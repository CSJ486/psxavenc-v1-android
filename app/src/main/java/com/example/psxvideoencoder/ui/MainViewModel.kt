package com.example.psxvideoencoder.ui

import android.app.Application
import android.net.Uri
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.example.psxvideoencoder.data.BatchItem
import com.example.psxvideoencoder.data.BatchItemStatus
import com.example.psxvideoencoder.data.EncodePlanDefaults
import com.example.psxvideoencoder.data.FileNaming
import com.example.psxvideoencoder.data.PsxFormat
import com.example.psxvideoencoder.data.SafFileHelper
import com.example.psxvideoencoder.nativebridge.EncodeOptions
import com.example.psxvideoencoder.nativebridge.NativePsxAvEnc
import com.example.psxvideoencoder.nativebridge.NativeStatus
import com.example.psxvideoencoder.nativebridge.ProbeInfo
import com.example.psxvideoencoder.nativebridge.ValidationPlan
import com.example.psxvideoencoder.nativebridge.VerifyParams
import com.example.psxvideoencoder.nativebridge.VerifyReport
import com.example.psxvideoencoder.service.EncodeJobStore
import com.example.psxvideoencoder.service.EncodeService
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.util.UUID

data class EncodeFormState(
    val options: EncodeOptions = EncodeOptions(),
    val batchItems: List<BatchItem> = emptyList(),
    val selectedItemId: String? = null,
    val batchOutputTreeUri: String? = null,
    val batchOutputTreeLabel: String = "",
    val validationPlan: ValidationPlan? = null,
    val validationError: String? = null,
    val previousCrashBanner: String? = null,
    val nativeLoaded: Boolean = NativePsxAvEnc.isLoaded,
    val nativeLoadError: String? = NativePsxAvEnc.loadError
) {
    val activeItem: BatchItem?
        get() = batchItems.firstOrNull { it.id == selectedItemId } ?: batchItems.firstOrNull()

    val canStart: Boolean
        get() = nativeLoaded &&
            batchItems.isNotEmpty() &&
            batchItems.all { !it.outputUri.isNullOrBlank() } &&
            validationError == null &&
            validationPlan != null
}

data class VerifyScreenState(
    val selectedUri: String? = null,
    val selectedFileName: String = "",
    val selectedFormat: PsxFormat = PsxFormat.STR2CD,
    val running: Boolean = false,
    val report: VerifyReport? = null,
    val errorText: String? = null
)

class MainViewModel(application: Application) : AndroidViewModel(application) {

    private val _formState = MutableStateFlow(EncodeFormState())
    val formState: StateFlow<EncodeFormState> = _formState.asStateFlow()

    private val _verifyState = MutableStateFlow(VerifyScreenState())
    val verifyState: StateFlow<VerifyScreenState> = _verifyState.asStateFlow()

    val jobState = EncodeJobStore.state
    val logs = EncodeJobStore.logs

    init {
        viewModelScope.launch(Dispatchers.IO) {
            val crashInfo = SafFileHelper.consumeCrashMarker(getApplication())
            SafFileHelper.cleanupOrphanTempFiles(getApplication())
            if (crashInfo != null) {
                _formState.value = _formState.value.copy(
                    previousCrashBanner = "The previous job ended unexpectedly ($crashInfo). Temporary files were cleaned up."
                )
            }
            revalidateCurrent()
        }

        viewModelScope.launch {
            EncodeJobStore.batchUpdates.collect { updates ->
                if (updates.isEmpty()) return@collect
                val cur = _formState.value
                val updatedList = cur.batchItems.map { item -> updates[item.id] ?: item }
                _formState.value = cur.copy(batchItems = updatedList)
            }
        }
    }

    fun dismissCrashBanner() {
        _formState.value = _formState.value.copy(previousCrashBanner = null)
    }

