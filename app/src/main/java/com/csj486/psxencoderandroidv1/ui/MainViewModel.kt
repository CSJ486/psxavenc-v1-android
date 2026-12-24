package com.csj486.psxencoderandroidv1.ui

import android.app.Application
import android.net.Uri
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.csj486.psxencoderandroidv1.data.BatchQueueItem
import com.csj486.psxencoderandroidv1.data.ConvertOptions
import com.csj486.psxencoderandroidv1.data.EncodeOptions
import com.csj486.psxencoderandroidv1.data.FileNaming
import com.csj486.psxencoderandroidv1.data.PsxFormat
import com.csj486.psxencoderandroidv1.data.QueueItemStatus
import com.csj486.psxencoderandroidv1.data.SafFileHelper
import com.csj486.psxencoderandroidv1.data.SampleAssetHelper
import com.csj486.psxencoderandroidv1.data.SelfTestGenerator
import com.csj486.psxencoderandroidv1.nativebridge.ConverterCaps
import com.csj486.psxencoderandroidv1.nativebridge.EncodeResult
import com.csj486.psxencoderandroidv1.nativebridge.NativeBuildInfo
import com.csj486.psxencoderandroidv1.nativebridge.NativeProgressCallback
import com.csj486.psxencoderandroidv1.nativebridge.NativePsxAvEnc
import com.csj486.psxencoderandroidv1.nativebridge.PlanResult
import com.csj486.psxencoderandroidv1.nativebridge.VerifyReport
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import java.io.File
import java.util.UUID

class MainViewModel(application: Application) : AndroidViewModel(application) {

    private val _buildInfo = MutableStateFlow(NativePsxAvEnc.safeGetBuildInfo())
    val buildInfo: StateFlow<NativeBuildInfo> = _buildInfo.asStateFlow()

    private val _converterCaps = MutableStateFlow(NativePsxAvEnc.safeGetConverterCaps())
    val converterCaps: StateFlow<ConverterCaps> = _converterCaps.asStateFlow()

    private val _selectedTab = MutableStateFlow(0)
    val selectedTab: StateFlow<Int> = _selectedTab.asStateFlow()

    private val _pendingPreviewUri = MutableStateFlow<Uri?>(null)
    val pendingPreviewUri: StateFlow<Uri?> = _pendingPreviewUri.asStateFlow()

    // Encoder state
    private val _encQueue = MutableStateFlow<List<BatchQueueItem>>(emptyList())
    val encQueue: StateFlow<List<BatchQueueItem>> = _encQueue.asStateFlow()
    private val _encOptions = MutableStateFlow(EncodeOptions())
    val encOptions: StateFlow<EncodeOptions> = _encOptions.asStateFlow()
    private val _encOutTreeUri = MutableStateFlow<Uri?>(null)
    val encOutTreeUri: StateFlow<Uri?> = _encOutTreeUri.asStateFlow()
    private val _encPlan = MutableStateFlow(NativePsxAvEnc.safeComputePlan(EncodeOptions()))
    val encPlan: StateFlow<PlanResult> = _encPlan.asStateFlow()
    private val _encRunning = MutableStateFlow(false)
    val encRunning: StateFlow<Boolean> = _encRunning.asStateFlow()
    private val _encProgress = MutableStateFlow(0)
    val encProgress: StateFlow<Int> = _encProgress.asStateFlow()
    private val _encStatus = MutableStateFlow("Idle")
    val encStatus: StateFlow<String> = _encStatus.asStateFlow()
    private val _encLog = MutableStateFlow("[ready] Select input media files and choose a target PSX format.")
    val encLog: StateFlow<String> = _encLog.asStateFlow()

