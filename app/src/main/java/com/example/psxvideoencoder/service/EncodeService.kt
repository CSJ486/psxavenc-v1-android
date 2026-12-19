package com.example.psxvideoencoder.service

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.net.Uri
import android.os.Build
import android.os.IBinder
import android.os.ParcelFileDescriptor
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.LifecycleService
import com.example.R
import com.example.psxvideoencoder.MainActivity
import com.example.psxvideoencoder.data.BatchItem
import com.example.psxvideoencoder.data.BatchItemStatus
import com.example.psxvideoencoder.data.EncodePlanDefaults
import com.example.psxvideoencoder.data.JobPhase
import com.example.psxvideoencoder.data.JobProgressState
import com.example.psxvideoencoder.data.LogBufferReducer
import com.example.psxvideoencoder.data.PsxFormat
import com.example.psxvideoencoder.data.SafFileHelper
import com.example.psxvideoencoder.data.SelfTestGenerator
import com.example.psxvideoencoder.nativebridge.EncodeCallbacks
import com.example.psxvideoencoder.nativebridge.EncodeOptions
import com.example.psxvideoencoder.nativebridge.NativePsxAvEnc
import com.example.psxvideoencoder.nativebridge.NativeStatus
import com.example.psxvideoencoder.nativebridge.VerifyParams
import com.example.psxvideoencoder.nativebridge.VerifyReport
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import java.io.File
import java.io.IOException
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicBoolean

object EncodeJobStore {
    private val _state = MutableStateFlow(JobProgressState())
    val state: StateFlow<JobProgressState> = _state.asStateFlow()

    private val _logs = MutableStateFlow<List<String>>(emptyList())
    val logs: StateFlow<List<String>> = _logs.asStateFlow()

    private val _batchUpdates = MutableStateFlow<Map<String, BatchItem>>(emptyMap())
    val batchUpdates: StateFlow<Map<String, BatchItem>> = _batchUpdates.asStateFlow()

    private val pendingLock = Any()
    private var pendingRequest: PendingEncodeRequest? = null

    fun setPendingRequest(request: PendingEncodeRequest) {
        synchronized(pendingLock) {
            pendingRequest = request
        }
    }

    fun consumePendingRequest(): PendingEncodeRequest? {
        synchronized(pendingLock) {
            val req = pendingRequest
            pendingRequest = null
            return req
        }
    }

    internal fun updateState(transform: (JobProgressState) -> JobProgressState) {
        _state.value = transform(_state.value)
    }

    internal fun appendLog(line: String) {
        _logs.value = LogBufferReducer.appendLine(_logs.value, line)
    }

    internal fun clearLogs() {
        _logs.value = emptyList()
    }

    internal fun publishBatchItem(item: BatchItem) {
        val next = _batchUpdates.value.toMutableMap()
        next[item.id] = item
        _batchUpdates.value = next
    }

    internal fun clearBatchUpdates() {
        _batchUpdates.value = emptyMap()
    }
}

sealed class PendingEncodeRequest {
    data class Batch(
        val items: List<BatchItem>,
        val options: EncodeOptions
    ) : PendingEncodeRequest()

    data object SelfTest : PendingEncodeRequest()
}

class EncodeService : LifecycleService() {

    private val serviceScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val running = AtomicBoolean(false)
    private val cancelRequested = AtomicBoolean(false)
    private val timedOutBySystem = AtomicBoolean(false)
    private val activeTempFiles = ConcurrentHashMap.newKeySet<File>()

