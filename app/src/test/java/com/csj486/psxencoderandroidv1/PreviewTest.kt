package com.csj486.psxencoderandroidv1

import android.content.Intent
import android.net.Uri
import android.os.Looper
import android.widget.LinearLayout
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import com.csj486.psxencoderandroidv1.about.AboutFragment
import com.csj486.psxencoderandroidv1.about.PsxAboutTheme
import com.csj486.psxencoderandroidv1.data.PsxFormat
import com.csj486.psxencoderandroidv1.preview.PreviewFormatInspector
import com.csj486.psxencoderandroidv1.preview.PreviewFragment
import com.csj486.psxencoderandroidv1.preview.PreviewManualConfig
import com.csj486.psxencoderandroidv1.preview.PreviewMediaInfo
import com.csj486.psxencoderandroidv1.preview.PreviewPlaybackState
import com.csj486.psxencoderandroidv1.preview.PreviewPlaylistItem
import com.csj486.psxencoderandroidv1.preview.PreviewScreenContent
import com.csj486.psxencoderandroidv1.preview.PreviewStats
import com.csj486.psxencoderandroidv1.preview.PreviewUiState
import com.csj486.psxencoderandroidv1.preview.formatPreviewTimeMs
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [36])
class PreviewTest {

    @get:Rule
    val composeRule = createComposeRule()

    private fun putLe16(buf: ByteArray, off: Int, v: Int) {
        buf[off] = (v and 0xFF).toByte()
        buf[off + 1] = ((v ushr 8) and 0xFF).toByte()
    }

    private fun putBe16(buf: ByteArray, off: Int, v: Int) {
        buf[off] = ((v ushr 8) and 0xFF).toByte()
        buf[off + 1] = (v and 0xFF).toByte()
    }

    private fun putBe32(buf: ByteArray, off: Int, v: Long) {
        buf[off] = ((v ushr 24) and 0xFF).toByte()
        buf[off + 1] = ((v ushr 16) and 0xFF).toByte()
        buf[off + 2] = ((v ushr 8) and 0xFF).toByte()
        buf[off + 3] = (v and 0xFF).toByte()
    }

    private fun putAscii(buf: ByteArray, off: Int, s: String) {
        for (i in s.indices) buf[off + i] = s[i].code.toByte()
    }

    private fun putCdSync(buf: ByteArray, off: Int) {
        buf[off] = 0x00
        for (i in 1..10) buf[off + i] = 0xFF.toByte()
        buf[off + 11] = 0x00
    }

