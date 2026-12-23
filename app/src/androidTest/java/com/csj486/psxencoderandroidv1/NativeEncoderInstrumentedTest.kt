package com.csj486.psxencoderandroidv1

import android.content.Context
import android.os.ParcelFileDescriptor
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.csj486.psxencoderandroidv1.about.AboutActivity
import com.csj486.psxencoderandroidv1.data.BsCodec
import com.csj486.psxencoderandroidv1.data.ConvertOptions
import com.csj486.psxencoderandroidv1.data.EncodeOptions
import com.csj486.psxencoderandroidv1.data.OutputContainer
import com.csj486.psxencoderandroidv1.data.PsxFormat
import com.csj486.psxencoderandroidv1.data.SelfTestGenerator
import com.csj486.psxencoderandroidv1.nativebridge.NativeProgressCallback
import com.csj486.psxencoderandroidv1.nativebridge.NativePsxAvEnc
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File

@RunWith(AndroidJUnit4::class)
class NativeEncoderInstrumentedTest {

    @get:Rule
    val aboutComposeRule = createAndroidComposeRule<AboutActivity>()

    private fun context(): Context = ApplicationProvider.getApplicationContext()

    @Test
    fun aboutActivityRendersIdentityAndNavigatesToSubpages() {
        aboutComposeRule.onNodeWithTag("about_header_card").assertIsDisplayed()
        aboutComposeRule.onNode(
            hasText("com.csj486.psxencoderandroidv1") and hasAnyAncestor(hasTestTag("about_header_card"))
        ).assertIsDisplayed()
        aboutComposeRule.onNodeWithTag("nav_app_license").performScrollTo().performClick()
        aboutComposeRule.onNodeWithTag("subpage_app_license").assertIsDisplayed()
        aboutComposeRule.onNodeWithTag("about_nav_back").performClick()
        aboutComposeRule.onNodeWithTag("nav_privacy_policy").performScrollTo().performClick()
        aboutComposeRule.onNodeWithTag("subpage_privacy_policy").assertIsDisplayed()
    }

    @Test
    fun nativeLibraryLoadsAndReportsPinnedPsxavencAdpBuildInfo() {
        assertTrue("Expected libpsxavenc.so to load: ${NativePsxAvEnc.loadError}", NativePsxAvEnc.isLoaded)
        val info = NativePsxAvEnc.safeGetBuildInfo()
        assertTrue("Expected loaded=true", info.loaded)
        assertEquals("d014a2f322238f31ae46304f37f6dc69241372a6", info.upstreamCommit)
        assertFalse("STRSPU must be reported unsupported", info.strspuSupported)
        assertTrue("ADP must be reported supported", info.adpSupported)
        assertTrue("STRV must be reported supported", info.strvSupported)

        val caps = NativePsxAvEnc.safeGetConverterCaps()
        assertTrue("Expected converter caps loaded=true", caps.loaded)
        assertTrue("Expected built-in mpeg4 encoder", caps.hasVideoEncoder("mpeg4"))
        assertTrue("Expected built-in aac encoder", caps.hasAudioEncoder("aac"))
        assertTrue("Expected mp4 muxer", caps.hasMuxer("mp4"))
        assertTrue("Expected wav muxer", caps.hasMuxer("wav"))
    }

    @Test
    fun planRejectsStrspuAndAcceptsStrcdAdpAndStrv() {
        val strspu = NativePsxAvEnc.safeComputePlan(EncodeOptions(format = PsxFormat.STRSPU))
        assertFalse("STRSPU plan must be unsupported", strspu.supported)
        assertEquals("UNSUPPORTED_FEATURE", strspu.status)

        val strcd = NativePsxAvEnc.safeComputePlan(EncodeOptions(format = PsxFormat.STRCD, width = 320, height = 240))
        assertEquals("OK", strcd.status)
        assertEquals(2352, strcd.sectorSize)

        val adp = NativePsxAvEnc.safeComputePlan(EncodeOptions(format = PsxFormat.ADP, audioFrequency = 37800, audioChannels = 2))
        assertEquals("OK", adp.status)
        assertEquals(2324, adp.sectorSize)

        val strv = NativePsxAvEnc.safeComputePlan(EncodeOptions(format = PsxFormat.STRV, width = 320, height = 240))
        assertEquals("OK", strv.status)
        assertEquals(2048, strv.sectorSize)
    }

