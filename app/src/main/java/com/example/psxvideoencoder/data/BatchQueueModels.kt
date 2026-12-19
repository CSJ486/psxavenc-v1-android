package com.example.psxvideoencoder.data

import com.example.psxvideoencoder.nativebridge.EncodeOptions
import com.example.psxvideoencoder.nativebridge.EncodeResult
import com.example.psxvideoencoder.nativebridge.ProbeInfo
import com.example.psxvideoencoder.nativebridge.VerifyReport

enum class BatchItemStatus {
    PENDING,
    RUNNING,
    SUCCEEDED,
    FAILED,
    CANCELLED
}

data class BatchItem(
    val id: String,
    val inputUri: String,
    val inputDisplayName: String,
    val inputSizeBytes: Long,
    val outputUri: String?,
    val outputDisplayName: String,
    val probeInfo: ProbeInfo? = null,
    val probeError: String? = null,
    val status: BatchItemStatus = BatchItemStatus.PENDING,
    val result: EncodeResult? = null,
    val verifyReport: VerifyReport? = null,
    val message: String = ""
)

enum class JobPhase {
    IDLE,
    COPYING_INPUT,
    PROBING,
    ENCODING,
    VERIFYING,
    COPYING_OUTPUT,
    FINALIZING,
    DONE,
    FAILED,
    CANCELLED
}

data class JobProgressState(
    val running: Boolean = false,
    val isBatch: Boolean = false,
    val isSelfTest: Boolean = false,
    val currentItemIndex: Int = 0,
    val totalItems: Int = 0,
    val currentFileName: String = "",
    val phase: JobPhase = JobPhase.IDLE,
    val stageLabel: String = "",
    val percent: Int? = null,
    val indeterminate: Boolean = true,
    val mediaTimeUs: Long = 0L,
    val durationUs: Long = -1L,
    val framesDecoded: Int = 0,
    val framesDropped: Int = 0,
    val framesDuplicated: Int = 0,
    val framesEncoded: Int = 0,
    val sectorsWritten: Long = 0L,
    val bytesWritten: Long = 0L,
    val avgQuantScale: Double = 0.0,
    val elapsedUs: Long = 0L,
    val throughputBytesPerSec: Double = 0.0,
    val estimatedRemainingSec: Long? = null,
    val copyBytesDone: Long = 0L,
    val copyBytesTotal: Long = -1L,
    val activeOptions: EncodeOptions? = null,
    val lastResult: EncodeResult? = null,
    val lastVerifyReport: VerifyReport? = null,
    val lastOutputUri: String? = null,
    val lastOutputFileName: String? = null,
    val lastFormatId: Int = PsxFormat.STR2CD.id,
    val statusMessage: String = "",
    val errorSummary: String = ""
)

object EncodePlanDefaults {
    private const val PRACTICAL_MAX_PIXELS = 300_000
    private const val PRACTICAL_MAX_WIDTH = 720
    private const val PRACTICAL_MAX_HEIGHT = 416

    fun computeDefaultBoxSize(probe: ProbeInfo?): Pair<Int, Int> {
        val v = probe?.streams?.firstOrNull { it.isVideo && it.width > 0 && it.height > 0 }
            ?: return 320 to 240
        val w = v.width
        val h = v.height
        val pixels = w.toLong() * h.toLong()
        if (w <= PRACTICAL_MAX_WIDTH && h <= PRACTICAL_MAX_HEIGHT && pixels <= PRACTICAL_MAX_PIXELS) {
            return roundUp16(w) to roundUp16(h)
        }
        val scaleW = PRACTICAL_MAX_WIDTH.toDouble() / w.toDouble()
        val scaleH = PRACTICAL_MAX_HEIGHT.toDouble() / h.toDouble()
        val scalePx = kotlin.math.sqrt(PRACTICAL_MAX_PIXELS.toDouble() / pixels.toDouble())
        val scale = minOf(scaleW, scaleH, scalePx)
        val scaledW = roundUp16((w * scale).toInt().coerceAtLeast(16)).coerceIn(16, 1280)
        val scaledH = roundUp16((h * scale).toInt().coerceAtLeast(16)).coerceIn(16, 768)
        return scaledW to scaledH
    }

    fun computeDefaultChannels(probe: ProbeInfo?, format: PsxFormat): Int {
        if (format == PsxFormat.SPU || format == PsxFormat.VAG) return 1
        val audio = probe?.streams?.firstOrNull { it.isAudio }
        return if (format.isXaFamily) {
            if ((audio?.channels ?: 0) >= 2) 2 else 1
        } else {
            (audio?.channels ?: 1).coerceIn(1, 24)
        }
    }

    fun applyProbeDefaults(current: EncodeOptions, probe: ProbeInfo?): EncodeOptions {
        val next = current.copyOf()
        val fmt = PsxFormat.fromId(next.format)
        val (defW, defH) = computeDefaultBoxSize(probe)
        next.videoWidth = defW
        next.videoHeight = defH
        next.channels = computeDefaultChannels(probe, fmt)
        next.audioStreamIndex = -1
        next.videoStreamIndex = -1
        return next
    }

    fun computeRealProgressPercent(mediaTimeUs: Long, durationUs: Long): Int? {
        if (durationUs <= 0L || mediaTimeUs < 0L) return null
        return ((mediaTimeUs.toDouble() / durationUs.toDouble()) * 100.0)
            .toInt()
            .coerceIn(0, 100)
    }

    fun computeEstimatedRemainingSeconds(
        mediaTimeUs: Long,
        durationUs: Long,
        elapsedUs: Long
    ): Long? {
        if (durationUs <= 0L || mediaTimeUs <= 100_000L || elapsedUs <= 500_000L) return null
        if (mediaTimeUs >= durationUs) return 0L
        val rate = mediaTimeUs.toDouble() / elapsedUs.toDouble()
        if (rate <= 0.0001) return null
        val remUs = (durationUs - mediaTimeUs).toDouble() / rate
        return (remUs / 1_000_000.0).toLong().coerceAtLeast(0L)
    }

    fun computeCopyPercent(done: Long, total: Long): Int? {
        if (total <= 0L || done < 0L) return null
        return ((done.toDouble() / total.toDouble()) * 100.0).toInt().coerceIn(0, 100)
    }

    private fun roundUp16(v: Int): Int = ((v.coerceAtLeast(16) + 15) / 16) * 16
}

object LogBufferReducer {
    const val MAX_LINES = 500

    fun appendLine(existing: List<String>, line: String, maxLines: Int = MAX_LINES): List<String> {
        if (line.isBlank()) return existing
        val next = existing.toMutableList()
        next.add(line)
        val overflow = next.size - maxLines
        if (overflow > 0) {
            return next.drop(overflow)
        }
        return next
    }
}
