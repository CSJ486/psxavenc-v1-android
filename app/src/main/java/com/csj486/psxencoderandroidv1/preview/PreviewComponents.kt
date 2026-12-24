package com.csj486.psxencoderandroidv1.preview

import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.VolumeOff
import androidx.compose.material.icons.automirrored.filled.VolumeUp
import androidx.compose.material.icons.filled.AudioFile
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.ErrorOutline
import androidx.compose.material.icons.filled.FastForward
import androidx.compose.material.icons.filled.FastRewind
import androidx.compose.material.icons.filled.Fullscreen
import androidx.compose.material.icons.filled.FullscreenExit
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.SkipNext
import androidx.compose.material.icons.filled.SkipPrevious
import androidx.compose.material.icons.filled.Stop
import androidx.compose.material.icons.filled.VideoFile
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ElevatedCard
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import com.csj486.psxencoderandroidv1.R
import com.csj486.psxencoderandroidv1.data.PsxFormat
import java.util.Locale

@Composable
fun PreviewVideoViewport(
    state: PreviewUiState,
    onSurfaceChanged: (Surface?) -> Unit,
    onOpenFile: () -> Unit,
    onToggleOverlay: () -> Unit,
    onRetrySurface: () -> Unit = {},
    onOpenSampleVideo: () -> Unit = {},
    modifier: Modifier = Modifier,
    fillContainer: Boolean = false,
    onSurfaceChangedWithOwner: ((Surface?, Any) -> Unit)? = null
) {
    val info = state.mediaInfo
    val showVideoSurface = info?.hasVideo == true && !state.settings.audioOnly && state.nativeLoaded
    val viewportAspect = if (state.isFullScreen || fillContainer) {
        null
    } else if (info != null && info.width > 0 && info.height > 0) {
        (info.width.toFloat() / info.height.toFloat()).coerceIn(1.0f, 2.2f)
    } else {
        4f / 3f
    }

    val emitSurface: (Surface?, Any) -> Unit = { surface, owner ->
        if (onSurfaceChangedWithOwner != null) {
            onSurfaceChangedWithOwner(surface, owner)
        } else {
            onSurfaceChanged(surface)
        }
    }

    Box(
        modifier = modifier
            .then(
                if (viewportAspect != null) {
                    Modifier.fillMaxWidth().aspectRatio(viewportAspect)
                } else {
                    Modifier.fillMaxSize()
                }
            )
            .clip(if (state.isFullScreen) RoundedCornerShape(0.dp) else RoundedCornerShape(12.dp))
            .background(Color.Black)
            .clickable { onToggleOverlay() }
            .testTag("preview_viewport"),
        contentAlignment = Alignment.Center
    ) {
        if (showVideoSurface) {
            AndroidView(
                modifier = Modifier.fillMaxSize().testTag("preview_surface_view"),
                factory = { ctx ->
                    SurfaceView(ctx).apply {
                        val ownerView = this
                        val cb = object : SurfaceHolder.Callback {
                            override fun surfaceCreated(holder: SurfaceHolder) {
                                val s = holder.surface
                                emitSurface(if (s != null && s.isValid) s else null, ownerView)
                            }

                            override fun surfaceChanged(
                                holder: SurfaceHolder,
                                format: Int,
                                width: Int,
                                height: Int
                            ) {
                                val s = holder.surface
                                emitSurface(if (s != null && s.isValid && width > 0 && height > 0) s else null, ownerView)
                            }

                            override fun surfaceDestroyed(holder: SurfaceHolder) {
                                emitSurface(null, ownerView)
                            }
                        }
                        tag = cb
                        holder.addCallback(cb)
                    }
                },
                onRelease = { view ->
                    val cb = view.tag as? SurfaceHolder.Callback
                    if (cb != null) {
                        view.holder.removeCallback(cb)
                        view.tag = null
                    }
                    emitSurface(null, view)
                }
            )
        }

        when {
            state.playbackState.isLoading -> {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    CircularProgressIndicator(color = MaterialTheme.colorScheme.primary)
                    Spacer(Modifier.height(10.dp))
                    Text(
                        text = state.statusBanner ?: stringResource(R.string.preview_loading),
                        style = MaterialTheme.typography.bodySmall,
                        color = Color.White
                    )
                }
            }
            state.playbackState == PreviewPlaybackState.ERROR -> {
                Column(
                    modifier = Modifier.padding(16.dp),
                    horizontalAlignment = Alignment.CenterHorizontally
                ) {
                    Icon(
                        imageVector = Icons.Filled.ErrorOutline,
                        contentDescription = stringResource(R.string.preview_error_desc),
                        tint = Color(0xFFFF8A80),
                        modifier = Modifier.size(36.dp)
                    )
                    Spacer(Modifier.height(8.dp))
                    Text(
                        text = state.errorMessage ?: stringResource(R.string.preview_generic_error),
                        style = MaterialTheme.typography.bodyMedium,
                        color = Color.White,
                        textAlign = TextAlign.Center
                    )
                    Spacer(Modifier.height(10.dp))
                    OutlinedButton(
                        onClick = onOpenFile,
                        modifier = Modifier.testTag("preview_error_open_button")
                    ) {
                        Text(stringResource(R.string.preview_open_file))
                    }
                }
            }
            info == null -> {
                Column(
                    modifier = Modifier.padding(20.dp),
                    horizontalAlignment = Alignment.CenterHorizontally
                ) {
                    Icon(
                        imageVector = Icons.Filled.VideoFile,
                        contentDescription = stringResource(R.string.preview_empty_desc),
                        tint = Color(0xFFB0BEC5),
                        modifier = Modifier.size(44.dp)
                    )
                    Spacer(Modifier.height(10.dp))
                    Text(
                        text = stringResource(R.string.preview_empty_title),
                        style = MaterialTheme.typography.titleMedium,
                        color = Color.White,
                        textAlign = TextAlign.Center
                    )
                    Spacer(Modifier.height(4.dp))
                    Text(
                        text = stringResource(R.string.preview_empty_subtitle),
                        style = MaterialTheme.typography.bodySmall,
                        color = Color(0xFFB0BEC5),
                        textAlign = TextAlign.Center
                    )
                    Spacer(Modifier.height(14.dp))
                    Row(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Button(
                            onClick = onOpenFile,
                            modifier = Modifier.testTag("preview_empty_open_button")
                        ) {
                            Text(stringResource(R.string.preview_open_file))
                        }
                        OutlinedButton(
                            onClick = onOpenSampleVideo,
                            modifier = Modifier.testTag("preview_empty_sample_button")
                        ) {
                            Text(stringResource(R.string.preview_open_sample_video))
                        }
                    }
                }
            }
            !showVideoSurface -> {
                Column(
                    modifier = Modifier.padding(16.dp),
                    horizontalAlignment = Alignment.CenterHorizontally
                ) {
                    Icon(
                        imageVector = if (info.hasAudio) Icons.Filled.AudioFile else Icons.Filled.VideoFile,
                        contentDescription = stringResource(R.string.preview_audio_only_desc),
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(44.dp)
                    )
                    Spacer(Modifier.height(8.dp))
                    Text(
                        text = info.fileName,
                        style = MaterialTheme.typography.titleSmall,
                        color = Color.White,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    Spacer(Modifier.height(4.dp))
                    val detail = buildString {
                        append(info.formatName.ifBlank { "PSX Media" })
                        if (info.hasAudio && info.sampleRate > 0) {
                            append(" • ${info.sampleRate} Hz • ${info.channelDisplay}")
                        }
                        if (state.settings.audioOnly && info.hasVideo) {
                            append(" • Audio-Only Mode")
                        }
                        if (!state.nativeLoaded) {
                            append(" • Native decoder unavailable")
                        }
                    }
                    Text(
                        text = detail,
                        style = MaterialTheme.typography.bodySmall,
                        color = Color(0xFFB0BEC5),
                        textAlign = TextAlign.Center
                    )
                    if (state.statusBanner != null) {
                        Spacer(Modifier.height(6.dp))
                        Text(
                            text = state.statusBanner,
                            style = MaterialTheme.typography.labelSmall,
                            color = Color(0xFFFFD54F),
                            textAlign = TextAlign.Center
                        )
                    }
                }
            }
        }

        val showSurfaceBanner = showVideoSurface && (
            state.stats.surfaceLost ||
                state.playbackState == PreviewPlaybackState.SURFACE_LOST ||
                state.playbackState == PreviewPlaybackState.WAITING_FOR_SURFACE ||
                state.stats.eglStatus == "ERROR" ||
                state.stats.eglStatus == "CONTEXT_LOST"
            )
        if (showSurfaceBanner) {
            val bannerText = when {
                state.stats.eglStatus == "ERROR" || state.stats.eglStatus == "CONTEXT_LOST" ->
                    stringResource(R.string.preview_surface_egl_error)
                state.playbackState == PreviewPlaybackState.WAITING_FOR_SURFACE ->
                    stringResource(R.string.preview_surface_waiting)
                else -> stringResource(R.string.preview_surface_lost)
            }
            Surface(
                color = Color(0xDD000000),
                shape = RoundedCornerShape(8.dp),
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .padding(8.dp)
                    .testTag("preview_surface_banner")
            ) {
                Row(
                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    Text(
                        text = bannerText,
                        style = MaterialTheme.typography.labelSmall,
                        color = Color(0xFFFFD54F),
                        modifier = Modifier.weight(1f, fill = false)
                    )
                    TextButton(
                        onClick = onRetrySurface,
                        modifier = Modifier.testTag("preview_retry_surface_button")
                    ) {
                        Text(
                            text = stringResource(R.string.preview_surface_reattach),
                            style = MaterialTheme.typography.labelSmall,
                            color = Color(0xFF80CBC4)
                        )
                    }
                }
            }
        }
    }
}

