package com.csj486.psxencoderandroidv1.pimp

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Album
import androidx.compose.material.icons.filled.Build
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.FolderOpen
import androidx.compose.material.icons.filled.Games
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Public
import androidx.compose.material.icons.filled.Security
import androidx.compose.material.icons.filled.Shield
import androidx.compose.material.icons.filled.UploadFile
import androidx.compose.material.icons.filled.VerifiedUser
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import com.csj486.psxencoderandroidv1.data.FileNaming

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PimpRegionSection(
    selectedRegion: PimpRegion,
    onSelectRegion: (PimpRegion) -> Unit
) {
    Card(
        modifier = Modifier
            .fillMaxWidth()
            .testTag("pimp_region_card"),
        colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    ) {
        Column(modifier = Modifier.padding(16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Default.Public, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
                Spacer(modifier = Modifier.width(8.dp))
                Text("Select PlayStation Region", style = MaterialTheme.typography.titleMedium)
            }
            Spacer(modifier = Modifier.height(8.dp))
            FlowRow(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                PimpRegion.entries.forEach { region ->
                    FilterChip(
                        selected = region == selectedRegion,
                        onClick = { onSelectRegion(region) },
                        label = { Text(region.displayName) },
                        modifier = Modifier.testTag("pimp_region_${region.id}")
                    )
                }
            }
            Spacer(modifier = Modifier.height(10.dp))
            Surface(
                color = MaterialTheme.colorScheme.surfaceVariant,
                shape = MaterialTheme.shapes.small,
                modifier = Modifier.fillMaxWidth()
            ) {
                Column(modifier = Modifier.padding(12.dp)) {
                    Text(
                        text = "Console Region: ${selectedRegion.consoleRegion}\n" +
                            "Video System: ${selectedRegion.videoSystem} (${selectedRegion.refreshRateHz})\n" +
                            "Reference EXE: ${selectedRegion.referenceExeName}  •  CTI: ${selectedRegion.ctiFileName}\n" +
                            "Regional Data: ${selectedRegion.infoDataFileName} (37,632 B, user-supplied)",
                        style = MaterialTheme.typography.labelMedium,
                        fontFamily = FontFamily.Monospace,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                    Spacer(modifier = Modifier.height(6.dp))
                    Text(
                        text = selectedRegion.compatibilityWarning,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }
        }
    }
}

@Composable
fun PimpProtectionAndAssetsSection(
    region: PimpRegion,
    exeInfo: PimpExeInfo?,
    infoData: PimpInfoDataState?,
    onImportExe: () -> Unit,
    onClearExe: () -> Unit,
    onImportInfoData: () -> Unit,
    onClearInfoData: () -> Unit
) {
    Card(
        modifier = Modifier
            .fillMaxWidth()
            .testTag("pimp_protection_card"),
        colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    ) {
        Column(modifier = Modifier.padding(16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Default.Security, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
                Spacer(modifier = Modifier.width(8.dp))
                Text("System Config, Player EXE & Protection", style = MaterialTheme.typography.titleMedium)
            }
            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = "Sony Psy-Q player executables (ntsc.exe/pal.exe) and regional license sectors (info*.dat) are NOT bundled in this app or CI. " +
                    "Import a legally licensed or open-source homebrew PS-X EXE below. No fake PSX.EXE or forged Sony license data is ever created.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )

            Spacer(modifier = Modifier.height(10.dp))
            Surface(
                color = MaterialTheme.colorScheme.surfaceVariant,
                shape = MaterialTheme.shapes.small,
                modifier = Modifier.fillMaxWidth()
            ) {
                Text(
                    text = "system.cnf:\nBOOT = cdrom:\\PSX.EXE;1\nTCB = 4\nEVENT = 16",
                    style = MaterialTheme.typography.labelMedium,
                    fontFamily = FontFamily.Monospace,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(10.dp)
                )
            }

            Spacer(modifier = Modifier.height(12.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text("Player Executable (PSX.EXE)", style = MaterialTheme.typography.titleSmall)
                    Text(
                        text = exeInfo?.let {
                            "${it.sourceFileName} • ${FileNaming.formatBytes(it.sizeBytes)} • " +
                                if (it.isValidPsxExe) "Valid PS-X EXE (PC=0x${it.pc0.toString(16)})" else "Invalid"
                        } ?: "Not supplied (disc will not boot until provided)",
                        style = MaterialTheme.typography.bodySmall,
                        color = if (exeInfo != null && !exeInfo.isValidPsxExe) MaterialTheme.colorScheme.error
                        else MaterialTheme.colorScheme.onSurfaceVariant
                    )
                    exeInfo?.issues?.forEach { iss ->
                        Text(
                            text = "• ${iss.message}",
                            style = MaterialTheme.typography.bodySmall,
                            color = if (iss.severity == PimpValidationSeverity.ERROR) MaterialTheme.colorScheme.error
                            else MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
                if (exeInfo != null) {
                    IconButton(onClick = onClearExe, modifier = Modifier.testTag("pimp_clear_exe_button")) {
                        Icon(Icons.Default.Close, contentDescription = "Remove PSX.EXE")
                    }
                }
            }
            Spacer(modifier = Modifier.height(6.dp))
            OutlinedButton(
                onClick = onImportExe,
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pimp_import_exe_button")
            ) {
                Icon(Icons.Default.UploadFile, contentDescription = null, modifier = Modifier.size(18.dp))
                Spacer(modifier = Modifier.width(8.dp))
                Text("Import PS-X EXE (User-Supplied / Homebrew)")
            }

            Spacer(modifier = Modifier.height(14.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text("Regional System Area (${region.infoDataFileName}, Optional)", style = MaterialTheme.typography.titleSmall)
                    Text(
                        text = infoData?.let {
                            "${it.sourceFileName} • ${it.sizeBytes} B • " +
                                if (it.matchesSelectedRegionHash) "SHA-256 matches reference" else if (it.isValid) "Valid size/header" else "Invalid"
                        } ?: "Not supplied (LBA 0..15 will be zeroed)",
                        style = MaterialTheme.typography.bodySmall,
                        color = if (infoData != null && !infoData.isValid) MaterialTheme.colorScheme.error
                        else MaterialTheme.colorScheme.onSurfaceVariant
                    )
                    infoData?.issues?.forEach { iss ->
                        Text(
                            text = "• ${iss.message}",
                            style = MaterialTheme.typography.bodySmall,
                            color = if (iss.severity == PimpValidationSeverity.ERROR) MaterialTheme.colorScheme.error
                            else MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
                if (infoData != null) {
                    IconButton(onClick = onClearInfoData, modifier = Modifier.testTag("pimp_clear_info_button")) {
                        Icon(Icons.Default.Close, contentDescription = "Remove regional info data")
                    }
                }
            }
            Spacer(modifier = Modifier.height(6.dp))
            OutlinedButton(
                onClick = onImportInfoData,
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pimp_import_info_button")
            ) {
                Icon(Icons.Default.Shield, contentDescription = null, modifier = Modifier.size(18.dp))
                Spacer(modifier = Modifier.width(8.dp))
                Text("Import ${region.infoDataFileName} (37,632 B Opaque)")
            }

            Spacer(modifier = Modifier.height(12.dp))
            Surface(
                color = MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.5f),
                shape = MaterialTheme.shapes.small,
                modifier = Modifier.fillMaxWidth()
            ) {
                Column(modifier = Modifier.padding(10.dp)) {
                    Text(
                        text = "Disc Protection vs. Integrity Checking",
                        style = MaterialTheme.typography.titleSmall,
                        color = MaterialTheme.colorScheme.onPrimaryContainer
                    )
                    Spacer(modifier = Modifier.height(4.dp))
                    Text(
                        text = "• Authentic Sony PS1 disc authentication uses physical wobble/region hardware checks that cannot be created by software.\n" +
                            "• This app provides SHA-256 homebrew integrity manifests (disc_manifest.txt) covering movie slots, names.txt, region config, and BIN/CUE pairing.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onPrimaryContainer
                    )
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PimpDiscSettingsAndBuildSection(
    state: PimpUiState,
    onSelectFormat: (PimpImageFormat) -> Unit,
    onVolumeIdChange: (String) -> Unit,
    onPreparerChange: (String) -> Unit,
    onIncludeManifestChange: (Boolean) -> Unit,
    onIncludeEmptySlotsChange: (Boolean) -> Unit,
    onPickOutputFolder: () -> Unit,
    onBuildDisc: () -> Unit,
    onValidateImage: () -> Unit
) {
    val isBuilding = state.buildStatus is PimpBuildStatus.Running

    Card(
        modifier = Modifier
            .fillMaxWidth()
            .testTag("pimp_build_card"),
        colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    ) {
        Column(modifier = Modifier.padding(16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Default.Album, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
                Spacer(modifier = Modifier.width(8.dp))
                Text("Disc Image Settings & Authoring", style = MaterialTheme.typography.titleMedium)
            }
            Spacer(modifier = Modifier.height(8.dp))

            FlowRow(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                PimpImageFormat.entries.forEach { fmt ->
                    FilterChip(
                        selected = fmt == state.imageFormat,
                        onClick = { onSelectFormat(fmt) },
                        label = { Text(fmt.displayName) },
                        modifier = Modifier.testTag("pimp_format_${fmt.id}")
                    )
                }
            }
            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = state.imageFormat.description,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )

            Spacer(modifier = Modifier.height(10.dp))
            OutlinedTextField(
                value = state.volumeIdentifier,
                onValueChange = onVolumeIdChange,
                label = { Text("Volume Identifier (max 32 ASCII)") },
                singleLine = true,
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pimp_volume_id_input")
            )
            Spacer(modifier = Modifier.height(8.dp))
            OutlinedTextField(
                value = state.dataPreparer,
                onValueChange = onPreparerChange,
                label = { Text("Data Preparer Identifier") },
                singleLine = true,
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pimp_preparer_input")
            )

            Spacer(modifier = Modifier.height(8.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("Generate SHA-256 disc_manifest.txt", style = MaterialTheme.typography.bodyMedium)
                Switch(
                    checked = state.includeManifest,
                    onCheckedChange = onIncludeManifestChange,
                    modifier = Modifier.testTag("pimp_manifest_switch")
                )
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("Include empty 0.str–9.str placeholders", style = MaterialTheme.typography.bodyMedium)
                Switch(
                    checked = state.includeEmptyPlaceholderSlots,
                    onCheckedChange = onIncludeEmptySlotsChange,
                    modifier = Modifier.testTag("pimp_placeholders_switch")
                )
            }

            Spacer(modifier = Modifier.height(10.dp))
            OutlinedButton(
                onClick = onPickOutputFolder,
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pimp_pick_output_button")
            ) {
                Icon(Icons.Default.FolderOpen, contentDescription = null, modifier = Modifier.size(18.dp))
                Spacer(modifier = Modifier.width(8.dp))
                Text(
                    if (state.outputTreeUri != null) "Output Folder Selected (PiMP_Movie_Disc)"
                    else "Select Export Folder (Optional SAF)"
                )
            }

            Spacer(modifier = Modifier.height(10.dp))
            PimpBootReadinessChecklist(state = state)

            Spacer(modifier = Modifier.height(10.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Button(
                    onClick = onBuildDisc,
                    enabled = !isBuilding,
                    modifier = Modifier
                        .weight(1f)
                        .testTag("pimp_build_disc_button")
                ) {
                    Icon(Icons.Default.Build, contentDescription = null, modifier = Modifier.size(18.dp))
                    Spacer(modifier = Modifier.width(6.dp))
                    Text(if (state.imageFormat == PimpImageFormat.BIN_CUE_MODE2_2352) "Build BIN/CUE" else "Build ISO")
                }
                OutlinedButton(
                    onClick = onValidateImage,
                    enabled = !isBuilding,
                    modifier = Modifier
                        .weight(1f)
                        .testTag("pimp_validate_image_button")
                ) {
                    Icon(Icons.Default.VerifiedUser, contentDescription = null, modifier = Modifier.size(18.dp))
                    Spacer(modifier = Modifier.width(6.dp))
                    Text("Validate Disc")
                }
            }

            when (val bs = state.buildStatus) {
                is PimpBuildStatus.Running -> {
                    Spacer(modifier = Modifier.height(10.dp))
                    LinearProgressIndicator(
                        progress = { bs.progressPercent / 100f },
                        modifier = Modifier.fillMaxWidth()
                    )
                    Spacer(modifier = Modifier.height(4.dp))
                    Text(
                        text = "${bs.stage} (${bs.progressPercent}%)",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                is PimpBuildStatus.Completed -> {
                    val missingExe = bs.result.issues.any { it.code == "BOOT_MISSING_PSX_EXE" }
                    val showWarning = !bs.result.success || missingExe
                    val containerColor = if (showWarning) MaterialTheme.colorScheme.errorContainer
                    else MaterialTheme.colorScheme.tertiaryContainer
                    val contentColor = if (showWarning) MaterialTheme.colorScheme.onErrorContainer
                    else MaterialTheme.colorScheme.onTertiaryContainer
                    Spacer(modifier = Modifier.height(10.dp))
                    Surface(
                        color = containerColor,
                        shape = MaterialTheme.shapes.small,
                        modifier = Modifier
                            .fillMaxWidth()
                            .testTag(if (showWarning) "pimp_build_warning_banner" else "pimp_build_success_banner")
                    ) {
                        Column(modifier = Modifier.padding(10.dp)) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Icon(
                                    if (showWarning) Icons.Default.Warning else Icons.Default.CheckCircle,
                                    contentDescription = if (showWarning) "Build warning" else "Build succeeded",
                                    modifier = Modifier.size(16.dp),
                                    tint = contentColor
                                )
                                Spacer(modifier = Modifier.width(6.dp))
                                Text(
                                    text = bs.result.summary,
                                    style = MaterialTheme.typography.bodySmall,
                                    color = contentColor
                                )
                            }
                            Text(
                                text = "Output: ${bs.result.outputDirPath}",
                                style = MaterialTheme.typography.labelMedium,
                                fontFamily = FontFamily.Monospace,
                                color = contentColor,
                                modifier = Modifier.padding(top = 4.dp)
                            )
                        }
                    }
                }
                is PimpBuildStatus.Failed -> {
                    Spacer(modifier = Modifier.height(10.dp))
                    Text(
                        text = "Build failed: ${bs.message}",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.error
                    )
                }
                PimpBuildStatus.Idle -> Unit
            }

            state.standaloneValidation?.let { rep ->
                Spacer(modifier = Modifier.height(10.dp))
                Surface(
                    color = MaterialTheme.colorScheme.surfaceVariant,
                    shape = MaterialTheme.shapes.small,
                    modifier = Modifier
                        .fillMaxWidth()
                        .testTag("pimp_validation_report")
                ) {
                    Column(modifier = Modifier.padding(10.dp)) {
                        Text(
                            text = "Validation: ${if (rep.passed) "PASSED" else "FAILED"} • ${rep.imageFileName}",
                            style = MaterialTheme.typography.titleSmall,
                            color = if (rep.passed) MaterialTheme.colorScheme.tertiary else MaterialTheme.colorScheme.error
                        )
                        Text(
                            text = "Format: ${rep.imageFormat.displayName} • Sectors: ${rep.totalSectors} • Size: ${rep.fileSizeBytes} B\n" +
                                "PVD: System='${rep.pvdSystemId}', Volume='${rep.pvdVolumeId}'\n" +
                                "Sync errors: ${rep.syncErrors} • EDC errors: ${rep.edcErrors} • CUE paired: ${if (rep.cuePaired) "Yes" else "No"}\n" +
                                "Files (${rep.filesFound.size}): ${rep.filesFound.joinToString(", ")}\n" +
                                "SHA-256: ${rep.sha256.take(24)}…",
                            style = MaterialTheme.typography.labelMedium,
                            fontFamily = FontFamily.Monospace,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(top = 4.dp)
                        )
                        rep.issues.take(5).forEach { issue ->
                            Text(
                                text = "[${issue.severity}] ${issue.message}",
                                style = MaterialTheme.typography.bodySmall,
                                color = if (issue.severity == PimpValidationSeverity.ERROR) MaterialTheme.colorScheme.error
                                else MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.padding(top = 2.dp)
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun PimpBootReadinessChecklist(state: PimpUiState) {
    val hasValidExe = state.exeInfo?.isValidPsxExe == true
    val hasValidCnf = PimpValidator.validateSystemCnf(state.systemCnfText)
        .none { it.severity == PimpValidationSeverity.ERROR }
    val hasValidNames = state.namesIssues.none { it.severity == PimpValidationSeverity.ERROR }
    val validStrCount = state.slots.count { it.isAssigned && it.probe?.isValidForDisc == true }
    val hasInfoData = state.infoData?.isValid == true

    Surface(
        color = if (hasValidExe) MaterialTheme.colorScheme.surfaceVariant
        else MaterialTheme.colorScheme.errorContainer.copy(alpha = 0.55f),
        shape = MaterialTheme.shapes.small,
        border = BorderStroke(
            1.dp,
            if (hasValidExe) MaterialTheme.colorScheme.outlineVariant
            else MaterialTheme.colorScheme.error.copy(alpha = 0.5f)
        ),
        modifier = Modifier
            .fillMaxWidth()
            .testTag("pimp_boot_checklist")
    ) {
        Column(
            modifier = Modifier.padding(10.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            Text(
                text = "Boot Readiness Checklist",
                style = MaterialTheme.typography.titleSmall,
                color = if (hasValidExe) MaterialTheme.colorScheme.onSurfaceVariant
                else MaterialTheme.colorScheme.onErrorContainer
            )
            BootChecklistRow(
                ready = hasValidExe,
                isCritical = true,
                text = if (hasValidExe) "PSX.EXE;1 ready (${state.exeInfo?.sourceFileName})"
                else "PSX.EXE;1 missing — required to boot past PlayStation logo"
            )
            BootChecklistRow(
                ready = hasValidCnf,
                isCritical = true,
                text = if (hasValidCnf) "system.cnf valid (BOOT = cdrom:\\PSX.EXE;1)"
                else "system.cnf invalid"
            )
            BootChecklistRow(
                ready = hasValidNames,
                isCritical = false,
                text = if (hasValidNames) "names.txt ready (2,048 B)"
                else "names.txt has validation errors"
            )
            BootChecklistRow(
                ready = validStrCount > 0,
                isCritical = false,
                text = if (validStrCount > 0) "$validStrCount valid STR movie slot(s) assigned"
                else "No STR movie slots assigned yet (0.str–9.str)"
            )
            BootChecklistRow(
                ready = hasInfoData,
                isCritical = false,
                isOptional = true,
                text = if (hasInfoData) "${state.region.infoDataFileName} loaded (LBA 0..15)"
                else "${state.region.infoDataFileName} not supplied (optional for OpenBIOS/HLE; required for real Sony BIOS logo)"
            )
        }
    }
}

@Composable
private fun BootChecklistRow(
    ready: Boolean,
    isCritical: Boolean,
    isOptional: Boolean = false,
    text: String
) {
    val icon = when {
        ready -> Icons.Default.CheckCircle
        isOptional -> Icons.Default.Info
        else -> Icons.Default.Warning
    }
    val tint = when {
        ready -> MaterialTheme.colorScheme.tertiary
        isOptional -> MaterialTheme.colorScheme.onSurfaceVariant
        isCritical -> MaterialTheme.colorScheme.error
        else -> MaterialTheme.colorScheme.secondary
    }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Icon(
            imageVector = icon,
            contentDescription = if (ready) "Ready" else if (isOptional) "Optional" else "Attention required",
            tint = tint,
            modifier = Modifier.size(15.dp)
        )
        Spacer(modifier = Modifier.width(6.dp))
        Text(
            text = text,
            style = MaterialTheme.typography.bodySmall,
            color = if (!ready && isCritical) MaterialTheme.colorScheme.onErrorContainer
            else MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}

@Composable
fun PimpEmulatorTestingCard(region: PimpRegion) {
    Card(
        modifier = Modifier
            .fillMaxWidth()
            .testTag("pimp_emulator_card"),
        colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    ) {
        Column(modifier = Modifier.padding(16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Default.Games, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
                Spacer(modifier = Modifier.width(8.dp))
                Text("Test with PS1 Emulator", style = MaterialTheme.typography.titleMedium)
            }
            Spacer(modifier = Modifier.height(6.dp))
            Text(
                text = "Load the exported PiMP_Movie_Disc/movie.cue (paired with movie.bin) in Mednafen, PCSX-Redux (MIT OpenBIOS), or DuckStation. " +
                    "On Android devices, emulator playback is run externally — this app does not claim automated in-app PS1 execution.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Spacer(modifier = Modifier.height(8.dp))
            Surface(
                color = MaterialTheme.colorScheme.surfaceVariant,
                shape = MaterialTheme.shapes.small,
                modifier = Modifier.fillMaxWidth()
            ) {
                Text(
                    text = "CI Test Script (host / GitHub Actions):\n" +
                        "tests/pimp/pimp-disc-test.sh --region ${region.id}\n" +
                        "Original Player Controls (from PiMP v0.1.9B):\n" +
                        "Up/Down: Select • X: Play • O: Stop • L1: 16/24-bit\n" +
                        "L2: Borders • R1/R2: Volume • SELECT: Res • TRI: Debug",
                    style = MaterialTheme.typography.labelMedium,
                    fontFamily = FontFamily.Monospace,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(10.dp)
                )
            }
        }
    }
}
