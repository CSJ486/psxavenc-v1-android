package com.csj486.psxencoderandroidv1.preview

import android.app.Application
import android.content.Context
import android.net.Uri
import android.view.Surface
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.csj486.psxencoderandroidv1.data.SafFileHelper
import com.csj486.psxencoderandroidv1.data.SampleAssetHelper
import com.csj486.psxencoderandroidv1.nativebridge.NativePsxAvEnc
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import java.util.UUID
import kotlin.random.Random

class PreviewViewModel(application: Application) : AndroidViewModel(application) {

    private val prefs = application.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    private val _uiState = MutableStateFlow(
        PreviewUiState(
            nativeLoaded = NativePsxAvEnc.isLoaded,
            nativeLoadError = NativePsxAvEnc.loadError,
            settings = loadSettings()
        )
    )
    val uiState: StateFlow<PreviewUiState> = _uiState.asStateFlow()

    private var pollJob: Job? = null
    private var openJob: Job? = null
    private var seekJob: Job? = null
    @Volatile private var pendingSeekTargetMs: Long = -1L
    private var wasPlayingBeforeBackground = false

    private val controller = PreviewController(
        context = application,
        onNoisyOrFocusLoss = { pause() },
        onFocusGainResume = { resume() },
        onLog = { line -> appendLog(line) }
    )

    fun attachSurface(surface: Surface?) {
        attachSurface(surface, owner = null)
    }

    fun attachSurface(surface: Surface?, owner: Any?) {
        controller.setSurface(surface, owner)
        if (surface != null && surface.isValid) {
            _uiState.update { cur ->
                if (cur.stats.surfaceLost) {
                    cur.copy(stats = cur.stats.copy(surfaceLost = false, surfaceAttached = true, surfaceStatus = "ATTACHED"))
                } else cur
            }
            val st = _uiState.value.playbackState
            if (st == PreviewPlaybackState.SURFACE_LOST || st == PreviewPlaybackState.WAITING_FOR_SURFACE || st == PreviewPlaybackState.PLAYING) {
                startPolling()
            }
        }
    }

    fun retrySurface() {
        controller.reattachSurface()
        appendLog("Retrying video surface / EGL attachment…")
        startPolling()
    }

