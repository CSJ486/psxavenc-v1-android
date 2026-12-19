package com.example.psxvideoencoder

import android.content.Context
import android.os.ParcelFileDescriptor
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.example.psxvideoencoder.data.PsxFormat
import com.example.psxvideoencoder.data.SelfTestGenerator
import com.example.psxvideoencoder.nativebridge.EncodeCallbacks
import com.example.psxvideoencoder.nativebridge.EncodeOptions
import com.example.psxvideoencoder.nativebridge.NativePsxAvEnc
import com.example.psxvideoencoder.nativebridge.NativeStatus
import com.example.psxvideoencoder.nativebridge.VerifyParams
import com.example.psxvideoencoder.nativebridge.VerifyReport
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.StandardCharsets
import kotlin.random.Random

@RunWith(AndroidJUnit4::class)
class NativeEncoderInstrumentedTest {

    private fun context(): Context = ApplicationProvider.getApplicationContext()

    @Test
    fun nativeLibraryLoadsAndBuildInfoIsNonEmpty() {
        assertTrue("Expected native library to load: ${NativePsxAvEnc.loadError}", NativePsxAvEnc.isLoaded)
        val info = NativePsxAvEnc.safeBuildInfo().getOrThrow()
        assertTrue("Expected non-empty build info", info.isNotBlank())
        assertTrue("Expected upstream commit in build info", info.contains("510b11ba44725037ce0b8ab043819fab6b16a33c"))
    }

    @Test
    fun selfTestY4mEncodesExactlyNFramesAndPassesVerifier() {
        val dir = context().cacheDir
        val inFile = File(dir, "it_selftest_${System.nanoTime()}.y4m")
        val outFile = File(dir, "it_selftest_${System.nanoTime()}.str")
        try {
            SelfTestGenerator.generateMovingPatternY4m(inFile, width = 160, height = 120, frameCount = 30, fpsNum = 15, fpsDen = 1)
            val opt = EncodeOptions(
                format = PsxFormat.STR2CD.id,
                videoWidth = 160,
                videoHeight = 120,
                videoFpsNum = 15,
                videoFpsDen = 1,
                cdSpeed = 2
            )
            val runOut = ParcelFileDescriptor.open(inFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(outFile, ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE).use { outPfd ->
                    NativePsxAvEnc.safeRun(opt, inPfd.fd, inFile.name, outPfd.fd, null)
                }
            }
            assertEquals("Expected OK status: ${runOut.error?.message}", NativeStatus.OK.code, runOut.statusCode)
            val res = runOut.result
            assertNotNull(res)
            assertEquals(30, res!!.framesEncoded)

            val verifyOut = ParcelFileDescriptor.open(outFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                NativePsxAvEnc.safeVerify(
                    pfd.fd,
                    PsxFormat.STR2CD.id,
                    VerifyParams(
                        expectedWidth = res.finalWidth,
                        expectedHeight = res.finalHeight,
                        expectedFramesEncoded = res.framesEncoded
                    )
                )
            }
            assertEquals(NativeStatus.OK.code, verifyOut.statusCode)
            val rep = verifyOut.report!!
            assertFalse("Expected verdict != FAIL: ${rep.issues.firstOrNull()?.message}", rep.verdict == VerifyReport.VERDICT_FAIL)
            assertEquals(30, rep.framesFound)
        } finally {
            inFile.delete()
            outFile.delete()
        }
    }

