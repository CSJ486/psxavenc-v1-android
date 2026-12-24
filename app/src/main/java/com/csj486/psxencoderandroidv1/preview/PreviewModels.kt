package com.csj486.psxencoderandroidv1.preview

import android.net.Uri
import java.util.Locale

enum class PreviewPlaybackState {
    IDLE,
    LOADING,
    OPENING_FILE,
    DETECTING_STREAMS,
    INITIALIZING_DECODER,
    WAITING_FOR_SURFACE,
    READY,
    OPENED,
    PLAYING,
    PAUSED,
    RESUMING,
    BUFFERING,
    STOPPED,
    COMPLETED,
    SURFACE_LOST,
    ERROR;

    val isLoading: Boolean
        get() = this == LOADING || this == OPENING_FILE || this == DETECTING_STREAMS || this == INITIALIZING_DECODER

    val isReady: Boolean
        get() = this == READY || this == OPENED
}

enum class PreviewScaleMode(val nativeValue: Int, val label: String) {
    FIT(0, "Fit Aspect"),
    ORIGINAL(1, "Original 1:1"),
    STRETCH(2, "Stretch");

    companion object {
        fun fromNative(value: Int): PreviewScaleMode =
            entries.firstOrNull { it.nativeValue == value } ?: FIT
    }
}

enum class PreviewRepeatMode(val label: String) {
    OFF("Repeat Off"),
    ONE("Repeat One"),
    ALL("Repeat All");

    fun next(): PreviewRepeatMode = when (this) {
        OFF -> ONE
        ONE -> ALL
        ALL -> OFF
    }
}

enum class PreviewThemeMode(val id: Int, val label: String) {
    SYSTEM(0, "System"),
    DARK(1, "Dark"),
    LIGHT(2, "Light");

    companion object {
        fun fromId(id: Int): PreviewThemeMode =
            entries.firstOrNull { it.id == id } ?: SYSTEM
    }
}

data class PreviewManualConfig(
    val formatHintId: Int = -1, // -1 = auto-detect
    val sampleRate: Int = 44100,
    val channels: Int = 1,
    val interleave: Int = 2048,
    val width: Int = 320,
    val height: Int = 240,
    val sbsAlign: Int = 65536
)

data class PreviewMediaInfo(
    val ok: Boolean = false,
    val error: String = "",
    val failureStage: String = "",
    val fileName: String = "",
    val formatName: String = "",
    val psxFormatId: Int = -1,
    val fileSize: Long = 0L,
    val hasVideo: Boolean = false,
    val hasAudio: Boolean = false,
    val videoCodec: String = "",
    val audioCodec: String = "",
    val width: Int = 0,
    val height: Int = 0,
    val fpsNum: Int = 0,
    val fpsDen: Int = 1,
    val bsVersion: Int = 0,
    val frameCount: Int = 0,
    val sampleRate: Int = 0,
    val channels: Int = 0,
    val bitsPerSample: Int = 0,
    val sectorSize: Int = 0,
    val interleave: Int = 0,
    val loopPointMs: Int = -1,
    val durationMs: Long = 0L,
    val isSeekable: Boolean = false,
    val isHeaderlessFallback: Boolean = false,
    val containerLabel: String = ""
) {
    val fpsDisplay: String
        get() = if (fpsNum > 0 && fpsDen > 0) {
            String.format(Locale.US, "%.2f fps", fpsNum.toDouble() / fpsDen.toDouble())
        } else {
            "N/A"
        }

    val resolutionDisplay: String
        get() = if (width > 0 && height > 0) "${width}x${height}" else "N/A"

    val channelDisplay: String
        get() = when (channels) {
            1 -> "Mono"
            2 -> "Stereo"
            0 -> "N/A"
            else -> "$channels ch"
        }
}

