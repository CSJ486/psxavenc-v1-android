package com.csj486.psxencoderandroidv1

import com.csj486.psxencoderandroidv1.data.BsCodec
import com.csj486.psxencoderandroidv1.data.EncodeOptions
import com.csj486.psxencoderandroidv1.data.FileNaming
import com.csj486.psxencoderandroidv1.data.OutputContainer
import com.csj486.psxencoderandroidv1.data.PsxFlags
import com.csj486.psxencoderandroidv1.data.PsxFormat
import com.csj486.psxencoderandroidv1.data.SelfTestGenerator
import com.csj486.psxencoderandroidv1.nativebridge.ConverterCaps
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.StandardCharsets

class PsxPureLogicTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun `application identity matches required package ID and upstream metadata`() {
        assertEquals("com.csj486.psxencoderandroidv1", BuildConfig.APPLICATION_ID)
        assertEquals("8.0.1", BuildConfig.FFMPEG_VERSION)
        assertEquals("d014a2f322238f31ae46304f37f6dc69241372a6", BuildConfig.UPSTREAM_COMMIT)
    }

    @Test
    fun `PsxFormat exposes 12 upstream formats with 11 supported and STRSPU disabled`() {
        assertEquals(12, PsxFormat.entries.size)
        assertEquals(11, PsxFormat.supportedEntries.size)
        assertFalse(PsxFormat.STRSPU.supported)
        assertEquals(8, PsxFormat.STRSPU.id)
        assertTrue(PsxFormat.ADP.supported)
        assertEquals(11, PsxFormat.ADP.id)
        assertEquals(".adp", PsxFormat.ADP.extension)
        assertTrue(PsxFormat.STRV.supported)
        assertEquals(9, PsxFormat.STRV.id)
        assertEquals(PsxFormat.STRCD, PsxFormat.fromId(999))
        assertEquals(PsxFormat.ADP, PsxFormat.fromId(11))
    }

    @Test
    fun `BsCodec defines v2, v3, and v3dc matching upstream IDs`() {
        assertEquals(3, BsCodec.entries.size)
        assertEquals("v2", BsCodec.V2.cliName)
        assertEquals("v3", BsCodec.V3.cliName)
        assertEquals("v3dc", BsCodec.V3DC.cliName)
        assertEquals(BsCodec.V3DC, BsCodec.fromId(2))
        assertEquals(BsCodec.V2, BsCodec.fromId(-1))
    }

    @Test
    fun `OutputContainer defines 14 containers and flags external codec requirements honestly`() {
        assertEquals(14, OutputContainer.entries.size)
        assertEquals("mpeg4", OutputContainer.MP4.defaultVideoCodec)
        assertEquals("aac", OutputContainer.MP4.defaultAudioCodec)
        assertEquals("libvpx", OutputContainer.WEBM.defaultVideoCodec)
        assertEquals("libmp3lame", OutputContainer.MP3.defaultAudioCodec)
        assertEquals("pcm_s16le", OutputContainer.WAV.defaultAudioCodec)
        assertEquals("pcm_s16be", OutputContainer.AIFF.defaultAudioCodec)
        assertTrue(OutputContainer.FLAC.audioOnly)
        assertFalse(OutputContainer.MKV.audioOnly)
    }

    @Test
    fun `EncodeOptions toFlags packs all selected bit flags correctly`() {
        val defaults = EncodeOptions()
        assertEquals(PsxFlags.FLAG_QUIET or PsxFlags.FLAG_HIDE_PROGRESS, defaults.toFlags())

        val all = EncodeOptions(
            ignoreAspect = true,
            trailingAudio = true,
            enableLoop = true,
            noLeadingDummy = true,
            loopMs = 1250
        ).toFlags()
        assertTrue((all and PsxFlags.FLAG_BS_IGNORE_ASPECT) != 0)
        assertTrue((all and PsxFlags.FLAG_STR_TRAILING_AUDIO) != 0)
        assertTrue((all and PsxFlags.FLAG_SPU_ENABLE_LOOP) != 0)
        assertTrue((all and PsxFlags.FLAG_SPU_NO_LEADING_DUMMY) != 0)
        assertTrue((all and PsxFlags.FLAG_OVERRIDE_LOOP_POINT) != 0)
    }

    @Test
    fun `FileNaming builds collision-safe output and converted names`() {
        assertEquals("intro.str", FileNaming.buildOutputName("intro.mp4", PsxFormat.STRCD))
        assertEquals("bgm.adp", FileNaming.buildOutputName("bgm.wav", PsxFormat.ADP))
        assertEquals(
            "bgm_2.adp",
            FileNaming.buildOutputName("bgm.wav", PsxFormat.ADP, setOf("bgm.adp"))
        )
        assertEquals(
            "movie_conv.mp4",
            FileNaming.buildConvertedOutputName("movie.str", OutputContainer.MP4)
        )
        assertEquals(
            "movie_conv_2.mp4",
            FileNaming.buildConvertedOutputName("movie.str", OutputContainer.MP4, setOf("movie_conv.mp4"))
        )
        assertEquals("a_b_c.vag", FileNaming.buildOutputName("a:b?c.wav", PsxFormat.VAG))
    }

    @Test
    fun `FileNaming helpers format byte sizes and enforce 16px alignment`() {
        assertEquals("512 B", FileNaming.formatBytes(512))
        assertEquals("2.0 KB", FileNaming.formatBytes(2048))
        assertEquals("1.50 MB", FileNaming.formatBytes(1536L * 1024L))
        assertTrue(FileNaming.isEvenMultipleOf16(320))
        assertFalse(FileNaming.isEvenMultipleOf16(322))
        assertFalse(FileNaming.isEvenMultipleOf16(8))
        assertEquals(320, FileNaming.roundUp16(310))
        assertEquals(16, FileNaming.roundUp16(1))
    }

    @Test
    fun `ConverterCaps reports unavailable state clearly when native library is not loaded`() {
        val caps = ConverterCaps(loaded = false)
        assertFalse(caps.hasVideoEncoder("mpeg4"))
        assertTrue(caps.formatMatrix().contains("8.0.1"))
    }

    @Test
    fun `SelfTestGenerator writes exact Y4M dimensions and valid RIFF WAVE PCM`() {
        val y4m = File(tempFolder.root, "selftest.y4m")
        SelfTestGenerator.generateMovingPatternY4m(y4m, width = 160, height = 120, frameCount = 30, fpsNum = 15, fpsDen = 1)
        val header = "YUV4MPEG2 W160 H120 F15:1 Ip A1:1 C420\n"
        val frameMarker = "FRAME\n"
        val i420FrameBytes = 160 * 120 * 3 / 2
        val expectedY4mBytes = header.length + 30L * (frameMarker.length + i420FrameBytes)
        assertEquals(expectedY4mBytes, y4m.length())

        val wav = File(tempFolder.root, "selftest.wav")
        SelfTestGenerator.writeSineWav(wav, sampleRate = 37800, channels = 2, durationSec = 0.5, freqHz = 440.0)
        val bytes = wav.readBytes()
        val riff = String(bytes, 0, 4, StandardCharsets.US_ASCII)
        val wave = String(bytes, 8, 4, StandardCharsets.US_ASCII)
        val dataSize = ByteBuffer.wrap(bytes, 40, 4).order(ByteOrder.LITTLE_ENDIAN).int
        assertEquals("RIFF", riff)
        assertEquals("WAVE", wave)
        assertEquals(18900 * 2 * 2, dataSize)
        assertEquals(44 + dataSize, bytes.size)
    }
}