    fun openUri(uri: Uri, addToPlaylist: Boolean = true, manualOverride: PreviewManualConfig? = null) {
        val ctx = getApplication<Application>()
        val meta = SafFileHelper.queryMeta(ctx.contentResolver, uri)
        val itemId = if (addToPlaylist) {
            val existing = _uiState.value.playlist.firstOrNull { it.uri == uri }
            if (existing != null) {
                existing.id
            } else {
                val newItem = PreviewPlaylistItem(
                    id = UUID.randomUUID().toString(),
                    uri = uri,
                    displayName = meta.displayName,
                    sizeBytes = meta.sizeBytes
                )
                _uiState.update { it.copy(playlist = it.playlist + newItem) }
                newItem.id
            }
        } else {
            _uiState.value.currentItemId
        }

        val manual = manualOverride ?: _uiState.value.manualConfig
        openJob?.cancel()
        seekJob?.cancel()
        pendingSeekTargetMs = -1L
        pollJob?.cancel()
        _uiState.update {
            it.copy(
                playbackState = PreviewPlaybackState.LOADING,
                currentUri = uri,
                currentItemId = itemId,
                errorMessage = null,
                completionMessage = null,
                statusBanner = "Opening ${meta.displayName}…",
                manualConfig = manual
            )
        }

        openJob = viewModelScope.launch(Dispatchers.IO) {
            // Read small header first for instant Kotlin content inspection (no copying huge movies!)
            val header = readHeaderBytes(uri, HEADER_PROBE_BYTES)
            val inspected = PreviewFormatInspector.inspect(header, meta.sizeBytes, meta.displayName, manual)
            if (inspected.ok && itemId != null) {
                updatePlaylistItemMeta(itemId, inspected)
            }

            if (!NativePsxAvEnc.isLoaded) {
                _uiState.update {
                    it.copy(
                        nativeLoaded = false,
                        nativeLoadError = NativePsxAvEnc.loadError,
                        playbackState = if (inspected.ok) PreviewPlaybackState.OPENED else PreviewPlaybackState.ERROR,
                        mediaInfo = if (inspected.ok) inspected else null,
                        statusBanner = if (inspected.ok) {
                            "Header parsed (${inspected.formatName}) — native libpsxavenc.so not loaded for decoding"
                        } else {
                            null
                        },
                        errorMessage = if (inspected.ok) {
                            "libpsxavenc.so is not bundled in this build. Media playback requires the native ABI build."
                        } else {
                            inspected.error
                        }
                    )
                }
                appendLog("Native library unavailable; content probe ok=${inspected.ok}")
                return@launch
            }

            val pfd = try {
                ctx.contentResolver.openFileDescriptor(uri, "r")
            } catch (t: Throwable) {
                _uiState.update {
                    it.copy(
                        playbackState = PreviewPlaybackState.ERROR,
                        statusBanner = null,
                        errorMessage = "Cannot open file descriptor: ${t.message}"
                    )
                }
                return@launch
            }

            if (pfd == null) {
                _uiState.update {
                    it.copy(
                        playbackState = PreviewPlaybackState.ERROR,
                        statusBanner = null,
                        errorMessage = "Provider returned a null file descriptor."
                    )
                }
                return@launch
            }

            val nativeInfo = pfd.use { descriptor ->
                controller.openFd(descriptor.fd, meta.displayName, manual)
            }

            if (!nativeInfo.ok) {
                val showManualPrompt = PreviewFormatInspector.isLikelyHeaderlessSpuExtension(meta.displayName)
                _uiState.update {
                    it.copy(
                        playbackState = PreviewPlaybackState.ERROR,
                        mediaInfo = if (inspected.ok) inspected else nativeInfo,
                        statusBanner = null,
                        errorMessage = nativeInfo.error.ifBlank { "Unsupported or damaged media file." },
                        showManualConfigDialog = showManualPrompt
                    )
                }
                appendLog("Open failed: ${nativeInfo.error}")
                return@launch
            }

            val mergedInfo = if (inspected.ok && nativeInfo.containerLabel.isBlank()) {
                nativeInfo.copy(containerLabel = inspected.containerLabel)
            } else {
                nativeInfo
            }
            if (itemId != null) updatePlaylistItemMeta(itemId, mergedInfo)
            appendLog("Opened ${mergedInfo.fileName} (${mergedInfo.formatName}, ${mergedInfo.resolutionDisplay}, ${mergedInfo.sampleRate} Hz)")

            _uiState.update {
                it.copy(
                    playbackState = PreviewPlaybackState.OPENED,
                    mediaInfo = mergedInfo,
                    positionMs = 0L,
                    statusBanner = null,
                    errorMessage = null
                )
            }

            if (_uiState.value.settings.autoPlayOnOpen) {
                startPlaybackInternal(mergedInfo)
            }
        }
    }

    fun openSampleVideo() {
        val ctx = getApplication<Application>()
        _uiState.update {
            it.copy(
                playbackState = PreviewPlaybackState.LOADING,
                errorMessage = null,
                completionMessage = null,
                statusBanner = "Extracting ${SampleAssetHelper.SAMPLE_VIDEO_ASSET_NAME}…"
            )
        }
        viewModelScope.launch(Dispatchers.IO) {
            try {
                val sampleFile = SampleAssetHelper.extractSampleVideo(ctx)
                openUri(Uri.fromFile(sampleFile), addToPlaylist = true)
            } catch (t: Throwable) {
                _uiState.update {
                    it.copy(
                        playbackState = PreviewPlaybackState.ERROR,
                        statusBanner = null,
                        errorMessage = "Failed to load sample video: ${t.message}"
                    )
                }
            }
        }
    }

