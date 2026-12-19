package com.example.psxvideoencoder.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.os.Bundle
import android.text.Editable
import android.text.TextWatcher
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.ArrayAdapter
import android.widget.EditText
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.content.ContextCompat
import androidx.fragment.app.Fragment
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.example.R
import com.example.databinding.FragmentEncodeBinding
import com.example.databinding.ItemBatchQueueBinding
import com.example.psxvideoencoder.MainActivity
import com.example.psxvideoencoder.data.BatchItem
import com.example.psxvideoencoder.data.BatchItemStatus
import com.example.psxvideoencoder.data.FileNaming
import com.example.psxvideoencoder.data.JobPhase
import com.example.psxvideoencoder.data.JobProgressState
import com.example.psxvideoencoder.data.PsxFormat
import com.example.psxvideoencoder.nativebridge.EncodeOptions
import com.example.psxvideoencoder.nativebridge.VerifyReport
import kotlinx.coroutines.launch
import java.util.Locale

class EncodeFragment : Fragment() {

    private var _binding: FragmentEncodeBinding? = null
    private val binding get() = _binding!!
    private lateinit var viewModel: MainViewModel
    private var suppressUiEvents = false
    private var pendingOutputTargetItemId: String? = null

    private val pickSingleInput = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri != null) {
            viewModel.addInputs(listOf(uri), replaceQueue = true)
        }
    }

    private val addBatchInputs = registerForActivityResult(
        ActivityResultContracts.OpenMultipleDocuments()
    ) { uris ->
        if (!uris.isNullOrEmpty()) {
            viewModel.addInputs(uris, replaceQueue = false)
        }
    }

    private val pickBatchFolder = registerForActivityResult(
        ActivityResultContracts.OpenDocumentTree()
    ) { treeUri ->
        if (treeUri != null) {
            viewModel.assignBatchOutputTree(treeUri)
        }
    }

    private val createSingleOutput = registerForActivityResult(
        ActivityResultContracts.CreateDocument("application/octet-stream")
    ) { uri ->
        val itemId = pendingOutputTargetItemId
        pendingOutputTargetItemId = null
        if (uri != null && itemId != null) {
            viewModel.assignOutputUriForItem(itemId, uri)
        }
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentEncodeBinding.inflate(inflater, container, false)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        viewModel = ViewModelProvider(requireActivity())[MainViewModel::class.java]
        setupControls()

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
                launch { viewModel.formState.collect { renderForm(it) } }
                launch { viewModel.jobState.collect { renderProgressAndResult(it) } }
                launch { viewModel.logs.collect { renderLogs(it) } }
            }
        }
    }

    private fun setupControls() {
        val fmtLabels = PsxFormat.entries.map { "${it.cliName} - ${it.description}" }
        val fmtAdapter = ArrayAdapter(requireContext(), android.R.layout.simple_dropdown_item_1line, fmtLabels)
        binding.dropdownFormat.setAdapter(fmtAdapter)
        binding.dropdownFormat.setOnItemClickListener { _, _, position, _ ->
            if (!suppressUiEvents) {
                val chosen = PsxFormat.entries[position]
                viewModel.updateOptions { it.format = chosen.id }
            }
        }

        binding.btnDismissCrashBanner.setOnClickListener {
            viewModel.dismissCrashBanner()
        }
        binding.btnPickSingleInput.setOnClickListener {
            pickSingleInput.launch(arrayOf("*/*"))
        }
        binding.btnAddBatchInputs.setOnClickListener {
            addBatchInputs.launch(arrayOf("*/*"))
        }
        binding.btnPickBatchFolder.setOnClickListener {
            pickBatchFolder.launch(null)
        }
        binding.btnClearQueue.setOnClickListener {
            viewModel.clearBatchQueue()
        }

        binding.toggleXaFreq.addOnButtonCheckedListener { _, checkedId, isChecked ->
            if (!isChecked || suppressUiEvents) return@addOnButtonCheckedListener
            val hz = if (checkedId == R.id.btn_freq_18900) 18900 else 37800
            viewModel.updateOptions { it.frequency = hz }
        }

        binding.toggleBitDepth.addOnButtonCheckedListener { _, checkedId, isChecked ->
            if (!isChecked || suppressUiEvents) return@addOnButtonCheckedListener
            val bits = if (checkedId == R.id.btn_bits_8) 8 else 4
            viewModel.updateOptions { it.bitsPerSample = bits }
        }

        binding.toggleXaChannels.addOnButtonCheckedListener { _, checkedId, isChecked ->
            if (!isChecked || suppressUiEvents) return@addOnButtonCheckedListener
            val ch = if (checkedId == R.id.btn_ch_2) 2 else 1
            viewModel.updateOptions { it.channels = ch }
        }

        binding.toggleCdSpeed.addOnButtonCheckedListener { _, checkedId, isChecked ->
            if (!isChecked || suppressUiEvents) return@addOnButtonCheckedListener
            val sp = if (checkedId == R.id.btn_speed_1x) 1 else 2
            viewModel.updateOptions { it.cdSpeed = sp }
        }

        binding.switchLoop.setOnCheckedChangeListener { _, checked ->
            if (!suppressUiEvents) viewModel.updateOptions { it.loop = checked }
        }
        binding.switchStretch.setOnCheckedChangeListener { _, checked ->
            if (!suppressUiEvents) viewModel.updateOptions { it.ignoreAspectRatio = checked }
        }
        binding.switchTimeProportionalAudio.setOnCheckedChangeListener { _, checked ->
            if (!suppressUiEvents) viewModel.updateOptions { it.timeProportionalAudio = checked }
        }
        binding.switchVerboseLog.setOnCheckedChangeListener { _, checked ->
            if (!suppressUiEvents) viewModel.updateOptions { it.quiet = !checked }
        }

        attachTextUpdater(binding.etFileNumber) { txt ->
            txt.toIntOrNull()?.let { n -> viewModel.updateOptions { it.fileNumber = n } }
        }
        attachTextUpdater(binding.etChannelNumber) { txt ->
            txt.toIntOrNull()?.let { n -> viewModel.updateOptions { it.channelNumber = n } }
        }
        attachTextUpdater(binding.etSpuFrequency) { txt ->
            val n = txt.toIntOrNull() ?: 0
            viewModel.updateOptions { it.frequency = n }
        }
        attachTextUpdater(binding.etSpuiChannels) { txt ->
            val n = txt.toIntOrNull() ?: 0
            viewModel.updateOptions { it.channels = n }
        }
        attachTextUpdater(binding.etInterleave) { txt ->
            val n = txt.toIntOrNull() ?: 0
            viewModel.updateOptions { it.interleave = n }
        }
        attachTextUpdater(binding.etAlignment) { txt ->
            val n = txt.toIntOrNull() ?: 0
            viewModel.updateOptions { it.alignment = n }
        }
        attachTextUpdater(binding.etVideoWidth) { txt ->
            val n = txt.toIntOrNull() ?: 0
            viewModel.updateOptions { it.videoWidth = n }
        }
        attachTextUpdater(binding.etVideoHeight) { txt ->
            val n = txt.toIntOrNull() ?: 0
            viewModel.updateOptions { it.videoHeight = n }
        }
        attachTextUpdater(binding.etFps) { txt ->
            val parsed = FileNaming.parseFps(txt)
            viewModel.updateOptions {
                if (parsed != null) {
                    it.videoFpsNum = parsed.first
                    it.videoFpsDen = parsed.second
                } else {
                    it.videoFpsNum = 0
                    it.videoFpsDen = 1
                }
            }
        }
        attachTextUpdater(binding.etAudioStreamIdx) { txt ->
            val idx = txt.toIntOrNull() ?: -1
            viewModel.updateOptions { it.audioStreamIndex = idx }
        }
        attachTextUpdater(binding.etVideoStreamIdx) { txt ->
            val idx = txt.toIntOrNull() ?: -1
            viewModel.updateOptions { it.videoStreamIndex = idx }
        }
        attachTextUpdater(binding.etSwresampleOpts) { txt ->
            viewModel.updateOptions { it.swresampleOptions = txt }
        }
        attachTextUpdater(binding.etSwscaleOpts) { txt ->
            viewModel.updateOptions { it.swscaleOptions = txt }
        }

        binding.btnCopyCmdline.setOnClickListener {
            copyToClipboard("psxavenc command", binding.tvEquivalentCmdline.text.toString())
        }
        binding.btnCopyLogs.setOnClickListener {
            copyToClipboard("psxavenc logs", binding.tvLogOutput.text.toString())
        }
        binding.btnStartEncode.setOnClickListener {
            viewModel.startEncode()
        }
        binding.btnCancelJob.setOnClickListener {
            viewModel.cancelActiveJob()
        }
        binding.btnRunSelftest.setOnClickListener {
            viewModel.startSelfTest()
        }
        binding.btnVerifyAgain.setOnClickListener {
            viewModel.verifyLastEncodedOutput()
            (activity as? MainActivity)?.switchToVerifyTab()
        }
    }

    private fun attachTextUpdater(editText: EditText, onText: (String) -> Unit) {
        editText.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) = Unit
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) = Unit
            override fun afterTextChanged(s: Editable?) {
                if (!suppressUiEvents) {
                    onText(s?.toString()?.trim().orEmpty())
                }
            }
        })
    }

    private fun renderForm(state: EncodeFormState) {
        suppressUiEvents = true
        try {
            if (!state.nativeLoaded) {
                binding.cardNativeMissing.visibility = View.VISIBLE
                binding.tvNativeMissingDetail.text = state.nativeLoadError ?: getString(R.string.native_missing_hint)
            } else {
                binding.cardNativeMissing.visibility = View.GONE
            }

            if (state.previousCrashBanner != null) {
                binding.cardCrashBanner.visibility = View.VISIBLE
                binding.tvCrashBanner.text = state.previousCrashBanner
            } else {
                binding.cardCrashBanner.visibility = View.GONE
            }

            binding.tvBatchFolderStatus.text = if (state.batchOutputTreeUri != null) {
                getString(R.string.batch_folder_selected, state.batchOutputTreeLabel)
            } else {
                getString(R.string.batch_folder_none)
            }

            renderBatchItems(state.batchItems, state.selectedItemId)
            renderProbeCard(state)
            renderOptionsControls(state)
            renderActionButtons(state, viewModel.jobState.value)
        } finally {
            suppressUiEvents = false
        }
    }

    private fun renderBatchItems(items: List<BatchItem>, selectedId: String?) {
        binding.containerBatchItems.removeAllViews()
        binding.tvBatchEmpty.visibility = if (items.isEmpty()) View.VISIBLE else View.GONE
        binding.btnClearQueue.isEnabled = items.isNotEmpty()

        val inflater = LayoutInflater.from(requireContext())
        for (item in items) {
            val row = ItemBatchQueueBinding.inflate(inflater, binding.containerBatchItems, false)
            row.tvItemInputName.text = "${item.inputDisplayName} (${FileNaming.formatBytes(item.inputSizeBytes)})"

            val statusText = when {
                item.message.isNotBlank() -> "${item.status.name}: ${item.message}"
                item.probeError != null -> "Probe error: ${item.probeError}"
                else -> item.status.name
            }
            row.tvItemStatusLine.text = statusText

            row.tvItemOutputName.text = if (!item.outputUri.isNullOrBlank()) {
                getString(R.string.batch_item_output_set, item.outputDisplayName)
            } else {
                getString(R.string.batch_item_output_unset)
            }

            val isSelected = item.id == selectedId
            row.cardBatchItem.strokeWidth = if (isSelected) 3 else 1
            row.cardBatchItem.strokeColor = ContextCompat.getColor(
                requireContext(),
                if (isSelected) R.color.md_primary else R.color.md_outline
            )
            row.cardBatchItem.setOnClickListener { viewModel.selectBatchItem(item.id) }
            row.btnItemPickOutput.setOnClickListener {
                pendingOutputTargetItemId = item.id
                createSingleOutput.launch(item.outputDisplayName)
            }
            row.btnItemRemove.setOnClickListener {
                viewModel.removeBatchItem(item.id)
            }
            binding.containerBatchItems.addView(row.root)
        }
    }

    private fun renderProbeCard(state: EncodeFormState) {
        val active = state.activeItem
        if (active == null) {
            binding.cardProbe.visibility = View.GONE
            return
        }
        binding.cardProbe.visibility = View.VISIBLE
        if (active.probeError != null) {
            binding.tvProbeSummary.text = active.probeError
            binding.tvProbeStreams.text = ""
            binding.tvProbeFormatCompat.text = ""
            return
        }
        val probe = active.probeInfo ?: run {
            binding.tvProbeSummary.text = getString(R.string.probe_no_file)
            binding.tvProbeStreams.text = ""
            binding.tvProbeFormatCompat.text = ""
            return
        }

        binding.tvProbeSummary.text = getString(
            R.string.probe_summary_fmt,
            probe.containerName,
            FileNaming.formatDurationUs(probe.durationUs),
            probe.audioStreamCount,
            probe.videoStreamCount
        )

        val streamLines = StringBuilder()
        for (s in probe.streams) {
            val decState = if (s.decoderAvailable) "decoder OK" else "UNSUPPORTED DECODER"
            when {
                s.isVideo -> {
                    val fpsStr = if (s.fpsDen > 0) String.format(Locale.US, "%.2f fps", s.fpsNum.toDouble() / s.fpsDen) else "fps ?"
                    streamLines.appendLine("#${s.index} VIDEO ${s.codecName} ($decState) ${s.width}x${s.height}, $fpsStr, frames=${s.nbFrames}")
                }
                s.isAudio -> {
                    streamLines.appendLine("#${s.index} AUDIO ${s.codecName} ($decState) ${s.sampleRate} Hz, ${s.channels} ch")
                }
                else -> {
                    streamLines.appendLine("#${s.index} OTHER ${s.codecName}")
                }
            }
        }
        binding.tvProbeStreams.text = streamLines.toString().trim()

        val fmtId = state.options.format.coerceIn(0, 8)
        val reason = probe.formatReasons.getOrNull(fmtId).orEmpty()
        val compat = probe.formatSupported.getOrNull(fmtId) == true
        binding.tvProbeFormatCompat.text = getString(R.string.probe_format_status, reason)
        binding.tvProbeFormatCompat.setTextColor(
            ContextCompat.getColor(
                requireContext(),
                if (compat) R.color.status_pass else R.color.md_error
            )
        )
    }

    private fun renderOptionsControls(state: EncodeFormState) {
        val opt = state.options
        val fmt = PsxFormat.fromId(opt.format)
        val fmtLabel = "${fmt.cliName} - ${fmt.description}"
        if (binding.dropdownFormat.text.toString() != fmtLabel) {
            binding.dropdownFormat.setText(fmtLabel, false)
        }

        // Strict A6 control visibility
        binding.groupXaIds.visibility = if (fmt.isXaFamily) View.VISIBLE else View.GONE
        binding.groupXaFrequency.visibility = if (fmt.isXaFamily) View.VISIBLE else View.GONE
        binding.layoutSpuFrequency.visibility = if (fmt.isSpuFamily) View.VISIBLE else View.GONE
        binding.groupBitDepthXa.visibility = if (fmt.isXaFamily) View.VISIBLE else View.GONE
        binding.tvBitDepthFixedSpu.visibility = if (fmt.isSpuFamily) View.VISIBLE else View.GONE

        binding.groupChannelsXa.visibility = if (fmt.isXaFamily) View.VISIBLE else View.GONE
        binding.tvChannelsFixedMono.visibility = if (fmt == PsxFormat.SPU || fmt == PsxFormat.VAG) View.VISIBLE else View.GONE
        binding.layoutSpuiChannels.visibility = if (fmt.isSpuInterleaved) View.VISIBLE else View.GONE

        binding.switchLoop.visibility = if (fmt.isSpuFamily) View.VISIBLE else View.GONE
        binding.layoutInterleave.visibility = if (fmt.isSpuInterleaved) View.VISIBLE else View.GONE
        binding.layoutAlignment.visibility = if (fmt.isSpuInterleaved || fmt.isSbs) View.VISIBLE else View.GONE

        binding.groupVideoOptions.visibility = if (fmt.usesVideo) View.VISIBLE else View.GONE
        binding.groupStrSpeed.visibility = if (fmt.isStrFamily) View.VISIBLE else View.GONE
        binding.layoutSwresampleOpts.visibility = if (fmt.usesAudio) View.VISIBLE else View.GONE
        binding.layoutSwscaleOpts.visibility = if (fmt.usesVideo) View.VISIBLE else View.GONE

        val probe = state.activeItem?.probeInfo
        binding.layoutAudioStreamIdx.visibility = if (fmt.usesAudio && (probe?.audioStreamCount ?: 0) > 1) View.VISIBLE else View.GONE
        binding.layoutVideoStreamIdx.visibility = if (fmt.usesVideo && (probe?.videoStreamCount ?: 0) > 1) View.VISIBLE else View.GONE

        setTextIfChanged(binding.etFileNumber, opt.fileNumber.toString())
        setTextIfChanged(binding.etChannelNumber, opt.channelNumber.toString())
        binding.toggleXaFreq.check(if (opt.frequency == 18900) R.id.btn_freq_18900 else R.id.btn_freq_37800)
        setTextIfChanged(binding.etSpuFrequency, opt.frequency.toString())
        binding.toggleBitDepth.check(if (opt.bitsPerSample == 8) R.id.btn_bits_8 else R.id.btn_bits_4)
        binding.toggleXaChannels.check(if (opt.channels == 2) R.id.btn_ch_2 else R.id.btn_ch_1)
        setTextIfChanged(binding.etSpuiChannels, opt.channels.toString())

        binding.switchLoop.isChecked = opt.loop
        setTextIfChanged(binding.etInterleave, opt.interleave.toString())
        setTextIfChanged(binding.etAlignment, opt.alignment.toString())
        setTextIfChanged(binding.etVideoWidth, opt.videoWidth.toString())
        setTextIfChanged(binding.etVideoHeight, opt.videoHeight.toString())
        binding.switchStretch.isChecked = opt.ignoreAspectRatio
        val fpsTxt = if (opt.videoFpsDen == 1) opt.videoFpsNum.toString() else "${opt.videoFpsNum}/${opt.videoFpsDen}"
        setTextIfChanged(binding.etFps, fpsTxt)
        binding.toggleCdSpeed.check(if (opt.cdSpeed == 1) R.id.btn_speed_1x else R.id.btn_speed_2x)
        binding.switchTimeProportionalAudio.isChecked = opt.timeProportionalAudio
        binding.switchVerboseLog.isChecked = !opt.quiet
        setTextIfChanged(binding.etAudioStreamIdx, opt.audioStreamIndex.toString())
        setTextIfChanged(binding.etVideoStreamIdx, opt.videoStreamIndex.toString())
        setTextIfChanged(binding.etSwresampleOpts, opt.swresampleOptions)
        setTextIfChanged(binding.etSwscaleOpts, opt.swscaleOptions)

        val plan = state.validationPlan
        if (plan != null) {
            binding.tvPlannedVideoSize.text = getString(R.string.label_planned_size, plan.finalWidth, plan.finalHeight)
            binding.tvInterleaveRatio.text = getString(R.string.label_interleave_ratio, plan.interleaveLabel)
            binding.tvEquivalentCmdline.text = plan.equivalentCmdline
        } else {
            binding.tvPlannedVideoSize.text = ""
            binding.tvInterleaveRatio.text = ""
            binding.tvEquivalentCmdline.text = ""
        }

        if (state.validationError != null) {
            binding.tvValidationError.visibility = View.VISIBLE
            binding.tvValidationError.text = state.validationError
        } else {
            binding.tvValidationError.visibility = View.GONE
        }
    }

    private fun renderActionButtons(form: EncodeFormState, job: JobProgressState) {
        val count = form.batchItems.size
        binding.btnStartEncode.text = if (count > 1) {
            getString(R.string.btn_start_batch, count)
        } else {
            getString(R.string.btn_start_encode)
        }
        binding.btnStartEncode.isEnabled = form.canStart && !job.running
        binding.btnCancelJob.isEnabled = job.running
        binding.btnRunSelftest.isEnabled = form.nativeLoaded && !job.running

        binding.tvStartBlocker.text = when {
            !form.nativeLoaded -> form.nativeLoadError ?: getString(R.string.native_missing_title)
            form.batchItems.isEmpty() -> getString(R.string.batch_queue_empty)
            form.batchItems.any { it.outputUri.isNullOrBlank() } -> getString(R.string.msg_pick_outputs_first)
            form.validationError != null -> form.validationError
            else -> ""
        }
    }

    private fun renderProgressAndResult(job: JobProgressState) {
        renderActionButtons(viewModel.formState.value, job)

        val prefix = if (job.isBatch && job.totalItems > 0) {
            "[${job.currentItemIndex}/${job.totalItems}] ${job.currentFileName}: "
        } else if (job.currentFileName.isNotBlank()) {
            "${job.currentFileName}: "
        } else ""

        binding.tvProgressStage.text = when (job.phase) {
            JobPhase.IDLE -> getString(R.string.progress_idle)
            else -> "$prefix${job.stageLabel}" +
                (if (job.percent != null) " (${job.percent}%)" else if (job.running) " (${getString(R.string.progress_indeterminate_reason)})" else "")
        }

        binding.progressEncode.isIndeterminate = job.running && job.indeterminate
        if (!job.indeterminate && job.percent != null) {
            binding.progressEncode.setProgressCompat(job.percent, true)
        } else if (!job.running && job.phase == JobPhase.DONE) {
            binding.progressEncode.setProgressCompat(100, false)
        } else if (!job.running && job.phase == JobPhase.IDLE) {
            binding.progressEncode.setProgressCompat(0, false)
        }

        val m = StringBuilder()
        if (job.phase == JobPhase.COPYING_INPUT || job.phase == JobPhase.COPYING_OUTPUT) {
            m.appendLine("Copied: ${FileNaming.formatBytes(job.copyBytesDone)} / ${if (job.copyBytesTotal > 0) FileNaming.formatBytes(job.copyBytesTotal) else "unknown"}")
        } else if (job.running || job.sectorsWritten > 0 || job.framesEncoded > 0) {
            val elapsedSec = job.elapsedUs / 1_000_000.0
            val throughputStr = if (job.throughputBytesPerSec > 0.0) {
                "${FileNaming.formatBytes(job.throughputBytesPerSec.toLong())}/s"
            } else "n/a"
            val etaStr = job.estimatedRemainingSec?.let { "${it}s (estimate)" } ?: "unknown"
            m.appendLine("Frames encoded: ${job.framesEncoded} (dec=${job.framesDecoded}, drop=${job.framesDropped}, dup=${job.framesDuplicated})")
            m.appendLine("Sectors: ${job.sectorsWritten} | Written: ${FileNaming.formatBytes(job.bytesWritten)}")
            m.appendLine(String.format(Locale.US, "Elapsed: %.1fs | Throughput: %s | ETA: %s | Avg Q: %.2f", elapsedSec, throughputStr, etaStr, job.avgQuantScale))
        }
        if (job.errorSummary.isNotBlank()) {
            m.appendLine("Error: ${job.errorSummary}")
        } else if (job.statusMessage.isNotBlank() && !job.running) {
            m.appendLine(job.statusMessage)
        }
        binding.tvProgressMetrics.text = m.toString().trim()

        val res = job.lastResult
        val rep = job.lastVerifyReport
        if (!job.running && (res != null || rep != null || job.phase == JobPhase.DONE || job.phase == JobPhase.FAILED)) {
            binding.cardResult.visibility = View.VISIBLE
            val ok = (job.phase == JobPhase.DONE && (rep == null || rep.verdict != VerifyReport.VERDICT_FAIL))
            binding.tvResultVerdict.text = when {
                job.phase == JobPhase.CANCELLED -> getString(R.string.stage_cancelled)
                !ok -> "FAILED: ${job.errorSummary.ifBlank { job.statusMessage }}"
                rep?.verdict == VerifyReport.VERDICT_PASS_WITH_WARNINGS -> "DONE (Verified: PASS WITH WARNINGS)"
                else -> "DONE (Verified: PASS)"
            }
            binding.tvResultVerdict.setTextColor(
                ContextCompat.getColor(
                    requireContext(),
                    when {
                        !ok -> R.color.md_error
                        rep?.verdict == VerifyReport.VERDICT_PASS_WITH_WARNINGS -> R.color.status_warn
                        else -> R.color.status_pass
                    }
                )
            )

            // N24(c): container frame count warning
            if (res != null && res.containerFrameCount > 0 && res.framesDecoded < res.containerFrameCount) {
                binding.tvResultFrameWarning.visibility = View.VISIBLE
                binding.tvResultFrameWarning.text = getString(
                    R.string.warning_container_frame_count,
                    res.framesDecoded,
                    res.containerFrameCount
                )
            } else {
                binding.tvResultFrameWarning.visibility = View.GONE
            }

            val summary = StringBuilder()
            if (job.lastOutputFileName != null) {
                summary.appendLine("File: ${job.lastOutputFileName}")
            }
            if (res != null) {
                summary.appendLine("Dimensions: ${res.finalWidth}x${res.finalHeight} | Avg Quant Scale: ${String.format(Locale.US, "%.2f", res.avgQuantScale)}")
                summary.appendLine("Frames: decoded=${res.framesDecoded}, dropped=${res.framesDropped}, duplicated=${res.framesDuplicated}, encoded=${res.framesEncoded}")
                summary.appendLine("Encoder Sectors: total=${res.sectorsWritten} (audio=${res.audioSectorsWritten}, video=${res.videoSectorsWritten}) | Bytes: ${FileNaming.formatBytes(res.bytesWritten)}")
            }
            if (rep != null) {
                summary.appendLine("Verifier Errors: ${rep.errorCount} | Warnings: ${rep.warningCount} | Frames Verified: ${rep.framesFound}")
                summary.appendLine("Verified Sectors: total=${rep.totalSectors} (audio=${rep.audioSectors}, video=${rep.videoSectors})")
                if (rep.videoDurationSec > 0.0 || rep.audioCoverageSec > 0.0) {
                    summary.appendLine(
                        String.format(
                            Locale.US,
                            "Audio coverage: %.2f s of %.2f s video (U8)",
                            rep.audioCoverageSec,
                            rep.videoDurationSec
                        )
                    )
                }
            }
            binding.tvResultSummary.text = summary.toString().trim()
            binding.btnVerifyAgain.visibility = if (job.lastOutputUri != null) View.VISIBLE else View.GONE
        } else {
            binding.cardResult.visibility = View.GONE
        }
    }

    private fun renderLogs(lines: List<String>) {
        binding.tvLogOutput.text = lines.joinToString("\n")
    }

    private fun setTextIfChanged(editText: EditText, value: String) {
        if (!editText.hasFocus() && editText.text?.toString() != value) {
            editText.setText(value)
        }
    }

    private fun copyToClipboard(label: String, text: String) {
        val cm = requireContext().getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
        cm.setPrimaryClip(ClipData.newPlainText(label, text))
        Toast.makeText(requireContext(), "Copied $label", Toast.LENGTH_SHORT).show()
    }

    override fun onDestroyView() {
        super.onDestroyView()
        _binding = null
    }
}
