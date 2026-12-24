package com.csj486.psxencoderandroidv1.preview

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.ArrowDownward
import androidx.compose.material.icons.filled.ArrowUpward
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material.icons.filled.Repeat
import androidx.compose.material.icons.filled.RepeatOne
import androidx.compose.material.icons.filled.Shuffle
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

@Composable
fun PreviewPlaylistDialog(
    state: PreviewUiState,
    onAddFiles: () -> Unit,
    onPlayItem: (PreviewPlaylistItem) -> Unit,
    onMoveItem: (String, Int) -> Unit,
    onRemoveItem: (String) -> Unit,
    onCycleRepeat: () -> Unit,
    onToggleShuffle: () -> Unit,
    onDismiss: () -> Unit
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("Playlist (${state.playlist.size})")
                Row {
                    IconButton(
                        onClick = onCycleRepeat,
                        modifier = Modifier.testTag("playlist_repeat_button")
                    ) {
                        Icon(
                            imageVector = if (state.repeatMode == PreviewRepeatMode.ONE) {
                                Icons.Filled.RepeatOne
                            } else {
                                Icons.Filled.Repeat
                            },
                            contentDescription = state.repeatMode.label,
                            tint = if (state.repeatMode != PreviewRepeatMode.OFF) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurfaceVariant
                            }
                        )
                    }
                    IconButton(
                        onClick = onToggleShuffle,
                        modifier = Modifier.testTag("playlist_shuffle_button")
                    ) {
                        Icon(
                            imageVector = Icons.Filled.Shuffle,
                            contentDescription = if (state.shuffleEnabled) "Shuffle On" else "Shuffle Off",
                            tint = if (state.shuffleEnabled) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurfaceVariant
                            }
                        )
                    }
                }
            }
        },
        text = {
            Column(modifier = Modifier.fillMaxWidth()) {
                OutlinedButton(
                    onClick = onAddFiles,
                    modifier = Modifier.fillMaxWidth().testTag("playlist_add_button")
                ) {
                    Icon(Icons.Filled.Add, contentDescription = null)
                    Text("  Add Media Files")
                }
                Spacer(Modifier.height(6.dp))
                Text(
                    text = "${state.repeatMode.label} • Shuffle ${if (state.shuffleEnabled) "On" else "Off"}",
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Spacer(Modifier.height(8.dp))
                HorizontalDivider()
                if (state.playlist.isEmpty()) {
                    Text(
                        text = "No files in playlist yet.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(vertical = 20.dp)
                    )
                } else {
                    LazyColumn(modifier = Modifier.fillMaxWidth().heightIn(max = 280.dp)) {
                        itemsIndexed(state.playlist, key = { _, it -> it.id }) { idx, item ->
                            val isCurrent = item.id == state.currentItemId
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .clickable { onPlayItem(item) }
                                    .padding(vertical = 6.dp)
                                    .testTag("playlist_item_$idx"),
                                verticalAlignment = Alignment.CenterVertically
                            ) {
                                Column(modifier = Modifier.weight(1f)) {
                                    Text(
                                        text = item.displayName,
                                        style = MaterialTheme.typography.bodyMedium,
                                        fontWeight = if (isCurrent) FontWeight.Bold else FontWeight.Normal,
                                        color = if (isCurrent) {
                                            MaterialTheme.colorScheme.primary
                                        } else {
                                            MaterialTheme.colorScheme.onSurface
                                        },
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                    Text(
                                        text = buildString {
                                            if (item.detectedFormatName.isNotBlank()) {
                                                append(item.detectedFormatName)
                                                append(" • ")
                                            }
                                            append(formatPreviewBytes(item.sizeBytes))
                                        },
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant
                                    )
                                }
                                IconButton(
                                    onClick = { onMoveItem(item.id, -1) },
                                    enabled = idx > 0,
                                    modifier = Modifier.testTag("playlist_up_$idx")
                                ) {
                                    Icon(Icons.Filled.ArrowUpward, contentDescription = "Move up")
                                }
                                IconButton(
                                    onClick = { onMoveItem(item.id, 1) },
                                    enabled = idx < state.playlist.lastIndex,
                                    modifier = Modifier.testTag("playlist_down_$idx")
                                ) {
                                    Icon(Icons.Filled.ArrowDownward, contentDescription = "Move down")
                                }
                                IconButton(
                                    onClick = { onRemoveItem(item.id) },
                                    modifier = Modifier.testTag("playlist_remove_$idx")
                                ) {
                                    Icon(Icons.Filled.Delete, contentDescription = "Remove item")
                                }
                            }
                            HorizontalDivider()
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss, modifier = Modifier.testTag("playlist_close_button")) {
                Text("Done")
            }
        }
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PreviewSettingsDialog(
    initial: PreviewSettings,
    onDismiss: () -> Unit,
    onSave: (PreviewSettings) -> Unit
) {
    var draft by remember { mutableStateOf(initial) }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Preview Settings") },
        text = {
            Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
                Text("Theme", style = MaterialTheme.typography.labelLarge, fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(4.dp))
                FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    PreviewThemeMode.entries.forEach { mode ->
                        FilterChip(
                            selected = draft.themeMode == mode,
                            onClick = { draft = draft.copy(themeMode = mode) },
                            label = { Text(mode.label) },
                            modifier = Modifier.testTag("preview_theme_${mode.name.lowercase()}")
                        )
                    }
                }
                Spacer(Modifier.height(10.dp))
                Text("Video Scaling", style = MaterialTheme.typography.labelLarge, fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(4.dp))
                FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    PreviewScaleMode.entries.forEach { mode ->
                        FilterChip(
                            selected = draft.scaleMode == mode,
                            onClick = { draft = draft.copy(scaleMode = mode) },
                            label = { Text(mode.label) },
                            modifier = Modifier.testTag("preview_scale_${mode.name.lowercase()}")
                        )
                    }
                }
                Spacer(Modifier.height(8.dp))
                HorizontalDivider()
                SettingToggle("Audio-Only Mode", draft.audioOnly) { draft = draft.copy(audioOnly = it) }
                SettingToggle("Performance Mode (Prefer Drop)", draft.performanceMode) {
                    draft = draft.copy(performanceMode = it)
                }
                SettingToggle("Auto-Play on Open", draft.autoPlayOnOpen) {
                    draft = draft.copy(autoPlayOnOpen = it)
                }
                SettingToggle("Auto-Advance Playlist", draft.autoAdvancePlaylist) {
                    draft = draft.copy(autoAdvancePlaylist = it)
                }
                SettingToggle("Auto Full-Screen in Landscape", draft.autoFullscreenLandscape) {
                    draft = draft.copy(autoFullscreenLandscape = it)
                }
                SettingToggle("Show Diagnostics Panel", draft.showDiagnostics) {
                    draft = draft.copy(showDiagnostics = it)
                }
                SettingToggle("Enable Diagnostic Logging", draft.enableLogging) {
                    draft = draft.copy(enableLogging = it)
                }
            }
        },
        confirmButton = {
            Button(
                onClick = { onSave(draft) },
                modifier = Modifier.testTag("preview_settings_save_button")
            ) {
                Text("Save")
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text("Cancel") }
        }
    )
}

@Composable
private fun SettingToggle(label: String, checked: Boolean, onCheckedChange: (Boolean) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable { onCheckedChange(!checked) }
            .padding(vertical = 6.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(text = label, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
        Switch(checked = checked, onCheckedChange = onCheckedChange)
    }
}
