package com.csj486.psxencoderandroidv1.nativebridge

import android.view.Surface
import com.csj486.psxencoderandroidv1.data.ConvertOptions
import com.csj486.psxencoderandroidv1.data.EncodeOptions
import org.json.JSONObject
import java.nio.ByteBuffer

object NativePsxAvEnc {
    val isLoaded: Boolean
    val loadError: String

    init {
        var ok = false
        var err = ""
        try {
            System.loadLibrary("psxavenc")
            ok = true
        } catch (t: UnsatisfiedLinkError) {
            err = t.message ?: "libpsxavenc.so not found in APK"
        } catch (t: Throwable) {
            err = t.message ?: t.javaClass.simpleName
        }
        isLoaded = ok
        loadError = err
    }

    @JvmStatic external fun nativeGetBuildInfoJson(): String
    @JvmStatic external fun nativeGetConverterCapsJson(): String
    @JvmStatic external fun nativeCancel()
    @JvmStatic external fun nativeProbeFd(inFd: Int, nameHint: String): String
    @JvmStatic external fun nativeComputePlanJson(
        format: Int, bsCodec: Int, w: Int, h: Int,
        fpsNum: Int, fpsDen: Int, cdSpeed: Int,
        freq: Int, ch: Int, bits: Int,
        xaFile: Int, xaChan: Int, interleave: Int,
        loopMs: Int, strVidId: Int, strAudId: Int,
        align: Int, flags: Int,
        hasVideo: Int, hasAudio: Int, outName: String
    ): String

    @JvmStatic external fun nativeEncodeFd(
        inFd: Int, outFd: Int, nameHint: String,
        format: Int, bsCodec: Int, w: Int, h: Int,
        fpsNum: Int, fpsDen: Int, cdSpeed: Int,
        freq: Int, ch: Int, bits: Int,
        xaFile: Int, xaChan: Int, interleave: Int,
        loopMs: Int, strVidId: Int, strAudId: Int,
        align: Int, flags: Int,
        prefAud: Int, prefVid: Int,
        swrOpts: String, swsOpts: String, outName: String,
        callback: NativeProgressCallback?
    ): String

    @JvmStatic external fun nativeVerifyFd(
        inFd: Int, format: Int, w: Int, h: Int, align: Int, checkEcc: Boolean
    ): String

    @JvmStatic external fun nativeProbePsxFd(
        inFd: Int, formatHint: Int, fallbackRate: Int, fallbackCh: Int, fallbackInterleave: Int
    ): String

    @JvmStatic external fun nativeConvertFd(
        inFd: Int, outFd: Int, psxFormat: Int,
        container: String, vCodec: String, aCodec: String,
        extractMode: Int, targetW: Int, targetH: Int,
        targetFpsNum: Int, targetFpsDen: Int,
        sampleRate: Int, channels: Int,
        vBitrateKbps: Int, aBitrateKbps: Int, quality: Int,
        selXaCh: Int, selStrId: Int,
        fbRate: Int, fbCh: Int, fbIlv: Int,
        fbW: Int, fbH: Int, fbSbsAlign: Int,
        callback: NativeProgressCallback?
    ): String

    // Preview player opaque handle JNI bridge
    @JvmStatic external fun nativeCreatePreview(): Long
    @JvmStatic external fun nativeOpenPreview(
        handle: Long, fd: Int, nameHint: String,
        formatHint: Int, manualRate: Int, manualCh: Int,
        manualIlv: Int, manualW: Int, manualH: Int, manualSbsAlign: Int
    ): String
    @JvmStatic external fun nativeGetPreviewInfo(handle: Long): String
    @JvmStatic external fun nativeStartPreview(handle: Long): Int
    @JvmStatic external fun nativePausePreview(handle: Long): Int
    @JvmStatic external fun nativeResumePreview(handle: Long): Int
    @JvmStatic external fun nativeStopPreview(handle: Long): Int
    @JvmStatic external fun nativeSeekPreview(handle: Long, targetMs: Long): Int
    @JvmStatic external fun nativeSetPreviewVolume(handle: Long, volume: Float, muted: Boolean)
    @JvmStatic external fun nativeGetPreviewPosition(handle: Long): Long
    @JvmStatic external fun nativeGetPreviewStatistics(handle: Long): String
    @JvmStatic external fun nativeCancelPreview(handle: Long)
    @JvmStatic external fun nativeReleasePreview(handle: Long)
    @JvmStatic external fun nativeSetPreviewSurface(handle: Long, surface: Surface?)
    @JvmStatic external fun nativeSetPreviewOptions(
        handle: Long, scaleMode: Int, audioOnly: Boolean, perfMode: Boolean
    )
    @JvmStatic external fun nativeReadPreviewAudio(
        handle: Long, directBuf: ByteBuffer, maxBytes: Int
    ): Int
    @JvmStatic external fun nativeSetPreviewAudioDelayMs(handle: Long, delayMs: Long)