    override fun onCreate() {
        super.onCreate()
        ensureNotificationChannel()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        super.onStartCommand(intent, flags, startId)
        when (intent?.action) {
            ACTION_CANCEL -> {
                requestCancel()
                return START_NOT_STICKY
            }
            ACTION_START -> {
                val request = EncodeJobStore.consumePendingRequest() ?: run {
                    stopSelfResult(startId)
                    return START_NOT_STICKY
                }
                if (!running.compareAndSet(false, true)) {
                    EncodeJobStore.appendLog("[SERVICE] Ignored start: another encode job is already running (BUSY).")
                    return START_NOT_STICKY
                }
                cancelRequested.set(false)
                timedOutBySystem.set(false)
                startAsForeground(buildNotification(getString(R.string.notification_preparing), 0, true))
                serviceScope.launch {
                    try {
                        when (request) {
                            is PendingEncodeRequest.Batch -> runBatch(request.items, request.options)
                            is PendingEncodeRequest.SelfTest -> runSelfTest()
                        }
                    } finally {
                        deleteTrackedTempFiles()
                        SafFileHelper.clearCrashMarker(applicationContext)
                        running.set(false)
                        stopForeground(STOP_FOREGROUND_DETACH)
                        stopSelf()
                    }
                }
                return START_NOT_STICKY
            }
            else -> {
                stopSelfResult(startId)
                return START_NOT_STICKY
            }
        }
    }

    override fun onTimeout(startId: Int, fgsType: Int) {
        timedOutBySystem.set(true)
        cancelRequested.set(true)
        NativePsxAvEnc.safeCancel()
        deleteTrackedTempFiles()
        SafFileHelper.clearCrashMarker(applicationContext)
        val timeoutMsg = getString(R.string.error_fgs_timeout)
        EncodeJobStore.appendLog("[SERVICE] $timeoutMsg")
        EncodeJobStore.updateState {
            it.copy(
                running = false,
                phase = JobPhase.FAILED,
                stageLabel = getString(R.string.stage_failed),
                errorSummary = timeoutMsg,
                statusMessage = timeoutMsg
            )
        }
        postTerminalNotification(timeoutMsg)
        stopSelf(startId)
    }

    override fun onBind(intent: Intent): IBinder? {
        super.onBind(intent)
        return null
    }

    override fun onDestroy() {
        serviceScope.cancel()
        super.onDestroy()
    }

    private fun requestCancel() {
        cancelRequested.set(true)
        NativePsxAvEnc.safeCancel()
        EncodeJobStore.appendLog("[SERVICE] Cancel requested by user.")
    }

    private fun runBatch(items: List<BatchItem>, baseOptions: EncodeOptions) {
        if (!NativePsxAvEnc.isLoaded) {
            val err = NativePsxAvEnc.loadError ?: getString(R.string.native_missing_title)
            EncodeJobStore.updateState {
                it.copy(
                    running = false,
                    phase = JobPhase.FAILED,
                    stageLabel = getString(R.string.stage_failed),
                    errorSummary = err,
                    statusMessage = err
                )
            }
            postTerminalNotification(err)
            return
        }

        EncodeJobStore.clearLogs()
        EncodeJobStore.clearBatchUpdates()
        SafFileHelper.writeCrashMarker(
            applicationContext,
            "Batch of ${items.size} file(s), started at ${System.currentTimeMillis()}"
        )

        val total = items.size
        val isBatch = total > 1
        var succeededCount = 0
        var lastErrorSummary = ""

        for ((index, item) in items.withIndex()) {
            if (cancelRequested.get()) {
                val cancelledItem = item.copy(
                    status = BatchItemStatus.CANCELLED,
                    message = if (timedOutBySystem.get()) getString(R.string.error_fgs_timeout) else getString(R.string.stage_cancelled)
                )
                EncodeJobStore.publishBatchItem(cancelledItem)
                continue
            }

            EncodeJobStore.publishBatchItem(item.copy(status = BatchItemStatus.RUNNING, message = getString(R.string.stage_encoding)))
            EncodeJobStore.updateState {
                JobProgressState(
                    running = true,
                    isBatch = isBatch,
                    isSelfTest = false,
                    currentItemIndex = index + 1,
                    totalItems = total,
                    currentFileName = item.inputDisplayName,
                    phase = JobPhase.PROBING,
                    stageLabel = getString(R.string.stage_probing),
                    indeterminate = true,
                    activeOptions = baseOptions.copyOf(),
                    lastFormatId = baseOptions.format
                )
            }

            val updatedItem = executeSingleItem(item, baseOptions, index + 1, total)
            EncodeJobStore.publishBatchItem(updatedItem)
            if (updatedItem.status == BatchItemStatus.SUCCEEDED) {
                succeededCount++
            } else if (updatedItem.status == BatchItemStatus.FAILED) {
                lastErrorSummary = updatedItem.message
            }
        }

        val finalState = EncodeJobStore.state.value
        if (timedOutBySystem.get()) {
            return
        }
        if (cancelRequested.get()) {
            val msg = getString(R.string.stage_cancelled)
            EncodeJobStore.updateState {
                it.copy(
                    running = false,
                    phase = JobPhase.CANCELLED,
                    stageLabel = msg,
                    statusMessage = msg
                )
            }
            postTerminalNotification(msg)
        } else if (succeededCount == total) {
            val msg = if (isBatch) {
                getString(R.string.batch_complete_summary, succeededCount, total)
            } else {
                getString(R.string.job_done_verified)
            }
            EncodeJobStore.updateState {
                it.copy(
                    running = false,
                    phase = JobPhase.DONE,
                    stageLabel = getString(R.string.stage_done),
                    percent = 100,
                    indeterminate = false,
                    statusMessage = msg
                )
            }
            postTerminalNotification(msg)
        } else {
            val msg = lastErrorSummary.ifBlank {
                getString(R.string.batch_partial_failure, succeededCount, total)
            }
            EncodeJobStore.updateState {
                it.copy(
                    running = false,
                    phase = JobPhase.FAILED,
                    stageLabel = getString(R.string.stage_failed),
                    errorSummary = msg,
                    statusMessage = msg
                )
            }
            postTerminalNotification(msg)
        }
    }