    @Test
    fun `PreviewFormatInspector detects all 11 PSX formats and rejects corrupt input`() {
        // Empty / corrupt
        assertFalse(PreviewFormatInspector.inspect(ByteArray(0), 0, "empty.str").ok)
        assertFalse(PreviewFormatInspector.inspect(ByteArray(64) { 0x55 }, 64, "junk.bin").ok)

        // ADP (AIFF-APCM, 44100 Hz = IEEE 80-bit: 0x400E 0xAC440000 0x00000000)
        val adp = ByteArray(64)
        putAscii(adp, 0, "FORM")
        putAscii(adp, 8, "AIFF")
        putAscii(adp, 12, "COMM")
        putBe16(adp, 20, 2)
        putBe32(adp, 22, 44100L)
        putBe16(adp, 26, 4)
        adp[28] = 0x40; adp[29] = 0x0E
        putBe32(adp, 30, 0xAC440000L)
        putAscii(adp, 38, "APCM")
        putBe32(adp, 50, 2324L)
        val adpInfo = PreviewFormatInspector.inspect(adp, 2324L + 54L, "music.adp")
        assertTrue(adpInfo.ok)
        assertEquals(PsxFormat.ADP.id, adpInfo.psxFormatId)
        assertEquals(44100, adpInfo.sampleRate)
        assertEquals(2, adpInfo.channels)
        assertTrue(adpInfo.isSeekable)

        // VAGp
        val vag = ByteArray(64)
        putAscii(vag, 0, "VAGp")
        putBe32(vag, 0x0C, 1600L)
        putBe32(vag, 0x10, 22050L)
        val vagInfo = PreviewFormatInspector.inspect(vag, 1648L, "sfx.vag")
        assertTrue(vagInfo.ok)
        assertEquals(PsxFormat.VAG.id, vagInfo.psxFormatId)
        assertEquals(22050, vagInfo.sampleRate)
        assertEquals(1, vagInfo.channels)

        // VAGi
        val vagi = ByteArray(64)
        putAscii(vagi, 0, "VAGi")
        vagi[0x08] = 0x00; vagi[0x09] = 0x08 // 2048 LE
        putBe32(vagi, 0x0C, 4096L)
        putBe32(vagi, 0x10, 44100L)
        vagi[0x1E] = 2
        val vagiInfo = PreviewFormatInspector.inspect(vagi, 10240L, "bgm.vagi")
        assertTrue(vagiInfo.ok)
        assertEquals(PsxFormat.VAGI.id, vagiInfo.psxFormatId)
        assertEquals(2, vagiInfo.channels)
        assertEquals(2048, vagiInfo.interleave)

        // STRCD (2352 B/sector, video + audio)
        val strcd = ByteArray(2352 * 2)
        putCdSync(strcd, 0)
        strcd[18] = 0x08
        putLe16(strcd, 24, 0x0160)
        putLe16(strcd, 24 + 8, 150)
        putLe16(strcd, 24 + 16, 320)
        putLe16(strcd, 24 + 18, 240)
        strcd[24 + 26] = 2
        putCdSync(strcd, 2352)
        strcd[2352 + 18] = 0x64
        strcd[2352 + 19] = 0x01 // stereo 37800 4-bit
        val strcdInfo = PreviewFormatInspector.inspect(strcd, (2352 * 150).toLong(), "movie.strcd")
        assertTrue(strcdInfo.ok)
        assertEquals(PsxFormat.STRCD.id, strcdInfo.psxFormatId)
        assertTrue(strcdInfo.hasVideo && strcdInfo.hasAudio)
        assertEquals(320, strcdInfo.width)
        assertEquals(240, strcdInfo.height)
        assertEquals(37800, strcdInfo.sampleRate)

        // XACD (2352 B/sector, audio only)
        val xacd = ByteArray(2352)
        putCdSync(xacd, 0)
        xacd[18] = 0x64
        xacd[19] = 0x05 // stereo 18900
        val xacdInfo = PreviewFormatInspector.inspect(xacd, 2352L * 30L, "audio.xacd")
        assertTrue(xacdInfo.ok)
        assertEquals(PsxFormat.XACD.id, xacdInfo.psxFormatId)
        assertFalse(xacdInfo.hasVideo)
        assertTrue(xacdInfo.hasAudio)
        assertEquals(18900, xacdInfo.sampleRate)

        // STR (2336 B/sector)
        val str = ByteArray(2336)
        str[0] = 0x01; str[1] = 0x01; str[2] = 0x08; str[3] = 0x00
        System.arraycopy(str, 0, str, 4, 4)
        putLe16(str, 8, 0x0160)
        putLe16(str, 8 + 16, 256)
        putLe16(str, 8 + 18, 192)
        str[8 + 26] = 3
        val strInfo = PreviewFormatInspector.inspect(str, 2336L * 10L, "clip.str")
        assertTrue(strInfo.ok)
        assertEquals(PsxFormat.STR.id, strInfo.psxFormatId)
        assertEquals(3, strInfo.bsVersion)

        // XA (2336 B/sector, audio only)
        val xa = ByteArray(2336)
        xa[0] = 0x01; xa[1] = 0x01; xa[2] = 0x64; xa[3] = 0x01
        System.arraycopy(xa, 0, xa, 4, 4)
        val xaInfo = PreviewFormatInspector.inspect(xa, 2336L * 10L, "voice.xa")
        assertTrue(xaInfo.ok)
        assertEquals(PsxFormat.XA.id, xaInfo.psxFormatId)
        assertFalse(xaInfo.hasVideo)
        assertTrue(xaInfo.hasAudio)

        // STRV (2048 B/sector)
        val strv = ByteArray(2048)
        putLe16(strv, 0, 0x0160)
        putLe16(strv, 16, 320)
        putLe16(strv, 18, 224)
        strv[26] = 2
        val strvInfo = PreviewFormatInspector.inspect(strv, 2048L * 5L, "vidonly.strv")
        assertTrue(strvInfo.ok)
        assertEquals(PsxFormat.STRV.id, strvInfo.psxFormatId)
        assertTrue(strvInfo.hasVideo && !strvInfo.hasAudio)

        // SBS raw BS frames
        val sbs = ByteArray(16)
        sbs[3] = 0x38; sbs[6] = 0x02
        val sbsInfo = PreviewFormatInspector.inspect(
            sbs, 65536L * 4L, "raw.sbs",
            PreviewManualConfig(width = 320, height = 240, sbsAlign = 65536)
        )
        assertTrue(sbsInfo.ok)
        assertEquals(PsxFormat.SBS.id, sbsInfo.psxFormatId)
        assertEquals(4, sbsInfo.frameCount)

        // Headerless SPU & SPUI via manual config
        val spuInfo = PreviewFormatInspector.inspect(
            ByteArray(16), 1600L, "raw.spu",
            PreviewManualConfig(formatHintId = PsxFormat.SPU.id, sampleRate = 44100)
        )
        assertTrue(spuInfo.ok)
        assertEquals(PsxFormat.SPU.id, spuInfo.psxFormatId)

        val spuiInfo = PreviewFormatInspector.inspect(
            ByteArray(16), 3200L, "raw.spui",
            PreviewManualConfig(formatHintId = PsxFormat.SPUI.id, sampleRate = 44100, channels = 2, interleave = 1024)
        )
        assertTrue(spuiInfo.ok)
        assertEquals(PsxFormat.SPUI.id, spuiInfo.psxFormatId)
        assertEquals(2, spuiInfo.channels)
    }

