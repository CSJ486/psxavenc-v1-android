package com.example.psxvideoencoder.ui

import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.ArrayAdapter
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.content.ContextCompat
import androidx.fragment.app.Fragment
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.example.R
import com.example.databinding.FragmentVerifyBinding
import com.example.databinding.ItemVerifyIssueBinding
import com.example.psxvideoencoder.data.FileNaming
import com.example.psxvideoencoder.data.PsxFormat
import com.example.psxvideoencoder.nativebridge.NativePsxAvEnc
import com.example.psxvideoencoder.nativebridge.VerifyReport
import kotlinx.coroutines.launch
import java.util.Locale

class VerifyFragment : Fragment() {

    private var _binding: FragmentVerifyBinding? = null
    private val binding get() = _binding!!
    private lateinit var viewModel: MainViewModel

    private val pickVerifyFile = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri != null) {
            viewModel.selectVerifyInput(uri)
        }
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentVerifyBinding.inflate(inflater, container, false)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        viewModel = ViewModelProvider(requireActivity())[MainViewModel::class.java]

        val formatLabels = PsxFormat.entries.map { "${it.cliName} - ${it.description}" }
        val adapter = ArrayAdapter(requireContext(), android.R.layout.simple_dropdown_item_1line, formatLabels)
        binding.dropdownVerifyFormat.setAdapter(adapter)
        binding.dropdownVerifyFormat.setOnItemClickListener { _, _, position, _ ->
            viewModel.setVerifyFormat(PsxFormat.entries[position])
        }

        binding.btnPickVerifyFile.setOnClickListener {
            pickVerifyFile.launch(arrayOf("*/*"))
        }
        binding.btnRunVerify.setOnClickListener {
            viewModel.runVerifySelected()
        }

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
                viewModel.verifyState.collect { st -> render(st) }
            }
        }
    }

    private fun render(st: VerifyScreenState) {
        if (!NativePsxAvEnc.isLoaded) {
            binding.cardVerifyNativeBanner.visibility = View.VISIBLE
            binding.tvVerifyNativeError.text = NativePsxAvEnc.loadError ?: getString(R.string.native_missing_hint)
            binding.btnRunVerify.isEnabled = false
        } else {
            binding.cardVerifyNativeBanner.visibility = View.GONE
            binding.btnRunVerify.isEnabled = st.selectedUri != null && !st.running
        }

        binding.tvVerifySelectedFile.text = if (st.selectedFileName.isNotBlank()) {
            st.selectedFileName
        } else {
            getString(R.string.verify_no_file)
        }

        val fmtLabel = "${st.selectedFormat.cliName} - ${st.selectedFormat.description}"
        if (binding.dropdownVerifyFormat.text.toString() != fmtLabel) {
            binding.dropdownVerifyFormat.setText(fmtLabel, false)
        }

        binding.progressVerify.visibility = if (st.running) View.VISIBLE else View.GONE

        if (st.errorText != null) {
            binding.cardVerifyReport.visibility = View.VISIBLE
            binding.tvVerifyVerdict.text = getString(R.string.stage_failed)
            binding.tvVerifyVerdict.setTextColor(ContextCompat.getColor(requireContext(), R.color.md_error))
            binding.tvVerifyDetails.text = st.errorText
            binding.containerVerifyIssues.removeAllViews()
            return
        }

        val rep = st.report
        if (rep == null) {
            binding.cardVerifyReport.visibility = View.GONE
            return
        }

        binding.cardVerifyReport.visibility = View.VISIBLE
        val (verdictLabel, verdictColor) = when (rep.verdict) {
            VerifyReport.VERDICT_PASS -> "VERDICT: PASS" to ContextCompat.getColor(requireContext(), R.color.status_pass)
            VerifyReport.VERDICT_PASS_WITH_WARNINGS -> "VERDICT: PASS WITH WARNINGS" to ContextCompat.getColor(requireContext(), R.color.status_warn)
            else -> "VERDICT: FAIL" to ContextCompat.getColor(requireContext(), R.color.md_error)
        }
        binding.tvVerifyVerdict.text = verdictLabel
        binding.tvVerifyVerdict.setTextColor(verdictColor)

        val sb = StringBuilder()
        sb.appendLine("Size: ${FileNaming.formatBytes(rep.fileSizeBytes)} (${rep.fileSizeBytes} bytes)")
        sb.appendLine("Sectors/Blocks: ${rep.totalSectors} (audio=${rep.audioSectors}, video=${rep.videoSectors}, other=${rep.otherSectors})")
        sb.appendLine("Frames found: ${rep.framesFound} | EOF audio sectors: ${rep.eofFlaggedAudioSectors}")
        sb.appendLine("Errors: ${rep.errorCount} | Warnings: ${rep.warningCount}")
        if (rep.videoDurationSec > 0.0 || rep.audioCoverageSec > 0.0) {
            sb.appendLine(
                String.format(
                    Locale.US,
                    "Audio coverage: %.2f s of %.2f s video (U8)",
                    rep.audioCoverageSec,
                    rep.videoDurationSec
                )
            )
        }
        if (rep.structureCheckOnly) {
            sb.appendLine("Note: structure check only (SPU/VAG)")
        }
        binding.tvVerifyDetails.text = sb.toString().trim()

        binding.containerVerifyIssues.removeAllViews()
        val inflater = LayoutInflater.from(requireContext())
        for (iss in rep.issues) {
            val itemBinding = ItemVerifyIssueBinding.inflate(inflater, binding.containerVerifyIssues, false)
            val prefix = if (iss.severity >= 2) "ERROR" else "WARN"
            itemBinding.tvIssueHeader.text = String.format(
                Locale.US,
                "[%s] sector=%d offset=0x%X",
                prefix,
                iss.sectorIndex,
                iss.byteOffset
            )
            itemBinding.tvIssueHeader.setTextColor(
                ContextCompat.getColor(
                    requireContext(),
                    if (iss.severity >= 2) R.color.md_error else R.color.status_warn
                )
            )
            itemBinding.tvIssueMessage.text = iss.message
            binding.containerVerifyIssues.addView(itemBinding.root)
        }
    }

    override fun onDestroyView() {
        super.onDestroyView()
        _binding = null
    }
}
