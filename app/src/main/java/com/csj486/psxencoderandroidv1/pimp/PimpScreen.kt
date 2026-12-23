package com.csj486.psxencoderandroidv1.pimp

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Album
import androidx.compose.material.icons.filled.Terminal
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PimpScreen(viewModel: PimpViewModel) {
    val state by viewModel.state.collectAsStateWithLifecycle()

    val pickSingleStr = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        val slot = state.activeSlotForImport
        if (uri != null && slot != null) {
            viewModel.importStrIntoSlot(slot, uri)
        } else {
            viewModel.prepareSlotImport(null)
        }
    }

    val pickMultipleStr = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) {
            viewModel.importMultipleStrs(uris)
        }
    }

    val pickNamesTxt = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) viewModel.importNamesTxt(uri)
    }

    val exportNamesTxt = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri ->
        if (uri != null) viewModel.exportNamesTxt(uri)
    }

    val pickPlayerExe = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) viewModel.importPlayerExe(uri)
    }

    val pickInfoData = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) viewModel.importInfoData(uri)
    }

    val pickOutputTree = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) viewModel.setOutputTreeUri(uri)
    }

    val pickValidateImage = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) viewModel.validateExistingImage(uri)
    }

    val scrollState = rememberScrollState()

    Column(
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
            .verticalScroll(scrollState)
            .padding(horizontal = 16.dp, vertical = 14.dp)
            .testTag("pimp_screen_root"),
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .widthIn(max = 720.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            // Hero Header Card: Create Movie Disc
            Card(
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pimp_header_card"),
                colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.primaryContainer),
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.35f))
            ) {
                Column(modifier = Modifier.padding(16.dp)) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Icon(
                            imageVector = Icons.Default.Album,
                            contentDescription = "PiMP disc icon",
                            tint = MaterialTheme.colorScheme.onPrimaryContainer,
                            modifier = Modifier.size(28.dp)
                        )
                        Spacer(modifier = Modifier.width(10.dp))
                        Column {
                            Text(
                                text = "PiMP — Movie Disc Builder",
                                style = MaterialTheme.typography.headlineSmall,
                                color = MaterialTheme.colorScheme.onPrimaryContainer
                            )
                            Text(
                                text = "PlayStation intelligent Movie Player (v0.1.9B layout)",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = 0.85f)
                            )
                        }
                    }
                    Spacer(modifier = Modifier.height(10.dp))
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                        verticalArrangement = Arrangement.spacedBy(6.dp)
                    ) {
                        PimpStatusPill("${state.slots.count { it.isAssigned }}/10 STRs")
                        PimpStatusPill(state.region.displayName)
                        PimpStatusPill(state.imageFormat.displayName)
                        PimpStatusPill(if (state.exeInfo?.isValidPsxExe == true) "PSX.EXE Ready" else "No PSX.EXE")
                    }
                }
            }

            // Manage STR Movies (0.str - 9.str)
            PimpMovieSlotsSection(
                slots = state.slots,
                onImportMultiple = { pickMultipleStr.launch(arrayOf("*/*")) },
                onImportSingleSlot = { idx ->
                    viewModel.prepareSlotImport(idx)
                    pickSingleStr.launch(arrayOf("*/*"))
                },
                onClearSlot = { idx -> viewModel.clearSlot(idx) }
            )

            // Edit Movie Names (2,048-byte names.txt)
            PimpNamesEditorSection(
                namesDoc = state.namesDoc,
                issues = state.namesIssues,
                onSlotTitleChanged = { slot, title -> viewModel.updateSlotTitle(slot, title) },
                onImportNames = { pickNamesTxt.launch(arrayOf("text/*", "application/octet-stream", "*/*")) },
                onExportNames = { exportNamesTxt.launch(PimpConstants.DEFAULT_NAMES_TXT_NAME) },
                onNormalizeReserved = { viewModel.normalizeNamesReservedBytes() },
                onResetTemplate = { viewModel.resetNamesTemplate() }
            )

            // Select PlayStation Region
            PimpRegionSection(
                selectedRegion = state.region,
                onSelectRegion = { viewModel.selectRegion(it) }
            )

            // System Config, Player Executable, Regional info*.dat & Protection
            PimpProtectionAndAssetsSection(
                region = state.region,
                exeInfo = state.exeInfo,
                infoData = state.infoData,
                onImportExe = { pickPlayerExe.launch(arrayOf("*/*")) },
                onClearExe = { viewModel.clearPlayerExe() },
                onImportInfoData = { pickInfoData.launch(arrayOf("*/*")) },
                onClearInfoData = { viewModel.clearInfoData() }
            )

            // Disc Image Settings, Build BIN/CUE or ISO & Validate Disc Image
            PimpDiscSettingsAndBuildSection(
                state = state,
                onSelectFormat = { viewModel.selectImageFormat(it) },
                onVolumeIdChange = { viewModel.updateVolumeId(it) },
                onPreparerChange = { viewModel.updateDataPreparer(it) },
                onIncludeManifestChange = { viewModel.setIncludeManifest(it) },
                onIncludeEmptySlotsChange = { viewModel.setIncludeEmptyPlaceholderSlots(it) },
                onPickOutputFolder = { pickOutputTree.launch(null) },
                onBuildDisc = { viewModel.buildMovieDisc() },
                onValidateImage = { pickValidateImage.launch(arrayOf("*/*")) }
            )

            // Test with PS1 Emulator
            PimpEmulatorTestingCard(region = state.region)

            // Log Console
            Card(
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pimp_log_card"),
                colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceVariant),
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
            ) {
                Column(modifier = Modifier.padding(12.dp)) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Icon(
                            imageVector = Icons.Default.Terminal,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.primary,
                            modifier = Modifier.size(16.dp)
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text("PiMP Activity Log", style = MaterialTheme.typography.titleSmall)
                    }
                    Spacer(modifier = Modifier.height(6.dp))
                    Text(
                        text = state.statusLog.takeLast(12).joinToString("\n"),
                        style = MaterialTheme.typography.labelMedium,
                        fontFamily = FontFamily.Monospace,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }

            Spacer(modifier = Modifier.height(16.dp))
        }
    }
}

@Composable
private fun PimpStatusPill(label: String) {
    Surface(
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.78f),
        shape = MaterialTheme.shapes.small,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelMedium,
            color = MaterialTheme.colorScheme.onSurface,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp)
        )
    }
}