@Composable
fun PreviewTransportControls(
    state: PreviewUiState,
    onTogglePlayPause: () -> Unit,
    onStop: () -> Unit,
    onSeekTo: (Long) -> Unit,
    onSkipRelative: (Long) -> Unit,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    onVolumeChange: (Float) -> Unit,
    onToggleMute: () -> Unit,
    onToggleFullScreen: () -> Unit,
    modifier: Modifier = Modifier
) {
    val info = state.mediaInfo
    val hasMedia = info != null
    val duration = info?.durationMs ?: 0L
    val isSeekable = info?.isSeekable == true && duration > 0L
    var isDragging by remember { mutableStateOf(false) }
    var dragFraction by remember { mutableFloatStateOf(0f) }

    val sliderValue = if (isDragging) {
        dragFraction
    } else if (duration > 0L) {
        (state.positionMs.toFloat() / duration.toFloat()).coerceIn(0f, 1f)
    } else {
        0f
    }

    val displayPosMs = if (isDragging && duration > 0L) {
        (dragFraction * duration).toLong()
    } else {
        state.positionMs
    }

    ElevatedCard(modifier = modifier.fillMaxWidth()) {
        Column(modifier = Modifier.padding(horizontal = 12.dp, vertical = 10.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    text = formatPreviewTimeMs(displayPosMs),
                    style = MaterialTheme.typography.labelMedium,
                    modifier = Modifier.testTag("preview_position_text")
                )
                Text(
                    text = if (isSeekable) {
                        formatPreviewTimeMs(duration)
                    } else if (hasMedia) {
                        stringResource(R.string.preview_not_seekable)
                    } else {
                        "00:00"
                    },
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.testTag("preview_duration_text")
                )
            }

            Slider(
                value = sliderValue,
                onValueChange = { f ->
                    isDragging = true
                    dragFraction = f
                },
                onValueChangeFinished = {
                    isDragging = false
                    if (isSeekable) {
                        onSeekTo((dragFraction * duration).toLong())
                    }
                },
                enabled = isSeekable,
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("preview_seek_slider")
            )

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceEvenly,
                verticalAlignment = Alignment.CenterVertically
            ) {
                IconButton(
                    onClick = onPrevious,
                    enabled = state.playlist.isNotEmpty(),
                    modifier = Modifier.testTag("preview_prev_button")
                ) {
                    Icon(Icons.Filled.SkipPrevious, contentDescription = stringResource(R.string.preview_prev_desc))
                }
                IconButton(
                    onClick = { onSkipRelative(-5000L) },
                    enabled = isSeekable,
                    modifier = Modifier.testTag("preview_rew_button")
                ) {
                    Icon(Icons.Filled.FastRewind, contentDescription = stringResource(R.string.preview_rew_desc))
                }
                IconButton(
                    onClick = onTogglePlayPause,
                    enabled = hasMedia && !state.playbackState.isLoading,
                    modifier = Modifier.testTag("preview_play_pause_button")
                ) {
                    val isPlaying = state.playbackState == PreviewPlaybackState.PLAYING ||
                        state.playbackState == PreviewPlaybackState.RESUMING ||
                        state.playbackState == PreviewPlaybackState.BUFFERING
                    Icon(
                        imageVector = if (isPlaying) Icons.Filled.Pause else Icons.Filled.PlayArrow,
                        contentDescription = stringResource(
                            if (isPlaying) R.string.preview_pause_desc else R.string.preview_play_desc
                        ),
                        modifier = Modifier.size(32.dp)
                    )
                }
                IconButton(
                    onClick = onStop,
                    enabled = hasMedia,
                    modifier = Modifier.testTag("preview_stop_button")
                ) {
                    Icon(Icons.Filled.Stop, contentDescription = stringResource(R.string.preview_stop_desc))
                }
                IconButton(
                    onClick = { onSkipRelative(5000L) },
                    enabled = isSeekable,
                    modifier = Modifier.testTag("preview_ff_button")
                ) {
                    Icon(Icons.Filled.FastForward, contentDescription = stringResource(R.string.preview_ff_desc))
                }
                IconButton(
                    onClick = onNext,
                    enabled = state.playlist.isNotEmpty(),
                    modifier = Modifier.testTag("preview_next_button")
                ) {
                    Icon(Icons.Filled.SkipNext, contentDescription = stringResource(R.string.preview_next_desc))
                }
            }

            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically
            ) {
                IconButton(
                    onClick = onToggleMute,
                    modifier = Modifier.testTag("preview_mute_button")
                ) {
                    Icon(
                        imageVector = if (state.muted || state.volume <= 0.001f) {
                            Icons.AutoMirrored.Filled.VolumeOff
                        } else {
                            Icons.AutoMirrored.Filled.VolumeUp
                        },
                        contentDescription = stringResource(
                            if (state.muted) R.string.preview_unmute_desc else R.string.preview_mute_desc
                        )
                    )
                }
                Slider(
                    value = if (state.muted) 0f else state.volume,
                    onValueChange = onVolumeChange,
                    modifier = Modifier
                        .weight(1f)
                        .testTag("preview_volume_slider")
                )
                IconButton(
                    onClick = onToggleFullScreen,
                    modifier = Modifier.testTag("preview_fullscreen_button")
                ) {
                    Icon(
                        imageVector = if (state.isFullScreen) Icons.Filled.FullscreenExit else Icons.Filled.Fullscreen,
                        contentDescription = stringResource(
                            if (state.isFullScreen) R.string.preview_exit_fullscreen_desc
                            else R.string.preview_fullscreen_desc
                        )
                    )
                }
            }
        }
    }
}