    fun addFilesToPlaylist(uris: List<Uri>) {
        if (uris.isEmpty()) return
        val ctx = getApplication<Application>()
        viewModelScope.launch(Dispatchers.IO) {
            val existingUris = _uiState.value.playlist.map { it.uri }.toSet()
            val added = mutableListOf<PreviewPlaylistItem>()
            for (uri in uris) {
                if (uri in existingUris) continue
                val meta = SafFileHelper.queryMeta(ctx.contentResolver, uri)
                val header = readHeaderBytes(uri, HEADER_PROBE_BYTES)
                val info = PreviewFormatInspector.inspect(header, meta.sizeBytes, meta.displayName)
                added.add(
                    PreviewPlaylistItem(
                        id = UUID.randomUUID().toString(),
                        uri = uri,
                        displayName = meta.displayName,
                        sizeBytes = meta.sizeBytes,
                        detectedFormatName = if (info.ok) info.formatName else "",
                        hasVideo = info.hasVideo,
                        hasAudio = info.hasAudio
                    )
                )
            }
            if (added.isNotEmpty()) {
                _uiState.update { it.copy(playlist = it.playlist + added) }
                if (_uiState.value.currentUri == null) {
                    openUri(added.first().uri, addToPlaylist = false)
                }
            }
        }
    }

    fun togglePlayPause() {
        val state = _uiState.value
        val info = state.mediaInfo ?: return
        when (state.playbackState) {
            PreviewPlaybackState.PLAYING,
            PreviewPlaybackState.SURFACE_LOST,
            PreviewPlaybackState.WAITING_FOR_SURFACE -> pause()
            PreviewPlaybackState.PAUSED -> resume()
            PreviewPlaybackState.OPENED,
            PreviewPlaybackState.READY,
            PreviewPlaybackState.STOPPED,
            PreviewPlaybackState.COMPLETED -> startPlaybackInternal(info)
            else -> Unit
        }
    }

    private fun startPlaybackInternal(info: PreviewMediaInfo) {
        val state = _uiState.value
        if (!state.nativeLoaded) {
            _uiState.update {
                it.copy(errorMessage = "Cannot play: libpsxavenc.so is not loaded in this APK.")
            }
            return
        }
        val ok = controller.start(info, state.settings, state.volume, state.muted)
        if (!ok) {
            _uiState.update {
                it.copy(
                    playbackState = PreviewPlaybackState.ERROR,
                    errorMessage = "Native preview engine failed to start playback."
                )
            }
            return
        }
        _uiState.update {
            it.copy(
                playbackState = PreviewPlaybackState.PLAYING,
                completionMessage = null,
                errorMessage = null
            )
        }
        startPolling()
    }

    fun pause() {
        val st = _uiState.value.playbackState
        if (st != PreviewPlaybackState.PLAYING && st != PreviewPlaybackState.SURFACE_LOST && st != PreviewPlaybackState.WAITING_FOR_SURFACE) return
        controller.pause()
        _uiState.update { it.copy(playbackState = PreviewPlaybackState.PAUSED) }
    }

    fun resume() {
        val state = _uiState.value
        if (state.playbackState != PreviewPlaybackState.PAUSED) return
        controller.resume(state.mediaInfo?.hasAudio == true)
        _uiState.update { it.copy(playbackState = PreviewPlaybackState.PLAYING) }
        startPolling()
    }

    fun stop() {
        seekJob?.cancel()
        pendingSeekTargetMs = -1L
        pollJob?.cancel()
        controller.stop()
        _uiState.update {
            it.copy(
                playbackState = if (it.mediaInfo != null) PreviewPlaybackState.STOPPED else PreviewPlaybackState.IDLE,
                positionMs = 0L
            )
        }
    }

    fun cancelPlayback() {
        openJob?.cancel()
        seekJob?.cancel()
        pendingSeekTargetMs = -1L
        pollJob?.cancel()
        controller.cancel()
        _uiState.update {
            it.copy(
                playbackState = PreviewPlaybackState.STOPPED,
                statusBanner = "Playback cancelled"
            )
        }
    }