    private fun executeSingleItem(
        item: BatchItem,
        options: EncodeOptions,
        itemIndex: Int,
        totalItems: Int
    ): BatchItem {
        val outputUriStr = item.outputUri
        if (outputUriStr.isNullOrBlank()) {
            val msg = getString(R.string.error_no_output_uri, item.inputDisplayName)
            EncodeJobStore.updateState { it.copy(errorSummary = msg) }
            return item.copy(status = BatchItemStatus.FAILED, message = msg)
        }

        val inputUri = Uri.parse(item.inputUri)
        val outputUri = Uri.parse(outputUriStr)
        val tempDir = SafFileHelper.tempWorkDir(applicationContext)
        val tempOutFile = File(tempDir, "out_${System.nanoTime()}.${PsxFormat.fromId(options.format).defaultExtension}")
        var tempInFile: File? = null
        activeTempFiles.add(tempOutFile)

        try {
            // 1. Validate options + cached probe if available
            val valOut = NativePsxAvEnc.safeValidate(options, item.probeInfo)
            if (valOut.statusCode != NativeStatus.OK.code || valOut.plan == null) {
                val msg = valOut.error?.formatSummary() ?: getString(R.string.error_validation_failed)
                return item.copy(status = BatchItemStatus.FAILED, message = msg)
            }
            val plan = valOut.plan

            // 2. Run native encode from SAF descriptor (falling back to cacheDir copy if non-seekable per N4/A3)
            var runOutcome = openAndRunFromUri(inputUri, item.inputDisplayName, options, tempOutFile, itemIndex, totalItems)
            if (runOutcome.statusCode == NativeStatus.INPUT_UNSUPPORTED.code &&
                (runOutcome.error?.ffmpegText?.contains("seek", ignoreCase = true) == true ||
                    runOutcome.error?.message?.contains("seek", ignoreCase = true) == true)
            ) {
                EncodeJobStore.appendLog("[SERVICE] Input descriptor is not seekable; copying input to cacheDir (N4/A3)...")
                tempInFile = File(tempDir, "in_${System.nanoTime()}_${item.inputDisplayName.replace('/', '_')}")
                activeTempFiles.add(tempInFile)
                EncodeJobStore.updateState {
                    it.copy(
                        phase = JobPhase.COPYING_INPUT,
                        stageLabel = getString(R.string.stage_copying_input),
                        percent = 0,
                        indeterminate = item.inputSizeBytes <= 0L
                    )
                }
                SafFileHelper.copyUriToTempFile(
                    contentResolver = contentResolver,
                    uri = inputUri,
                    destFile = tempInFile,
                    expectedSizeBytes = item.inputSizeBytes,
                    isCancelled = { cancelRequested.get() },
                    onProgress = { done, totalBytes ->
                        val pct = EncodePlanDefaults.computeCopyPercent(done, totalBytes)
                        EncodeJobStore.updateState {
                            it.copy(
                                phase = JobPhase.COPYING_INPUT,
                                stageLabel = getString(R.string.stage_copying_input),
                                copyBytesDone = done,
                                copyBytesTotal = totalBytes,
                                percent = pct,
                                indeterminate = pct == null
                            )
                        }
                        updateProgressNotification(
                            "${item.inputDisplayName}: ${getString(R.string.stage_copying_input)}",
                            pct ?: 0,
                            pct == null
                        )
                    }
                )
                runOutcome = runFromLocalFile(tempInFile, item.inputDisplayName, options, tempOutFile, itemIndex, totalItems)
            }

            if (cancelRequested.get() || runOutcome.statusCode == NativeStatus.CANCELLED.code) {
                return item.copy(status = BatchItemStatus.CANCELLED, message = getString(R.string.stage_cancelled))
            }

            val encodeResult = runOutcome.result
            if (runOutcome.statusCode != NativeStatus.OK.code || encodeResult == null) {
                val msg = runOutcome.error?.formatSummary() ?: "Encode failed (${runOutcome.statusName})"
                EncodeJobStore.appendLog("[ERROR] $msg")
                return item.copy(status = BatchItemStatus.FAILED, message = msg)
            }

            // 3. Independent native verifier check BEFORE trusting output (P2 / V1 / V2)
            EncodeJobStore.updateState {
                it.copy(
                    phase = JobPhase.VERIFYING,
                    stageLabel = getString(R.string.stage_verifying),
                    indeterminate = true,
                    lastResult = encodeResult
                )
            }
            updateProgressNotification("${item.inputDisplayName}: ${getString(R.string.stage_verifying)}", 0, true)

            val verifyParams = VerifyParams(
                expectedWidth = encodeResult.finalWidth,
                expectedHeight = encodeResult.finalHeight,
                expectedFpsNum = options.videoFpsNum,
                expectedFpsDen = options.videoFpsDen,
                expectedFrequency = plan.effectiveFrequency,
                expectedChannels = plan.effectiveChannels,
                expectedBitsPerSample = options.bitsPerSample,
                expectedFileNumber = options.fileNumber,
                expectedChannelNumber = options.channelNumber,
                expectedCdSpeed = options.cdSpeed,
                expectedAlignment = options.alignment,
                expectedInterleave = plan.roundedInterleave,
                expectedLoop = options.loop,
                expectedFramesEncoded = encodeResult.framesEncoded,
                timeProportionalAudio = options.timeProportionalAudio
            )

            val verifyOutcome = ParcelFileDescriptor.open(tempOutFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                NativePsxAvEnc.safeVerify(pfd.fd, options.format, verifyParams)
            }

            val report = verifyOutcome.report
            if (verifyOutcome.statusCode != NativeStatus.OK.code || report == null) {
                val msg = verifyOutcome.error?.formatSummary() ?: "Verifier failed (${verifyOutcome.statusName})"
                EncodeJobStore.appendLog("[VERIFY-ERROR] $msg")
                return item.copy(status = BatchItemStatus.FAILED, result = encodeResult, message = msg)
            }

            if (report.verdict == VerifyReport.VERDICT_FAIL || report.errorCount > 0) {
                val firstErr = report.issues.firstOrNull { it.severity >= 2 }?.message ?: "Verifier found ${report.errorCount} error(s)"
                val msg = getString(R.string.error_verifier_rejected, report.errorCount, firstErr)
                EncodeJobStore.appendLog("[VERIFY-FAIL] $msg")
                EncodeJobStore.updateState {
                    it.copy(lastResult = encodeResult, lastVerifyReport = report)
                }
                return item.copy(
                    status = BatchItemStatus.FAILED,
                    result = encodeResult,
                    verifyReport = report,
                    message = msg
                )
            }

            // 4. Stream-copy verified temp output to SAF destination and verify exact byte count (P2 / A3)
            val expectedBytes = tempOutFile.length()
            EncodeJobStore.updateState {
                it.copy(
                    phase = JobPhase.COPYING_OUTPUT,
                    stageLabel = getString(R.string.stage_copying_output),
                    copyBytesDone = 0L,
                    copyBytesTotal = expectedBytes,
                    percent = 0,
                    indeterminate = expectedBytes <= 0L,
                    lastResult = encodeResult,
                    lastVerifyReport = report
                )
            }

            val copiedBytes = SafFileHelper.copyTempFileToSaf(
                contentResolver = contentResolver,
                sourceFile = tempOutFile,
                destUri = outputUri,
                isCancelled = { cancelRequested.get() },
                onProgress = { copied, totalBytes ->
                    val pct = EncodePlanDefaults.computeCopyPercent(copied, totalBytes)
                    EncodeJobStore.updateState {
                        it.copy(
                            copyBytesDone = copied,
                            copyBytesTotal = totalBytes,
                            percent = pct,
                            indeterminate = pct == null
                        )
                    }
                    updateProgressNotification(
                        "${item.inputDisplayName}: ${getString(R.string.stage_copying_output)}",
                        pct ?: 0,
                        pct == null
                    )
                }
            )

            if (copiedBytes != expectedBytes) {
                SafFileHelper.deleteSafDocumentBestEffort(contentResolver, outputUri)
                val msg = getString(R.string.error_copy_size_mismatch, copiedBytes, expectedBytes)
                EncodeJobStore.appendLog("[COPY-ERROR] $msg")
                return item.copy(
                    status = BatchItemStatus.FAILED,
                    result = encodeResult,
                    verifyReport = report,
                    message = msg
                )
            }

            EncodeJobStore.updateState {
                it.copy(
                    lastResult = encodeResult,
                    lastVerifyReport = report,
                    lastOutputUri = outputUriStr,
                    lastOutputFileName = item.outputDisplayName,
                    lastFormatId = options.format
                )
            }

            return item.copy(
                status = BatchItemStatus.SUCCEEDED,
                result = encodeResult,
                verifyReport = report,
                message = getString(R.string.job_done_verified)
            )
        } catch (e: InterruptedException) {
            SafFileHelper.deleteSafDocumentBestEffort(contentResolver, outputUri)
            return item.copy(status = BatchItemStatus.CANCELLED, message = e.message ?: getString(R.string.stage_cancelled))
        } catch (e: IOException) {
            SafFileHelper.deleteSafDocumentBestEffort(contentResolver, outputUri)
            val msg = "I/O error: ${e.message ?: "unknown"}"
            EncodeJobStore.appendLog("[IO-ERROR] $msg")
            return item.copy(status = BatchItemStatus.FAILED, message = msg)
        } catch (e: Exception) {
            SafFileHelper.deleteSafDocumentBestEffort(contentResolver, outputUri)
            val msg = "Error: ${e.message ?: e::class.java.simpleName}"
            EncodeJobStore.appendLog("[ERROR] $msg")
            return item.copy(status = BatchItemStatus.FAILED, message = msg)
        } finally {
            tempOutFile.delete()
            activeTempFiles.remove(tempOutFile)
            tempInFile?.let {
                it.delete()
                activeTempFiles.remove(it)
            }
        }
    }

