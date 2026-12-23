package com.csj486.psxencoderandroidv1.pimp

import android.app.Application
import android.net.Uri
import android.provider.DocumentsContract
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.csj486.psxencoderandroidv1.data.SafFileHelper
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import java.io.File

data class PimpUiState(
    val region: PimpRegion = PimpRegion.USA,
    val imageFormat: PimpImageFormat = PimpImageFormat.BIN_CUE_MODE2_2352,
    val volumeIdentifier: String = PimpConstants.DEFAULT_VOLUME_ID,
    val dataPreparer: String = PimpConstants.DEFAULT_DATA_PREPARER,
    val includeManifest: Boolean = true,
    val includeEmptyPlaceholderSlots: Boolean = true,
    val systemCnfText: String = PimpConstants.DEFAULT_SYSTEM_CNF_BODY,
    val slots: List<PimpMovieSlot> = (0 until PimpConstants.SLOT_COUNT).map { PimpMovieSlot(slotIndex = it) },
    val namesDoc: PimpNamesDocument = PimpNamesDocument.createDefault(),
    val namesIssues: List<PimpValidationIssue> = emptyList(),
    val exeInfo: PimpExeInfo? = null,
    val infoData: PimpInfoDataState? = null,
    val outputTreeUri: Uri? = null,
    val buildStatus: PimpBuildStatus = PimpBuildStatus.Idle,
    val standaloneValidation: PimpDiscValidationReport? = null,
    val activeSlotForImport: Int? = null,
    val statusLog: List<String> = listOf(
        "[ready] PiMP Movie Disc Builder ready. Import 0.str–9.str, edit names.txt, and select a region."
    )
)

class PimpViewModel(application: Application) : AndroidViewModel(application) {

    private val _state = MutableStateFlow(PimpUiState())
    val state: StateFlow<PimpUiState> = _state.asStateFlow()

    private fun pimpWorkDir(): File {
        val ctx = getApplication<Application>()
        return File(ctx.filesDir, "pimp_workspace").apply { mkdirs() }
    }

    private fun pimpSlotDir(): File = File(pimpWorkDir(), "slots").apply { mkdirs() }

    private fun appendLog(line: String) {
        _state.update { s ->
            s.copy(statusLog = (s.statusLog + line).takeLast(40))
        }
    }

    fun selectRegion(region: PimpRegion) {
        _state.update { s ->
            val updatedExe = s.exeInfo?.let { exe ->
                val f = File(exe.localCachePath)
                if (f.exists()) PimpValidator.inspectPsxExe(f, region) else exe
            }
            val updatedInfo = s.infoData?.let { info ->
                val f = File(info.localCachePath)
                if (f.exists()) PimpValidator.validateInfoData(f, region) else info
            }
            s.copy(
                region = region,
                exeInfo = updatedExe,
                infoData = updatedInfo
            )
        }
        appendLog("[region] Selected ${region.displayName} (${region.ctiFileName}, ${region.referenceExeName}, ${region.infoDataFileName}).")
    }

    fun selectImageFormat(format: PimpImageFormat) {
        _state.update { it.copy(imageFormat = format) }
        appendLog("[format] Disc output set to ${format.displayName}.")
    }

    fun updateVolumeId(value: String) {
        val clean = value.uppercase().filter { it.code in 0x20..0x7E }.take(32)
        _state.update { it.copy(volumeIdentifier = clean) }
    }

    fun updateDataPreparer(value: String) {
        val clean = value.uppercase().filter { it.code in 0x20..0x7E }.take(32)
        _state.update { it.copy(dataPreparer = clean) }
    }

    fun setIncludeManifest(enabled: Boolean) {
        _state.update { it.copy(includeManifest = enabled) }
    }

    fun setIncludeEmptyPlaceholderSlots(enabled: Boolean) {
        _state.update { it.copy(includeEmptyPlaceholderSlots = enabled) }
    }