    fun seekTo(targetMs: Long) {
        val snapshot = _uiState.value
        val info = snapshot.mediaInfo ?: return
        if (!info.isSeekable || info.durationMs <= 0L) return
        val clamped = targetMs.coerceIn(0L, info.durationMs)
        val curState = snapshot.playbackState
        _uiState.update {
            it.copy(
                positionMs = clamped,
                completionMessage = if (curState == PreviewPlaybackState.COMPLETED) null else it.completionMessage
            )
        }
        pendingSeekTargetMs = clamped
        if (seekJob?.isActive == true) return
        seekJob = viewModelScope.launch(Dispatchers.IO) {
            while (true) {
                val nextTarget = pendingSeekTargetMs
                pendingSeekTargetMs = -1L
                if (nextTarget < 0L) break
                if (controller.seek(nextTarget)) {
                    val liveState = _uiState.value.playbackState
                    if (liveState == PreviewPlaybackState.COMPLETED) {
                        _uiState.update { it.copy(playbackState = PreviewPlaybackState.PLAYING, completionMessage = null) }
                        controller.ensureAudioRunning(info, resumeAudio = true)
                        startPolling()
                    } else if (liveState == PreviewPlaybackState.PLAYING) {
                        controller.ensureAudioRunning(info, resumeAudio = false)
                        if (pollJob?.isActive != true) {
                            startPolling()
                        }
                    }
                }
            }
        }
    }

    fun skipRelative(deltaMs: Long) {
        val info = _uiState.value.mediaInfo ?: return
        if (!info.isSeekable) return
        seekTo(_uiState.value.positionMs + deltaMs)
    }

    fun setVolume(volume: Float) {
        val clamped = volume.coerceIn(0f, 1f)
        controller.setVolume(clamped, _uiState.value.muted)
        _uiState.update { it.copy(volume = clamped) }
    }

    fun toggleMute() {
        val next = !_uiState.value.muted
        controller.setVolume(_uiState.value.volume, next)
        _uiState.update { it.copy(muted = next) }
    }

    fun playPlaylistItem(item: PreviewPlaylistItem) {
        _uiState.update { it.copy(currentItemId = item.id, showPlaylistSheet = false) }
        openUri(item.uri, addToPlaylist = false)
    }

    fun removePlaylistItem(id: String) {
        _uiState.update { state ->
            state.copy(playlist = state.playlist.filterNot { it.id == id })
        }
    }

    fun movePlaylistItem(id: String, delta: Int) {
        _uiState.update { state ->
            val list = state.playlist.toMutableList()
            val idx = list.indexOfFirst { it.id == id }
            if (idx < 0) return@update state
            val target = (idx + delta).coerceIn(0, list.lastIndex)
            if (target == idx) return@update state
            val moved = list.removeAt(idx)
            list.add(target, moved)
            state.copy(playlist = list)
        }
    }

    fun playNext(fromCompletion: Boolean = false) {
        val state = _uiState.value
        val list = state.playlist
        if (list.isEmpty()) return
        if (fromCompletion && state.repeatMode == PreviewRepeatMode.ONE) {
            state.mediaInfo?.let { startPlaybackInternal(it) }
            return
        }
        val curIdx = list.indexOfFirst { it.id == state.currentItemId }
        val nextItem = when {
            state.shuffleEnabled && list.size > 1 -> {
                val candidates = list.filter { it.id != state.currentItemId }
                candidates[Random.nextInt(candidates.size)]
            }
            curIdx in 0 until list.lastIndex -> list[curIdx + 1]
            state.repeatMode == PreviewRepeatMode.ALL -> list.first()
            else -> null
        }
        if (nextItem != null) {
            _uiState.update { it.copy(currentItemId = nextItem.id) }
            openUri(nextItem.uri, addToPlaylist = false)
        } else if (fromCompletion) {
            _uiState.update {
                it.copy(
                    playbackState = PreviewPlaybackState.COMPLETED,
                    completionMessage = "Finished playing ${it.mediaInfo?.fileName ?: "media"}"
                )
            }
        }
    }

    fun playPrevious() {
        val state = _uiState.value
        val list = state.playlist
        if (list.isEmpty()) return
        if (state.positionMs > 3000L && state.mediaInfo?.isSeekable == true) {
            seekTo(0L)
            return
        }
        val curIdx = list.indexOfFirst { it.id == state.currentItemId }
        val prevItem = when {
            curIdx > 0 -> list[curIdx - 1]
            state.repeatMode == PreviewRepeatMode.ALL -> list.last()
            else -> list.first()
        }
        _uiState.update { it.copy(currentItemId = prevItem.id) }
        openUri(prevItem.uri, addToPlaylist = false)
    }

    fun cycleRepeatMode() {
        _uiState.update { it.copy(repeatMode = it.repeatMode.next()) }
    }