    fun safeGetBuildInfo(): NativeBuildInfo {
        if (!isLoaded) return NativeBuildInfo(loaded = false, loadError = loadError)
        return try {
            val j = JSONObject(nativeGetBuildInfoJson())
            NativeBuildInfo(
                loaded = true,
                upstreamRepo = j.optString("upstreamRepo", "John-Spier/psxavenc-adp"),
                upstreamCommit = j.optString("upstreamCommit", "d014a2f322238f31ae46304f37f6dc69241372a6"),
                upstreamTag = j.optString("upstreamTag", "0.3.2"),
                abi = j.optString("abi", "unknown"),
                ffmpegVersion = j.optString("ffmpegVersion", "unknown"),
                libavformat = j.optString("libavformat", "-"),
                libavcodec = j.optString("libavcodec", "-"),
                libavutil = j.optString("libavutil", "-"),
                libswresample = j.optString("libswresample", "-"),
                libswscale = j.optString("libswscale", "-"),
                strspuSupported = j.optBoolean("strspuSupported", false),
                adpSupported = j.optBoolean("adpSupported", true),
                strvSupported = j.optBoolean("strvSupported", true),
                license = j.optString("license", "zlib + LGPLv2.1+")
            )
        } catch (t: Throwable) {
            NativeBuildInfo(loaded = false, loadError = t.message ?: "JSON parse error")
        }
    }

    fun safeGetConverterCaps(): ConverterCaps {
        if (!isLoaded) return ConverterCaps(loaded = false)
        return try {
            val j = JSONObject(nativeGetConverterCapsJson())
            fun toMap(key: String): Map<String, Boolean> {
                val obj = j.optJSONObject(key) ?: return emptyMap()
                val map = linkedMapOf<String, Boolean>()
                val keys = obj.keys()
                while (keys.hasNext()) {
                    val k = keys.next()
                    map[k] = obj.optBoolean(k, false)
                }
                return map
            }
            ConverterCaps(
                loaded = true,
                videoEncoders = toMap("videoEncoders"),
                audioEncoders = toMap("audioEncoders"),
                muxers = toMap("muxers")
            )
        } catch (_: Throwable) {
            ConverterCaps(loaded = false)
        }
    }

    fun safeCancel() {
        if (isLoaded) {
            try { nativeCancel() } catch (_: Throwable) {}
        }
    }