data class PreviewStats(
    val state: PreviewPlaybackState = PreviewPlaybackState.IDLE,
    val positionMs: Long = 0L,
    val durationMs: Long = 0L,
    val playbackClockMs: Long = 0L,
    val measuredFps: Double = 0.0,
    val sourceFps: Double = 0.0,
    val decodedFps: Double = 0.0,
    val presentedFps: Double = 0.0,
    val framesDecoded: Long = 0L,
    val framesRendered: Long = 0L,
    val framesDropped: Long = 0L,
    val decoderErrors: Long = 0L,
    val decodeTimeMs: Double = 0.0,
    val renderTimeMs: Double = 0.0,
    val avgFrameTimeMs: Double = 0.0,
    val maxFrameTimeMs: Double = 0.0,
    val audioUnderruns: Int = 0,
    val videoPacketQueue: Int = 0,
    val videoFrameQueue: Int = 0,
    val audioBufferBytes: Int = 0,
    val audioBufferCap: Int = 0,
    val initTimeMs: Double = 0.0,
    val rssBytes: Long = 0L,
    val surfaceLost: Boolean = false,
    val surfaceAttached: Boolean = false,
    val surfaceStatus: String = "NONE",
    val eglStatus: String = "UNINIT",
    val decoderStatus: String = "IDLE",
    val glRenderer: String = "unknown",
    val failureStage: String = "",
    val lastError: String = ""
)

data class PreviewPlaylistItem(
    val id: String,
    val uri: Uri,
    val displayName: String,
    val sizeBytes: Long,
    val detectedFormatName: String = "",
    val hasVideo: Boolean = false,
    val hasAudio: Boolean = false
)

data class PreviewSettings(
    val scaleMode: PreviewScaleMode = PreviewScaleMode.FIT,
    val audioOnly: Boolean = false,
    val performanceMode: Boolean = false,
    val showDiagnostics: Boolean = false,
    val enableLogging: Boolean = false,
    val autoPlayOnOpen: Boolean = true,
    val autoAdvancePlaylist: Boolean = true,
    val autoFullscreenLandscape: Boolean = false,
    val themeMode: PreviewThemeMode = PreviewThemeMode.SYSTEM
)

data class PreviewUiState(
    val nativeLoaded: Boolean = false,
    val nativeLoadError: String = "",
    val playbackState: PreviewPlaybackState = PreviewPlaybackState.IDLE,
    val currentUri: Uri? = null,
    val currentItemId: String? = null,
    val mediaInfo: PreviewMediaInfo? = null,
    val stats: PreviewStats = PreviewStats(),
    val positionMs: Long = 0L,
    val volume: Float = 1.0f,
    val muted: Boolean = false,
    val isFullScreen: Boolean = false,
    val showControlsOverlay: Boolean = true,
    val showPlaylistSheet: Boolean = false,
    val showSettingsDialog: Boolean = false,
    val showManualConfigDialog: Boolean = false,
    val showDiagnosticsPanel: Boolean = false,
    val repeatMode: PreviewRepeatMode = PreviewRepeatMode.OFF,
    val shuffleEnabled: Boolean = false,
    val playlist: List<PreviewPlaylistItem> = emptyList(),
    val manualConfig: PreviewManualConfig = PreviewManualConfig(),
    val settings: PreviewSettings = PreviewSettings(),
    val statusBanner: String? = null,
    val errorMessage: String? = null,
    val completionMessage: String? = null,
    val diagnosticLog: List<String> = emptyList()
)

fun formatPreviewTimeMs(ms: Long): String {
    val safe = ms.coerceAtLeast(0L)
    val totalSec = safe / 1000L
    val hours = totalSec / 3600L
    val minutes = (totalSec % 3600L) / 60L
    val seconds = totalSec % 60L
    return if (hours > 0L) {
        String.format(Locale.US, "%d:%02d:%02d", hours, minutes, seconds)
    } else {
        String.format(Locale.US, "%02d:%02d", minutes, seconds)
    }
}

fun formatPreviewBytes(bytes: Long): String {
    if (bytes <= 0L) return "0 B"
    val kb = 1024.0
    val mb = kb * 1024.0
    val gb = mb * 1024.0
    return when {
        bytes >= gb -> String.format(Locale.US, "%.2f GB", bytes / gb)
        bytes >= mb -> String.format(Locale.US, "%.2f MB", bytes / mb)
        bytes >= kb -> String.format(Locale.US, "%.1f KB", bytes / kb)
        else -> "$bytes B"
    }
}