    @Test
    fun `PreviewFormatInspector computes exact XA and XACD durations across modes`() {
        // 37.8 kHz stereo 4-bit: 2016 frames/sector -> 3450 sectors = 184,000 ms (previously 23,000 ms!)
        val xaStereo4 = ByteArray(2336)
        xaStereo4[0] = 0x01; xaStereo4[1] = 0x01; xaStereo4[2] = 0x64; xaStereo4[3] = 0x01
        System.arraycopy(xaStereo4, 0, xaStereo4, 4, 4)
        val info378S4 = PreviewFormatInspector.inspect(xaStereo4, 2336L * 3450L, "song.xa")
        assertTrue(info378S4.ok)
        assertEquals(PsxFormat.XA.id, info378S4.psxFormatId)
        assertEquals(184_000L, info378S4.durationMs)
        assertEquals("03:04", formatPreviewTimeMs(info378S4.durationMs))

        // 18.9 kHz mono 4-bit: 4032 frames/sector -> 100 sectors = 21,333 ms
        val xaMono189 = ByteArray(2336)
        xaMono189[0] = 0x01; xaMono189[1] = 0x00; xaMono189[2] = 0x64; xaMono189[3] = 0x04
        System.arraycopy(xaMono189, 0, xaMono189, 4, 4)
        val info189M4 = PreviewFormatInspector.inspect(xaMono189, 2336L * 100L, "voice_mono.xa")
        assertTrue(info189M4.ok)
        assertEquals(21_333L, info189M4.durationMs)

        // 37.8 kHz stereo 8-bit: 1008 frames/sector -> 375 sectors = 10,000 ms
        val xaStereo8 = ByteArray(2336)
        xaStereo8[0] = 0x01; xaStereo8[1] = 0x00; xaStereo8[2] = 0x64; xaStereo8[3] = 0x11
        System.arraycopy(xaStereo8, 0, xaStereo8, 4, 4)
        val info378S8 = PreviewFormatInspector.inspect(xaStereo8, 2336L * 375L, "hifi.xa")
        assertTrue(info378S8.ok)
        assertEquals(10_000L, info378S8.durationMs)

        // XACD 37.8 kHz stereo 4-bit: 1875 sectors = 100,000 ms
        val xacd = ByteArray(2352)
        putCdSync(xacd, 0)
        xacd[18] = 0x64; xacd[19] = 0x01
        val infoXacd = PreviewFormatInspector.inspect(xacd, 2352L * 1875L, "track.xacd")
        assertTrue(infoXacd.ok)
        assertEquals(PsxFormat.XACD.id, infoXacd.psxFormatId)
        assertEquals(100_000L, infoXacd.durationMs)
    }