@Composable
fun PreviewMetadataCard(info: PreviewMediaInfo, modifier: Modifier = Modifier) {
    ElevatedCard(modifier = modifier.fillMaxWidth().testTag("preview_metadata_card")) {
        Column(modifier = Modifier.padding(14.dp)) {
            Text(
                text = info.fileName,
                style = MaterialTheme.typography.titleSmall,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
            Spacer(Modifier.height(2.dp))
            Text(
                text = "${info.formatName.ifBlank { "Unknown" }} • ${formatPreviewBytes(info.fileSize)}" +
                    if (info.containerLabel.isNotBlank()) " • ${info.containerLabel}" else "",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Spacer(Modifier.height(10.dp))
            HorizontalDivider()
            Spacer(Modifier.height(8.dp))

            if (info.hasVideo) {
                Text("Video Stream", style = MaterialTheme.typography.labelLarge, fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(4.dp))
                MetaRow("Codec", info.videoCodec.ifBlank { "N/A" })
                MetaRow("Resolution", info.resolutionDisplay)
                MetaRow("Frame Rate", info.fpsDisplay)
                MetaRow("BS Version", if (info.bsVersion > 0) "v${info.bsVersion}" else "N/A")
                MetaRow("Sector Size", if (info.sectorSize > 0) "${info.sectorSize} B" else "N/A")
                MetaRow("Duration", if (info.durationMs > 0) formatPreviewTimeMs(info.durationMs) else "Unknown")
            }

            if (info.hasVideo && info.hasAudio) {
                Spacer(Modifier.height(8.dp))
                HorizontalDivider()
                Spacer(Modifier.height(8.dp))
            }

            if (info.hasAudio) {
                Text("Audio Stream", style = MaterialTheme.typography.labelLarge, fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(4.dp))
                MetaRow("Codec", info.audioCodec.ifBlank { "N/A" })
                MetaRow("Sample Rate", if (info.sampleRate > 0) "${info.sampleRate} Hz" else "N/A")
                MetaRow("Channels", info.channelDisplay)
                MetaRow("Bit Depth", if (info.bitsPerSample > 0) "${info.bitsPerSample}-bit" else "N/A")
                if (info.interleave > 0) MetaRow("Interleave", "${info.interleave} B")
                if (info.loopPointMs >= 0) MetaRow("Loop Point", formatPreviewTimeMs(info.loopPointMs.toLong()))
            }
        }
    }
}

@Composable
fun PreviewDiagnosticsCard(
    state: PreviewUiState,
    onClose: () -> Unit,
    modifier: Modifier = Modifier
) {
    val s = state.stats
    ElevatedCard(modifier = modifier.fillMaxWidth().testTag("preview_diagnostics_card")) {
        Column(modifier = Modifier.padding(14.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("Diagnostics (Live Native Stats)", style = MaterialTheme.typography.titleSmall)
                IconButton(onClick = onClose, modifier = Modifier.testTag("preview_diag_close_button")) {
                    Icon(Icons.Filled.Close, contentDescription = "Close diagnostics")
                }
            }
            MetaRow("Engine State", s.state.name)
            MetaRow("Playback Clock", formatPreviewTimeMs(s.playbackClockMs))
            MetaRow("Source FPS", if (s.sourceFps > 0.0) String.format(Locale.US, "%.2f fps", s.sourceFps) else "N/A")
            MetaRow("Decoded FPS", String.format(Locale.US, "%.2f fps", s.decodedFps))
            MetaRow("Presented FPS", String.format(Locale.US, "%.2f fps", s.presentedFps))
            MetaRow("Frames Decoded / Rendered", "${s.framesDecoded} / ${s.framesRendered}")
            MetaRow("Frames Dropped", "${s.framesDropped}")
            MetaRow("Decode / Render Time", String.format(Locale.US, "%.2f / %.2f ms", s.decodeTimeMs, s.renderTimeMs))
            MetaRow("Avg / Max Frame Time", String.format(Locale.US, "%.2f / %.2f ms", s.avgFrameTimeMs, s.maxFrameTimeMs))
            MetaRow("Decoder Errors", "${s.decoderErrors}")
            MetaRow("Audio Underruns", "${s.audioUnderruns}")
            MetaRow("Video Queues (Pkt / Frame)", "${s.videoPacketQueue} / ${s.videoFrameQueue}")
            MetaRow("Audio Ring Buffer", "${formatPreviewBytes(s.audioBufferBytes.toLong())} / ${formatPreviewBytes(s.audioBufferCap.toLong())}")
            MetaRow("Surface Status", s.surfaceStatus)
            MetaRow("EGL Status", s.eglStatus)
            MetaRow("Decoder Status", s.decoderStatus)
            MetaRow("GL Renderer", s.glRenderer)
            if (s.failureStage.isNotBlank()) {
                MetaRow("First Failure Stage", s.failureStage)
            }
            if (s.lastError.isNotBlank()) {
                MetaRow("Last Error", s.lastError)
            }
            MetaRow("Open Init Time", String.format(Locale.US, "%.1f ms", s.initTimeMs))
            MetaRow("Process RSS", formatPreviewBytes(s.rssBytes))
            if (state.settings.enableLogging && state.diagnosticLog.isNotEmpty()) {
                Spacer(Modifier.height(8.dp))
                HorizontalDivider()
                Spacer(Modifier.height(6.dp))
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(max = 140.dp)
                        .verticalScroll(rememberScrollState())
                ) {
                    state.diagnosticLog.forEach { line ->
                        Text(
                            text = line,
                            style = MaterialTheme.typography.labelSmall.copy(fontFamily = FontFamily.Monospace),
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun MetaRow(label: String, value: String) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 2.dp),
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        Text(
            text = value,
            style = MaterialTheme.typography.labelMedium,
            fontWeight = FontWeight.Medium
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PreviewManualConfigDialog(
    initial: PreviewManualConfig,
    onDismiss: () -> Unit,
    onApply: (PreviewManualConfig) -> Unit
) {
    var formatHint by remember { mutableStateOf(initial.formatHintId) }
    var rateText by remember { mutableStateOf(initial.sampleRate.toString()) }
    var channels by remember { mutableStateOf(initial.channels.coerceIn(1, 2)) }
    var interleaveText by remember { mutableStateOf(initial.interleave.toString()) }
    var widthText by remember { mutableStateOf(initial.width.toString()) }
    var heightText by remember { mutableStateOf(initial.height.toString()) }
    var alignText by remember { mutableStateOf(initial.sbsAlign.toString()) }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Manual Headerless Config") },
        text = {
            Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
                Text(
                    "Use only for headerless formats (SPU, SPUI) or custom-aligned SBS streams.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Spacer(Modifier.height(8.dp))
                FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    listOf(
                        -1 to "Auto",
                        PsxFormat.SPU.id to "SPU",
                        PsxFormat.SPUI.id to "SPUI",
                        PsxFormat.SBS.id to "SBS"
                    ).forEach { (id, label) ->
                        FilterChip(
                            selected = formatHint == id,
                            onClick = { formatHint = id },
                            label = { Text(label) },
                            modifier = Modifier.testTag("manual_fmt_${label.lowercase()}")
                        )
                    }
                }
                Spacer(Modifier.height(8.dp))
                if (formatHint == PsxFormat.SPU.id || formatHint == PsxFormat.SPUI.id) {
                    OutlinedTextField(
                        value = rateText,
                        onValueChange = { rateText = it.filter(Char::isDigit) },
                        label = { Text("Sample Rate (Hz)") },
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                        singleLine = true,
                        modifier = Modifier.fillMaxWidth()
                    )
                    if (formatHint == PsxFormat.SPUI.id) {
                        Spacer(Modifier.height(6.dp))
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            FilterChip(selected = channels == 1, onClick = { channels = 1 }, label = { Text("Mono") })
                            FilterChip(selected = channels == 2, onClick = { channels = 2 }, label = { Text("Stereo") })
                        }
                        Spacer(Modifier.height(6.dp))
                        OutlinedTextField(
                            value = interleaveText,
                            onValueChange = { interleaveText = it.filter(Char::isDigit) },
                            label = { Text("Interleave (bytes/ch)") },
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            singleLine = true,
                            modifier = Modifier.fillMaxWidth()
                        )
                    }
                } else if (formatHint == PsxFormat.SBS.id) {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedTextField(
                            value = widthText,
                            onValueChange = { widthText = it.filter(Char::isDigit) },
                            label = { Text("Width") },
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            singleLine = true,
                            modifier = Modifier.weight(1f)
                        )
                        OutlinedTextField(
                            value = heightText,
                            onValueChange = { heightText = it.filter(Char::isDigit) },
                            label = { Text("Height") },
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            singleLine = true,
                            modifier = Modifier.weight(1f)
                        )
                    }
                    Spacer(Modifier.height(6.dp))
                    OutlinedTextField(
                        value = alignText,
                        onValueChange = { alignText = it.filter(Char::isDigit) },
                        label = { Text("Frame Alignment (bytes)") },
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                        singleLine = true,
                        modifier = Modifier.fillMaxWidth()
                    )
                }
            }
        },
        confirmButton = {
            Button(
                onClick = {
                    onApply(
                        PreviewManualConfig(
                            formatHintId = formatHint,
                            sampleRate = rateText.toIntOrNull()?.coerceIn(4000, 96000) ?: 44100,
                            channels = channels,
                            interleave = interleaveText.toIntOrNull()?.coerceAtLeast(16) ?: 2048,
                            width = widthText.toIntOrNull()?.coerceAtLeast(16) ?: 320,
                            height = heightText.toIntOrNull()?.coerceAtLeast(16) ?: 240,
                            sbsAlign = alignText.toIntOrNull()?.coerceAtLeast(1024) ?: 65536
                        )
                    )
                },
                modifier = Modifier.testTag("manual_config_apply_button")
            ) {
                Text("Apply & Open")
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text("Cancel") }
        }
    )
}