    fun addInputs(uris: List<Uri>, replaceQueue: Boolean) {
        if (uris.isEmpty()) return
        val app = getApplication<Application>()
        val cr = app.contentResolver
        val curFormat = PsxFormat.fromId(_formState.value.options.format)

        viewModelScope.launch {
            val added = withContext(Dispatchers.IO) {
                uris.map { uri ->
                    val meta = SafFileHelper.queryMeta(cr, uri)
                    val probeResult = probeUriInternal(uri, meta.displayName, meta.sizeBytes)
                    val outName = FileNaming.suggestOutputName(meta.displayName, curFormat)
                    val treeStr = _formState.value.batchOutputTreeUri
                    val autoOutUri = if (!treeStr.isNullOrBlank()) {
                        runCatching {
                            SafFileHelper.createDocumentInTree(cr, Uri.parse(treeStr), outName)?.toString()
                        }.getOrNull()
                    } else null

                    BatchItem(
                        id = UUID.randomUUID().toString(),
                        inputUri = uri.toString(),
                        inputDisplayName = meta.displayName,
                        inputSizeBytes = meta.sizeBytes,
                        outputUri = autoOutUri,
                        outputDisplayName = outName,
                        probeInfo = probeResult.first,
                        probeError = probeResult.second,
                        status = BatchItemStatus.PENDING
                    )
                }
            }

            val existing = if (replaceQueue) emptyList() else _formState.value.batchItems
            val merged = existing + added
            val active = merged.firstOrNull { it.id == _formState.value.selectedItemId } ?: merged.firstOrNull()
            val updatedOptions = if (replaceQueue || existing.isEmpty()) {
                EncodePlanDefaults.applyProbeDefaults(_formState.value.options, active?.probeInfo)
            } else {
                _formState.value.options
            }
            _formState.value = _formState.value.copy(
                batchItems = merged,
                selectedItemId = active?.id,
                options = updatedOptions
            )
            revalidateCurrent()
        }
    }

    fun selectBatchItem(itemId: String) {
        _formState.value = _formState.value.copy(selectedItemId = itemId)
        revalidateCurrent()
    }

    fun removeBatchItem(itemId: String) {
        val next = _formState.value.batchItems.filterNot { it.id == itemId }
        val nextSelected = if (_formState.value.selectedItemId == itemId) next.firstOrNull()?.id else _formState.value.selectedItemId
        _formState.value = _formState.value.copy(batchItems = next, selectedItemId = nextSelected)
        revalidateCurrent()
    }

    fun clearBatchQueue() {
        _formState.value = _formState.value.copy(batchItems = emptyList(), selectedItemId = null)
        revalidateCurrent()
    }

    fun assignOutputUriForItem(itemId: String, uri: Uri) {
        val cr = getApplication<Application>().contentResolver
        viewModelScope.launch {
            val meta = withContext(Dispatchers.IO) { SafFileHelper.queryMeta(cr, uri) }
            val next = _formState.value.batchItems.map { item ->
                if (item.id == itemId) {
                    item.copy(
                        outputUri = uri.toString(),
                        outputDisplayName = meta.displayName,
                        status = BatchItemStatus.PENDING,
                        message = ""
                    )
                } else item
            }
            _formState.value = _formState.value.copy(batchItems = next)
        }
    }

    fun assignBatchOutputTree(treeUri: Uri) {
        val cr = getApplication<Application>().contentResolver
        val cur = _formState.value
        val fmt = PsxFormat.fromId(cur.options.format)
        viewModelScope.launch {
            val updatedItems = withContext(Dispatchers.IO) {
                cur.batchItems.map { item ->
                    val suggested = FileNaming.suggestOutputName(item.inputDisplayName, fmt)
                    val created = runCatching {
                        SafFileHelper.createDocumentInTree(cr, treeUri, suggested)?.toString()
                    }.getOrNull()
                    if (created != null) {
                        item.copy(
                            outputUri = created,
                            outputDisplayName = suggested,
                            status = BatchItemStatus.PENDING,
                            message = ""
                        )
                    } else {
                        item
                    }
                }
            }
            _formState.value = _formState.value.copy(
                batchOutputTreeUri = treeUri.toString(),
                batchOutputTreeLabel = treeUri.lastPathSegment ?: treeUri.toString(),
                batchItems = updatedItems
            )
        }
    }

