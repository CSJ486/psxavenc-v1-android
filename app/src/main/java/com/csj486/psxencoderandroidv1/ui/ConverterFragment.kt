package com.csj486.psxencoderandroidv1.ui

import android.content.Intent
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.Button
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
import com.csj486.psxencoderandroidv1.data.ConvertOptions
import com.csj486.psxencoderandroidv1.data.FileNaming
import com.csj486.psxencoderandroidv1.data.OutputContainer
import com.csj486.psxencoderandroidv1.data.PsxFormat
import com.csj486.psxencoderandroidv1.data.QueueItemStatus
import kotlinx.coroutines.launch

class ConverterFragment : Fragment() {

    private lateinit var vm: MainViewModel

    private val pickFiles = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) {
            uris.forEach {
                try {
                    requireContext().contentResolver.takePersistableUriPermission(it, Intent.FLAG_GRANT_READ_URI_PERMISSION)
                } catch (_: Throwable) {}
            }
            vm.addConvFiles(uris)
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
            vm.setConvOutTreeUri(uri)
        }
    }

    override fun onCreateView(inflater: LayoutInflater, container: ViewGroup?, savedInstanceState: Bundle?): View {
        return inflater.inflate(R.layout.fragment_converter, container, false)
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        vm = (requireActivity() as MainActivity).viewModel

        val queueContainer = view.findViewById<LinearLayout>(R.id.container_conv_queue)
        val tvOutDir = view.findViewById<TextView>(R.id.tv_conv_out_dir)
        val spSrcFmt = view.findViewById<Spinner>(R.id.spinner_conv_src_fmt)
        val spContainer = view.findViewById<Spinner>(R.id.spinner_conv_container)
        val spMode = view.findViewById<Spinner>(R.id.spinner_conv_mode)
        val tvCompat = view.findViewById<TextView>(R.id.tv_conv_compat_note)
        val spVCodec = view.findViewById<Spinner>(R.id.spinner_conv_vcodec)
        val spACodec = view.findViewById<Spinner>(R.id.spinner_conv_acodec)
        val etW = view.findViewById<EditText>(R.id.et_conv_width)
        val etH = view.findViewById<EditText>(R.id.et_conv_height)
        val etFps = view.findViewById<EditText>(R.id.et_conv_fps)
        val spSr = view.findViewById<Spinner>(R.id.spinner_conv_sr)
        val spCh = view.findViewById<Spinner>(R.id.spinner_conv_ch)
        val etVbr = view.findViewById<EditText>(R.id.et_conv_vbitrate)
        val etAbr = view.findViewById<EditText>(R.id.et_conv_abitrate)
        val etQ = view.findViewById<EditText>(R.id.et_conv_quality)
        val etXaCh = view.findViewById<EditText>(R.id.et_conv_xa_ch)
        val etFbRate = view.findViewById<EditText>(R.id.et_conv_fb_rate)
        val tvCaps = view.findViewById<TextView>(R.id.tv_conv_caps)
        val btnStart = view.findViewById<Button>(R.id.btn_conv_start)
        val btnCancel = view.findViewById<Button>(R.id.btn_conv_cancel)
        val progressBar = view.findViewById<ProgressBar>(R.id.progress_conv)
        val tvStatus = view.findViewById<TextView>(R.id.tv_conv_status)
        val tvLog = view.findViewById<TextView>(R.id.tv_conv_log)

        val srcFormats = listOf(-1 to "Auto-detect") + PsxFormat.supportedEntries.map { it.id to it.displayName }
        spSrcFmt.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, srcFormats.map { it.second })

        val containers = OutputContainer.entries
        spContainer.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, containers.map { it.label })

        val modes = listOf("Mux Audio + Video", "Video Only", "Audio Only")
        spMode.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, modes)

        val vCodecs = listOf("mpeg4", "mjpeg", "mpeg1video", "mpeg2video", "ffv1", "rawvideo", "png", "libx264", "libvpx")
        spVCodec.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, vCodecs)

        val aCodecs = listOf("aac", "pcm_s16le", "pcm_s16be", "flac", "opus", "vorbis", "alac", "mp2", "libmp3lame")
        spACodec.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, aCodecs)

        val sampleRates = listOf(0, 18900, 22050, 32000, 37800, 44100, 48000)
        spSr.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, sampleRates.map { if (it == 0) "Source" else "$it Hz" })

        val chOpts = listOf(0 to "Source", 1 to "Mono", 2 to "Stereo")
        spCh.adapter = ArrayAdapter(requireContext(), android.R.layout.simple_spinner_dropdown_item, chOpts.map { it.second })

        fun updateCompatNote() {
            val c = containers[spContainer.selectedItemPosition.coerceIn(containers.indices)]
            val vc = vCodecs[spVCodec.selectedItemPosition.coerceIn(vCodecs.indices)]
            val ac = aCodecs[spACodec.selectedItemPosition.coerceIn(aCodecs.indices)]
            val caps = vm.converterCaps.value
            val warnings = mutableListOf<String>()
            if (caps.loaded) {
                if (!c.audioOnly && !caps.hasVideoEncoder(vc)) warnings.add("Video encoder '$vc' unavailable in this LGPL FFmpeg 8.0.1 build.")
                if (!caps.hasAudioEncoder(ac)) warnings.add("Audio encoder '$ac' unavailable in this LGPL FFmpeg 8.0.1 build.")
                if (!caps.hasMuxer(c.muxerName)) warnings.add("Container muxer '${c.muxerName}' unavailable.")
            } else {
                if (c == OutputContainer.MP3 || ac == "libmp3lame") warnings.add("MP3 requires external libmp3lame (not enabled in default LGPL script).")
                if (vc == "libx264") warnings.add("H.264 requires GPL libx264 (not enabled in default LGPL script).")
                if (c == OutputContainer.WEBM || vc == "libvpx") warnings.add("WebM VP8/VP9 requires external libvpx.")
            }
            tvCompat.text = warnings.joinToString("\n")
        }

        spContainer.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: AdapterView<*>?, v: View?, position: Int, id: Long) {
                val c = containers[position.coerceIn(containers.indices)]
                val vi = vCodecs.indexOf(c.defaultVideoCodec)
                if (vi >= 0) spVCodec.setSelection(vi)
                val ai = aCodecs.indexOf(c.defaultAudioCodec)
                if (ai >= 0) spACodec.setSelection(ai)
                if (c.audioOnly) spMode.setSelection(2)
                updateCompatNote()
            }
            override fun onNothingSelected(parent: AdapterView<*>?) {}
        }

        val codecListener = object : AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: AdapterView<*>?, v: View?, position: Int, id: Long) = updateCompatNote()
            override fun onNothingSelected(parent: AdapterView<*>?) {}
        }
        spVCodec.onItemSelectedListener = codecListener
        spACodec.onItemSelectedListener = codecListener

        fun collectOptions(): ConvertOptions {
            val c = containers[spContainer.selectedItemPosition.coerceIn(containers.indices)]
            return ConvertOptions(
                sourceFormatOverride = srcFormats[spSrcFmt.selectedItemPosition.coerceIn(srcFormats.indices)].first,
                container = c,
                videoCodec = vCodecs[spVCodec.selectedItemPosition.coerceIn(vCodecs.indices)],
                audioCodec = aCodecs[spACodec.selectedItemPosition.coerceIn(aCodecs.indices)],
                extractMode = spMode.selectedItemPosition,
                targetWidth = etW.text.toString().toIntOrNull() ?: 0,
                targetHeight = etH.text.toString().toIntOrNull() ?: 0,
                targetFps = etFps.text.toString().toIntOrNull() ?: 0,
                sampleRate = sampleRates[spSr.selectedItemPosition.coerceIn(sampleRates.indices)],
                channels = chOpts[spCh.selectedItemPosition.coerceIn(chOpts.indices)].first,
                videoBitrateKbps = etVbr.text.toString().toIntOrNull() ?: 0,
                audioBitrateKbps = etAbr.text.toString().toIntOrNull() ?: 128,
                quality = etQ.text.toString().toIntOrNull() ?: 5,
                selectedXaChannel = etXaCh.text.toString().toIntOrNull() ?: -1,
                fallbackSpuRate = etFbRate.text.toString().toIntOrNull() ?: 44100
            )
        }

        view.findViewById<Button>(R.id.btn_conv_add_files).setOnClickListener { pickFiles.launch(arrayOf("*/*")) }
        view.findViewById<Button>(R.id.btn_conv_pick_out).setOnClickListener { pickOutDir.launch(null) }
        view.findViewById<Button>(R.id.btn_conv_clear).setOnClickListener { vm.clearConvQueue() }
        btnStart.setOnClickListener {
            vm.updateConvertOptions(collectOptions())
            vm.startBatchConvert()
        }
        btnCancel.setOnClickListener { vm.cancelConvert() }

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
                launch {
                    vm.convQueue.collect { list -> renderQueue(queueContainer, list) { vm.removeConvFile(it) } }
                }
                launch {
                    vm.convOutTreeUri.collect { uri ->
                        tvOutDir.text = if (uri == null) "Output: app cache/psx_converted (or pick SAF folder)" else "Output SAF: $uri"
                    }
                }
                launch {
                    vm.converterCaps.collect { caps ->
                        tvCaps.text = caps.formatMatrix()
                        updateCompatNote()
                    }
                }
                launch {
                    vm.convRunning.collect { running ->
                        btnStart.isEnabled = !running
                        btnCancel.isEnabled = running
                    }
                }
                launch { vm.convProgress.collect { progressBar.progress = it } }
                launch { vm.convStatus.collect { tvStatus.text = it } }
                launch { vm.convLog.collect { tvLog.text = it } }
            }
        }
    }

    private fun renderQueue(container: LinearLayout, items: List<BatchQueueItem>, onRemove: (String) -> Unit) {
        container.removeAllViews()
        if (items.isEmpty()) {
            val empty = TextView(requireContext()).apply {
                text = "No PSX files queued. Tap 'Add Files' to select STR/XA/ADP/SPU/VAG/SBS."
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
