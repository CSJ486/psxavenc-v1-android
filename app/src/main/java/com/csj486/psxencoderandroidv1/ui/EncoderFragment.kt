package com.csj486.psxencoderandroidv1.ui

import android.content.Intent
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.ImageButton
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.Spinner
import android.widget.TextView
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.content.ContextCompat
import androidx.fragment.app.Fragment
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.csj486.psxencoderandroidv1.MainActivity
import com.csj486.psxencoderandroidv1.R
import com.csj486.psxencoderandroidv1.data.BatchQueueItem
import com.csj486.psxencoderandroidv1.data.BsCodec
import com.csj486.psxencoderandroidv1.data.EncodeOptions
import com.csj486.psxencoderandroidv1.data.FileNaming
import com.csj486.psxencoderandroidv1.data.PsxFormat
import com.csj486.psxencoderandroidv1.data.QueueItemStatus
import kotlinx.coroutines.launch

class EncoderFragment : Fragment() {

    private lateinit var vm: MainViewModel

    private val pickFiles = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) {
            uris.forEach {
                try {
                    requireContext().contentResolver.takePersistableUriPermission(it, Intent.FLAG_GRANT_READ_URI_PERMISSION)
                } catch (_: Throwable) {}
            }
            vm.addEncFiles(uris)
        }
    }

    private val pickOutDir = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) {
            try {
                requireContext().contentResolver.takePersistableUriPermission(
                    uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                )
            } catch (_: Throwable) {}
            vm.setEncOutTreeUri(uri)
        }
    }

    override fun onCreateView(inflater: LayoutInflater, container: ViewGroup?, savedInstanceState: Bundle?): View {
        return inflater.inflate(R.layout.fragment_encoder, container, false)
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        vm = (requireActivity() as MainActivity).viewModel

        val queueContainer = view.findViewById<LinearLayout>(R.id.container_enc_queue)
        val tvOutDir = view.findViewById<TextView>(R.id.tv_enc_out_dir)
        val spFormat = view.findViewById<Spinner>(R.id.spinner_enc_format)
        val tvFmtNote = view.findViewById<TextView>(R.id.tv_enc_format_note)
        val spBsCodec = view.findViewById<Spinner>(R.id.spinner_enc_bs_codec)
        val etW = view.findViewById<EditText>(R.id.et_enc_width)
        val etH = view.findViewById<EditText>(R.id.et_enc_height)
        val etFps = view.findViewById<EditText>(R.id.et_enc_fps)
        val spCdSpeed = view.findViewById<Spinner>(R.id.spinner_enc_cd_speed)
        val etStrId = view.findViewById<EditText>(R.id.et_enc_str_vid_id)
        val etAlign = view.findViewById<EditText>(R.id.et_enc_alignment)
        val cbAspect = view.findViewById<CheckBox>(R.id.cb_enc_ignore_aspect)
        val cbTrail = view.findViewById<CheckBox>(R.id.cb_enc_trailing_audio)
        val spFreq = view.findViewById<Spinner>(R.id.spinner_enc_freq)
        val spCh = view.findViewById<Spinner>(R.id.spinner_enc_channels)
        val spBits = view.findViewById<Spinner>(R.id.spinner_enc_bits)
        val etIlv = view.findViewById<EditText>(R.id.et_enc_interleave)
        val etXaFile = view.findViewById<EditText>(R.id.et_enc_xa_file)
        val etXaCh = view.findViewById<EditText>(R.id.et_enc_xa_channel)
        val etLoopMs = view.findViewById<EditText>(R.id.et_enc_loop_ms)
        val cbLoop = view.findViewById<CheckBox>(R.id.cb_enc_enable_loop)
        val cbNoDummy = view.findViewById<CheckBox>(R.id.cb_enc_no_dummy)
        val cbAutoVerify = view.findViewById<CheckBox>(R.id.cb_enc_auto_verify)
        val tvPlan = view.findViewById<TextView>(R.id.tv_enc_plan)
        val btnStart = view.findViewById<Button>(R.id.btn_enc_start)
        val btnCancel = view.findViewById<Button>(R.id.btn_enc_cancel)
        val progressBar = view.findViewById<ProgressBar>(R.id.progress_enc)
        val tvStatus = view.findViewById<TextView>(R.id.tv_enc_status)
        val tvLog = view.findViewById<TextView>(R.id.tv_enc_log)

        val formats = PsxFormat.entries
        spFormat.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, formats.map { it.displayName })
        spFormat.setSelection(formats.indexOf(vm.encOptions.value.format).coerceAtLeast(0))

        val bsCodecs = BsCodec.entries
        spBsCodec.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, bsCodecs.map { it.label })

        val speeds = listOf("1x (75 sectors/s)", "2x (150 sectors/s)")
        spCdSpeed.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, speeds)
        spCdSpeed.setSelection(1)

        val freqs = listOf(18900, 37800, 11025, 22050, 44100, 48000)
        spFreq.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, freqs.map { "$it Hz" })
        spFreq.setSelection(1)

        val chs = listOf("1 (Mono)", "2 (Stereo)")
        spCh.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, chs)
        spCh.setSelection(1)

        val bitsList = listOf(4, 8)
        spBits.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, bitsList.map { "$it-bit" })

        fun collectOptions(): EncodeOptions {
            val fmt = formats[spFormat.selectedItemPosition.coerceIn(formats.indices)]
            val bs = bsCodecs[spBsCodec.selectedItemPosition.coerceIn(bsCodecs.indices)]
            val fpsRaw = etFps.text.toString().toDoubleOrNull() ?: 15.0
            val fpsNum = fpsRaw.toInt().coerceIn(1, 60)
            val strId = etStrId.text.toString().trim().removePrefix("0x").toIntOrNull(16) ?: 0x8001
            return EncodeOptions(
                format = fmt,
                bsCodec = bs,
                width = etW.text.toString().toIntOrNull() ?: 320,
                height = etH.text.toString().toIntOrNull() ?: 240,
                fpsNum = fpsNum,
                fpsDen = 1,
                cdSpeed = if (spCdSpeed.selectedItemPosition == 0) 1 else 2,
                audioFrequency = freqs[spFreq.selectedItemPosition.coerceIn(freqs.indices)],
                audioChannels = spCh.selectedItemPosition + 1,
                audioBitDepth = bitsList[spBits.selectedItemPosition.coerceIn(bitsList.indices)],
                xaFile = etXaFile.text.toString().toIntOrNull() ?: 1,
                xaChannel = etXaCh.text.toString().toIntOrNull() ?: 0,
                interleave = etIlv.text.toString().toIntOrNull() ?: 2048,
                loopMs = etLoopMs.text.toString().toIntOrNull() ?: -1,
                strVideoId = strId,
                alignment = etAlign.text.toString().toIntOrNull() ?: 16,
                ignoreAspect = cbAspect.isChecked,
                trailingAudio = cbTrail.isChecked,
                enableLoop = cbLoop.isChecked,
                noLeadingDummy = cbNoDummy.isChecked,
                autoVerify = cbAutoVerify.isChecked
            )
        }

        val itemSelected = object : AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: AdapterView<*>?, v: View?, position: Int, id: Long) {
                val opts = collectOptions()
                tvFmtNote.text = opts.format.description
                tvFmtNote.setTextColor(
                    ContextCompat.getColor(
                        requireContext(),
                        if (opts.format.supported) R.color.holo_text_secondary else R.color.holo_red
                    )
                )
                vm.updateEncodeOptions(opts)
            }
            override fun onNothingSelected(parent: AdapterView<*>?) {}
        }

        spFormat.onItemSelectedListener = itemSelected
        spBsCodec.onItemSelectedListener = itemSelected
        spCdSpeed.onItemSelectedListener = itemSelected
        spFreq.onItemSelectedListener = itemSelected
        spCh.onItemSelectedListener = itemSelected
        spBits.onItemSelectedListener = itemSelected

        view.findViewById<Button>(R.id.btn_enc_add_files).setOnClickListener { pickFiles.launch(arrayOf("video/*", "audio/*", "*/*")) }
        view.findViewById<Button>(R.id.btn_enc_add_sample).setOnClickListener { vm.addSampleVideoToEncoder() }
        view.findViewById<Button>(R.id.btn_enc_pick_out).setOnClickListener { pickOutDir.launch(null) }
        view.findViewById<Button>(R.id.btn_enc_clear).setOnClickListener { vm.clearEncQueue() }
        btnStart.setOnClickListener {
            vm.updateEncodeOptions(collectOptions())
            vm.startBatchEncode()
        }
        btnCancel.setOnClickListener { vm.cancelEncode() }

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
                launch {
                    vm.encQueue.collect { list -> renderQueue(queueContainer, list) { vm.removeEncFile(it) } }
                }
                launch {
                    vm.encOutTreeUri.collect { uri ->
                        tvOutDir.text = if (uri == null) "Output: app cache/psx_encoded (or pick SAF folder)" else "Output SAF: $uri"
                    }
                }
                launch {
                    vm.encPlan.collect { plan ->
                        tvPlan.text = buildString {
                            append(plan.cmdline)
                            if (plan.error.isNotBlank()) append("\n[").append(plan.status).append("] ").append(plan.error)
                        }
                    }
                }
                launch {
                    vm.encRunning.collect { running ->
                        btnStart.isEnabled = !running
                        btnCancel.isEnabled = running
                    }
                }
                launch { vm.encProgress.collect { progressBar.progress = it } }
                launch { vm.encStatus.collect { tvStatus.text = it } }
                launch { vm.encLog.collect { tvLog.text = it } }
            }
        }
    }

    private fun renderQueue(container: LinearLayout, items: List<BatchQueueItem>, onRemove: (String) -> Unit) {
        container.removeAllViews()
        if (items.isEmpty()) {
            val empty = TextView(requireContext()).apply {
                text = "No files queued. Tap 'Add Files' to begin."
                textSize = 11f
                setPadding(8, 12, 8, 12)
                setTextColor(ContextCompat.getColor(requireContext(), R.color.holo_text_muted))
            }
            container.addView(empty)
            return
        }
        val inf = LayoutInflater.from(requireContext())
        items.forEach { item ->
            val row = inf.inflate(R.layout.item_batch_queue, container, false)
            row.findViewById<TextView>(R.id.tv_item_name).text = item.displayName
            row.findViewById<TextView>(R.id.tv_item_meta).text = "${FileNaming.formatBytes(item.sizeBytes)}${if (item.detail.isNotBlank()) " • ${item.detail}" else ""}"
            val tvSt = row.findViewById<TextView>(R.id.tv_item_status)
            tvSt.text = item.status.name
            val col = when (item.status) {
                QueueItemStatus.DONE -> R.color.holo_green
                QueueItemStatus.FAILED -> R.color.holo_red
                QueueItemStatus.CANCELLED -> R.color.holo_amber
                else -> R.color.holo_blue
            }
            tvSt.setTextColor(ContextCompat.getColor(requireContext(), col))
            row.findViewById<ImageButton>(R.id.btn_item_remove).setOnClickListener { onRemove(item.id) }
            container.addView(row)
        }
    }
}
