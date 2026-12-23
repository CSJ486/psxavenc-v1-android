package com.csj486.psxencoderandroidv1.pimp

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material.icons.filled.Movie
import androidx.compose.material.icons.filled.UploadFile
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.csj486.psxencoderandroidv1.data.FileNaming

@Composable
fun PimpMovieSlotsSection(
    slots: List<PimpMovieSlot>,
    onImportMultiple: () -> Unit,
    onImportSingleSlot: (Int) -> Unit,
    onClearSlot: (Int) -> Unit
) {
    val assignedCount = slots.count { it.isAssigned }

    Card(
        modifier = Modifier
            .fillMaxWidth()
            .testTag("pimp_movies_card"),
        colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    ) {
        Column(modifier = Modifier.padding(16.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Icon(
                        imageVector = Icons.Default.Movie,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(20.dp)
                    )
                    Spacer(modifier = Modifier.width(8.dp))
                    Text(
                        text = "Manage STR Movies",
                        style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                }
                Surface(
                    color = MaterialTheme.colorScheme.primaryContainer,
                    shape = MaterialTheme.shapes.small
                ) {
                    Text(
                        text = "$assignedCount / 10",
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onPrimaryContainer,
                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp)
                    )
                }
            }

            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = "Import PlayStation .STR/.STRCD/.STRV movies into slots 0.str–9.str via Android Storage Access Framework. Slot 9 uses Form 1 data in original PiMP CTI scripts.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )

            Spacer(modifier = Modifier.height(12.dp))
            Button(
                onClick = onImportMultiple,
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pimp_import_multi_str_button")
            ) {
                Icon(
                    imageVector = Icons.Default.UploadFile,
                    contentDescription = null,
                    modifier = Modifier.size(18.dp)
                )
                Spacer(modifier = Modifier.width(8.dp))
                Text("Import Multiple STR Files")
            }

            Spacer(modifier = Modifier.height(12.dp))
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)

            slots.forEachIndexed { idx, slot ->
                PimpMovieSlotRow(
                    slot = slot,
                    onImport = { onImportSingleSlot(slot.slotIndex) },
                    onClear = { onClearSlot(slot.slotIndex) }
                )
                if (idx < slots.lastIndex) {
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.5f))
                }
            }
        }
    }
}

@Composable
private fun PimpMovieSlotRow(
    slot: PimpMovieSlot,
    onImport: () -> Unit,
    onClear: () -> Unit
) {
    val probe = slot.probe
    val hasErrors = probe?.issues?.any { it.severity == PimpValidationSeverity.ERROR } == true
    val hasWarnings = probe?.issues?.any { it.severity == PimpValidationSeverity.WARNING } == true

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 8.dp)
            .testTag("pimp_slot_row_${slot.slotIndex}"),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Surface(
            color = if (slot.isAssigned) MaterialTheme.colorScheme.primaryContainer
            else MaterialTheme.colorScheme.surfaceVariant,
            shape = MaterialTheme.shapes.small
        ) {
            Text(
                text = slot.targetFileName,
                style = MaterialTheme.typography.labelMedium,
                fontFamily = FontFamily.Monospace,
                color = if (slot.isAssigned) MaterialTheme.colorScheme.onPrimaryContainer
                else MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(horizontal = 8.dp, vertical = 6.dp)
            )
        }

        Spacer(modifier = Modifier.width(10.dp))

        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = slot.sourceFileName ?: "Unassigned (0 B placeholder)",
                style = MaterialTheme.typography.bodyMedium,
                color = if (slot.isAssigned) MaterialTheme.colorScheme.onSurface
                else MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
            if (probe != null && slot.isAssigned) {
                val metaParts = buildList {
                    add(probe.kind.label)
                    add(FileNaming.formatBytes(slot.sizeBytes))
                    if (probe.width != null && probe.height != null) {
                        add("${probe.width}x${probe.height}")
                    }
                    if (probe.bsVersion != null) {
                        add("BS v${probe.bsVersion}")
                    }
                    if (probe.hasXaAudio) {
                        add("XA Audio")
                    }
                }
                Text(
                    text = metaParts.joinToString(" • "),
                    style = MaterialTheme.typography.bodySmall,
                    color = if (hasErrors) MaterialTheme.colorScheme.error
                    else MaterialTheme.colorScheme.onSurfaceVariant
                )
                probe.issues.firstOrNull()?.let { issue ->
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.padding(top = 2.dp)
                    ) {
                        Icon(
                            imageVector = Icons.Default.Warning,
                            contentDescription = null,
                            tint = if (hasErrors) MaterialTheme.colorScheme.error
                            else MaterialTheme.colorScheme.tertiary,
                            modifier = Modifier.size(14.dp)
                        )
                        Spacer(modifier = Modifier.width(4.dp))
                        Text(
                            text = issue.message,
                            style = MaterialTheme.typography.bodySmall,
                            color = if (hasErrors) MaterialTheme.colorScheme.error
                            else MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 2,
                            overflow = TextOverflow.Ellipsis
                        )
                    }
                }
            } else if (hasWarnings) {
                Text(
                    text = "Zero-length slot",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }

        if (slot.isAssigned) {
            OutlinedButton(
                onClick = onImport,
                modifier = Modifier.testTag("pimp_slot_replace_${slot.slotIndex}")
            ) {
                Text("Replace")
            }
            IconButton(
                onClick = onClear,
                modifier = Modifier.testTag("pimp_slot_clear_${slot.slotIndex}")
            ) {
                Icon(
                    imageVector = Icons.Default.Delete,
                    contentDescription = "Clear slot ${slot.slotIndex}",
                    tint = MaterialTheme.colorScheme.error
                )
            }
        } else {
            IconButton(
                onClick = onImport,
                modifier = Modifier.testTag("pimp_slot_add_${slot.slotIndex}")
            ) {
                Icon(
                    imageVector = Icons.Default.Add,
                    contentDescription = "Import movie into slot ${slot.slotIndex}",
                    tint = MaterialTheme.colorScheme.primary
                )
            }
        }
    }
}