    @Test
    fun cancelStopsLongEncodeAndReturnsCancelled() {
        val dir = context().cacheDir
        val inFile = File(dir, "it_cancel_${System.nanoTime()}.y4m")
        val outFile = File(dir, "it_cancel_${System.nanoTime()}.str")
        try {
            SelfTestGenerator.generateMovingPatternY4m(inFile, width = 320, height = 240, frameCount = 120, fpsNum = 15, fpsDen = 1)
            val opt = EncodeOptions(format = PsxFormat.STR2CD.id, videoWidth = 320, videoHeight = 240)
            val callbacks = object : EncodeCallbacks {
                override fun onProgress(
                    stage: Int, mediaTimeUs: Long, durationUs: Long,
                    framesDecoded: Int, framesDropped: Int, framesDuplicated: Int,
                    framesEncoded: Int, sectorsWritten: Long, bytesWritten: Long,
                    avgQuantScale: Double, elapsedUs: Long
                ) {
                    if (framesEncoded >= 2) {
                        NativePsxAvEnc.nativeCancel()
                    }
                }
                override fun onLog(level: Int, message: String) = Unit
            }
            val runOut = ParcelFileDescriptor.open(inFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(outFile, ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE).use { outPfd ->
                    NativePsxAvEnc.safeRun(opt, inPfd.fd, inFile.name, outPfd.fd, callbacks)
                }
            }
            assertEquals(NativeStatus.CANCELLED.code, runOut.statusCode)
        } finally {
            inFile.delete()
            outFile.delete()
        }
    }