    fun updateSlotTitle(slotIndex: Int, rawInput: String) {
        if (slotIndex !in 0 until PimpConstants.SLOT_COUNT) return
        val sanitized = PimpNamesDocument.sanitizeName(rawInput)
        _state.update { s ->
            val newDoc = s.namesDoc.withSlotName(slotIndex, sanitized)
            val newSlots = s.slots.map {
                if (it.slotIndex == slotIndex) it.copy(displayTitle = sanitized) else it
            }
            s.copy(
                namesDoc = newDoc,
                namesIssues = newDoc.validate(),
                slots = newSlots
            )
        }
    }

    fun normalizeNamesReservedBytes() {
        _state.update { s ->
            val normalized = s.namesDoc.normalizeReservedBytes()
            s.copy(namesDoc = normalized, namesIssues = normalized.validate())
        }
        appendLog("[names] Normalized reserved byte before ']' to 0x00 across all 10 slots.")
    }

    fun resetNamesTemplate() {
        val fresh = PimpNamesDocument.createDefault()
        _state.update { s ->
            s.copy(
                namesDoc = fresh,
                namesIssues = fresh.validate(),
                slots = s.slots.map { it.copy(displayTitle = "") }
            )
        }
        appendLog("[names] Reset names.txt to clean 2,048-byte template.")
    }

    fun prepareSlotImport(slotIndex: Int?) {
        _state.update { it.copy(activeSlotForImport = slotIndex) }
    }

    fun importStrIntoSlot(slotIndex: Int, uri: Uri) {
        if (slotIndex !in 0 until PimpConstants.SLOT_COUNT) return
        viewModelScope.launch(Dispatchers.IO) {
            importStrInternal(slotIndex, uri)
        }
    }

    fun importMultipleStrs(uris: List<Uri>) {
        if (uris.isEmpty()) return
        viewModelScope.launch(Dispatchers.IO) {
            val currentSlots = _state.value.slots
            var cursor = 0
            for (uri in uris) {
                // First fill unassigned slots, otherwise overwrite sequentially up to slot 9
                val emptyIdx = currentSlots.indices.firstOrNull { idx ->
                    idx >= cursor && !_state.value.slots[idx].isAssigned
                }
                val target = emptyIdx ?: cursor
                if (target >= PimpConstants.SLOT_COUNT) {
                    appendLog("[warn] All 10 slots (0.str–9.str) are full; skipped extra file.")
                    break
                }
                importStrInternal(target, uri)
                cursor = target + 1
            }
        }
    }

    private fun importStrInternal(slotIndex: Int, uri: Uri) {
        val ctx = getApplication<Application>()
        try {
            val meta = SafFileHelper.queryMeta(ctx.contentResolver, uri)
            val dest = File(pimpSlotDir(), "slot_$slotIndex.str")
            SafFileHelper.copyUriToTempFile(
                contentResolver = ctx.contentResolver,
                uri = uri,
                destFile = dest,
                expectedSizeBytes = meta.sizeBytes,
                isCancelled = { false },
                onProgress = { _, _ -> }
            )
            val probe = PimpValidator.probeStrFile(dest, computeHash = true)
            _state.update { s ->
                val updated = s.slots.map { slot ->
                    if (slot.slotIndex == slotIndex) {
                        slot.copy(
                            uri = uri,
                            sourceFileName = meta.displayName,
                            localCachePath = dest.absolutePath,
                            sizeBytes = dest.length(),
                            probe = probe
                        )
                    } else slot
                }
                s.copy(slots = updated, activeSlotForImport = null)
            }
            appendLog("[slot $slotIndex] Imported '${meta.displayName}' -> ${PimpConstants.slotFileName(slotIndex)} (${probe.kind.label}, ${dest.length()} B).")
        } catch (t: Throwable) {
            appendLog("[error] Failed importing slot $slotIndex: ${t.message}")
        }
    }

    fun clearSlot(slotIndex: Int) {
        if (slotIndex !in 0 until PimpConstants.SLOT_COUNT) return
        val oldPath = _state.value.slots[slotIndex].localCachePath
        if (oldPath != null) {
            runCatching { File(oldPath).delete() }
        }
        _state.update { s ->
            val updated = s.slots.map { slot ->
                if (slot.slotIndex == slotIndex) {
                    PimpMovieSlot(slotIndex = slotIndex, displayTitle = slot.displayTitle)
                } else slot
            }
            s.copy(slots = updated)
        }
        appendLog("[slot $slotIndex] Cleared ${PimpConstants.slotFileName(slotIndex)}.")
    }

