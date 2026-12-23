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
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material.icons.filled.FileDownload
import androidx.compose.material.icons.filled.FileUpload
import androidx.compose.material.icons.filled.RestartAlt
import androidx.compose.material.icons.filled.Verified
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp

@Composable
fun PimpNamesEditorSection(
    namesDoc: PimpNamesDocument,
    issues: List<PimpValidationIssue>,
    onSlotTitleChanged: (Int, String) -> Unit,
    onImportNames: () -> Unit,
    onExportNames: () -> Unit,
    onNormalizeReserved: () -> Unit,
    onResetTemplate: () -> Unit
) {
    val nonZeroReserved = (0 until PimpConstants.SLOT_COUNT).filter {
        namesDoc.getReservedByte(it) != 0x00.toByte()
    }

    Card(
        modifier = Modifier
            .fillMaxWidth()
            .testTag("pimp_names_card"),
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
                        imageVector = Icons.Default.Edit,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(20.dp)
                    )
                    Spacer(modifier = Modifier.width(8.dp))
                    Text(
                        text = "Edit Movie Names (names.txt)",
                        style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                }
                Surface(
                    color = MaterialTheme.colorScheme.tertiaryContainer,
                    shape = MaterialTheme.shapes.small
                ) {
                    Text(
                        text = "2048 B",
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onTertiaryContainer,
                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp)
                    )
                }
            }

            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = "Preserves exact 2,048-byte PiMP binary layout: 10 entries, up to 15 printable ASCII characters per slot, CRLF line endings, reserved byte before ']' kept at 0x00, and trailing instruction padding.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )

            Spacer(modifier = Modifier.height(10.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                OutlinedButton(
                    onClick = onImportNames,
                    modifier = Modifier
                        .weight(1f)
                        .testTag("pimp_import_names_button")
                ) {
                    Icon(Icons.Default.FileUpload, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(modifier = Modifier.width(6.dp))
                    Text("Import")
                }
                OutlinedButton(
                    onClick = onExportNames,
                    modifier = Modifier
                        .weight(1f)
                        .testTag("pimp_export_names_button")
                ) {
                    Icon(Icons.Default.FileDownload, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(modifier = Modifier.width(6.dp))
                    Text("Export")
                }
                OutlinedButton(
                    onClick = onResetTemplate,
                    modifier = Modifier.testTag("pimp_reset_names_button")
                ) {
                    Icon(Icons.Default.RestartAlt, contentDescription = "Reset names.txt template", modifier = Modifier.size(18.dp))
                }
            }

            if (nonZeroReserved.isNotEmpty()) {
                Spacer(modifier = Modifier.height(8.dp))
                Surface(
                    color = MaterialTheme.colorScheme.surfaceVariant,
                    shape = MaterialTheme.shapes.small,
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 12.dp, vertical = 8.dp),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Text(
                            text = "Slot(s) ${nonZeroReserved.joinToString()} have non-zero reserved byte before ']'.",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.weight(1f)
                        )
                        Spacer(modifier = Modifier.width(8.dp))
                        OutlinedButton(
                            onClick = onNormalizeReserved,
                            modifier = Modifier.testTag("pimp_normalize_reserved_button")
                        ) {
                            Text("Set 0x00")
                        }
                    }
                }
            }

            Spacer(modifier = Modifier.height(10.dp))

            for (slot in 0 until PimpConstants.SLOT_COUNT) {
                val value = namesDoc.getSlotName(slot)
                val reservedByte = namesDoc.getReservedByte(slot).toInt() and 0xFF
                OutlinedTextField(
                    value = value,
                    onValueChange = { onSlotTitleChanged(slot, it) },
                    label = {
                        Text(
                            "Slot $slot (${slot}.str) • reserved 0x${reservedByte.toString(16).uppercase().padStart(2, '0')}",
                            style = MaterialTheme.typography.bodySmall
                        )
                    },
                    supportingText = {
                        Text(
                            "${value.length} / ${PimpConstants.NAMES_MAX_EDITABLE_CHARS} chars",
                            fontFamily = FontFamily.Monospace
                        )
                    },
                    singleLine = true,
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(vertical = 2.dp)
                        .testTag("pimp_name_input_$slot")
                )
            }

            val fatalIssues = issues.filter { it.severity == PimpValidationSeverity.ERROR }
            if (fatalIssues.isEmpty()) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.padding(top = 6.dp)
                ) {
                    Icon(
                        imageVector = Icons.Default.Verified,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.tertiary,
                        modifier = Modifier.size(16.dp)
                    )
                    Spacer(modifier = Modifier.width(6.dp))
                    Text(
                        text = "Binary layout valid: 2,048 bytes exact",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.tertiary
                    )
                }
            } else {
                fatalIssues.forEach { err ->
                    Text(
                        text = "Error: ${err.message}",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.error,
                        modifier = Modifier.padding(top = 4.dp)
                    )
                }
            }
        }
    }
}
