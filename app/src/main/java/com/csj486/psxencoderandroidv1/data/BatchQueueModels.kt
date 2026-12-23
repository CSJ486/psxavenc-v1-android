package com.csj486.psxencoderandroidv1.data

import android.net.Uri

enum class QueueItemStatus {
    PENDING,
    RUNNING,
    DONE,
    FAILED,
    CANCELLED
}

data class BatchQueueItem(
    val id: String,
    val uri: Uri,
    val displayName: String,
    val sizeBytes: Long,
    val status: QueueItemStatus = QueueItemStatus.PENDING,
    val detail: String = ""
)

data class EncodeOptions(
    val format: PsxFormat = PsxFormat.STRCD,
    val bsCodec: BsCodec = BsCodec.V2,
    val width: Int = 320,
    val height: Int = 240,
    val fpsNum: Int = 15,
    val fpsDen: Int = 1,
    val cdSpeed: Int = 2,
    val audioFrequency: Int = 37800,
    val audioChannels: Int = 2,
    val audioBitDepth: Int = 4,
    val xaFile: Int = 1,
    val xaChannel: Int = 0,
    val interleave: Int = 2048,
    val loopMs: Int = -1,
    val strVideoId: Int = 0x8001,
    val strAudioId: Int = 0,
    val alignment: Int = 16,
    val ignoreAspect: Boolean = false,
    val trailingAudio: Boolean = false,
    val enableLoop: Boolean = false,
    val noLeadingDummy: Boolean = false,
    val autoVerify: Boolean = true
) {
    fun toFlags(): Int {
        var f = PsxFlags.FLAG_QUIET or PsxFlags.FLAG_HIDE_PROGRESS
        if (ignoreAspect) f = f or PsxFlags.FLAG_BS_IGNORE_ASPECT
        if (trailingAudio) f = f or PsxFlags.FLAG_STR_TRAILING_AUDIO
        if (enableLoop) f = f or PsxFlags.FLAG_SPU_ENABLE_LOOP
        if (noLeadingDummy) f = f or PsxFlags.FLAG_SPU_NO_LEADING_DUMMY
        if (loopMs >= 0) f = f or PsxFlags.FLAG_OVERRIDE_LOOP_POINT
        return f
    }
}

data class ConvertOptions(
    val sourceFormatOverride: Int = -1, // -1 = auto-detect
    val container: OutputContainer = OutputContainer.MP4,
    val videoCodec: String = "mpeg4",
    val audioCodec: String = "aac",
    val extractMode: Int = 0, // 0=mux A/V, 1=video only, 2=audio only
    val targetWidth: Int = 0,
    val targetHeight: Int = 0,
    val targetFps: Int = 0,
    val sampleRate: Int = 0,
    val channels: Int = 0,
    val videoBitrateKbps: Int = 0,
    val audioBitrateKbps: Int = 128,
    val quality: Int = 5,
    val selectedXaChannel: Int = -1,
    val fallbackSpuRate: Int = 44100,
    val fallbackSpuChannels: Int = 2,
    val fallbackSpuInterleave: Int = 2048,
    val fallbackSbsWidth: Int = 320,
    val fallbackSbsHeight: Int = 240,
    val fallbackSbsAlign: Int = 65536
)