    private fun openAndRunFromUri(
        inputUri: Uri,
        displayName: String,
        options: EncodeOptions,
        tempOutFile: File,
        itemIndex: Int,
        totalItems: Int
    ) = contentResolver.openFileDescriptor(inputUri, "r")?.use { inPfd ->
        ParcelFileDescriptor.open(
            tempOutFile,
            ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
        ).use { outPfd ->
            NativePsxAvEnc.safeRun(
                options,
                inPfd.fd,
                displayName,
                outPfd.fd,
                buildCallbacks(displayName, itemIndex, totalItems)
            )
        }
    } ?: throw IOException("Could not open input descriptor for $displayName")

    private fun runFromLocalFile(
        localFile: File,
        displayName: String,
        options: EncodeOptions,
        tempOutFile: File,
        itemIndex: Int,
        totalItems: Int
    ) = ParcelFileDescriptor.open(localFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
        ParcelFileDescriptor.open(
            tempOutFile,
            ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
        ).use { outPfd ->
            NativePsxAvEnc.safeRun(
                options,
                inPfd.fd,
                displayName,
                outPfd.fd,
                buildCallbacks(displayName, itemIndex, totalItems)
            )
        }
    }

    private fun runSelfTest() {
        if (!NativePsxAvEnc.isLoaded) {
            val err = NativePsxAvEnc.loadError ?: getString(R.string.native_missing_title)
            EncodeJobStore.updateState {
                it.copy(
                    running = false,
                    isSelfTest = true,
                    phase = JobPhase.FAILED,
                    stageLabel = getString(R.string.stage_failed),
                    errorSummary = err,
                    statusMessage = err
                )
            }
            postTerminalNotification(err)
            return
        }

        EncodeJobStore.clearLogs()
        SafFileHelper.writeCrashMarker(applicationContext, "Built-in self-test")

        val tempDir = SafFileHelper.tempWorkDir(applicationContext)
        val y4mFile = File(tempDir, "selftest_${System.nanoTime()}.y4m")
        val strFile = File(tempDir, "selftest_${System.nanoTime()}.str")
        activeTempFiles.add(y4mFile)
        activeTempFiles.add(strFile)

        try {
            EncodeJobStore.appendLog("[SELF-TEST] Generating deterministic 160x120 30-frame Y4M clip...")
            SelfTestGenerator.generateMovingPatternY4m(y4mFile, width = 160, height = 120, frameCount = 30, fpsNum = 15, fpsDen = 1)

            val opt = EncodeOptions(
                format = PsxFormat.STR2CD.id,
                videoWidth = 160,
                videoHeight = 120,
                videoFpsNum = 15,
                videoFpsDen = 1,
                cdSpeed = 2,
                quiet = false
            )

            EncodeJobStore.updateState {
                JobProgressState(
                    running = true,
                    isBatch = false,
                    isSelfTest = true,
                    currentItemIndex = 1,
                    totalItems = 1,
                    currentFileName = "selftest_160x120_30f.y4m",
                    phase = JobPhase.PROBING,
                    stageLabel = getString(R.string.stage_probing),
                    indeterminate = true,
                    activeOptions = opt,
                    lastFormatId = PsxFormat.STR2CD.id
                )
            }

            val probeOut = ParcelFileDescriptor.open(y4mFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                NativePsxAvEnc.safeProbe(pfd.fd, y4mFile.name)
            }
            if (probeOut.statusCode != NativeStatus.OK.code || probeOut.probe == null) {
                val msg = "Self-test probe failed: ${probeOut.error?.formatSummary() ?: probeOut.statusName}"
                EncodeJobStore.updateState {
                    it.copy(running = false, phase = JobPhase.FAILED, stageLabel = getString(R.string.stage_failed), errorSummary = msg, statusMessage = msg)
                }
                return
            }

            val valOut = NativePsxAvEnc.safeValidate(opt, probeOut.probe)
            if (valOut.statusCode != NativeStatus.OK.code || valOut.plan == null) {
                val msg = "Self-test validation failed: ${valOut.error?.formatSummary() ?: valOut.statusName}"
                EncodeJobStore.updateState {
                    it.copy(running = false, phase = JobPhase.FAILED, stageLabel = getString(R.string.stage_failed), errorSummary = msg, statusMessage = msg)
                }
                return
            }

            val runOutcome = runFromLocalFile(y4mFile, y4mFile.name, opt, strFile, 1, 1)
            val result = runOutcome.result
            if (runOutcome.statusCode != NativeStatus.OK.code || result == null) {
                val msg = "Self-test encode failed: ${runOutcome.error?.formatSummary() ?: runOutcome.statusName}"
                EncodeJobStore.updateState {
                    it.copy(running = false, phase = JobPhase.FAILED, stageLabel = getString(R.string.stage_failed), errorSummary = msg, statusMessage = msg)
                }
                return
            }

            val verifyParams = VerifyParams(
                expectedWidth = result.finalWidth,
                expectedHeight = result.finalHeight,
                expectedFpsNum = 15,
                expectedFpsDen = 1,
                expectedCdSpeed = 2,
                expectedFramesEncoded = 30
            )
            val verifyOutcome = ParcelFileDescriptor.open(strFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                NativePsxAvEnc.safeVerify(pfd.fd, PsxFormat.STR2CD.id, verifyParams)
            }
            val report = verifyOutcome.report
            if (verifyOutcome.statusCode != NativeStatus.OK.code || report == null) {
                val msg = "Self-test verify failed: ${verifyOutcome.error?.formatSummary() ?: verifyOutcome.statusName}"
                EncodeJobStore.updateState {
                    it.copy(running = false, phase = JobPhase.FAILED, stageLabel = getString(R.string.stage_failed), lastResult = result, errorSummary = msg, statusMessage = msg)
                }
                return
            }

            val ok = result.framesEncoded == 30 && report.verdict != VerifyReport.VERDICT_FAIL
            val summary = if (ok) {
                getString(R.string.selftest_passed_summary, result.framesEncoded, report.totalSectors)
            } else {
                getString(R.string.selftest_failed_summary, result.framesEncoded, report.errorCount)
            }
            EncodeJobStore.appendLog("[SELF-TEST] $summary")
            EncodeJobStore.updateState {
                it.copy(
                    running = false,
                    phase = if (ok) JobPhase.DONE else JobPhase.FAILED,
                    stageLabel = if (ok) getString(R.string.stage_done) else getString(R.string.stage_failed),
                    percent = if (ok) 100 else it.percent,
                    indeterminate = false,
                    lastResult = result,
                    lastVerifyReport = report,
                    lastOutputUri = null,
                    lastOutputFileName = "selftest_160x120_30f.str (temp)",
                    lastFormatId = PsxFormat.STR2CD.id,
                    statusMessage = summary,
                    errorSummary = if (ok) "" else summary
                )
            }
            postTerminalNotification(summary)
        } catch (e: Exception) {
            val msg = "Self-test error: ${e.message ?: e::class.java.simpleName}"
            EncodeJobStore.appendLog("[SELF-TEST-ERROR] $msg")
            EncodeJobStore.updateState {
                it.copy(running = false, phase = JobPhase.FAILED, stageLabel = getString(R.string.stage_failed), errorSummary = msg, statusMessage = msg)
            }
        } finally {
            y4mFile.delete()
            strFile.delete()
            activeTempFiles.remove(y4mFile)
            activeTempFiles.remove(strFile)
        }
    }