    fun safeComputePlan(opts: EncodeOptions, outName: String = "output${opts.format.extension}"): PlanResult {
        if (!isLoaded) {
            val fallbackCmd = buildString {
                append("psxavenc -t ${opts.format.cliName}")
                if (opts.format.hasVideo) {
                    append(" -v ${opts.bsCodec.cliName} -s ${opts.width}x${opts.height} -r ${opts.fpsNum}/${opts.fpsDen} -x ${opts.cdSpeed}")
                    if (opts.trailingAudio) append(" -X")
                }
                if (opts.format.hasAudio) {
                    append(" -f ${opts.audioFrequency} -c ${opts.audioChannels}")
                    if (opts.format.id in listOf(0, 1, 6, 7, 11)) append(" -b ${opts.audioBitDepth}")
                    if (opts.loopMs >= 0) append(" -l ${opts.loopMs}")
                    if (opts.noLeadingDummy) append(" -D")
                }
                append(" input $outName")
            }
            return PlanResult(
                status = if (opts.format.supported) "NATIVE_UNAVAILABLE" else "UNSUPPORTED_FEATURE",
                error = if (opts.format.supported) "libpsxavenc.so not loaded (preview only)" else "STRSPU is unimplemented upstream",
                supported = opts.format.supported,
                sectorSize = when (opts.format.id) { 0, 6 -> 2336; 1, 7 -> 2352; 11 -> 2324; 9 -> 2048; 10 -> opts.alignment; else -> 16 },
                interleave = opts.interleave,
                audioSectors = 0,
                videoSectors = 0,
                frameSectorBudget = 0.0,
                summary = "${opts.format.cliName} (native preview unavailable)",
                cmdline = fallbackCmd
            )
        }
        return try {
            val j = JSONObject(
                nativeComputePlanJson(
                    opts.format.id, opts.bsCodec.id, opts.width, opts.height,
                    opts.fpsNum, opts.fpsDen, opts.cdSpeed,
                    opts.audioFrequency, opts.audioChannels, opts.audioBitDepth,
                    opts.xaFile, opts.xaChannel, opts.interleave,
                    opts.loopMs, opts.strVideoId, opts.strAudioId,
                    opts.alignment, opts.toFlags(),
                    if (opts.format.hasVideo) 1 else 0,
                    if (opts.format.hasAudio) 1 else 0,
                    outName
                )
            )
            PlanResult(
                status = j.optString("status", "ERROR"),
                error = j.optString("error", ""),
                supported = j.optBoolean("supported", false),
                sectorSize = j.optInt("sectorSize", 0),
                interleave = j.optInt("interleave", 0),
                audioSectors = j.optInt("audioSectors", 0),
                videoSectors = j.optInt("videoSectors", 0),
                frameSectorBudget = j.optDouble("frameSectorBudget", 0.0),
                summary = j.optString("summary", ""),
                cmdline = j.optString("cmdline", "")
            )
        } catch (t: Throwable) {
            PlanResult("ERROR", t.message ?: "Plan failed", false, 0, 0, 0, 0, 0.0, "", "")
        }
    }

    fun safeEncodeFd(
        inFd: Int, outFd: Int, nameHint: String, opts: EncodeOptions, outName: String,
        callback: NativeProgressCallback?
    ): EncodeResult {
        if (!isLoaded) {
            return EncodeResult("NATIVE_UNAVAILABLE", "load", "libpsxavenc.so is not bundled in this APK: $loadError", 0, 0, 0, 0.0, 0.0)
        }
        return try {
            val j = JSONObject(
                nativeEncodeFd(
                    inFd, outFd, nameHint,
                    opts.format.id, opts.bsCodec.id, opts.width, opts.height,
                    opts.fpsNum, opts.fpsDen, opts.cdSpeed,
                    opts.audioFrequency, opts.audioChannels, opts.audioBitDepth,
                    opts.xaFile, opts.xaChannel, opts.interleave,
                    opts.loopMs, opts.strVideoId, opts.strAudioId,
                    opts.alignment, opts.toFlags(),
                    -1, -1, "", "", outName, callback
                )
            )
            EncodeResult(
                status = j.optString("status", "ERROR"),
                stage = j.optString("stage", ""),
                message = j.optString("message", ""),
                bytesWritten = j.optLong("bytesWritten", 0),
                framesWritten = j.optLong("framesWritten", 0),
                sectorsWritten = j.optLong("sectorsWritten", 0),
                avgQscale = j.optDouble("avgQscale", 0.0),
                elapsedSec = j.optDouble("elapsedSec", 0.0)
            )
        } catch (t: Throwable) {
            EncodeResult("ERROR", "jni", t.message ?: "JNI encode exception", 0, 0, 0, 0.0, 0.0)
        }
    }