    fun updateOptions(mutator: (EncodeOptions) -> Unit) {
        val cur = _formState.value
        val prevFormat = cur.options.format
        val nextOpt = cur.options.copyOf().apply(mutator)
        var nextItems = cur.batchItems

        if (nextOpt.format != prevFormat) {
            val newFmt = PsxFormat.fromId(nextOpt.format)
            if (newFmt == PsxFormat.SPU || newFmt == PsxFormat.VAG) {
                nextOpt.bitsPerSample = 4
                nextOpt.channels = 1
                nextOpt.interleave = 0
            } else if (newFmt == PsxFormat.SPUI || newFmt == PsxFormat.VAGI) {
                nextOpt.bitsPerSample = 4
                if (nextOpt.interleave < 16) nextOpt.interleave = 2048
            } else if (newFmt.isXaFamily) {
                if (nextOpt.frequency != 18900 && nextOpt.frequency != 37800) {
                    nextOpt.frequency = 37800
                }
                nextOpt.channels = EncodePlanDefaults.computeDefaultChannels(cur.activeItem?.probeInfo, newFmt)
                nextOpt.loop = false
            } else if (newFmt.isSbs) {
                if (nextOpt.alignment < 256) nextOpt.alignment = 2048
                nextOpt.loop = false
            }
            nextItems = cur.batchItems.map { item ->
                item.copy(outputDisplayName = FileNaming.suggestOutputName(item.inputDisplayName, newFmt))
            }
        }

        _formState.value = cur.copy(options = nextOpt, batchItems = nextItems)
        revalidateCurrent()
    }

    fun startEncode() {
        val cur = _formState.value
        if (!cur.canStart || jobState.value.running) return
        val resetItems = cur.batchItems.map {
            it.copy(status = BatchItemStatus.PENDING, result = null, verifyReport = null, message = "")
        }
        _formState.value = cur.copy(batchItems = resetItems)
        EncodeService.startBatch(getApplication(), resetItems, cur.options)
    }

    fun startSelfTest() {
        if (jobState.value.running) return
        EncodeService.startSelfTest(getApplication())
    }

    fun cancelActiveJob() {
        EncodeService.cancelJob(getApplication())
    }

    fun selectVerifyInput(uri: Uri) {
        val cr = getApplication<Application>().contentResolver
        viewModelScope.launch {
            val meta = withContext(Dispatchers.IO) { SafFileHelper.queryMeta(cr, uri) }
            val inferred = FileNaming.inferVerifyFormatFromName(meta.displayName)
            _verifyState.value = VerifyScreenState(
                selectedUri = uri.toString(),
                selectedFileName = meta.displayName,
                selectedFormat = inferred
            )
            runVerifySelected()
        }
    }

    fun setVerifyFormat(format: PsxFormat) {
        _verifyState.value = _verifyState.value.copy(selectedFormat = format)
    }