    private fun buildCallbacks(fileName: String, itemIndex: Int, totalItems: Int): EncodeCallbacks =
        object : EncodeCallbacks {
            override fun onProgress(
                stage: Int,
                mediaTimeUs: Long,
                durationUs: Long,
                framesDecoded: Int,
                framesDropped: Int,
                framesDuplicated: Int,
                framesEncoded: Int,
                sectorsWritten: Long,
                bytesWritten: Long,
                avgQuantScale: Double,
                elapsedUs: Long
            ) {
                val pct = EncodePlanDefaults.computeRealProgressPercent(mediaTimeUs, durationUs)
                val etaSec = EncodePlanDefaults.computeEstimatedRemainingSeconds(mediaTimeUs, durationUs, elapsedUs)
                val throughput = if (elapsedUs > 0L) bytesWritten.toDouble() / (elapsedUs.toDouble() / 1_000_000.0) else 0.0
                val phase = when (stage) {
                    0 -> JobPhase.PROBING
                    2 -> JobPhase.FINALIZING
                    else -> JobPhase.ENCODING
                }
                val label = when (phase) {
                    JobPhase.PROBING -> getString(R.string.stage_probing)
                    JobPhase.FINALIZING -> getString(R.string.stage_finalizing)
                    else -> getString(R.string.stage_encoding)
                }
                EncodeJobStore.updateState {
                    it.copy(
                        phase = phase,
                        stageLabel = label,
                        percent = pct,
                        indeterminate = pct == null,
                        mediaTimeUs = mediaTimeUs,
                        durationUs = durationUs,
                        framesDecoded = framesDecoded,
                        framesDropped = framesDropped,
                        framesDuplicated = framesDuplicated,
                        framesEncoded = framesEncoded,
                        sectorsWritten = sectorsWritten,
                        bytesWritten = bytesWritten,
                        avgQuantScale = avgQuantScale,
                        elapsedUs = elapsedUs,
                        throughputBytesPerSec = throughput,
                        estimatedRemainingSec = etaSec
                    )
                }
                val prefix = if (totalItems > 1) "[$itemIndex/$totalItems] $fileName" else fileName
                updateProgressNotification("$prefix: $label", pct ?: 0, pct == null)
            }

