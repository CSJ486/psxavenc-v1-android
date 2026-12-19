package com.example.psxvideoencoder.nativebridge

enum class NativeStatus(val code: Int) {
    OK(0),
    CANCELLED(1),
    BUSY(2),
    INVALID_ARGUMENT(3),
    INPUT_OPEN_FAILED(4),
    INPUT_UNSUPPORTED(5),
    NO_STREAM(6),
    MULTIPLE_STREAMS(7),
    FRAME_TOO_LARGE(8),
    IO_ERROR(9),
    OUT_OF_MEMORY(10),
    INTERNAL(11),
    NATIVE_UNAVAILABLE(-1);

    companion object {
        fun fromCode(code: Int): NativeStatus =
            entries.firstOrNull { it.code == code } ?: INTERNAL
    }
}

class EncodeOptions(
    @JvmField var format: Int = 7,
    @JvmField var fileNumber: Int = 0,
    @JvmField var channelNumber: Int = 0,
    @JvmField var frequency: Int = 37800,
    @JvmField var bitsPerSample: Int = 4,
    @JvmField var channels: Int = 1,
    @JvmField var loop: Boolean = false,
    @JvmField var interleave: Int = 0,
    @JvmField var alignment: Int = 2048,
    @JvmField var videoWidth: Int = 320,
    @JvmField var videoHeight: Int = 240,
    @JvmField var ignoreAspectRatio: Boolean = false,
    @JvmField var videoFpsNum: Int = 15,
    @JvmField var videoFpsDen: Int = 1,
    @JvmField var cdSpeed: Int = 2,
    @JvmField var quiet: Boolean = false,
    @JvmField var timeProportionalAudio: Boolean = false,
    @JvmField var audioStreamIndex: Int = -1,
    @JvmField var videoStreamIndex: Int = -1,
    @JvmField var decodedQueueCapBytes: Long = 64L * 1024L * 1024L,
    @JvmField var swresampleOptions: String = "",
    @JvmField var swscaleOptions: String = ""
) {
    fun copyOf(): EncodeOptions = EncodeOptions(
        format = format,
        fileNumber = fileNumber,
        channelNumber = channelNumber,
        frequency = frequency,
        bitsPerSample = bitsPerSample,
        channels = channels,
        loop = loop,
        interleave = interleave,
        alignment = alignment,
        videoWidth = videoWidth,
        videoHeight = videoHeight,
        ignoreAspectRatio = ignoreAspectRatio,
        videoFpsNum = videoFpsNum,
        videoFpsDen = videoFpsDen,
        cdSpeed = cdSpeed,
        quiet = quiet,
        timeProportionalAudio = timeProportionalAudio,
        audioStreamIndex = audioStreamIndex,
        videoStreamIndex = videoStreamIndex,
        decodedQueueCapBytes = decodedQueueCapBytes,
        swresampleOptions = swresampleOptions,
        swscaleOptions = swscaleOptions
    )
}

class NativeErrorInfo(
    @JvmField val statusCode: Int,
    @JvmField val statusName: String,
    @JvmField val stage: String,
    @JvmField val frameIndex: Int,
    @JvmField val sectorIndex: Int,
    @JvmField val sysErrno: Int,
    @JvmField val ffmpegErr: Int,
    @JvmField val ffmpegText: String,
    @JvmField val message: String
) {
    fun formatSummary(): String {
        val parts = mutableListOf("$statusName: $message")
        if (stage.isNotBlank()) parts += "stage=$stage"
        if (frameIndex >= 0) parts += "frame=$frameIndex"
        if (sectorIndex >= 0) parts += "sector=$sectorIndex"
        if (ffmpegText.isNotBlank() && ffmpegErr != 0) parts += "ffmpeg=$ffmpegText"
        return parts.joinToString(" | ")
    }
}

class StreamInfo(
    @JvmField val index: Int,
    @JvmField val type: Int,
    @JvmField val codecName: String,
    @JvmField val decoderAvailable: Boolean,
    @JvmField val width: Int,
    @JvmField val height: Int,
    @JvmField val fpsNum: Int,
    @JvmField val fpsDen: Int,
    @JvmField val sampleRate: Int,
    @JvmField val channels: Int,
    @JvmField val durationUs: Long,
    @JvmField val nbFrames: Long
) {
    val isAudio: Boolean get() = type == 1
    val isVideo: Boolean get() = type == 2
}

class ProbeInfo(
    @JvmField val containerName: String,
    @JvmField val durationUs: Long,
    @JvmField val audioStreamCount: Int,
    @JvmField val videoStreamCount: Int,
    @JvmField val streams: Array<StreamInfo>,
    @JvmField val formatSupported: BooleanArray,
    @JvmField val formatReasons: Array<String>
)

