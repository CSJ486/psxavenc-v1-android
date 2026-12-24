package com.csj486.psxencoderandroidv1.preview

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.background
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.FolderOpen
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.automirrored.filled.QueueMusic
import androidx.compose.material.icons.outlined.BugReport
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.Tune
import androidx.compose.material.icons.outlined.VideoFile
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.csj486.psxencoderandroidv1.MainActivity
import com.csj486.psxencoderandroidv1.R
import com.csj486.psxencoderandroidv1.about.PsxAboutTheme

private tailrec fun Context.findActivity(): Activity? = when (this) {
    is Activity -> this
    is ContextWrapper -> baseContext.findActivity()
    else -> null
}

@Composable
fun PreviewScreen(
    viewModel: PreviewViewModel,
    onPickSingleFile: () -> Unit,
    onPickMultipleFiles: () -> Unit
) {
    val state by viewModel.uiState.collectAsStateWithLifecycle()
    val useDark = when (state.settings.themeMode) {
        PreviewThemeMode.SYSTEM -> isSystemInDarkTheme()
        PreviewThemeMode.DARK -> true
        PreviewThemeMode.LIGHT -> false
    }

    PsxAboutTheme(darkTheme = useDark, dynamicColor = false) {
        PreviewScreenContent(
            state = state,
            onSurfaceChanged = viewModel::attachSurface,
            onPickSingleFile = onPickSingleFile,
            onPickMultipleFiles = onPickMultipleFiles,
            onTogglePlayPause = viewModel::togglePlayPause,
            onStop = viewModel::stop,
            onSeekTo = viewModel::seekTo,
            onSkipRelative = viewModel::skipRelative,
            onPrevious = viewModel::playPrevious,
            onNext = { viewModel.playNext(fromCompletion = false) },
            onVolumeChange = viewModel::setVolume,
            onToggleMute = viewModel::toggleMute,
            onSetFullScreen = viewModel::setFullScreen,
            onToggleOverlay = viewModel::toggleControlsOverlay,
            onShowPlaylist = viewModel::setShowPlaylistSheet,
            onPlayPlaylistItem = viewModel::playPlaylistItem,
            onMovePlaylistItem = viewModel::movePlaylistItem,
            onRemovePlaylistItem = viewModel::removePlaylistItem,
            onCycleRepeat = viewModel::cycleRepeatMode,
            onToggleShuffle = viewModel::toggleShuffle,
            onShowSettings = viewModel::setShowSettingsDialog,
            onSaveSettings = { s ->
                viewModel.updateSettings(s)
                viewModel.setShowSettingsDialog(false)
            },
            onShowManualConfig = viewModel::setShowManualConfigDialog,
            onApplyManualConfig = viewModel::applyManualConfigAndReopen,
            onShowDiagnostics = viewModel::setShowDiagnosticsPanel,
            onCompletionShown = viewModel::clearCompletionMessage,
            onRetrySurface = viewModel::retrySurface,
            onOpenSampleVideo = viewModel::openSampleVideo,
            onSurfaceChangedWithOwner = viewModel::attachSurface
        )
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun PreviewScreenContent(
    state: PreviewUiState,
    onSurfaceChanged: (android.view.Surface?) -> Unit,
    onPickSingleFile: () -> Unit,
    onPickMultipleFiles: () -> Unit,
    onTogglePlayPause: () -> Unit,
    onStop: () -> Unit,
    onSeekTo: (Long) -> Unit,
    onSkipRelative: (Long) -> Unit,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    onVolumeChange: (Float) -> Unit,
    onToggleMute: () -> Unit,
    onSetFullScreen: (Boolean) -> Unit,
    onToggleOverlay: () -> Unit,
    onShowPlaylist: (Boolean) -> Unit,
    onPlayPlaylistItem: (PreviewPlaylistItem) -> Unit,
    onMovePlaylistItem: (String, Int) -> Unit,
    onRemovePlaylistItem: (String) -> Unit,
    onCycleRepeat: () -> Unit,
    onToggleShuffle: () -> Unit,
    onShowSettings: (Boolean) -> Unit,
    onSaveSettings: (PreviewSettings) -> Unit,
    onShowManualConfig: (Boolean) -> Unit,
    onApplyManualConfig: (PreviewManualConfig) -> Unit,
    onShowDiagnostics: (Boolean) -> Unit,
    onCompletionShown: () -> Unit,
    onRetrySurface: () -> Unit = {},
    onOpenSampleVideo: () -> Unit = {},
    onSurfaceChangedWithOwner: ((android.view.Surface?, Any) -> Unit)? = null
) {
    val context = LocalContext.current
    val snackbarHostState = remember { SnackbarHostState() }
    var menuExpanded by remember { mutableStateOf(false) }

    BackHandler(enabled = state.isFullScreen) {
        onSetFullScreen(false)
    }

    LaunchedEffect(state.completionMessage) {
        val msg = state.completionMessage
        if (msg != null) {
            snackbarHostState.showSnackbar(msg)
            onCompletionShown()
        }
    }

    DisposableEffect(state.isFullScreen, context) {
        val activity = context.findActivity()
        val mainActivity = activity as? MainActivity
        if (activity != null && !activity.isFinishing && !activity.isDestroyed) {
            mainActivity?.setFullScreenChromeHidden(state.isFullScreen)
            runCatching {
                val window = activity.window ?: return@runCatching
                val controller = WindowCompat.getInsetsController(window, window.decorView)
                if (state.isFullScreen) {
                    controller.systemBarsBehavior =
                        WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                    controller.hide(WindowInsetsCompat.Type.systemBars())
                } else {
                    controller.show(WindowInsetsCompat.Type.systemBars())
                }
            }
        }
        onDispose {
            if (state.isFullScreen && activity != null && !activity.isFinishing && !activity.isDestroyed) {
                mainActivity?.setFullScreenChromeHidden(false)
                runCatching {
                    val w = activity.window ?: return@runCatching
                    WindowCompat.getInsetsController(w, w.decorView)
                        .show(WindowInsetsCompat.Type.systemBars())
                }
            }
        }
    }

    if (state.isFullScreen) {
        Box(
            modifier = Modifier
                .fillMaxSize()
                .background(Color.Black)
                .testTag("preview_fullscreen_container")
        ) {
            PreviewVideoViewport(
                state = state,
                onSurfaceChanged = onSurfaceChanged,
                onOpenFile = onPickSingleFile,
                onToggleOverlay = onToggleOverlay,
                onRetrySurface = onRetrySurface,
                onOpenSampleVideo = onOpenSampleVideo,
                modifier = Modifier.fillMaxSize(),
                fillContainer = true,
                onSurfaceChangedWithOwner = onSurfaceChangedWithOwner
            )
            AnimatedVisibility(
                visible = state.showControlsOverlay,
                enter = fadeIn(),
                exit = fadeOut(),
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .padding(horizontal = 12.dp, vertical = 8.dp)
            ) {
                PreviewTransportControls(
                    state = state,
                    onTogglePlayPause = onTogglePlayPause,
                    onStop = onStop,
                    onSeekTo = onSeekTo,
                    onSkipRelative = onSkipRelative,
                    onPrevious = onPrevious,
                    onNext = onNext,
                    onVolumeChange = onVolumeChange,
                    onToggleMute = onToggleMute,
                    onToggleFullScreen = { onSetFullScreen(false) }
                )
            }
        }
    } else {
        Scaffold(
            snackbarHost = { SnackbarHost(snackbarHostState) },
            topBar = {
                TopAppBar(
                    title = { Text(stringResource(R.string.tab_preview)) },
                    actions = {
                        IconButton(
                            onClick = onPickSingleFile,
                            modifier = Modifier.testTag("preview_open_action")
                        ) {
                            Icon(
                                Icons.Filled.FolderOpen,
                                contentDescription = stringResource(R.string.preview_open_file)
                            )
                        }
                        IconButton(
                            onClick = { onShowPlaylist(true) },
                            modifier = Modifier.testTag("preview_playlist_action")
                        ) {
                            Icon(
                                Icons.AutoMirrored.Filled.QueueMusic,
                                contentDescription = stringResource(R.string.preview_playlist_desc)
                            )
                        }
                        Box {
                            IconButton(
                                onClick = { menuExpanded = true },
                                modifier = Modifier.testTag("preview_overflow_action")
                            ) {
                                Icon(
                                    Icons.Filled.MoreVert,
                                    contentDescription = stringResource(R.string.preview_more_desc)
                                )
                            }
                            DropdownMenu(
                                expanded = menuExpanded,
                                onDismissRequest = { menuExpanded = false }
                            ) {
                                DropdownMenuItem(
                                    text = { Text(stringResource(R.string.preview_open_sample_video)) },
                                    leadingIcon = { Icon(Icons.Outlined.VideoFile, contentDescription = null) },
                                    onClick = {
                                        menuExpanded = false
                                        onOpenSampleVideo()
                                    },
                                    modifier = Modifier.testTag("preview_menu_sample_video")
                                )
                                DropdownMenuItem(
                                    text = { Text("Manual Config (SPU/SBS)") },
                                    leadingIcon = { Icon(Icons.Outlined.Tune, contentDescription = null) },
                                    onClick = {
                                        menuExpanded = false
                                        onShowManualConfig(true)
                                    },
                                    modifier = Modifier.testTag("preview_menu_manual")
                                )
                                DropdownMenuItem(
                                    text = {
                                        Text(if (state.showDiagnosticsPanel) "Hide Diagnostics" else "Show Diagnostics")
                                    },
                                    leadingIcon = { Icon(Icons.Outlined.BugReport, contentDescription = null) },
                                    onClick = {
                                        menuExpanded = false
                                        onShowDiagnostics(!state.showDiagnosticsPanel)
                                    },
                                    modifier = Modifier.testTag("preview_menu_diagnostics")
                                )
                                DropdownMenuItem(
                                    text = { Text("Preview Settings") },
                                    leadingIcon = { Icon(Icons.Outlined.Settings, contentDescription = null) },
                                    onClick = {
                                        menuExpanded = false
                                        onShowSettings(true)
                                    },
                                    modifier = Modifier.testTag("preview_menu_settings")
                                )
                            }
                        }
                    }
                )
            }
        ) { innerPadding ->
            BoxWithConstraints(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(innerPadding)
            ) {
                val isWide = maxWidth > maxHeight && maxWidth >= 600.dp

                if (isWide) {
                    Row(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(12.dp),
                        horizontalArrangement = Arrangement.spacedBy(12.dp)
                    ) {
                        Column(
                            modifier = Modifier
                                .weight(1.35f)
                                .fillMaxHeight()
                                .verticalScroll(rememberScrollState()),
                            verticalArrangement = Arrangement.spacedBy(10.dp)
                        ) {
                            PreviewVideoViewport(
                                state = state,
                                onSurfaceChanged = onSurfaceChanged,
                                onOpenFile = onPickSingleFile,
                                onToggleOverlay = onToggleOverlay,
                                onRetrySurface = onRetrySurface,
                                onOpenSampleVideo = onOpenSampleVideo,
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .heightIn(min = 180.dp, max = 360.dp),
                                fillContainer = true,
                                onSurfaceChangedWithOwner = onSurfaceChangedWithOwner
                            )
                            PreviewTransportControls(
                                state = state,
                                onTogglePlayPause = onTogglePlayPause,
                                onStop = onStop,
                                onSeekTo = onSeekTo,
                                onSkipRelative = onSkipRelative,
                                onPrevious = onPrevious,
                                onNext = onNext,
                                onVolumeChange = onVolumeChange,
                                onToggleMute = onToggleMute,
                                onToggleFullScreen = { onSetFullScreen(true) }
                            )
                        }
                        Column(
                            modifier = Modifier
                                .weight(1f)
                                .fillMaxHeight()
                                .verticalScroll(rememberScrollState()),
                            verticalArrangement = Arrangement.spacedBy(10.dp)
                        ) {
                            StatusStrip(state)
                            state.mediaInfo?.let { PreviewMetadataCard(it) }
                            if (state.showDiagnosticsPanel || state.settings.showDiagnostics) {
                                PreviewDiagnosticsCard(
                                    state = state,
                                    onClose = { onShowDiagnostics(false) }
                                )
                            }
                        }
                    }
                } else {
                    Column(
                        modifier = Modifier
                            .fillMaxSize()
                            .verticalScroll(rememberScrollState())
                            .padding(12.dp),
                        verticalArrangement = Arrangement.spacedBy(12.dp)
                    ) {
                        StatusStrip(state)
                        PreviewVideoViewport(
                            state = state,
                            onSurfaceChanged = onSurfaceChanged,
                            onOpenFile = onPickSingleFile,
                            onToggleOverlay = onToggleOverlay,
                            onRetrySurface = onRetrySurface,
                            onOpenSampleVideo = onOpenSampleVideo,
                            modifier = Modifier,
                            fillContainer = false,
                            onSurfaceChangedWithOwner = onSurfaceChangedWithOwner
                        )
                        PreviewTransportControls(
                            state = state,
                            onTogglePlayPause = onTogglePlayPause,
                            onStop = onStop,
                            onSeekTo = onSeekTo,
                            onSkipRelative = onSkipRelative,
                            onPrevious = onPrevious,
                            onNext = onNext,
                            onVolumeChange = onVolumeChange,
                            onToggleMute = onToggleMute,
                            onToggleFullScreen = { onSetFullScreen(true) }
                        )
                        state.mediaInfo?.let { PreviewMetadataCard(it) }
                        if (state.showDiagnosticsPanel || state.settings.showDiagnostics) {
                            PreviewDiagnosticsCard(
                                state = state,
                                onClose = { onShowDiagnostics(false) }
                            )
                        }
                        Spacer(Modifier.height(12.dp))
                    }
                }
            }
        }
    }

    if (state.showPlaylistSheet) {
        PreviewPlaylistDialog(
            state = state,
            onAddFiles = onPickMultipleFiles,
            onPlayItem = onPlayPlaylistItem,
            onMoveItem = onMovePlaylistItem,
            onRemoveItem = onRemovePlaylistItem,
            onCycleRepeat = onCycleRepeat,
            onToggleShuffle = onToggleShuffle,
            onDismiss = { onShowPlaylist(false) }
        )
    }

    if (state.showSettingsDialog) {
        PreviewSettingsDialog(
            initial = state.settings,
            onDismiss = { onShowSettings(false) },
            onSave = onSaveSettings
        )
    }

    if (state.showManualConfigDialog) {
        PreviewManualConfigDialog(
            initial = state.manualConfig,
            onDismiss = { onShowManualConfig(false) },
            onApply = onApplyManualConfig
        )
    }
}

@Composable
private fun StatusStrip(state: PreviewUiState) {
    if (!state.nativeLoaded) {
        Surface(
            color = MaterialTheme.colorScheme.errorContainer,
            shape = MaterialTheme.shapes.small,
            modifier = Modifier.fillMaxWidth().testTag("preview_native_warning")
        ) {
            Text(
                text = "Native decoder (libpsxavenc.so) is not loaded in this build. Content inspection works; playback requires the compiled ABI libraries.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onErrorContainer,
                modifier = Modifier.padding(10.dp)
            )
        }
    } else if (state.statusBanner != null && !state.playbackState.isLoading) {
        Surface(
            color = MaterialTheme.colorScheme.secondaryContainer,
            shape = MaterialTheme.shapes.small,
            modifier = Modifier.fillMaxWidth()
        ) {
            Text(
                text = state.statusBanner,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSecondaryContainer,
                modifier = Modifier.padding(10.dp)
            )
        }
    }
}