    @Test
    fun `PreviewFormatInspector detects late audio and 24 25 30 fps STR streams`() {
        fun buildStr2x(totalSectors: Int, audioEvery: Int, videoStarts: Set<Int>): ByteArray {
            val buf = ByteArray(totalSectors * 2336)
            for (s in 0 until totalSectors) {
                val base = s * 2336
                if (audioEvery > 0 && s > 0 && (s % audioEvery) == 0) {
                    buf[base] = 0x01; buf[base + 1] = 0x01; buf[base + 2] = 0x64; buf[base + 3] = 0x01
                    System.arraycopy(buf, base, buf, base + 4, 4)
                } else {
                    buf[base] = 0x01; buf[base + 1] = 0x01; buf[base + 2] = 0x08; buf[base + 3] = 0x00
                    System.arraycopy(buf, base, buf, base + 4, 4)
                    putLe16(buf, base + 8, 0x0160)
                    putLe16(buf, base + 8 + 4, if (s in videoStarts) 0 else 1)
                    putLe16(buf, base + 8 + 6, 5)
                    putLe16(buf, base + 8 + 16, 320)
                    putLe16(buf, base + 8 + 18, 240)
                    buf[base + 8 + 26] = 2
                }
            }
            return buf
        }

        // 30 fps @ 2x CD (150 sec/s -> 5 sectors/frame), audio first appears at sector 8 (> 4!)
        val str30 = buildStr2x(
            totalSectors = 25,
            audioEvery = 8,
            videoStarts = setOf(0, 5, 10, 15, 20)
        )
        val info30 = PreviewFormatInspector.inspect(str30, str30.size.toLong(), "clip30.str")
        assertTrue(info30.ok)
        assertTrue(info30.hasVideo && info30.hasAudio)
        assertEquals(37800, info30.sampleRate)
        assertEquals(30, info30.fpsNum)
        assertEquals(1, info30.fpsDen)

        // 25 fps @ 2x CD (150 sec/s -> 6 sectors/frame)
        val str25 = buildStr2x(
            totalSectors = 24,
            audioEvery = 8,
            videoStarts = setOf(0, 6, 12, 18)
        )
        val info25 = PreviewFormatInspector.inspect(str25, str25.size.toLong(), "clip25.str")
        assertTrue(info25.ok)
        assertEquals(25, info25.fpsNum)
        assertEquals(1, info25.fpsDen)

        // 24 fps @ 2x CD (150 sec/s -> 6.25 sectors/frame: 0, 6, 12, 19, 25 -> 25/4 = 6.25 -> 24.0 fps)
        val str24 = buildStr2x(
            totalSectors = 28,
            audioEvery = 8,
            videoStarts = setOf(0, 6, 12, 19, 25)
        )
        val info24 = PreviewFormatInspector.inspect(str24, str24.size.toLong(), "clip24.str")
        assertTrue(info24.ok)
        assertEquals(24, info24.fpsNum)
        assertEquals(1, info24.fpsDen)

        // STRV 30 fps (2048 B/sector, 5 sectors/frame)
        val strv = ByteArray(2048 * 20)
        for (s in 0 until 20) {
            val base = s * 2048
            putLe16(strv, base, 0x0160)
            putLe16(strv, base + 4, s % 5)
            putLe16(strv, base + 6, 5)
            putLe16(strv, base + 16, 320)
            putLe16(strv, base + 18, 240)
            strv[base + 26] = 2
        }
        val infoStrv = PreviewFormatInspector.inspect(strv, strv.size.toLong(), "vid30.strv")
        assertTrue(infoStrv.ok)
        assertEquals(30, infoStrv.fpsNum)
        assertEquals(1, infoStrv.fpsDen)
    }

