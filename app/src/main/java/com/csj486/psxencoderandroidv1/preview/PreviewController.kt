package com.csj486.psxencoderandroidv1.preview

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioTrack
import android.os.Build
import android.os.Process
import android.view.Surface
import androidx.core.content.ContextCompat
import com.csj486.psxencoderandroidv1.nativebridge.NativePsxAvEnc
import org.json.JSONObject
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Manages a single opaque native preview handle, zero-copy DirectByteBuffer PCM pull into
 * Android AudioTrack (MODE_STREAM, API 23+), audio focus, headphone disconnect handling,
 * Surface attachment, and lifecycle cleanup.
 */
class PreviewController(
    private val context: Context,
    private val onNoisyOrFocusLoss: () -> Unit,
    private val onFocusGainResume: () -> Unit,
    private val onLog: (String) -> Unit
) {
    private val handleLock = Any()
    private val audioTrackLock = Any()
    @Volatile private var handle: Long = 0L
    @Volatile private var currentSurface: Surface? = null
    @Volatile private var currentSurfaceOwner: java.lang.ref.WeakReference<Any>? = null
    private val audioThreadRunning = AtomicBoolean(false)
    @Volatile private var audioThread: Thread? = null
    @Volatile private var audioTrack: AudioTrack? = null
    @Volatile private var audioSeekEpoch: Long = 0L
    @Volatile private var audioPaused: Boolean = false
    private var pausedByFocusLoss = false

    private val audioManager = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
    private var focusRequest: AudioFocusRequest? = null
    private var hasAudioFocus = false
    private var noisyReceiverRegistered = false

    private val focusListener = AudioManager.OnAudioFocusChangeListener { change ->
        when (change) {
            AudioManager.AUDIOFOCUS_LOSS -> {
                hasAudioFocus = false
                pausedByFocusLoss = false
                onLog("Audio focus lost permanently; pausing.")
                onNoisyOrFocusLoss()
            }
            AudioManager.AUDIOFOCUS_LOSS_TRANSIENT,
            AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK -> {
                pausedByFocusLoss = true
                onLog("Audio focus lost transiently; pausing.")
                onNoisyOrFocusLoss()
            }
            AudioManager.AUDIOFOCUS_GAIN -> {
                hasAudioFocus = true
                if (pausedByFocusLoss) {
                    pausedByFocusLoss = false
                    onLog("Audio focus regained; resuming.")
                    onFocusGainResume()
                }
            }
        }
    }

    private val noisyReceiver = object : BroadcastReceiver() {
        override fun onReceive(ctx: Context?, intent: Intent?) {
            if (intent?.action == AudioManager.ACTION_AUDIO_BECOMING_NOISY) {
                onLog("Audio output disconnected (becoming noisy); pausing.")
                onNoisyOrFocusLoss()
            }
        }
    }

    fun ensureHandle(): Long = synchronized(handleLock) {
        if (handle == 0L && NativePsxAvEnc.isLoaded) {
            handle = NativePsxAvEnc.safeCreatePreview()
            currentSurface?.takeIf { it.isValid }?.let { surf ->
                if (handle != 0L) NativePsxAvEnc.safeSetPreviewSurface(handle, surf)
            }
        }
        handle
    }

    fun setSurface(surface: Surface?, owner: Any? = null) = synchronized(handleLock) {
        val validSurface = if (surface != null && surface.isValid) surface else null
        if (validSurface == null && owner != null) {
            val activeOwner = currentSurfaceOwner?.get()
            if (activeOwner != null && activeOwner !== owner) {
                // Ignore stale surfaceDestroyed/onRelease from a previous SurfaceView during transitions.
                return
            }
        }
        currentSurface = validSurface
        currentSurfaceOwner = if (validSurface != null && owner != null) {
            java.lang.ref.WeakReference(owner)
        } else {
            null
        }
        val h = handle
        if (h != 0L) {
            NativePsxAvEnc.safeSetPreviewSurface(h, validSurface)
        }
    }

    fun reattachSurface() = synchronized(handleLock) {
        val h = handle
        if (h == 0L) return
        val surf = currentSurface?.takeIf { it.isValid }
        NativePsxAvEnc.safeSetPreviewSurface(h, null)
        if (surf != null) {
            NativePsxAvEnc.safeSetPreviewSurface(h, surf)
        }
    }

    fun setOptions(scaleMode: PreviewScaleMode, audioOnly: Boolean, perfMode: Boolean) {
        val h = handle
        if (h != 0L) {
            NativePsxAvEnc.safeSetPreviewOptions(h, scaleMode.nativeValue, audioOnly, perfMode)
        }
    }

    fun setVolume(volume: Float, muted: Boolean) {
        val h = handle
        if (h != 0L) {
            NativePsxAvEnc.safeSetPreviewVolume(h, volume.coerceIn(0f, 1f), muted)
        }
    }

    fun openFd(fd: Int, nameHint: String, manual: PreviewManualConfig): PreviewMediaInfo {
        stopAudioThread()
        val h = ensureHandle()
        if (h == 0L) {
            return PreviewMediaInfo(
                ok = false,
                error = if (!NativePsxAvEnc.isLoaded) {
                    "Native playback library (libpsxavenc.so) is not loaded in this build. " +
                        NativePsxAvEnc.loadError.ifBlank { "" }
                } else {
                    "Failed to create native preview session."
                },
                fileName = nameHint
            )
        }
        val rawJson = NativePsxAvEnc.safeOpenPreview(
            h, fd, nameHint,
            manual.formatHintId,
            manual.sampleRate,
            manual.channels,
            manual.interleave,
            manual.width,
            manual.height,
            manual.sbsAlign
        )
        return parseInfoJson(rawJson, nameHint)
    }

    fun start(info: PreviewMediaInfo, settings: PreviewSettings, volume: Float, muted: Boolean): Boolean {
        val h = handle
        if (h == 0L) return false
        setOptions(settings.scaleMode, settings.audioOnly, settings.performanceMode)
        setVolume(volume, muted)
        if (info.hasAudio) {
            requestAudioFocus()
            registerNoisyReceiver()
        }
        audioPaused = false
        val rc = NativePsxAvEnc.safeStartPreview(h)
        if (rc != 0) {
            onLog("Native start failed (rc=$rc)")
            return false
        }
        if (info.hasAudio) {
            startAudioThread(h, info.sampleRate, info.channels)
        }
        return true
    }

    fun ensureAudioRunning(info: PreviewMediaInfo, resumeAudio: Boolean = false) {
        val h = handle
        if (h == 0L || !info.hasAudio) return
        if (resumeAudio) {
            audioPaused = false
        }
        val alive = audioThread?.isAlive == true
        if (!alive) {
            requestAudioFocus()
            registerNoisyReceiver()
            startAudioThread(h, info.sampleRate, info.channels)
        } else if (resumeAudio) {
            synchronized(audioTrackLock) {
                try {
                    val tr = audioTrack
                    if (tr != null && tr.state == AudioTrack.STATE_INITIALIZED && tr.playState != AudioTrack.PLAYSTATE_PLAYING) {
                        tr.play()
                    }
                } catch (_: Throwable) {}
            }
        }
    }

    fun pause() {
        audioPaused = true
        val h = handle
        if (h != 0L) {
            NativePsxAvEnc.safePausePreview(h)
        }
        synchronized(audioTrackLock) {
            try {
                val tr = audioTrack
                if (tr != null && tr.state == AudioTrack.STATE_INITIALIZED) {
                    tr.pause()
                }
            } catch (_: Throwable) {}
        }
    }

    fun resume(hasAudio: Boolean) {
        audioPaused = false
        val h = handle
        if (h != 0L) {
            if (hasAudio) {
                requestAudioFocus()
                registerNoisyReceiver()
            }
            NativePsxAvEnc.safeResumePreview(h)
        }
        synchronized(audioTrackLock) {
            try {
                val tr = audioTrack
                if (tr != null && tr.state == AudioTrack.STATE_INITIALIZED && tr.playState != AudioTrack.PLAYSTATE_PLAYING) {
                    tr.play()
                }
            } catch (_: Throwable) {}
        }
    }

    fun stop() {
        audioPaused = false
        stopAudioThread()
        unregisterNoisyReceiver()
        abandonAudioFocus()
        val h = handle
        if (h != 0L) {
            NativePsxAvEnc.safeStopPreview(h)
        }
    }

    fun cancel() {
        audioPaused = false
        val h = handle
        if (h != 0L) {
            NativePsxAvEnc.safeCancelPreview(h)
        }
        stopAudioThread()
    }

    fun seek(targetMs: Long): Boolean {
        val h = handle
        if (h == 0L) return false
        val rc = NativePsxAvEnc.safeSeekPreview(h, targetMs.coerceAtLeast(0L))
        if (rc == 0) {
            // Do not call AudioTrack.flush() directly while playing on the caller thread;
            // Android treats flush() as a no-op unless paused/stopped. Signal the audio thread.
            audioSeekEpoch += 1L
        }
        return rc == 0
    }

    fun pollStats(): PreviewStats {
        val h = handle
        if (h == 0L) return PreviewStats()
        val raw = NativePsxAvEnc.safeGetPreviewStatistics(h)
        if (raw.isBlank()) return PreviewStats()
        return parseStatsJson(raw, currentUnderrunCount())
    }

    fun release() {
        stopAudioThread()
        unregisterNoisyReceiver()
        abandonAudioFocus()
        val h: Long
        synchronized(handleLock) {
            h = handle
            handle = 0L
            currentSurface = null
            currentSurfaceOwner = null
        }
        if (h != 0L) {
            NativePsxAvEnc.safeCancelPreview(h)
            NativePsxAvEnc.safeSetPreviewSurface(h, null)
            NativePsxAvEnc.safeReleasePreview(h)
        }
    }

    private fun startAudioThread(playerHandle: Long, sampleRate: Int, channels: Int) {
        stopAudioThread()
        val safeRate = if (sampleRate in 4000..96000) sampleRate else 44100
        val safeCh = if (channels >= 2) 2 else 1
        val chMask = if (safeCh == 2) AudioFormat.CHANNEL_OUT_STEREO else AudioFormat.CHANNEL_OUT_MONO
        val frameBytes = safeCh * 2
        val rawMinBuf = AudioTrack.getMinBufferSize(safeRate, chMask, AudioFormat.ENCODING_PCM_16BIT)
            .coerceAtLeast(frameBytes * 256)
        val minBuf = ((rawMinBuf + frameBytes - 1) / frameBytes) * frameBytes
        val targetBuf = ((safeRate / 10) * frameBytes).coerceAtLeast(minBuf) // ~100ms target buffer
        val bufBytes = ((targetBuf + frameBytes - 1) / frameBytes) * frameBytes

        val track = try {
            val attrs = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
                .build()
            val fmt = AudioFormat.Builder()
                .setSampleRate(safeRate)
                .setChannelMask(chMask)
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .build()
            AudioTrack.Builder()
                .setAudioAttributes(attrs)
                .setAudioFormat(fmt)
                .setBufferSizeInBytes(bufBytes)
                .setTransferMode(AudioTrack.MODE_STREAM)
                .build()
        } catch (t: Throwable) {
            onLog("AudioTrack creation failed: ${t.message}")
            return
        }

        if (track.state != AudioTrack.STATE_INITIALIZED) {
            onLog("AudioTrack failed to initialize (rate=$safeRate, ch=$safeCh)")
            track.release()
            return
        }

        audioTrack = track
        audioThreadRunning.set(true)

        val rawChunkBytes = ((safeRate / 50) * frameBytes).coerceIn(1024, 4096) // ~20ms chunks
        val chunkBytes = ((rawChunkBytes / frameBytes) * frameBytes).coerceAtLeast(frameBytes)
        val directBuf = ByteBuffer.allocateDirect(chunkBytes).order(ByteOrder.LITTLE_ENDIAN)
        val copyArray = ByteArray(chunkBytes)

        val t = Thread({
            try {
                Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO)
            } catch (_: Throwable) {}

            var lastEpoch = audioSeekEpoch
            var framesWrittenToTrack = 0L
            var trackStarted = false
            NativePsxAvEnc.safeSetPreviewAudioDelayMs(playerHandle, 0L)

            fun reportAudioDelay() {
                try {
                    if (track.state != AudioTrack.STATE_INITIALIZED) return
                    val headFrames = track.playbackHeadPosition.toLong() and 0xFFFFFFFFL
                    val bufferedFrames = (framesWrittenToTrack - headFrames).coerceAtLeast(0L)
                    val delayMs = ((bufferedFrames * 1000L) / safeRate).coerceIn(0L, 1000L)
                    NativePsxAvEnc.safeSetPreviewAudioDelayMs(playerHandle, delayMs)
                } catch (_: Throwable) {}
            }

            while (audioThreadRunning.get()) {
                val curEpoch = audioSeekEpoch
                if (curEpoch != lastEpoch) {
                    lastEpoch = curEpoch
                    synchronized(audioTrackLock) {
                        try {
                            if (track.state == AudioTrack.STATE_INITIALIZED) {
                                track.pause()
                                track.flush()
                            }
                        } catch (_: Throwable) {}
                    }
                    framesWrittenToTrack = 0L
                    trackStarted = false
                    NativePsxAvEnc.safeSetPreviewAudioDelayMs(playerHandle, 0L)
                    continue
                }
                if (audioPaused) {
                    try {
                        Thread.sleep(15)
                    } catch (_: InterruptedException) {
                        break
                    }
                    continue
                }
                directBuf.clear()
                val n = NativePsxAvEnc.safeReadPreviewAudio(playerHandle, directBuf, chunkBytes)
                if (n < 0) {
                    // Check if a seek just arrived and restarted the native engine before exiting.
                    if (audioSeekEpoch != lastEpoch) continue
                    break
                }
                if (n == 0) {
                    if (trackStarted) reportAudioDelay()
                    try {
                        Thread.sleep(4)
                    } catch (_: InterruptedException) {
                        break
                    }
                    continue
                }
                if (audioSeekEpoch != lastEpoch) continue

                val alignedBytes = (n / frameBytes) * frameBytes
                if (alignedBytes <= 0) continue

                var offset = 0
                var writeFailed = false
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
                    directBuf.position(0)
                    directBuf.limit(alignedBytes)
                    while (offset < alignedBytes && audioThreadRunning.get() && audioSeekEpoch == lastEpoch && !audioPaused) {
                        val written = track.write(directBuf, alignedBytes - offset, AudioTrack.WRITE_BLOCKING)
                        if (written < 0) {
                            writeFailed = true
                            break
                        }
                        if (written == 0) {
                            try { Thread.sleep(2) } catch (_: InterruptedException) { writeFailed = true; break }
                        } else {
                            offset += written
                            framesWrittenToTrack += (written / frameBytes).toLong()
                            if (!trackStarted) {
                                synchronized(audioTrackLock) {
                                    try {
                                        if (!audioPaused && audioThreadRunning.get() && track.state == AudioTrack.STATE_INITIALIZED) {
                                            track.play()
                                            trackStarted = true
                                        }
                                    } catch (_: Throwable) {}
                                }
                            }
                            reportAudioDelay()
                        }
                    }
                } else {
                    directBuf.position(0)
                    directBuf.limit(alignedBytes)
                    directBuf.get(copyArray, 0, alignedBytes)
                    while (offset < alignedBytes && audioThreadRunning.get() && audioSeekEpoch == lastEpoch && !audioPaused) {
                        val written = track.write(copyArray, offset, alignedBytes - offset)
                        if (written < 0) {
                            writeFailed = true
                            break
                        }
                        if (written == 0) {
                            try { Thread.sleep(2) } catch (_: InterruptedException) { writeFailed = true; break }
                        } else {
                            offset += written
                            framesWrittenToTrack += (written / frameBytes).toLong()
                            if (!trackStarted) {
                                synchronized(audioTrackLock) {
                                    try {
                                        if (!audioPaused && audioThreadRunning.get() && track.state == AudioTrack.STATE_INITIALIZED) {
                                            track.play()
                                            trackStarted = true
                                        }
                                    } catch (_: Throwable) {}
                                }
                            }
                            reportAudioDelay()
                        }
                    }
                }
                if (writeFailed) break
            }
            NativePsxAvEnc.safeSetPreviewAudioDelayMs(playerHandle, 0L)
            synchronized(audioTrackLock) {
                try {
                    if (track.state == AudioTrack.STATE_INITIALIZED) {
                        track.pause()
                        track.flush()
                    }
                    track.release()
                } catch (_: Throwable) {}
                if (audioTrack === track) audioTrack = null
            }
        }, "psx-preview-audio")
        t.isDaemon = true
        audioThread = t
        t.start()
    }

    private fun stopAudioThread() {
        audioThreadRunning.set(false)
        val t = audioThread
        audioThread = null
        if (t != null) {
            t.interrupt()
            try {
                t.join(500)
            } catch (_: InterruptedException) {}
        }
        synchronized(audioTrackLock) {
            try {
                audioTrack?.let { tr ->
                    if (tr.state == AudioTrack.STATE_INITIALIZED) {
                        tr.pause()
                        tr.flush()
                    }
                    tr.release()
                }
            } catch (_: Throwable) {}
            audioTrack = null
        }
    }

    private fun currentUnderrunCount(): Int = synchronized(audioTrackLock) {
        val tr = audioTrack ?: return 0
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            try { tr.underrunCount } catch (_: Throwable) { 0 }
        } else {
            0
        }
    }

    private fun requestAudioFocus() {
        if (hasAudioFocus) return
        val res = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val req = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(
                    AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
                        .build()
                )
                .setOnAudioFocusChangeListener(focusListener)
                .build()
            focusRequest = req
            audioManager.requestAudioFocus(req)
        } else {
            @Suppress("DEPRECATION")
            audioManager.requestAudioFocus(
                focusListener,
                AudioManager.STREAM_MUSIC,
                AudioManager.AUDIOFOCUS_GAIN
            )
        }
        hasAudioFocus = (res == AudioManager.AUDIOFOCUS_REQUEST_GRANTED)
    }

    private fun abandonAudioFocus() {
        if (!hasAudioFocus) return
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            focusRequest?.let { audioManager.abandonAudioFocusRequest(it) }
        } else {
            @Suppress("DEPRECATION")
            audioManager.abandonAudioFocus(focusListener)
        }
        hasAudioFocus = false
    }

    private fun registerNoisyReceiver() {
        if (noisyReceiverRegistered) return
        try {
            val filter = IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY)
            ContextCompat.registerReceiver(
                context, noisyReceiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED
            )
            noisyReceiverRegistered = true
        } catch (_: Throwable) {}
    }

    private fun unregisterNoisyReceiver() {
        if (!noisyReceiverRegistered) return
        try {
            context.unregisterReceiver(noisyReceiver)
        } catch (_: Throwable) {}
        noisyReceiverRegistered = false
    }

    private fun parseInfoJson(raw: String, fallbackName: String): PreviewMediaInfo {
        return try {
            val j = JSONObject(raw)
            PreviewMediaInfo(
                ok = j.optBoolean("ok", false),
                error = j.optString("error", ""),
                failureStage = j.optString("failureStage", ""),
                fileName = j.optString("fileName", fallbackName).ifBlank { fallbackName },
                formatName = j.optString("formatName", ""),
                psxFormatId = j.optInt("psxFormat", -1),
                fileSize = j.optLong("fileSize", 0L),
                hasVideo = j.optBoolean("hasVideo", false),
                hasAudio = j.optBoolean("hasAudio", false),
                videoCodec = j.optString("videoCodec", ""),
                audioCodec = j.optString("audioCodec", ""),
                width = j.optInt("width", 0),
                height = j.optInt("height", 0),
                fpsNum = j.optInt("fpsNum", 0),
                fpsDen = j.optInt("fpsDen", 1),
                bsVersion = j.optInt("bsVersion", 0),
                frameCount = j.optInt("frameCount", 0),
                sampleRate = j.optInt("sampleRate", 0),
                channels = j.optInt("channels", 0),
                bitsPerSample = j.optInt("bitsPerSample", 0),
                sectorSize = j.optInt("sectorSize", 0),
                interleave = j.optInt("interleave", 0),
                loopPointMs = j.optInt("loopPointMs", -1),
                durationMs = j.optLong("durationMs", 0L),
                isSeekable = j.optBoolean("isSeekable", false)
            )
        } catch (t: Throwable) {
            PreviewMediaInfo(
                ok = false,
                error = t.message ?: "Failed to parse media info JSON",
                fileName = fallbackName
            )
        }
    }

    private fun parseStatsJson(raw: String, underruns: Int): PreviewStats {
        return try {
            val j = JSONObject(raw)
            val st = when (j.optString("state", "IDLE")) {
                "OPENING_FILE" -> PreviewPlaybackState.OPENING_FILE
                "DETECTING_STREAMS" -> PreviewPlaybackState.DETECTING_STREAMS
                "INITIALIZING_DECODER" -> PreviewPlaybackState.INITIALIZING_DECODER
                "WAITING_FOR_SURFACE" -> PreviewPlaybackState.WAITING_FOR_SURFACE
                "READY" -> PreviewPlaybackState.READY
                "OPENED" -> PreviewPlaybackState.OPENED
                "PLAYING" -> PreviewPlaybackState.PLAYING
                "PAUSED" -> PreviewPlaybackState.PAUSED
                "RESUMING" -> PreviewPlaybackState.RESUMING
                "BUFFERING" -> PreviewPlaybackState.BUFFERING
                "STOPPED" -> PreviewPlaybackState.STOPPED
                "COMPLETED" -> PreviewPlaybackState.COMPLETED
                "SURFACE_LOST" -> PreviewPlaybackState.SURFACE_LOST
                "ERROR" -> PreviewPlaybackState.ERROR
                else -> PreviewPlaybackState.IDLE
            }
            PreviewStats(
                state = st,
                positionMs = j.optLong("positionMs", 0L),
                durationMs = j.optLong("durationMs", 0L),
                playbackClockMs = j.optLong("playbackClockMs", j.optLong("positionMs", 0L)),
                measuredFps = j.optDouble("measuredFps", 0.0),
                sourceFps = j.optDouble("sourceFps", 0.0),
                decodedFps = j.optDouble("decodedFps", 0.0),
                presentedFps = j.optDouble("presentedFps", j.optDouble("measuredFps", 0.0)),
                framesDecoded = j.optLong("framesDecoded", 0L),
                framesRendered = j.optLong("framesRendered", 0L),
                framesDropped = j.optLong("framesDropped", 0L),
                decoderErrors = j.optLong("decoderErrors", 0L),
                decodeTimeMs = j.optDouble("decodeTimeMs", 0.0),
                renderTimeMs = j.optDouble("renderTimeMs", 0.0),
                avgFrameTimeMs = j.optDouble("avgFrameTimeMs", 0.0),
                maxFrameTimeMs = j.optDouble("maxFrameTimeMs", 0.0),
                audioUnderruns = underruns,
                videoPacketQueue = j.optInt("videoPacketQueue", 0),
                videoFrameQueue = j.optInt("videoFrameQueue", 0),
                audioBufferBytes = j.optInt("audioBufferBytes", 0),
                audioBufferCap = j.optInt("audioBufferCap", 0),
                initTimeMs = j.optDouble("initTimeMs", 0.0),
                rssBytes = j.optLong("rssBytes", 0L),
                surfaceLost = j.optBoolean("surfaceLost", false),
                surfaceAttached = j.optBoolean("surfaceAttached", false),
                surfaceStatus = j.optString("surfaceStatus", "NONE"),
                eglStatus = j.optString("eglStatus", "UNINIT"),
                decoderStatus = j.optString("decoderStatus", "IDLE"),
                glRenderer = j.optString("glRenderer", "unknown"),
                failureStage = j.optString("failureStage", ""),
                lastError = j.optString("lastError", "")
            )
        } catch (_: Throwable) {
            PreviewStats()
        }
    }
}
