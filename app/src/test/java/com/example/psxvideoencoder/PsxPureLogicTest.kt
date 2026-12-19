package com.example.psxvideoencoder

import com.example.psxvideoencoder.data.EncodePlanDefaults
import com.example.psxvideoencoder.data.FileNaming
import com.example.psxvideoencoder.data.LogBufferReducer
import com.example.psxvideoencoder.data.PsxFormat
import com.example.psxvideoencoder.data.SelfTestGenerator
import com.example.psxvideoencoder.nativebridge.ProbeInfo
import com.example.psxvideoencoder.nativebridge.StreamInfo
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class PsxPureLogicTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun `suggestOutputName maps input base name and format extension`() {
        assertEquals("intro.str", FileNaming.suggestOutputName("intro.mp4", PsxFormat.STR2CD))
        assertEquals("intro.str", FileNaming.suggestOutputName("intro.mp4", PsxFormat.STR2))
        assertEquals("bgm.xa", FileNaming.suggestOutputName("bgm.wav", PsxFormat.XACD))
        assertEquals("sfx.vag", FileNaming.suggestOutputName("folder/sfx.ogg", PsxFormat.VAG))
        assertEquals("cutscene.sbs", FileNaming.suggestOutputName("cutscene", PsxFormat.SBS2))
    }

    @Test
    fun `inferVerifyFormatFromName infers format from extension`() {
        assertEquals(PsxFormat.XACD, FileNaming.inferVerifyFormatFromName("music.xa"))
        assertEquals(PsxFormat.SPU, FileNaming.inferVerifyFormatFromName("sfx.spu"))
        assertEquals(PsxFormat.SPU, FileNaming.inferVerifyFormatFromName("voice.snd"))
        assertEquals(PsxFormat.VAG, FileNaming.inferVerifyFormatFromName("sample.vag"))
        assertEquals(PsxFormat.SBS2, FileNaming.inferVerifyFormatFromName("movie.sbs"))
        assertEquals(PsxFormat.STR2CD, FileNaming.inferVerifyFormatFromName("movie.str"))
    }

    @Test
    fun `parseFps parses integer and rational rates`() {
        assertEquals(15 to 1, FileNaming.parseFps("15"))
        assertEquals(30000 to 1001, FileNaming.parseFps(" 30000 / 1001 "))
        assertNull(FileNaming.parseFps(""))
        assertNull(FileNaming.parseFps("abc"))
    }

    @Test
    fun `computeDefaultBoxSize keeps SD within practical limit and scales down HD`() {
        val sdProbe = ProbeInfo(
            containerName = "avi",
            durationUs = 2_000_000L,
            audioStreamCount = 1,
            videoStreamCount = 1,
            streams = arrayOf(
                StreamInfo(0, 2, "rawvideo", true, 320, 240, 15, 1, 0, 0, 2_000_000L, 30)
            ),
            formatSupported = BooleanArray(9) { true },
            formatReasons = Array(9) { "Compatible" }
        )
        assertEquals(320 to 240, EncodePlanDefaults.computeDefaultBoxSize(sdProbe))

        val hdProbe = ProbeInfo(
            containerName = "mov,mp4",
            durationUs = 2_000_000L,
            audioStreamCount = 1,
            videoStreamCount = 1,
            streams = arrayOf(
                StreamInfo(0, 2, "h264", true, 1920, 1080, 30, 1, 0, 0, 2_000_000L, 60)
            ),
            formatSupported = BooleanArray(9) { true },
            formatReasons = Array(9) { "Compatible" }
        )
        val (w, h) = EncodePlanDefaults.computeDefaultBoxSize(hdProbe)
        assertEquals(0, w % 16)
        assertEquals(0, h % 16)
        assertTrue("Expected scaled width <= 720, got $w", w <= 720)
        assertTrue("Expected scaled height <= 416, got $h", h <= 416)
    }

    @Test
    fun `computeDefaultChannels selects stereo for XA when source has at least 2 channels`() {
        val stereoProbe = ProbeInfo(
            containerName = "wav",
            durationUs = 1_000_000L,
            audioStreamCount = 1,
            videoStreamCount = 0,
            streams = arrayOf(
                StreamInfo(0, 1, "pcm_s16le", true, 0, 0, 0, 0, 44100, 2, 1_000_000L, 0)
            ),
            formatSupported = BooleanArray(9) { true },
            formatReasons = Array(9) { "Compatible" }
        )
        assertEquals(2, EncodePlanDefaults.computeDefaultChannels(stereoProbe, PsxFormat.STR2CD))
        assertEquals(1, EncodePlanDefaults.computeDefaultChannels(stereoProbe, PsxFormat.VAG))
    }

    @Test
    fun `real progress percent and ETA return null when duration unknown`() {
        assertNull(EncodePlanDefaults.computeRealProgressPercent(500_000L, -1L))
        assertNull(EncodePlanDefaults.computeRealProgressPercent(500_000L, 0L))
        assertEquals(50, EncodePlanDefaults.computeRealProgressPercent(1_000_000L, 2_000_000L))
        assertEquals(2L, EncodePlanDefaults.computeEstimatedRemainingSeconds(1_000_000L, 3_000_000L, 1_000_000L))
    }

    @Test
    fun `LogBufferReducer caps buffer to 500 lines`() {
        var lines = emptyList<String>()
        for (i in 1..525) {
            lines = LogBufferReducer.appendLine(lines, "line $i")
        }
        assertEquals(500, lines.size)
        assertEquals("line 26", lines.first())
        assertEquals("line 525", lines.last())
    }

    @Test
    fun `SelfTestGenerator writes expected Y4M header and exact frame byte size`() {
        val out = File(tempFolder.root, "selftest.y4m")
        SelfTestGenerator.generateMovingPatternY4m(out, width = 160, height = 120, frameCount = 30, fpsNum = 15, fpsDen = 1)
        val header = "YUV4MPEG2 W160 H120 F15:1 Ip A1:1 C420\n"
        val frameMarker = "FRAME\n"
        val i420FrameBytes = 160 * 120 * 3 / 2
        val expectedBytes = header.length + 30L * (frameMarker.length + i420FrameBytes)
        assertEquals(expectedBytes, out.length())
    }
}