    @Test
    fun `MainActivity exposes all 7 destinations and routes ACTION_VIEW to Preview`() {
        val controller = Robolectric.buildActivity(MainActivity::class.java).setup()
        val activity = controller.get()

        listOf(
            R.id.tab_home,
            R.id.tab_encoder,
            R.id.tab_converter,
            R.id.tab_preview,
            R.id.tab_pimp,
            R.id.tab_settings,
            R.id.tab_about
        ).forEach { id ->
            assertNotNull("Expected tab id $id", activity.findViewById<LinearLayout>(id))
        }

        activity.findViewById<LinearLayout>(R.id.tab_preview).performClick()
        Shadows.shadowOf(Looper.getMainLooper()).idle()
        assertTrue(activity.supportFragmentManager.findFragmentById(R.id.fragment_container) is PreviewFragment)

        activity.findViewById<LinearLayout>(R.id.tab_about).performClick()
        Shadows.shadowOf(Looper.getMainLooper()).idle()
        assertTrue(activity.supportFragmentManager.findFragmentById(R.id.fragment_container) is AboutFragment)

        val viewIntent = Intent(Intent.ACTION_VIEW, Uri.parse("content://example/movie.str"))
        controller.newIntent(viewIntent)
        Shadows.shadowOf(Looper.getMainLooper()).idle()
        assertEquals(3, activity.viewModel.selectedTab.value)
        assertTrue(activity.supportFragmentManager.findFragmentById(R.id.fragment_container) is PreviewFragment)
    }

    @Test
    fun `PreviewScreenContent renders empty, metadata, disabled seek, diagnostics, and playlist`() {
        val nonSeekableInfo = PreviewMediaInfo(
            ok = true,
            fileName = "demo.sbs",
            formatName = "PSX SBS",
            psxFormatId = PsxFormat.SBS.id,
            fileSize = 131072L,
            hasVideo = true,
            videoCodec = "MDEC (BS v2)",
            width = 320,
            height = 240,
            fpsNum = 15,
            fpsDen = 1,
            bsVersion = 2,
            isSeekable = false
        )
        val uiState = PreviewUiState(
            nativeLoaded = false,
            playbackState = PreviewPlaybackState.OPENED,
            mediaInfo = nonSeekableInfo,
            stats = PreviewStats(
                state = PreviewPlaybackState.OPENED,
                measuredFps = 14.9,
                framesDecoded = 42,
                framesRendered = 40,
                framesDropped = 2
            ),
            showDiagnosticsPanel = true,
            showPlaylistSheet = true,
            playlist = listOf(
                PreviewPlaylistItem("1", Uri.parse("content://x/demo.sbs"), "demo.sbs", 131072L, "PSX SBS", true, false)
            )
        )

        var repeatClicks = 0
        composeRule.setContent {
            PsxAboutTheme(darkTheme = true, dynamicColor = false) {
                PreviewScreenContent(
                    state = uiState,
                    onSurfaceChanged = {},
                    onPickSingleFile = {},
                    onPickMultipleFiles = {},
                    onTogglePlayPause = {},
                    onStop = {},
                    onSeekTo = {},
                    onSkipRelative = {},
                    onPrevious = {},
                    onNext = {},
                    onVolumeChange = {},
                    onToggleMute = {},
                    onSetFullScreen = {},
                    onToggleOverlay = {},
                    onShowPlaylist = {},
                    onPlayPlaylistItem = {},
                    onMovePlaylistItem = { _, _ -> },
                    onRemovePlaylistItem = {},
                    onCycleRepeat = { repeatClicks++ },
                    onToggleShuffle = {},
                    onShowSettings = {},
                    onSaveSettings = {},
                    onShowManualConfig = {},
                    onApplyManualConfig = {},
                    onShowDiagnostics = {},
                    onCompletionShown = {}
                )
            }
        }

        composeRule.onNodeWithTag("preview_native_warning").assertIsDisplayed()
        composeRule.onNodeWithTag("preview_seek_slider").assertIsNotEnabled()
        composeRule.onNodeWithTag("preview_metadata_card").performScrollTo().assertIsDisplayed()
        composeRule.onNodeWithTag("preview_diagnostics_card").performScrollTo().assertIsDisplayed()
        composeRule.onNodeWithTag("playlist_item_0").assertIsDisplayed()
        composeRule.onNodeWithTag("playlist_repeat_button").performClick()
        assertEquals(1, repeatClicks)
        assertEquals("01:05", formatPreviewTimeMs(65_000L))
    }

