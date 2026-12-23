package com.csj486.psxencoderandroidv1.nativebridge

data class NativeBuildInfo(
    val loaded: Boolean,
    val upstreamRepo: String = "John-Spier/psxavenc-adp",
    val upstreamCommit: String = "d014a2f322238f31ae46304f37f6dc69241372a6",
    val upstreamTag: String = "0.3.2",
    val abi: String = "unavailable",
    val ffmpegVersion: String = "not loaded",
    val libavformat: String = "-",
    val libavcodec: String = "-",
    val libavutil: String = "-",
    val libswresample: String = "-",
    val libswscale: String = "-",
    val strspuSupported: Boolean = false,
    val adpSupported: Boolean = true,
    val strvSupported: Boolean = true,
    val license: String = "zlib + LGPLv2.1+",
    val loadError: String = ""
)

data class ConverterCaps(
    val loaded: Boolean,
    val videoEncoders: Map<String, Boolean> = emptyMap(),
    val audioEncoders: Map<String, Boolean> = emptyMap(),
    val muxers: Map<String, Boolean> = emptyMap()
) {
    fun hasVideoEncoder(name: String): Boolean = videoEncoders[name] == true
    fun hasAudioEncoder(name: String): Boolean = audioEncoders[name] == true
    fun hasMuxer(name: String): Boolean = muxers[name] == true

    fun formatMatrix(): String {
        if (!loaded) return "libpsxavenc.so not loaded — runtime FFmpeg 8.0.1 encoder matrix unavailable.\n(Build static FFmpeg 8.0.1 via tools/build-ffmpeg-android.sh and compile with NDK.)"
        fun flag(ok: Boolean) = if (ok) "[OK]" else "[NO]"
        val sb = StringBuilder()
        sb.append("VIDEO ENCODERS:\n")
        videoEncoders.forEach { (k, v) -> sb.append("  ${flag(v)} $k\n") }
        sb.append("AUDIO ENCODERS:\n")
        audioEncoders.forEach { (k, v) -> sb.append("  ${flag(v)} $k\n") }
        sb.append("MUXERS:\n")
        muxers.entries.chunked(4).forEach { row ->
            sb.append("  ").append(row.joinToString("  ") { "${flag(it.value)} ${it.key}" }).append("\n")
        }
        return sb.toString().trimEnd()
    }
}

data class PlanResult(
    val status: String,
    val error: String,
    val supported: Boolean,
    val sectorSize: Int,
    val interleave: Int,
    val audioSectors: Int,
    val videoSectors: Int,
    val frameSectorBudget: Double,
    val summary: String,
    val cmdline: String
)

data class EncodeResult(
    val status: String,
    val stage: String,
    val message: String,
    val bytesWritten: Long,
    val framesWritten: Long,
    val sectorsWritten: Long,
    val avgQscale: Double,
    val elapsedSec: Double
) {
    val isOk: Boolean get() = status == "OK"
}

data class VerifyIssue(
    val severity: String,
    val offset: Long,
    val code: String,
    val message: String
)

data class VerifyReport(
    val status: String,
    val error: String,
    val passed: Boolean,
    val errorCount: Int,
    val warningCount: Int,
    val fileSize: Long,
    val totalSectors: Long,
    val videoSectors: Long,
    val audioSectors: Long,
    val videoFrames: Long,
    val bsVersion: Int,
    val width: Int,
    val height: Int,
    val sampleRate: Int,
    val channels: Int,
    val bitsPerSample: Int,
    val edcErrors: Long,
    val eccErrors: Long,
    val formatName: String,
    val summary: String,
    val issues: List<VerifyIssue>
)

data class PsxProbeResult(
    val status: String,
    val error: String,
    val detectedFormat: Int,
    val formatName: String,
    val bsVersion: Int,
    val hasVideo: Boolean,
    val hasAudio: Boolean,
    val width: Int,
    val height: Int,
    val sampleRate: Int,
    val channels: Int,
    val bitsPerSample: Int,
    val sectorSize: Int,
    val fileSize: Long,
    val totalSectors: Long,
    val durationSec: Double,
    val summary: String
)

interface NativeProgressCallback {
    fun onProgress(
        bytesRead: Long,
        bytesWritten: Long,
        framesWritten: Long,
        sectorsWritten: Long,
        avgQscale: Double,
        elapsedSec: Double,
        mediaSec: Double,
        totalDurationSec: Double,
        progressPercent: Int,
        stage: String
    )

    fun onLog(level: Int, message: String)
}