    @Test
    fun selfTestY4mEncodesStrcdAndStrvAndPassesVerifier() {
        val dir = context().cacheDir
        val inFile = File(dir, "it_selftest_${System.nanoTime()}.y4m")
        val strcdOut = File(dir, "it_selftest_${System.nanoTime()}.str")
        val strvOut = File(dir, "it_selftest_v_${System.nanoTime()}.str")
        try {
            SelfTestGenerator.generateMovingPatternY4m(inFile, width = 160, height = 128, frameCount = 30, fpsNum = 15, fpsDen = 1)

            val strcdOpts = EncodeOptions(
                format = PsxFormat.STRCD, bsCodec = BsCodec.V2,
                width = 160, height = 128, fpsNum = 15, fpsDen = 1, cdSpeed = 2
            )
            val strcdRes = encode(inFile, strcdOut, strcdOpts)
            assertTrue("STRCD encode failed: ${strcdRes.message}", strcdRes.isOk)
            assertTrue("Expected bytes written > 0", strcdRes.bytesWritten > 0)

            val strcdRep = verify(strcdOut, PsxFormat.STRCD.id, 160, 128, 0, true)
            assertTrue("STRCD verify failed: ${strcdRep.summary}", strcdRep.passed)
            assertEquals(0, strcdRep.edcErrors)

            val strvOpts = EncodeOptions(
                format = PsxFormat.STRV, bsCodec = BsCodec.V3,
                width = 160, height = 128, fpsNum = 15, fpsDen = 1, cdSpeed = 2
            )
            val strvRes = encode(inFile, strvOut, strvOpts)
            assertTrue("STRV encode failed: ${strvRes.message}", strvRes.isOk)

            val strvRep = verify(strvOut, PsxFormat.STRV.id, 160, 128, 0, false)
            assertTrue("STRV verify failed: ${strvRep.summary}", strvRep.passed)
        } finally {
            inFile.delete()
            strcdOut.delete()
            strvOut.delete()
        }
    }

    @Test
    fun sineWavEncodesAdpAndRoundTripsToWav() {
        val dir = context().cacheDir
        val inWav = File(dir, "it_sine_${System.nanoTime()}.wav")
        val adpFile = File(dir, "it_sine_${System.nanoTime()}.adp")
        val outWav = File(dir, "it_roundtrip_${System.nanoTime()}.wav")
        try {
            SelfTestGenerator.writeSineWav(inWav, sampleRate = 37800, channels = 2, durationSec = 1.0, freqHz = 440.0)
            val adpOpts = EncodeOptions(
                format = PsxFormat.ADP, audioFrequency = 37800, audioChannels = 2, audioBitDepth = 4
            )
            val encRes = encode(inWav, adpFile, adpOpts)
            assertTrue("ADP encode failed: ${encRes.message}", encRes.isOk)

            val adpRep = verify(adpFile, PsxFormat.ADP.id, 0, 0, 0, false)
            assertTrue("ADP verify failed: ${adpRep.summary}", adpRep.passed)

            val convOpts = ConvertOptions(
                sourceFormatOverride = PsxFormat.ADP.id,
                container = OutputContainer.WAV,
                audioCodec = "pcm_s16le",
                extractMode = 2
            )
            val convRes = ParcelFileDescriptor.open(adpFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(
                    outWav,
                    ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
                ).use { outPfd ->
                    NativePsxAvEnc.safeConvertFd(inPfd.fd, outPfd.fd, convOpts, null)
                }
            }
            assertTrue("ADP->WAV convert failed: ${convRes.message}", convRes.isOk)
            assertTrue("Expected WAV bytes > 44", outWav.length() > 44L)
        } finally {
            inWav.delete()
            adpFile.delete()
            outWav.delete()
        }
    }