    @Test
    fun validateRejectsInvalidArgumentsPerRuleFamily() {
        // Invalid format
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = 99), null).statusCode)
        // Invalid file/channel number
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.XA.id, fileNumber = 300), null).statusCode)
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.XA.id, channelNumber = 40), null).statusCode)
        // XA invalid sample rate & bits & channels
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.XA.id, frequency = 44100), null).statusCode)
        val badBits = NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.XA.id, bitsPerSample = 16), null)
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, badBits.statusCode)
        assertTrue(badBits.error?.message?.contains("16") == true)
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.XA.id, channels = 3), null).statusCode)
        // SPU/VAG loop on XA, missing interleave on spui, frequency <= 0
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.XA.id, loop = true), null).statusCode)
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.SPUI.id, interleave = 0), null).statusCode)
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.VAG.id, frequency = 0), null).statusCode)
        // Video size / fps / sbs2 alignment
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.STR2.id, videoWidth = 1400), null).statusCode)
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.STR2.id, videoFpsNum = 60, videoFpsDen = 1), null).statusCode)
        assertEquals(NativeStatus.INVALID_ARGUMENT.code, NativePsxAvEnc.safeValidate(EncodeOptions(format = PsxFormat.SBS2.id, alignment = 128), null).statusCode)
    }

    @Test
    fun u5NoiseFrame1280x768ReturnsFrameTooLargeWithoutCrash() {
        val dir = context().cacheDir
        val inFile = File(dir, "it_u5_noise_${System.nanoTime()}.y4m")
        val outFile = File(dir, "it_u5_noise_${System.nanoTime()}.str")
        try {
            writeRandomNoiseY4m(inFile, width = 1280, height = 768, frameCount = 2)
            val opt = EncodeOptions(
                format = PsxFormat.STR2CD.id,
                videoWidth = 1280,
                videoHeight = 768,
                ignoreAspectRatio = true
            )
            val runOut = ParcelFileDescriptor.open(inFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(outFile, ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE).use { outPfd ->
                    NativePsxAvEnc.safeRun(opt, inPfd.fd, inFile.name, outPfd.fd, null)
                }
            }
            assertEquals(NativeStatus.FRAME_TOO_LARGE.code, runOut.statusCode)
        } finally {
            inFile.delete()
            outFile.delete()
        }
    }

    @Test
    fun u20HighEntropyAviWithAudioEncodesAll30Frames() {
        val dir = context().cacheDir
        val inFile = File(dir, "it_u20_${System.nanoTime()}.avi")
        val outFile = File(dir, "it_u20_${System.nanoTime()}.str")
        try {
            writeUncompressedI420PcmAvi(inFile, width = 320, height = 240, fps = 15, frameCount = 30, sampleRate = 44100)
            val opt = EncodeOptions(
                format = PsxFormat.STR2.id,
                frequency = 37800,
                bitsPerSample = 4,
                channels = 2,
                cdSpeed = 2,
                videoWidth = 320,
                videoHeight = 240,
                videoFpsNum = 15,
                videoFpsDen = 1
            )
            val runOut = ParcelFileDescriptor.open(inFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(outFile, ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE).use { outPfd ->
                    NativePsxAvEnc.safeRun(opt, inPfd.fd, inFile.name, outPfd.fd, null)
                }
            }
            assertEquals("Expected OK status: ${runOut.error?.message}", NativeStatus.OK.code, runOut.statusCode)
            val res = runOut.result!!
            assertEquals(30, res.framesEncoded)

            val verifyOut = ParcelFileDescriptor.open(outFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                NativePsxAvEnc.safeVerify(
                    pfd.fd,
                    PsxFormat.STR2.id,
                    VerifyParams(
                        expectedWidth = 320,
                        expectedHeight = 240,
                        expectedFrequency = 37800,
                        expectedChannels = 2,
                        expectedBitsPerSample = 4,
                        expectedCdSpeed = 2,
                        expectedFramesEncoded = 30
                    )
                )
            }
            assertEquals(NativeStatus.OK.code, verifyOut.statusCode)
            val rep = verifyOut.report!!
            assertEquals(30, rep.framesFound)
            assertFalse(rep.verdict == VerifyReport.VERDICT_FAIL)
        } finally {
            inFile.delete()
            outFile.delete()
        }
    }

    private fun writeRandomNoiseY4m(file: File, width: Int, height: Int, frameCount: Int) {
        val rng = Random(42)
        val frameSize = width * height * 3 / 2
        val buf = ByteArray(frameSize)
        BufferedOutputStream(FileOutputStream(file)).use { bos ->
            bos.write("YUV4MPEG2 W$width H$height F15:1 Ip A1:1 C420\n".toByteArray(StandardCharsets.US_ASCII))
            repeat(frameCount) {
                bos.write("FRAME\n".toByteArray(StandardCharsets.US_ASCII))
                rng.nextBytes(buf)
                bos.write(buf)
            }
            bos.flush()
        }
    }

    private fun writeUncompressedI420PcmAvi(
        file: File,
        width: Int,
        height: Int,
        fps: Int,
        frameCount: Int,
        sampleRate: Int
    ) {
        val rng = Random(1337)
        val videoFrameBytes = width * height * 3 / 2
        val audioSamplesTotal = (sampleRate * frameCount) / fps
        val audioChunkSamples = sampleRate / fps
        val audioBlockAlign = 4 // 16-bit stereo

        val moviPayload = mutableListOf<Pair<String, ByteArray>>()
        var remainingSamples = audioSamplesTotal
        for (i in 0 until frameCount) {
            val vBytes = ByteArray(videoFrameBytes)
            rng.nextBytes(vBytes)
            moviPayload += "00dc" to vBytes

            val nSamp = if (i == frameCount - 1) remainingSamples else audioChunkSamples
            remainingSamples -= nSamp
            val aBuf = ByteBuffer.allocate(nSamp * audioBlockAlign).order(ByteOrder.LITTLE_ENDIAN)
            for (s in 0 until nSamp) {
                val sample = (kotlin.math.sin(2.0 * kotlin.math.PI * 440.0 * s / sampleRate) * 12000.0).toInt().toShort()
                aBuf.putShort(sample)
                aBuf.putShort(sample)
            }
            moviPayload += "01wb" to aBuf.array()
        }

        val moviListDataSize = 4 + moviPayload.sumOf { 8 + ((it.second.size + 1) and -2) }
        val idx1Size = moviPayload.size * 16

        fun chunk(fourCc: String, data: ByteArray): ByteArray {
            val padded = (data.size + 1) and -2
            return ByteBuffer.allocate(8 + padded).order(ByteOrder.LITTLE_ENDIAN).apply {
                put(fourCc.toByteArray(StandardCharsets.US_ASCII))
                putInt(data.size)
                put(data)
                if (padded > data.size) put(0)
            }.array()
        }

        fun list(fourCc: String, children: List<ByteArray>): ByteArray {
            val total = 4 + children.sumOf { it.size }
            return ByteBuffer.allocate(8 + total).order(ByteOrder.LITTLE_ENDIAN).apply {
                put("LIST".toByteArray(StandardCharsets.US_ASCII))
                putInt(total)
                put(fourCc.toByteArray(StandardCharsets.US_ASCII))
                children.forEach { put(it) }
            }.array()
        }

        val avih = ByteBuffer.allocate(56).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(1_000_000 / fps)
            putInt(videoFrameBytes * fps + sampleRate * audioBlockAlign)
            putInt(0)
            putInt(0x10) // AVIF_HASINDEX
            putInt(frameCount)
            putInt(0)
            putInt(2) // 2 streams
            putInt(videoFrameBytes)
            putInt(width)
            putInt(height)
            putInt(0); putInt(0); putInt(0); putInt(0)
        }.array()

        val strhVid = ByteBuffer.allocate(56).order(ByteOrder.LITTLE_ENDIAN).apply {
            put("vids".toByteArray(StandardCharsets.US_ASCII))
            put("I420".toByteArray(StandardCharsets.US_ASCII))
            putInt(0); putShort(0); putShort(0); putInt(0)
            putInt(1)
            putInt(fps)
            putInt(0)
            putInt(frameCount)
            putInt(videoFrameBytes)
            putInt(-1)
            putInt(0)
            putShort(0); putShort(0); putShort(width.toShort()); putShort(height.toShort())
        }.array()

        val strfVid = ByteBuffer.allocate(40).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(40)
            putInt(width)
            putInt(height)
            putShort(1)
            putShort(12)
            put("I420".toByteArray(StandardCharsets.US_ASCII))
            putInt(videoFrameBytes)
            putInt(0); putInt(0); putInt(0); putInt(0)
        }.array()

        val strhAud = ByteBuffer.allocate(56).order(ByteOrder.LITTLE_ENDIAN).apply {
            put("auds".toByteArray(StandardCharsets.US_ASCII))
            putInt(0)
            putInt(0); putShort(0); putShort(0); putInt(0)
            putInt(1)
            putInt(sampleRate)
            putInt(0)
            putInt(audioSamplesTotal)
            putInt(audioChunkSamples * audioBlockAlign)
            putInt(-1)
            putInt(audioBlockAlign)
            putShort(0); putShort(0); putShort(0); putShort(0)
        }.array()

        val strfAud = ByteBuffer.allocate(18).order(ByteOrder.LITTLE_ENDIAN).apply {
            putShort(1) // PCM
            putShort(2)
            putInt(sampleRate)
            putInt(sampleRate * audioBlockAlign)
            putShort(audioBlockAlign.toShort())
            putShort(16)
            putShort(0)
        }.array()

        val strlVid = list("strl", listOf(chunk("strh", strhVid), chunk("strf", strfVid)))
        val strlAud = list("strl", listOf(chunk("strh", strhAud), chunk("strf", strfAud)))
        val hdrl = list("hdrl", listOf(chunk("avih", avih), strlVid, strlAud))

        val riffPayloadSize = 4 + hdrl.size + (8 + moviListDataSize) + (8 + idx1Size)
        BufferedOutputStream(FileOutputStream(file)).use { bos ->
            val top = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN).apply {
                put("RIFF".toByteArray(StandardCharsets.US_ASCII))
                putInt(riffPayloadSize)
                put("AVI ".toByteArray(StandardCharsets.US_ASCII))
            }.array()
            bos.write(top)
            bos.write(hdrl)

            val moviHdr = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN).apply {
                put("LIST".toByteArray(StandardCharsets.US_ASCII))
                putInt(moviListDataSize)
                put("movi".toByteArray(StandardCharsets.US_ASCII))
            }.array()
            bos.write(moviHdr)

            val idxBuf = ByteBuffer.allocate(idx1Size).order(ByteOrder.LITTLE_ENDIAN)
            var offsetInMovi = 4
            for ((fourCc, data) in moviPayload) {
                bos.write(chunk(fourCc, data))
                idxBuf.put(fourCc.toByteArray(StandardCharsets.US_ASCII))
                idxBuf.putInt(0x10)
                idxBuf.putInt(offsetInMovi)
                idxBuf.putInt(data.size)
                offsetInMovi += 8 + ((data.size + 1) and -2)
            }

            bos.write(chunk("idx1", idxBuf.array()))
            bos.flush()
        }
    }
}