    // Converter state
    private val _convQueue = MutableStateFlow<List<BatchQueueItem>>(emptyList())
    val convQueue: StateFlow<List<BatchQueueItem>> = _convQueue.asStateFlow()
    private val _convOptions = MutableStateFlow(ConvertOptions())
    val convOptions: StateFlow<ConvertOptions> = _convOptions.asStateFlow()
    private val _convOutTreeUri = MutableStateFlow<Uri?>(null)
    val convOutTreeUri: StateFlow<Uri?> = _convOutTreeUri.asStateFlow()
    private val _convRunning = MutableStateFlow(false)
    val convRunning: StateFlow<Boolean> = _convRunning.asStateFlow()
    private val _convProgress = MutableStateFlow(0)
    val convProgress: StateFlow<Int> = _convProgress.asStateFlow()
    private val _convStatus = MutableStateFlow("Idle")
    val convStatus: StateFlow<String> = _convStatus.asStateFlow()
    private val _convLog = MutableStateFlow("[ready] Add PSX media files (STR, STRCD, STRV, SBS, XA, XACD, ADP, SPU, VAG, SPUI, VAGI).")
    val convLog: StateFlow<String> = _convLog.asStateFlow()

    // Verifier state
    private val _verifyReport = MutableStateFlow<VerifyReport?>(null)
    val verifyReport: StateFlow<VerifyReport?> = _verifyReport.asStateFlow()

    private var encJob: Job? = null
    private var convJob: Job? = null

    init {
        SafFileHelper.cleanupOrphanTempFiles(application)
    }

    fun selectTab(index: Int) {
        _selectedTab.value = index.coerceIn(0, 6)
    }

    fun enqueuePreviewUri(uri: Uri) {
        _pendingPreviewUri.value = uri
        _selectedTab.value = 3
    }

    fun consumePendingPreviewUri() {
        _pendingPreviewUri.value = null
    }

    fun refreshNativeStatus() {
        _buildInfo.value = NativePsxAvEnc.safeGetBuildInfo()
        _converterCaps.value = NativePsxAvEnc.safeGetConverterCaps()
        _encPlan.value = NativePsxAvEnc.safeComputePlan(_encOptions.value)
    }

    fun updateEncodeOptions(opts: EncodeOptions) {
        _encOptions.value = opts
        _encPlan.value = NativePsxAvEnc.safeComputePlan(opts)
    }

    fun updateConvertOptions(opts: ConvertOptions) {
        _convOptions.value = opts
    }

    fun setEncOutTreeUri(uri: Uri?) {
        _encOutTreeUri.value = uri
    }

    fun setConvOutTreeUri(uri: Uri?) {
        _convOutTreeUri.value = uri
    }

    fun addEncFiles(uris: List<Uri>) {
        val ctx = getApplication<Application>()
        val additions = uris.map { uri ->
            val info = SafFileHelper.queryFileInfo(ctx, uri)
            BatchQueueItem(UUID.randomUUID().toString(), uri, info.displayName, info.sizeBytes)
        }
        _encQueue.value = _encQueue.value + additions
    }

    fun removeEncFile(id: String) {
        _encQueue.value = _encQueue.value.filterNot { it.id == id }
    }

    fun clearEncQueue() {
        if (!_encRunning.value) _encQueue.value = emptyList()
    }

    fun addConvFiles(uris: List<Uri>) {
        val ctx = getApplication<Application>()
        val additions = uris.map { uri ->
            val info = SafFileHelper.queryFileInfo(ctx, uri)
            BatchQueueItem(UUID.randomUUID().toString(), uri, info.displayName, info.sizeBytes)
        }
        _convQueue.value = _convQueue.value + additions
    }

    fun removeConvFile(id: String) {
        _convQueue.value = _convQueue.value.filterNot { it.id == id }
    }

    fun clearConvQueue() {
        if (!_convRunning.value) _convQueue.value = emptyList()
    }

    private fun appendEncLog(line: String) {
        val cur = _encLog.value
        val lines = (cur.lines() + line).takeLast(40)
        _encLog.value = lines.joinToString("\n")
    }

    private fun appendConvLog(line: String) {
        val cur = _convLog.value
        val lines = (cur.lines() + line).takeLast(40)
        _convLog.value = lines.joinToString("\n")
    }