    @Test
    fun strcdRoundTripsToMp4() {
        val dir = context().cacheDir
        val inY4m = File(dir, "it_rt_${System.nanoTime()}.y4m")
        val strFile = File(dir, "it_rt_${System.nanoTime()}.str")
        val mp4File = File(dir, "it_rt_${System.nanoTime()}.mp4")
        try {
            SelfTestGenerator.generateMovingPatternY4m(inY4m, width = 160, height = 128, frameCount = 15, fpsNum = 15, fpsDen = 1)
            val encRes = encode(
                inY4m,
                strFile,
                EncodeOptions(format = PsxFormat.STRCD, width = 160, height = 128, fpsNum = 15, fpsDen = 1, cdSpeed = 2)
            )
            assertTrue("STRCD encode failed: ${encRes.message}", encRes.isOk)

            val convOpts = ConvertOptions(
                sourceFormatOverride = PsxFormat.STRCD.id,
                container = OutputContainer.MP4,
                videoCodec = "mpeg4",
                audioCodec = "aac",
                extractMode = 1
            )
            val convRes = ParcelFileDescriptor.open(strFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(
                    mp4File,
                    ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
                ).use { outPfd ->
                    NativePsxAvEnc.safeConvertFd(inPfd.fd, outPfd.fd, convOpts, null)
                }
            }
            assertTrue("STRCD->MP4 convert failed: ${convRes.message}", convRes.isOk)
            assertTrue("Expected non-empty MP4 output", mp4File.length() > 0L)
        } finally {
            inY4m.delete()
            strFile.delete()
            mp4File.delete()
        }
    }

    @Test
    fun cancelStopsLongEncode() {
        val dir = context().cacheDir
        val inFile = File(dir, "it_cancel_${System.nanoTime()}.y4m")
        val outFile = File(dir, "it_cancel_${System.nanoTime()}.str")
        try {
            SelfTestGenerator.generateMovingPatternY4m(inFile, width = 320, height = 240, frameCount = 120, fpsNum = 15, fpsDen = 1)
            val cb = object : NativeProgressCallback {
                override fun onProgress(
                    bytesRead: Long, bytesWritten: Long, framesWritten: Long, sectorsWritten: Long,
                    avgQscale: Double, elapsedSec: Double, mediaSec: Double, totalDurationSec: Double,
                    progressPercent: Int, stage: String
                ) {
                    if (framesWritten >= 2L) NativePsxAvEnc.safeCancel()
                }
                override fun onLog(level: Int, message: String) = Unit
            }
            val res = ParcelFileDescriptor.open(inFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(
                    outFile,
                    ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
                ).use { outPfd ->
                    NativePsxAvEnc.safeEncodeFd(
                        inPfd.fd, outPfd.fd, inFile.name,
                        EncodeOptions(format = PsxFormat.STRCD, width = 320, height = 240),
                        outFile.name, cb
                    )
                }
            }
            assertEquals("Expected CANCELLED: ${res.message}", "CANCELLED", res.status)
        } finally {
            inFile.delete()
            outFile.delete()
        }
    }

    private fun encode(inFile: File, outFile: File, opts: EncodeOptions) =
        ParcelFileDescriptor.open(inFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
            ParcelFileDescriptor.open(
                outFile,
                ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
            ).use { outPfd ->
                NativePsxAvEnc.safeEncodeFd(inPfd.fd, outPfd.fd, inFile.name, opts, outFile.name, null)
            }
        }

    private fun verify(file: File, formatId: Int, w: Int, h: Int, align: Int, checkEcc: Boolean) =
        ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
            NativePsxAvEnc.safeVerifyFd(pfd.fd, formatId, w, h, align, checkEcc)
        }
}