    fun toggleShuffle() {
        _uiState.update { it.copy(shuffleEnabled = !it.shuffleEnabled) }
    }

    fun setFullScreen(enabled: Boolean) {
        _uiState.update { it.copy(isFullScreen = enabled, showControlsOverlay = true) }
    }

    fun toggleControlsOverlay() {
        _uiState.update { it.copy(showControlsOverlay = !it.showControlsOverlay) }
    }

    fun setShowPlaylistSheet(show: Boolean) {
        _uiState.update { it.copy(showPlaylistSheet = show) }
    }

    fun setShowSettingsDialog(show: Boolean) {
        _uiState.update { it.copy(showSettingsDialog = show) }
    }

    fun setShowManualConfigDialog(show: Boolean) {
        _uiState.update { it.copy(showManualConfigDialog = show) }
    }

    fun setShowDiagnosticsPanel(show: Boolean) {
        _uiState.update { it.copy(showDiagnosticsPanel = show) }
    }

    fun applyManualConfigAndReopen(config: PreviewManualConfig) {
        _uiState.update { it.copy(manualConfig = config, showManualConfigDialog = false) }
        val uri = _uiState.value.currentUri ?: return
        openUri(uri, addToPlaylist = false, manualOverride = config)
    }

    fun updateSettings(settings: PreviewSettings) {
        saveSettings(settings)
        controller.setOptions(settings.scaleMode, settings.audioOnly, settings.performanceMode)
        _uiState.update {
            it.copy(
                settings = settings,
                showDiagnosticsPanel = if (!settings.showDiagnostics) false else it.showDiagnosticsPanel
            )
        }
    }

    fun clearCompletionMessage() {
        _uiState.update { it.copy(completionMessage = null) }
    }

    fun onHostPause() {
        wasPlayingBeforeBackground = (_uiState.value.playbackState == PreviewPlaybackState.PLAYING)
        if (wasPlayingBeforeBackground) {
            pause()
        }
    }

    fun onHostResume() {
        if (wasPlayingBeforeBackground) {
            wasPlayingBeforeBackground = false
            resume()
        }
    }

    private fun startPolling() {
        pollJob?.cancel()
        pollJob = viewModelScope.launch(Dispatchers.IO) {
            while (true) {
                val stats = controller.pollStats()
                val cur = _uiState.value
                val nextUiState = when (stats.state) {
                    PreviewPlaybackState.PLAYING,
                    PreviewPlaybackState.SURFACE_LOST,
                    PreviewPlaybackState.WAITING_FOR_SURFACE,
                    PreviewPlaybackState.BUFFERING,
                    PreviewPlaybackState.RESUMING -> stats.state
                    PreviewPlaybackState.ERROR -> PreviewPlaybackState.ERROR
                    else -> cur.playbackState
                }
                _uiState.update {
                    it.copy(
                        stats = stats,
                        playbackState = nextUiState,
                        errorMessage = if (stats.state == PreviewPlaybackState.ERROR && stats.lastError.isNotBlank()) {
                            stats.lastError
                        } else {
                            it.errorMessage
                        },
                        positionMs = if (stats.positionMs > 0L || nextUiState == PreviewPlaybackState.PLAYING) {
                            stats.positionMs
                        } else {
                            it.positionMs
                        }
                    )
                }
                if (stats.state == PreviewPlaybackState.COMPLETED) {
                    if (cur.settings.autoAdvancePlaylist && cur.playlist.isNotEmpty()) {
                        playNext(fromCompletion = true)
                    } else {
                        _uiState.update {
                            it.copy(
                                playbackState = PreviewPlaybackState.COMPLETED,
                                completionMessage = "Playback completed: ${it.mediaInfo?.fileName ?: "media"}"
                            )
                        }
                    }
                    break
                }
                if (stats.state == PreviewPlaybackState.ERROR) {
                    appendLog("Playback error (${stats.failureStage}): ${stats.lastError}")
                    break
                }
                val keepPolling = nextUiState == PreviewPlaybackState.PLAYING ||
                    nextUiState == PreviewPlaybackState.SURFACE_LOST ||
                    nextUiState == PreviewPlaybackState.WAITING_FOR_SURFACE ||
                    nextUiState == PreviewPlaybackState.BUFFERING ||
                    nextUiState == PreviewPlaybackState.RESUMING
                if (!keepPolling) break
                delay(200L)
            }
        }
    }