            override fun onLog(level: Int, message: String) {
                val tag = when (level) {
                    0 -> "D"
                    1 -> "I"
                    2 -> "W"
                    else -> "E"
                }
                EncodeJobStore.appendLog("[$tag] $message")
            }
        }

    private fun deleteTrackedTempFiles() {
        for (f in activeTempFiles) {
            f.delete()
        }
        activeTempFiles.clear()
    }

    private fun ensureNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val nm = getSystemService(NotificationManager::class.java)
            val existing = nm.getNotificationChannel(CHANNEL_ID)
            if (existing == null) {
                val ch = NotificationChannel(
                    CHANNEL_ID,
                    getString(R.string.notification_channel_name),
                    NotificationManager.IMPORTANCE_LOW
                )
                nm.createNotificationChannel(ch)
            }
        }
    }

    private fun canPostNotifications(): Boolean {
        return Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU ||
            ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED
    }

    private fun startAsForeground(notification: Notification) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            ServiceCompat.startForeground(
                this,
                NOTIFICATION_ID,
                notification,
                ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC
            )
        } else {
            startForeground(NOTIFICATION_ID, notification)
        }
    }

    private fun updateProgressNotification(contentText: String, percent: Int, indeterminate: Boolean) {
        if (!canPostNotifications()) return
        val nm = getSystemService(NotificationManager::class.java)
        nm.notify(NOTIFICATION_ID, buildNotification(contentText, percent, indeterminate))
    }

    private fun postTerminalNotification(contentText: String) {
        if (!canPostNotifications()) return
        val nm = getSystemService(NotificationManager::class.java)
        val openIntent = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val n = NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_encoder_stat)
            .setContentTitle(getString(R.string.app_name))
            .setContentText(contentText)
            .setContentIntent(openIntent)
            .setAutoCancel(true)
            .build()
        nm.notify(NOTIFICATION_TERMINAL_ID, n)
    }

    private fun buildNotification(contentText: String, percent: Int, indeterminate: Boolean): Notification {
        val openIntent = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val cancelIntent = PendingIntent.getService(
            this,
            1,
            Intent(this, EncodeService::class.java).setAction(ACTION_CANCEL),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_encoder_stat)
            .setContentTitle(getString(R.string.app_name))
            .setContentText(contentText)
            .setContentIntent(openIntent)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setProgress(100, percent.coerceIn(0, 100), indeterminate)
            .addAction(0, getString(R.string.action_cancel), cancelIntent)
            .build()
    }

    companion object {
        const val ACTION_START = "com.example.psxvideoencoder.ACTION_START"
        const val ACTION_CANCEL = "com.example.psxvideoencoder.ACTION_CANCEL"
        private const val CHANNEL_ID = "psx_encode_jobs"
        private const val NOTIFICATION_ID = 1001
        private const val NOTIFICATION_TERMINAL_ID = 1002

        fun startBatch(context: Context, items: List<BatchItem>, options: EncodeOptions) {
            EncodeJobStore.setPendingRequest(PendingEncodeRequest.Batch(items, options.copyOf()))
            val intent = Intent(context, EncodeService::class.java).setAction(ACTION_START)
            ContextCompat.startForegroundService(context, intent)
        }

        fun startSelfTest(context: Context) {
            EncodeJobStore.setPendingRequest(PendingEncodeRequest.SelfTest)
            val intent = Intent(context, EncodeService::class.java).setAction(ACTION_START)
            ContextCompat.startForegroundService(context, intent)
        }

        fun cancelJob(context: Context) {
            val intent = Intent(context, EncodeService::class.java).setAction(ACTION_CANCEL)
            context.startService(intent)
        }
    }
}