    fun importNamesTxt(uri: Uri) {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            try {
                val bytes = ctx.contentResolver.openInputStream(uri)?.use { it.readBytes() }
                    ?: error("Unable to open names.txt URI")
                val parsed = PimpNamesDocument.parse(bytes)
                parsed.onSuccess { doc ->
                    val issues = doc.validate()
                    _state.update { s ->
                        s.copy(
                            namesDoc = doc,
                            namesIssues = issues,
                            slots = s.slots.map { it.copy(displayTitle = doc.getSlotName(it.slotIndex)) }
                        )
                    }
                    appendLog("[names] Imported 2,048-byte names.txt (${issues.size} warning/info item(s)).")
                }.onFailure { err ->
                    appendLog("[error] names.txt rejected: ${err.message}")
                }
            } catch (t: Throwable) {
                appendLog("[error] Failed reading names.txt: ${t.message}")
            }
        }
    }

    fun exportNamesTxt(destUri: Uri) {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            try {
                val bytes = _state.value.namesDoc.toBytes()
                ctx.contentResolver.openOutputStream(destUri)?.use { os ->
                    os.write(bytes)
                    os.flush()
                } ?: error("Could not open destination URI")
                appendLog("[names] Exported names.txt (${bytes.size} B).")
            } catch (t: Throwable) {
                appendLog("[error] Failed exporting names.txt: ${t.message}")
            }
        }
    }

    fun importPlayerExe(uri: Uri) {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            try {
                val meta = SafFileHelper.queryMeta(ctx.contentResolver, uri)
                val dest = File(pimpWorkDir(), "PSX.EXE")
                SafFileHelper.copyUriToTempFile(ctx.contentResolver, uri, dest, meta.sizeBytes, { false }, { _, _ -> })
                val info = PimpValidator.inspectPsxExe(dest, _state.value.region)
                    .copy(sourceFileName = meta.displayName)
                _state.update { it.copy(exeInfo = info) }
                if (info.isValidPsxExe) {
                    appendLog("[exe] Imported PS-X EXE '${meta.displayName}' (PC=0x${info.pc0.toString(16)}, ${info.sizeBytes} B).")
                } else {
                    appendLog("[error] Player EXE '${meta.displayName}' invalid: ${info.issues.firstOrNull()?.message}")
                }
            } catch (t: Throwable) {
                appendLog("[error] Failed importing PSX.EXE: ${t.message}")
            }
        }
    }

    fun clearPlayerExe() {
        _state.value.exeInfo?.localCachePath?.let { runCatching { File(it).delete() } }
        _state.update { it.copy(exeInfo = null) }
        appendLog("[exe] Removed user-supplied PSX.EXE.")
    }

    fun importInfoData(uri: Uri) {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            try {
                val meta = SafFileHelper.queryMeta(ctx.contentResolver, uri)
                val dest = File(pimpWorkDir(), _state.value.region.infoDataFileName)
                SafFileHelper.copyUriToTempFile(ctx.contentResolver, uri, dest, meta.sizeBytes, { false }, { _, _ -> })
                val infoState = PimpValidator.validateInfoData(dest, _state.value.region)
                    .copy(sourceFileName = meta.displayName)
                _state.update { it.copy(infoData = infoState) }
                if (infoState.isValid) {
                    val matchNote = if (infoState.matchesSelectedRegionHash) "SHA-256 matches reference" else "custom hash"
                    appendLog("[info] Imported '${meta.displayName}' (${infoState.sizeBytes} B, $matchNote).")
                } else {
                    appendLog("[error] info*.dat rejected: ${infoState.issues.firstOrNull()?.message}")
                }
            } catch (t: Throwable) {
                appendLog("[error] Failed importing info*.dat: ${t.message}")
            }
        }
    }

    fun clearInfoData() {
        _state.value.infoData?.localCachePath?.let { runCatching { File(it).delete() } }
        _state.update { it.copy(infoData = null) }
        appendLog("[info] Removed optional regional info*.dat.")
    }

    fun setOutputTreeUri(uri: Uri?) {
        _state.update { it.copy(outputTreeUri = uri) }
        if (uri != null) {
            appendLog("[saf] Output folder selected for PiMP_Movie_Disc export.")
        }
    }

    fun buildMovieDisc() {
        if (_state.value.buildStatus is PimpBuildStatus.Running) return
        val snapshot = _state.value
        val options = PimpDiscBuildOptions(
            region = snapshot.region,
            imageFormat = snapshot.imageFormat,
            volumeIdentifier = snapshot.volumeIdentifier.ifBlank { PimpConstants.DEFAULT_VOLUME_ID },
            dataPreparer = snapshot.dataPreparer.ifBlank { PimpConstants.DEFAULT_DATA_PREPARER },
            includeManifest = snapshot.includeManifest,
            includeEmptyPlaceholderSlots = snapshot.includeEmptyPlaceholderSlots
        )

        _state.update { it.copy(buildStatus = PimpBuildStatus.Running("Preparing disc layout…", 2)) }
        appendLog("[build] Starting ${options.imageFormat.displayName} build for ${options.region.displayName}…")

        viewModelScope.launch(Dispatchers.IO) {
            try {
                val ctx = getApplication<Application>()
                val outDir = File(ctx.getExternalFilesDir(null) ?: ctx.filesDir, PimpConstants.DEFAULT_DISC_DIR_NAME)
                val result = PimpDiscAuthor.buildDisc(
                    outputDir = outDir,
                    options = options,
                    namesDoc = snapshot.namesDoc,
                    systemCnfText = snapshot.systemCnfText,
                    exeInfo = snapshot.exeInfo,
                    infoData = snapshot.infoData,
                    slots = snapshot.slots,
                    onProgress = { stage, pct ->
                        _state.update { it.copy(buildStatus = PimpBuildStatus.Running(stage, pct)) }
                    }
                )

                var exportedToSaf = false
                val treeUri = snapshot.outputTreeUri
                if (result.success && treeUri != null) {
                    _state.update { it.copy(buildStatus = PimpBuildStatus.Running("Exporting to PiMP_Movie_Disc via SAF…", 95)) }
                    exportedToSaf = exportDiscDirectoryToSaf(treeUri, outDir, result)
                }

                val finalResult = result.copy(exportedToSafTree = exportedToSaf)
                _state.update {
                    it.copy(
                        buildStatus = PimpBuildStatus.Completed(finalResult),
                        standaloneValidation = finalResult.validation
                    )
                }
                val missingExe = finalResult.issues.any { it.code == "BOOT_MISSING_PSX_EXE" }
                appendLog(
                    when {
                        !finalResult.success -> "[error] ${finalResult.summary}"
                        missingExe -> "[warn] ${finalResult.summary}"
                        else -> "[ok] ${finalResult.summary}"
                    }
                )
                if (exportedToSaf) {
                    appendLog("[saf] Exported disc files to PiMP_Movie_Disc/ in selected folder (replaced any previous files).")
                }
            } catch (t: Throwable) {
                val msg = t.message ?: "Unexpected disc authoring failure"
                _state.update { it.copy(buildStatus = PimpBuildStatus.Failed(msg)) }
                appendLog("[error] $msg")
            }
        }
    }

    private fun findChildDocument(
        cr: android.content.ContentResolver,
        treeUri: Uri,
        parentDocId: String,
        displayName: String
    ): Pair<Uri, String>? {
        val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocId)
        val projection = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE
        )
        cr.query(childrenUri, projection, null, null, null)?.use { cursor ->
            val idIdx = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
            val nameIdx = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
            val mimeIdx = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_MIME_TYPE)
            while (cursor.moveToNext()) {
                val name = if (nameIdx >= 0 && !cursor.isNull(nameIdx)) cursor.getString(nameIdx) else continue
                if (name == displayName && idIdx >= 0 && !cursor.isNull(idIdx)) {
                    val childId = cursor.getString(idIdx)
                    val mime = if (mimeIdx >= 0 && !cursor.isNull(mimeIdx)) cursor.getString(mimeIdx) else ""
                    val childUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId)
                    return childUri to mime
                }
            }
        }
        return null
    }

    private fun exportDiscDirectoryToSaf(treeUri: Uri, outDir: File, result: PimpDiscBuildResult): Boolean {
        val ctx = getApplication<Application>()
        return runCatching {
            val cr = ctx.contentResolver
            val parentId = DocumentsContract.getTreeDocumentId(treeUri)
            val parentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentId)

            val existingDir = findChildDocument(cr, treeUri, parentId, PimpConstants.DEFAULT_DISC_DIR_NAME)
                ?.takeIf { (_, mime) -> mime == DocumentsContract.Document.MIME_TYPE_DIR }
                ?.first
            val subDirUri = existingDir ?: DocumentsContract.createDocument(
                cr,
                parentUri,
                DocumentsContract.Document.MIME_TYPE_DIR,
                PimpConstants.DEFAULT_DISC_DIR_NAME
            ) ?: parentUri
            val subDirDocId = DocumentsContract.getDocumentId(subDirUri)

            val filesToCopy = listOfNotNull(
                result.imageFilePath?.let { File(it) },
                result.cueFilePath?.let { File(it) },
                result.namesFilePath?.let { File(it) },
                result.systemCnfFilePath?.let { File(it) },
                result.manifestFilePath?.let { File(it) }
            ).filter { it.exists() }

            for (f in filesToCopy) {
                val mimeType = when (f.extension.lowercase()) {
                    "cue", "txt", "cnf" -> "text/plain"
                    else -> "application/octet-stream"
                }
                val existing = findChildDocument(cr, treeUri, subDirDocId, f.name)
                    ?.takeIf { (_, mime) -> mime != DocumentsContract.Document.MIME_TYPE_DIR }
                    ?.first
                var targetUri: Uri? = null
                if (existing != null) {
                    val deleted = runCatching { DocumentsContract.deleteDocument(cr, existing) }.getOrDefault(false)
                    if (!deleted) {
                        // Fall back to truncating and overwriting the existing document in place
                        cr.openFileDescriptor(existing, "wt")?.use { pfd ->
                            java.io.FileInputStream(f).use { input ->
                                java.io.FileOutputStream(pfd.fileDescriptor).use { output ->
                                    input.copyTo(output, bufferSize = 256 * 1024)
                                    output.flush()
                                    pfd.fileDescriptor.sync()
                                }
                            }
                        } ?: error("Could not overwrite existing SAF document: ${f.name}")
                        continue
                    }
                }
                targetUri = DocumentsContract.createDocument(cr, subDirUri, mimeType, f.name)
                if (targetUri != null) {
                    SafFileHelper.copyTempFileToSaf(cr, f, targetUri, { false }, { _, _ -> })
                }
            }
            true
        }.getOrElse { err ->
            appendLog("[warn] SAF export failed: ${err.message}")
            false
        }
    }

    fun validateExistingImage(uri: Uri) {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            val tmp = File(SafFileHelper.tempWorkDir(ctx), "pimp_validate.bin")
            try {
                val meta = SafFileHelper.queryMeta(ctx.contentResolver, uri)
                SafFileHelper.copyUriToTempFile(ctx.contentResolver, uri, tmp, meta.sizeBytes, { false }, { _, _ -> })
                val expectedFmt = if (meta.displayName.endsWith(".iso", ignoreCase = true)) {
                    PimpImageFormat.ISO_2048
                } else {
                    PimpImageFormat.BIN_CUE_MODE2_2352
                }
                val report = PimpDiscAuthor.validateDiscImage(tmp, cueFile = null, expectedFormat = expectedFmt)
                    .copy(imageFileName = meta.displayName)
                _state.update { it.copy(standaloneValidation = report) }
                appendLog(
                    "[validate] ${meta.displayName}: ${if (report.passed) "PASSED" else "FAILED"} " +
                        "(${report.totalSectors} sectors, syncErr=${report.syncErrors}, edcErr=${report.edcErrors})."
                )
            } catch (t: Throwable) {
                appendLog("[error] Failed validating disc image: ${t.message}")
            } finally {
                tmp.delete()
            }
        }
    }
}