    fun startBatchEncode() {
        if (_encRunning.value) return
        val items = _encQueue.value
        if (items.isEmpty()) {
            appendEncLog("[warn] Queue is empty. Add input files first.")
            return
        }
        val opts = _encOptions.value
        if (!opts.format.supported) {
            appendEncLog("[error] ${opts.format.cliName} is unimplemented in upstream psxavenc-adp.")
            return
        }

        _encRunning.value = true
        _encProgress.value = 0
        _encStatus.value = "Starting batch (${items.size} file(s))…"

        encJob = viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            val existingNames = mutableSetOf<String>()
            val outDir = File(ctx.cacheDir, "psx_encoded").apply { mkdirs() }

            for ((idx, item) in items.withIndex()) {
                if (!_encRunning.value) break
                updateEncItem(item.id, QueueItemStatus.RUNNING, "Encoding…")
                val outName = FileNaming.buildOutputName(item.displayName, opts.format, existingNames)
                existingNames.add(outName.lowercase())
                appendEncLog("[start] (${idx + 1}/${items.size}) ${item.displayName} -> $outName")

                val result = runSingleEncode(item, outName, opts, outDir)
                if (result.isOk) {
                    val verifyNote = if (opts.autoVerify) " (done)" else ""
                    updateEncItem(item.id, QueueItemStatus.DONE, "${FileNaming.formatBytes(result.bytesWritten)}$verifyNote")
                    appendEncLog("[ok] $outName: ${FileNaming.formatBytes(result.bytesWritten)}, ${result.framesWritten} frames/blocks in ${String.format("%.2fs", result.elapsedSec)}")
                } else {
                    val status = if (result.status == "CANCELLED") QueueItemStatus.CANCELLED else QueueItemStatus.FAILED
                    updateEncItem(item.id, status, result.message.ifBlank { result.status })
                    appendEncLog("[${result.status.lowercase()}] ${item.displayName}: ${result.message}")
                    if (status == QueueItemStatus.CANCELLED) break
                }
                _encProgress.value = (((idx + 1) * 100) / items.size).coerceIn(0, 100)
            }
            _encRunning.value = false
            _encStatus.value = "Finished"
        }
    }

    private fun runSingleEncode(item: BatchQueueItem, outName: String, opts: EncodeOptions, fallbackDir: File): EncodeResult {
        val ctx = getApplication<Application>()
        val tempIn = File(SafFileHelper.tempWorkDir(ctx), "tmp_enc_in_${item.id}")
        return try {
            ctx.contentResolver.openInputStream(item.uri)?.use { input ->
                tempIn.outputStream().use { output -> input.copyTo(output) }
            } ?: return EncodeResult("INPUT_OPEN_FAILED", "open_in", "Cannot open input URI", 0, 0, 0, 0.0, 0.0)

            val outTree = _encOutTreeUri.value
            val outFile = File(fallbackDir, outName)
            val callback = object : NativeProgressCallback {
                override fun onProgress(
                    bytesRead: Long, bytesWritten: Long, framesWritten: Long, sectorsWritten: Long,
                    avgQscale: Double, elapsedSec: Double, mediaSec: Double, totalDurationSec: Double,
                    progressPercent: Int, stage: String
                ) {
                    if (progressPercent in 0..100) _encProgress.value = progressPercent
                    _encStatus.value = "$stage | frames=$framesWritten sec=$sectorsWritten q=${String.format("%.1f", avgQscale)}"
                }

                override fun onLog(level: Int, message: String) {
                    appendEncLog(message)
                }
            }

            val inPfd = android.os.ParcelFileDescriptor.open(tempIn, android.os.ParcelFileDescriptor.MODE_READ_ONLY)
            val outPfd = android.os.ParcelFileDescriptor.open(
                outFile,
                android.os.ParcelFileDescriptor.MODE_READ_WRITE or
                    android.os.ParcelFileDescriptor.MODE_CREATE or
                    android.os.ParcelFileDescriptor.MODE_TRUNCATE
            )
            val res = inPfd.use { ip ->
                outPfd.use { op ->
                    NativePsxAvEnc.safeEncodeFd(ip.fd, op.fd, item.displayName, opts, outName, callback)
                }
            }

            if (res.isOk && outTree != null) {
                val created = SafFileHelper.createOutputFile(ctx, outTree, opts.format.mimeType, outName)
                if (created != null) {
                    ctx.contentResolver.openOutputStream(created)?.use { os ->
                        outFile.inputStream().use { ins -> ins.copyTo(os) }
                    }
                    appendEncLog("[saved] Exported to SAF folder: $outName")
                }
            }

            if (res.isOk && opts.autoVerify && NativePsxAvEnc.isLoaded) {
                val vpfd = android.os.ParcelFileDescriptor.open(outFile, android.os.ParcelFileDescriptor.MODE_READ_ONLY)
                val rep = vpfd.use {
                    NativePsxAvEnc.safeVerifyFd(it.fd, opts.format.id, opts.width, opts.height, opts.alignment, true)
                }
                _verifyReport.value = rep
                appendEncLog("[verify] ${rep.summary}")
            }
            res
        } catch (t: Throwable) {
            EncodeResult("IO_ERROR", "kotlin_io", t.message ?: "I/O failure", 0, 0, 0, 0.0, 0.0)
        } finally {
            tempIn.delete()
        }
    }

    fun cancelEncode() {
        NativePsxAvEnc.safeCancel()
        _encStatus.value = "Cancelling…"
    }

    fun startBatchConvert() {
        if (_convRunning.value) return
        val items = _convQueue.value
        if (items.isEmpty()) {
            appendConvLog("[warn] Add PSX input files first.")
            return
        }
        val opts = _convOptions.value
        _convRunning.value = true
        _convProgress.value = 0
        _convStatus.value = "Starting conversion (${items.size} file(s))…"

        convJob = viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            val existingNames = mutableSetOf<String>()
            val outDir = File(ctx.cacheDir, "psx_converted").apply { mkdirs() }

            for ((idx, item) in items.withIndex()) {
                if (!_convRunning.value) break
                updateConvItem(item.id, QueueItemStatus.RUNNING, "Converting…")
                val outName = FileNaming.buildConvertedOutputName(item.displayName, opts.container, existingNames)
                existingNames.add(outName.lowercase())
                appendConvLog("[start] (${idx + 1}/${items.size}) ${item.displayName} -> $outName")

                val res = runSingleConvert(item, outName, opts, outDir)
                if (res.isOk) {
                    updateConvItem(item.id, QueueItemStatus.DONE, FileNaming.formatBytes(res.bytesWritten))
                    appendConvLog("[ok] $outName: ${FileNaming.formatBytes(res.bytesWritten)}, ${res.framesWritten} frames in ${String.format("%.2fs", res.elapsedSec)}")
                } else {
                    val status = if (res.status == "CANCELLED") QueueItemStatus.CANCELLED else QueueItemStatus.FAILED
                    updateConvItem(item.id, status, res.message.ifBlank { res.status })
                    appendConvLog("[${res.status.lowercase()}] ${item.displayName}: ${res.message}")
                    if (status == QueueItemStatus.CANCELLED) break
                }
                _convProgress.value = (((idx + 1) * 100) / items.size).coerceIn(0, 100)
            }
            _convRunning.value = false
            _convStatus.value = "Finished"
        }
    }

    private fun runSingleConvert(item: BatchQueueItem, outName: String, opts: ConvertOptions, fallbackDir: File): EncodeResult {
        val ctx = getApplication<Application>()
        val tempIn = File(SafFileHelper.tempWorkDir(ctx), "tmp_conv_in_${item.id}")
        return try {
            ctx.contentResolver.openInputStream(item.uri)?.use { input ->
                tempIn.outputStream().use { output -> input.copyTo(output) }
            } ?: return EncodeResult("INPUT_OPEN_FAILED", "open_in", "Cannot open input URI", 0, 0, 0, 0.0, 0.0)

            val outFile = File(fallbackDir, outName)
            val callback = object : NativeProgressCallback {
                override fun onProgress(
                    bytesRead: Long, bytesWritten: Long, framesWritten: Long, sectorsWritten: Long,
                    avgQscale: Double, elapsedSec: Double, mediaSec: Double, totalDurationSec: Double,
                    progressPercent: Int, stage: String
                ) {
                    if (progressPercent in 0..100) _convProgress.value = progressPercent
                    _convStatus.value = "$stage | frames=$framesWritten"
                }

                override fun onLog(level: Int, message: String) {
                    appendConvLog(message)
                }
            }

            val inPfd = android.os.ParcelFileDescriptor.open(tempIn, android.os.ParcelFileDescriptor.MODE_READ_ONLY)
            val outPfd = android.os.ParcelFileDescriptor.open(
                outFile,
                android.os.ParcelFileDescriptor.MODE_READ_WRITE or
                    android.os.ParcelFileDescriptor.MODE_CREATE or
                    android.os.ParcelFileDescriptor.MODE_TRUNCATE
            )
            val res = inPfd.use { ip ->
                outPfd.use { op ->
                    NativePsxAvEnc.safeConvertFd(ip.fd, op.fd, opts, callback)
                }
            }

            val outTree = _convOutTreeUri.value
            if (res.isOk && outTree != null) {
                val created = SafFileHelper.createOutputFile(ctx, outTree, opts.container.mimeType, outName)
                if (created != null) {
                    ctx.contentResolver.openOutputStream(created)?.use { os ->
                        outFile.inputStream().use { ins -> ins.copyTo(os) }
                    }
                    appendConvLog("[saved] Exported to SAF folder: $outName")
                }
            }
            res
        } catch (t: Throwable) {
            EncodeResult("IO_ERROR", "kotlin_io", t.message ?: "I/O failure", 0, 0, 0, 0.0, 0.0)
        } finally {
            tempIn.delete()
        }
    }

    fun cancelConvert() {
        NativePsxAvEnc.safeCancel()
        _convStatus.value = "Cancelling…"
    }

    fun verifyUri(uri: Uri, format: PsxFormat, checkEcc: Boolean) {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            val tmp = File(SafFileHelper.tempWorkDir(ctx), "tmp_verify.bin")
            try {
                ctx.contentResolver.openInputStream(uri)?.use { ins ->
                    tmp.outputStream().use { os -> ins.copyTo(os) }
                }
                val pfd = android.os.ParcelFileDescriptor.open(tmp, android.os.ParcelFileDescriptor.MODE_READ_ONLY)
                val rep = pfd.use {
                    NativePsxAvEnc.safeVerifyFd(it.fd, format.id, 0, 0, 0, checkEcc)
                }
                _verifyReport.value = rep
            } catch (t: Throwable) {
                _verifyReport.value = VerifyReport(
                    "IO_ERROR", t.message ?: "Failed", false, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                    format.cliName, "Error: ${t.message}", emptyList()
                )
            } finally {
                tmp.delete()
            }
        }
    }

    fun generateSelfTestSample() {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            val dir = File(ctx.cacheDir, "selftest").apply { mkdirs() }
            val wav = File(dir, "selftest_tone.wav")
            SelfTestGenerator.writeSineWav(wav)
            val uri = Uri.fromFile(wav)
            _encQueue.value = _encQueue.value + BatchQueueItem(
                UUID.randomUUID().toString(), uri, wav.name, wav.length()
            )
            appendEncLog("[selftest] Added generated 1s 440Hz WAV to Encoder queue: ${wav.name}")
        }
    }

    fun addSampleVideoToEncoder() {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            try {
                val sampleFile = SampleAssetHelper.extractSampleVideo(ctx)
                val uri = Uri.fromFile(sampleFile)
                _encQueue.value = _encQueue.value + BatchQueueItem(
                    UUID.randomUUID().toString(), uri, sampleFile.name, sampleFile.length()
                )
                appendEncLog("[sample] Added bundled 5s sample video (rawvideo I420 + pcm_s16le): ${sampleFile.name}")
            } catch (t: Throwable) {
                appendEncLog("[sample] Failed to extract SAMPLE.AVI: ${t.message}")
            }
        }
    }

    private fun updateEncItem(id: String, status: QueueItemStatus, detail: String) {
        _encQueue.value = _encQueue.value.map { if (it.id == id) it.copy(status = status, detail = detail) else it }
    }

    private fun updateConvItem(id: String, status: QueueItemStatus, detail: String) {
        _convQueue.value = _convQueue.value.map { if (it.id == id) it.copy(status = status, detail = detail) else it }
    }
}