    private fun updatePlaylistItemMeta(id: String, info: PreviewMediaInfo) {
        _uiState.update { state ->
            state.copy(
                playlist = state.playlist.map { item ->
                    if (item.id == id) {
                        item.copy(
                            detectedFormatName = info.formatName,
                            hasVideo = info.hasVideo,
                            hasAudio = info.hasAudio
                        )
                    } else item
                }
            )
        }
    }

    private fun readHeaderBytes(uri: Uri, maxBytes: Int): ByteArray {
        val ctx = getApplication<Application>()
        return try {
            ctx.contentResolver.openInputStream(uri)?.use { ins ->
                val out = ByteArray(maxBytes)
                var total = 0
                while (total < maxBytes) {
                    val r = ins.read(out, total, maxBytes - total)
                    if (r <= 0) break
                    total += r
                }
                if (total == maxBytes) out else out.copyOf(total)
            } ?: ByteArray(0)
        } catch (_: Throwable) {
            ByteArray(0)
        }
    }

    private fun appendLog(line: String) {
        if (!_uiState.value.settings.enableLogging) return
        _uiState.update { state ->
            state.copy(diagnosticLog = (state.diagnosticLog + line).takeLast(50))
        }
    }

    private fun loadSettings(): PreviewSettings {
        return PreviewSettings(
            scaleMode = PreviewScaleMode.fromNative(prefs.getInt(KEY_SCALE, 0)),
            audioOnly = prefs.getBoolean(KEY_AUDIO_ONLY, false),
            performanceMode = prefs.getBoolean(KEY_PERF_MODE, false),
            showDiagnostics = prefs.getBoolean(KEY_SHOW_DIAG, false),
            enableLogging = prefs.getBoolean(KEY_ENABLE_LOG, false),
            autoPlayOnOpen = prefs.getBoolean(KEY_AUTO_PLAY, true),
            autoAdvancePlaylist = prefs.getBoolean(KEY_AUTO_ADVANCE, true),
            autoFullscreenLandscape = prefs.getBoolean(KEY_AUTO_FS_LAND, false),
            themeMode = PreviewThemeMode.fromId(prefs.getInt(KEY_THEME_MODE, 0))
        )
    }

    private fun saveSettings(s: PreviewSettings) {
        prefs.edit()
            .putInt(KEY_SCALE, s.scaleMode.nativeValue)
            .putBoolean(KEY_AUDIO_ONLY, s.audioOnly)
            .putBoolean(KEY_PERF_MODE, s.performanceMode)
            .putBoolean(KEY_SHOW_DIAG, s.showDiagnostics)
            .putBoolean(KEY_ENABLE_LOG, s.enableLogging)
            .putBoolean(KEY_AUTO_PLAY, s.autoPlayOnOpen)
            .putBoolean(KEY_AUTO_ADVANCE, s.autoAdvancePlaylist)
            .putBoolean(KEY_AUTO_FS_LAND, s.autoFullscreenLandscape)
            .putInt(KEY_THEME_MODE, s.themeMode.id)
            .apply()
    }

    override fun onCleared() {
        openJob?.cancel()
        seekJob?.cancel()
        pollJob?.cancel()
        controller.release()
        super.onCleared()
    }

    companion object {
        private const val PREFS_NAME = "psx_preview_settings"
        private const val HEADER_PROBE_BYTES = 2352 * 32
        private const val KEY_SCALE = "scale_mode"
        private const val KEY_AUDIO_ONLY = "audio_only"
        private const val KEY_PERF_MODE = "perf_mode"
        private const val KEY_SHOW_DIAG = "show_diag"
        private const val KEY_ENABLE_LOG = "enable_log"
        private const val KEY_AUTO_PLAY = "auto_play"
        private const val KEY_AUTO_ADVANCE = "auto_advance"
        private const val KEY_AUTO_FS_LAND = "auto_fs_land"
        private const val KEY_THEME_MODE = "theme_mode"
    }
}