    fun runVerifySelected() {
        val st = _verifyState.value
        val uriStr = st.selectedUri ?: return
        if (!NativePsxAvEnc.isLoaded) {
            _verifyState.value = st.copy(errorText = NativePsxAvEnc.loadError ?: "Native library unavailable")
            return
        }
        _verifyState.value = st.copy(running = true, errorText = null, report = null)
        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                verifyUriInternal(Uri.parse(uriStr), st.selectedFormat, null)
            }
            _verifyState.value = _verifyState.value.copy(
                running = false,
                report = outcome.first,
                errorText = outcome.second
            )
        }
    }

    fun verifyLastEncodedOutput() {
        val js = jobState.value
        val uriStr = js.lastOutputUri ?: return
        val fmt = PsxFormat.fromId(js.lastFormatId)
        val opt = js.activeOptions
        val res = js.lastResult
        val params = if (opt != null && res != null) {
            VerifyParams(
                expectedWidth = res.finalWidth,
                expectedHeight = res.finalHeight,
                expectedFpsNum = opt.videoFpsNum,
                expectedFpsDen = opt.videoFpsDen,
                expectedFrequency = opt.frequency,
                expectedChannels = opt.channels,
                expectedBitsPerSample = opt.bitsPerSample,
                expectedFileNumber = opt.fileNumber,
                expectedChannelNumber = opt.channelNumber,
                expectedCdSpeed = opt.cdSpeed,
                expectedAlignment = opt.alignment,
                expectedInterleave = opt.interleave,
                expectedLoop = opt.loop,
                expectedFramesEncoded = res.framesEncoded,
                timeProportionalAudio = opt.timeProportionalAudio
            )
        } else null

        _verifyState.value = VerifyScreenState(
            selectedUri = uriStr,
            selectedFileName = js.lastOutputFileName ?: "output",
            selectedFormat = fmt,
            running = true
        )
        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                verifyUriInternal(Uri.parse(uriStr), fmt, params)
            }
            _verifyState.value = _verifyState.value.copy(
                running = false,
                report = outcome.first,
                errorText = outcome.second
            )
        }
    }

    fun readNativeBuildInfo(): String {
        val res = NativePsxAvEnc.safeBuildInfo()
        return res.getOrElse { err ->
            "Native library not loaded in this APK.\nReason: ${err.message ?: "UnsatisfiedLinkError"}\nBuild FFmpeg per ABI with tools/build-ffmpeg-android.sh and compile with -PforceNativeBuild=true."
        }
    }

    private fun revalidateCurrent() {
        val cur = _formState.value
        if (!cur.nativeLoaded) {
            _formState.value = cur.copy(
                validationPlan = null,
                validationError = cur.nativeLoadError ?: "Native library libpsxavenc.so is not loaded."
            )
            return
        }
        val activeProbe = cur.activeItem?.probeInfo
        val out = NativePsxAvEnc.safeValidate(cur.options, activeProbe)
        if (out.statusCode == NativeStatus.OK.code && out.plan != null) {
            _formState.value = cur.copy(validationPlan = out.plan, validationError = null)
        } else {
            _formState.value = cur.copy(
                validationPlan = null,
                validationError = out.error?.message ?: "Validation failed (${out.statusName})"
            )
        }
    }

    private fun probeUriInternal(uri: Uri, displayName: String, sizeBytes: Long): Pair<ProbeInfo?, String?> {
        if (!NativePsxAvEnc.isLoaded) {
            return null to (NativePsxAvEnc.loadError ?: "Native library not loaded")
        }
        val cr = getApplication<Application>().contentResolver
        return try {
            val outcome = cr.openFileDescriptor(uri, "r")?.use { pfd ->
                NativePsxAvEnc.safeProbe(pfd.fd, displayName)
            }
            if (outcome != null && outcome.statusCode == NativeStatus.OK.code && outcome.probe != null) {
                outcome.probe to null
            } else if (outcome != null && (outcome.error?.ffmpegText?.contains("seek", true) == true || outcome.error?.message?.contains("seek", true) == true)) {
                val tmp = File(SafFileHelper.tempWorkDir(getApplication()), "probe_${System.nanoTime()}")
                try {
                    SafFileHelper.copyUriToTempFile(cr, uri, tmp, sizeBytes, { false }, { _, _ -> })
                    val out2 = android.os.ParcelFileDescriptor.open(tmp, android.os.ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                        NativePsxAvEnc.safeProbe(pfd.fd, displayName)
                    }
                    if (out2.statusCode == NativeStatus.OK.code && out2.probe != null) {
                        out2.probe to null
                    } else {
                        null to (out2.error?.formatSummary() ?: out2.statusName)
                    }
                } finally {
                    tmp.delete()
                }
            } else {
                null to (outcome?.error?.formatSummary() ?: "Could not open file descriptor")
            }
        } catch (e: Exception) {
            null to (e.message ?: e::class.java.simpleName)
        }
    }

    private fun verifyUriInternal(uri: Uri, format: PsxFormat, params: VerifyParams?): Pair<VerifyReport?, String?> {
        val cr = getApplication<Application>().contentResolver
        return try {
            val outcome = cr.openFileDescriptor(uri, "r")?.use { pfd ->
                NativePsxAvEnc.safeVerify(pfd.fd, format.id, params)
            }
            if (outcome == null) {
                null to "Could not open descriptor for verification"
            } else if (outcome.statusCode == NativeStatus.OK.code && outcome.report != null) {
                outcome.report to null
            } else {
                null to (outcome.error?.formatSummary() ?: outcome.statusName)
            }
        } catch (e: Exception) {
            null to (e.message ?: e::class.java.simpleName)
        }
    }
}