    @Test
    fun `PreviewVideoViewport shows retry surface button when surface lost`() {
        val videoInfo = PreviewMediaInfo(
            ok = true,
            fileName = "FOREST_synth.STR",
            formatName = "PSX STRCD",
            psxFormatId = PsxFormat.STRCD.id,
            fileSize = 3_920_000L,
            hasVideo = true,
            hasAudio = true,
            videoCodec = "MDEC (BS v2)",
            audioCodec = "XA-ADPCM",
            width = 320,
            height = 240,
            fpsNum = 15,
            fpsDen = 1,
            bsVersion = 2,
            durationMs = 11_000L,
            isSeekable = true
        )
        val state = PreviewUiState(
            nativeLoaded = true,
            playbackState = PreviewPlaybackState.SURFACE_LOST,
            mediaInfo = videoInfo,
            stats = PreviewStats(
                state = PreviewPlaybackState.SURFACE_LOST,
                surfaceLost = true,
                surfaceAttached = false,
                surfaceStatus = "LOST",
                eglStatus = "NO_SURFACE",
                sourceFps = 15.0,
                decodedFps = 15.0,
                presentedFps = 14.8,
                decodeTimeMs = 4.2,
                renderTimeMs = 1.9,
                glRenderer = "Adreno"
            ),
            showDiagnosticsPanel = true
        )

        var retryClicks = 0
        composeRule.setContent {
            PsxAboutTheme(darkTheme = true, dynamicColor = false) {
                PreviewScreenContent(
                    state = state,
                    onSurfaceChanged = {},
                    onPickSingleFile = {},
                    onPickMultipleFiles = {},
                    onTogglePlayPause = {},
                    onStop = {},
                    onSeekTo = {},
                    onSkipRelative = {},
                    onPrevious = {},
                    onNext = {},
                    onVolumeChange = {},
                    onToggleMute = {},
                    onSetFullScreen = {},
                    onToggleOverlay = {},
                    onShowPlaylist = {},
                    onPlayPlaylistItem = {},
                    onMovePlaylistItem = { _, _ -> },
                    onRemovePlaylistItem = {},
                    onCycleRepeat = {},
                    onToggleShuffle = {},
                    onShowSettings = {},
                    onSaveSettings = {},
                    onShowManualConfig = {},
                    onApplyManualConfig = {},
                    onShowDiagnostics = {},
                    onCompletionShown = {},
                    onRetrySurface = { retryClicks++ }
                )
            }
        }

        composeRule.onNodeWithTag("preview_surface_banner", useUnmergedTree = true).assertIsDisplayed()
        composeRule.onNodeWithTag("preview_retry_surface_button").performClick()
        assertEquals(1, retryClicks)
        composeRule.onNodeWithTag("preview_diagnostics_card").performScrollTo().assertIsDisplayed()
    }