class ProbeOutcome(
    @JvmField val statusCode: Int,
    @JvmField val statusName: String,
    @JvmField val probe: ProbeInfo?,
    @JvmField val error: NativeErrorInfo?
)

class ValidationPlan(
    @JvmField val finalWidth: Int,
    @JvmField val finalHeight: Int,
    @JvmField val roundedInterleave: Int,
    @JvmField val effectiveFrequency: Int,
    @JvmField val effectiveChannels: Int,
    @JvmField val fpsNum: Int,
    @JvmField val fpsDen: Int,
    @JvmField val audioInterleaveNum: Int,
    @JvmField val videoInterleaveNum: Int,
    @JvmField val interleaveDen: Int,
    @JvmField val interleaveLabel: String,
    @JvmField val equivalentCmdline: String
)

class ValidateOutcome(
    @JvmField val statusCode: Int,
    @JvmField val statusName: String,
    @JvmField val plan: ValidationPlan?,
    @JvmField val error: NativeErrorInfo?
)

class EncodeResult(
    @JvmField val finalWidth: Int,
    @JvmField val finalHeight: Int,
    @JvmField val framesDecoded: Int,
    @JvmField val framesDropped: Int,
    @JvmField val framesDuplicated: Int,
    @JvmField val framesEncoded: Int,
    @JvmField val containerFrameCount: Long,
    @JvmField val sectorsWritten: Long,
    @JvmField val audioSectorsWritten: Long,
    @JvmField val videoSectorsWritten: Long,
    @JvmField val bytesWritten: Long,
    @JvmField val avgQuantScale: Double,
    @JvmField val elapsedUs: Long
)

class RunOutcome(
    @JvmField val statusCode: Int,
    @JvmField val statusName: String,
    @JvmField val result: EncodeResult?,
    @JvmField val error: NativeErrorInfo?
)

class VerifyParams(
    @JvmField var expectedWidth: Int = -1,
    @JvmField var expectedHeight: Int = -1,
    @JvmField var expectedFpsNum: Int = 15,
    @JvmField var expectedFpsDen: Int = 1,
    @JvmField var expectedFrequency: Int = -1,
    @JvmField var expectedChannels: Int = -1,
    @JvmField var expectedBitsPerSample: Int = -1,
    @JvmField var expectedFileNumber: Int = -1,
    @JvmField var expectedChannelNumber: Int = -1,
    @JvmField var expectedCdSpeed: Int = -1,
    @JvmField var expectedAlignment: Int = -1,
    @JvmField var expectedInterleave: Int = -1,
    @JvmField var expectedLoop: Boolean = false,
    @JvmField var expectedFramesEncoded: Int = -1,
    @JvmField var timeProportionalAudio: Boolean = false
)

class VerifyIssue(
    @JvmField val severity: Int,
    @JvmField val sectorIndex: Long,
    @JvmField val byteOffset: Long,
    @JvmField val message: String
)

class VerifyReport(
    @JvmField val verdict: Int,
    @JvmField val fileSizeBytes: Long,
    @JvmField val totalSectors: Long,
    @JvmField val audioSectors: Long,
    @JvmField val videoSectors: Long,
    @JvmField val otherSectors: Long,
    @JvmField val framesFound: Int,
    @JvmField val errorCount: Int,
    @JvmField val warningCount: Int,
    @JvmField val audioCoverageSec: Double,
    @JvmField val videoDurationSec: Double,
    @JvmField val realAudioEndSec: Double,
    @JvmField val eofFlaggedAudioSectors: Int,
    @JvmField val structureCheckOnly: Boolean,
    @JvmField val issues: Array<VerifyIssue>
) {
    companion object {
        const val VERDICT_PASS = 0
        const val VERDICT_PASS_WITH_WARNINGS = 1
        const val VERDICT_FAIL = 2
    }
}

class VerifyOutcome(
    @JvmField val statusCode: Int,
    @JvmField val statusName: String,
    @JvmField val report: VerifyReport?,
    @JvmField val error: NativeErrorInfo?
)

interface EncodeCallbacks {
    fun onProgress(
        stage: Int,
        mediaTimeUs: Long,
        durationUs: Long,
        framesDecoded: Int,
        framesDropped: Int,
        framesDuplicated: Int,
        framesEncoded: Int,
        sectorsWritten: Long,
        bytesWritten: Long,
        avgQuantScale: Double,
        elapsedUs: Long
    )

    fun onLog(level: Int, message: String)
}