    fun safeVerifyFd(inFd: Int, formatId: Int, w: Int, h: Int, align: Int, checkEcc: Boolean): VerifyReport {
        if (!isLoaded) {
            return VerifyReport(
                status = "NATIVE_UNAVAILABLE", error = loadError, passed = false,
                errorCount = 1, warningCount = 0, fileSize = 0, totalSectors = 0,
                videoSectors = 0, audioSectors = 0, videoFrames = 0, bsVersion = 0,
                width = 0, height = 0, sampleRate = 0, channels = 0, bitsPerSample = 0,
                edcErrors = 0, eccErrors = 0, formatName = "", summary = "Native library not loaded",
                issues = emptyList()
            )
        }
        return try {
            val j = JSONObject(nativeVerifyFd(inFd, formatId, w, h, align, checkEcc))
            val arr = j.optJSONArray("issues")
            val issues = mutableListOf<VerifyIssue>()
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val o = arr.optJSONObject(i) ?: continue
                    issues.add(
                        VerifyIssue(
                            severity = o.optString("severity", "WARN"),
                            offset = o.optLong("offset", 0),
                            code = o.optString("code", ""),
                            message = o.optString("message", "")
                        )
                    )
                }
            }
            VerifyReport(
                status = j.optString("status", "ERROR"),
                error = j.optString("error", ""),
                passed = j.optBoolean("passed", false),
                errorCount = j.optInt("errorCount", 0),
                warningCount = j.optInt("warningCount", 0),
                fileSize = j.optLong("fileSize", 0),
                totalSectors = j.optLong("totalSectors", 0),
                videoSectors = j.optLong("videoSectors", 0),
                audioSectors = j.optLong("audioSectors", 0),
                videoFrames = j.optLong("videoFrames", 0),
                bsVersion = j.optInt("bsVersion", 0),
                width = j.optInt("width", 0),
                height = j.optInt("height", 0),
                sampleRate = j.optInt("sampleRate", 0),
                channels = j.optInt("channels", 0),
                bitsPerSample = j.optInt("bitsPerSample", 0),
                edcErrors = j.optLong("edcErrors", 0),
                eccErrors = j.optLong("eccErrors", 0),
                formatName = j.optString("formatName", ""),
                summary = j.optString("summary", ""),
                issues = issues
            )
        } catch (t: Throwable) {
            VerifyReport("ERROR", t.message ?: "Verify failed", false, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "", t.message ?: "", emptyList())
        }
    }

    fun safeConvertFd(
        inFd: Int, outFd: Int, opts: ConvertOptions, callback: NativeProgressCallback?
    ): EncodeResult {
        if (!isLoaded) {
            return EncodeResult("NATIVE_UNAVAILABLE", "load", "libpsxavenc.so is not bundled in this APK: $loadError", 0, 0, 0, 0.0, 0.0)
        }
        return try {
            val j = JSONObject(
                nativeConvertFd(
                    inFd, outFd, opts.sourceFormatOverride,
                    opts.container.key, opts.videoCodec, opts.audioCodec,
                    opts.extractMode, opts.targetWidth, opts.targetHeight,
                    opts.targetFps, 1,
                    opts.sampleRate, opts.channels,
                    opts.videoBitrateKbps, opts.audioBitrateKbps, opts.quality,
                    opts.selectedXaChannel, -1,
                    opts.fallbackSpuRate, opts.fallbackSpuChannels, opts.fallbackSpuInterleave,
                    opts.fallbackSbsWidth, opts.fallbackSbsHeight, opts.fallbackSbsAlign,
                    callback
                )
            )
            EncodeResult(
                status = j.optString("status", "ERROR"),
                stage = j.optString("stage", ""),
                message = j.optString("message", ""),
                bytesWritten = j.optLong("bytesWritten", 0),
                framesWritten = j.optLong("framesWritten", 0),
                sectorsWritten = 0,
                avgQscale = 0.0,
                elapsedSec = j.optDouble("elapsedSec", 0.0)
            )
        } catch (t: Throwable) {
            EncodeResult("ERROR", "jni", t.message ?: "JNI convert exception", 0, 0, 0, 0.0, 0.0)
        }
    }

    fun safeCreatePreview(): Long {
        if (!isLoaded) return 0L
        return try { nativeCreatePreview() } catch (_: Throwable) { 0L }
    }

    fun safeOpenPreview(
        handle: Long, fd: Int, nameHint: String,
        formatHint: Int, manualRate: Int, manualCh: Int,
        manualIlv: Int, manualW: Int, manualH: Int, manualSbsAlign: Int
    ): String {
        if (!isLoaded || handle == 0L) {
            val msg = if (!isLoaded) loadError.ifBlank { "libpsxavenc.so not loaded in this APK" } else "Preview handle unavailable"
            return JSONObject().put("ok", false).put("error", msg).toString()
        }
        return try {
            nativeOpenPreview(handle, fd, nameHint, formatHint, manualRate, manualCh, manualIlv, manualW, manualH, manualSbsAlign)
        } catch (t: Throwable) {
            JSONObject().put("ok", false).put("error", t.message ?: "JNI open failed").toString()
        }
    }

    fun safeGetPreviewInfo(handle: Long): String {
        if (!isLoaded || handle == 0L) return ""
        return try { nativeGetPreviewInfo(handle) } catch (_: Throwable) { "" }
    }

    fun safeStartPreview(handle: Long): Int =
        if (!isLoaded || handle == 0L) -1 else try { nativeStartPreview(handle) } catch (_: Throwable) { -1 }

    fun safePausePreview(handle: Long): Int =
        if (!isLoaded || handle == 0L) -1 else try { nativePausePreview(handle) } catch (_: Throwable) { -1 }

    fun safeResumePreview(handle: Long): Int =
        if (!isLoaded || handle == 0L) -1 else try { nativeResumePreview(handle) } catch (_: Throwable) { -1 }

    fun safeStopPreview(handle: Long): Int =
        if (!isLoaded || handle == 0L) -1 else try { nativeStopPreview(handle) } catch (_: Throwable) { -1 }

    fun safeSeekPreview(handle: Long, targetMs: Long): Int =
        if (!isLoaded || handle == 0L) -1 else try { nativeSeekPreview(handle, targetMs) } catch (_: Throwable) { -1 }

    fun safeSetPreviewVolume(handle: Long, volume: Float, muted: Boolean) {
        if (!isLoaded || handle == 0L) return
        try { nativeSetPreviewVolume(handle, volume, muted) } catch (_: Throwable) {}
    }

    fun safeGetPreviewPosition(handle: Long): Long =
        if (!isLoaded || handle == 0L) 0L else try { nativeGetPreviewPosition(handle) } catch (_: Throwable) { 0L }

    fun safeGetPreviewStatistics(handle: Long): String {
        if (!isLoaded || handle == 0L) return ""
        return try { nativeGetPreviewStatistics(handle) } catch (_: Throwable) { "" }
    }

    fun safeCancelPreview(handle: Long) {
        if (!isLoaded || handle == 0L) return
        try { nativeCancelPreview(handle) } catch (_: Throwable) {}
    }

    fun safeReleasePreview(handle: Long) {
        if (!isLoaded || handle == 0L) return
        try { nativeReleasePreview(handle) } catch (_: Throwable) {}
    }

    fun safeSetPreviewSurface(handle: Long, surface: Surface?) {
        if (!isLoaded || handle == 0L) return
        try { nativeSetPreviewSurface(handle, surface) } catch (_: Throwable) {}
    }

    fun safeSetPreviewOptions(handle: Long, scaleMode: Int, audioOnly: Boolean, perfMode: Boolean) {
        if (!isLoaded || handle == 0L) return
        try { nativeSetPreviewOptions(handle, scaleMode, audioOnly, perfMode) } catch (_: Throwable) {}
    }

    fun safeReadPreviewAudio(handle: Long, directBuf: ByteBuffer, maxBytes: Int): Int =
        if (!isLoaded || handle == 0L) -1 else try { nativeReadPreviewAudio(handle, directBuf, maxBytes) } catch (_: Throwable) { -1 }

    fun safeSetPreviewAudioDelayMs(handle: Long, delayMs: Long) {
        if (!isLoaded || handle == 0L) return
        try { nativeSetPreviewAudioDelayMs(handle, delayMs) } catch (_: Throwable) {}
    }
}