    @Test
    fun `PreviewScreenContent toggles fullscreen cleanly without movableContent crash`() {
        val videoInfo = PreviewMediaInfo(
            ok = true,
            fileName = "SAMPLE.AVI",
            formatName = "AVI",
            hasVideo = true,
            hasAudio = true,
            videoCodec = "rawvideo",
            audioCodec = "pcm_s16le",
            width = 320,
            height = 240,
            fpsNum = 24,
            fpsDen = 1,
            durationMs = 5_000L,
            isSeekable = true
        )
        val fullScreenState = androidx.compose.runtime.mutableStateOf(false)
        composeRule.setContent {
            PsxAboutTheme(darkTheme = true, dynamicColor = false) {
                PreviewScreenContent(
                    state = PreviewUiState(
                        nativeLoaded = true,
                        playbackState = PreviewPlaybackState.PLAYING,
                        mediaInfo = videoInfo,
                        isFullScreen = fullScreenState.value
                    ),
                    onSurfaceChanged = {},
                    onPickSingleFile = {},
                    onPickMultipleFiles = {},
                    onTogglePlayPause = {},
                    onStop = {},
                    onSeekTo = {},
                    onSkipRelative = {},
                    onPrevious = {},
                    onNext = {},
                    onVolumeChange = {},
                    onToggleMute = {},
                    onSetFullScreen = { fullScreenState.value = it },
                    onToggleOverlay = {},
                    onShowPlaylist = {},
                    onPlayPlaylistItem = {},
                    onMovePlaylistItem = { _, _ -> },
                    onRemovePlaylistItem = {},
                    onCycleRepeat = {},
                    onToggleShuffle = {},
                    onShowSettings = {},
                    onSaveSettings = {},
                    onShowManualConfig = {},
                    onApplyManualConfig = {},
                    onShowDiagnostics = {},
                    onCompletionShown = {}
                )
            }
        }

        composeRule.onNodeWithTag("preview_fullscreen_button").performScrollTo().performClick()
        composeRule.waitForIdle()
        composeRule.onNodeWithTag("preview_fullscreen_container").assertIsDisplayed()
        composeRule.onNodeWithTag("preview_fullscreen_button").performClick()
        composeRule.waitForIdle()
        composeRule.onNodeWithTag("preview_viewport").assertIsDisplayed()
    }

    @Test
    fun `MainActivity restores tab bar and all tabs after fullscreen chrome hide and config change`() {
        val controller = Robolectric.buildActivity(MainActivity::class.java).setup()
        val activity = controller.get()

        activity.findViewById<LinearLayout>(R.id.tab_preview).performClick()
        Shadows.shadowOf(Looper.getMainLooper()).idle()

        activity.setFullScreenChromeHidden(true)
        Shadows.shadowOf(Looper.getMainLooper()).idle()
        assertEquals(android.view.View.GONE, activity.findViewById<android.view.View>(R.id.holo_action_bar).visibility)
        assertEquals(android.view.View.GONE, activity.findViewById<android.view.View>(R.id.holo_tab_container).visibility)

        activity.setFullScreenChromeHidden(false)
        activity.onConfigurationChanged(android.content.res.Configuration(activity.resources.configuration))
        Shadows.shadowOf(Looper.getMainLooper()).idle()

        assertEquals(android.view.View.VISIBLE, activity.findViewById<android.view.View>(R.id.holo_action_bar).visibility)
        assertEquals(android.view.View.VISIBLE, activity.findViewById<android.view.View>(R.id.holo_tab_container).visibility)
        assertEquals(android.view.View.VISIBLE, activity.findViewById<android.view.View>(R.id.holo_tab_scroll).visibility)
        val tabBar = activity.findViewById<LinearLayout>(R.id.holo_tab_bar)
        assertEquals(android.view.View.VISIBLE, tabBar.visibility)
        assertTrue("Expected tab bar measured width > 0", tabBar.measuredWidth > 0)
        assertTrue("Expected tab bar measured height > 0", tabBar.measuredHeight > 0)
        assertEquals(android.view.View.VISIBLE, activity.findViewById<android.view.View>(R.id.tab_preview).visibility)
    }
}
