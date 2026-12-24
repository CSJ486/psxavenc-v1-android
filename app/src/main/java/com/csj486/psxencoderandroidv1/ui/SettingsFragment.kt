package com.csj486.psxencoderandroidv1.ui

import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.CheckBox
import android.widget.LinearLayout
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
import com.csj486.psxencoderandroidv1.about.AboutActivity
import com.csj486.psxencoderandroidv1.data.PsxFormat
import kotlinx.coroutines.launch

class SettingsFragment : Fragment() {

    private lateinit var vm: MainViewModel
    private lateinit var spVerifyFmt: Spinner
    private lateinit var cbEcc: CheckBox

    private val pickVerifyFile = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            val fmt = PsxFormat.supportedEntries[spVerifyFmt.selectedItemPosition.coerceIn(PsxFormat.supportedEntries.indices)]
            vm.verifyUri(uri, fmt, cbEcc.isChecked)
        }
    }

    override fun onCreateView(inflater: LayoutInflater, container: ViewGroup?, savedInstanceState: Bundle?): View {
        return inflater.inflate(R.layout.fragment_settings, container, false)
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        vm = (requireActivity() as MainActivity).viewModel
        val tvBuild = view.findViewById<TextView>(R.id.tv_settings_build_info)
        val tvSummary = view.findViewById<TextView>(R.id.tv_verify_summary)
        val issuesBox = view.findViewById<LinearLayout>(R.id.container_verify_issues)
        spVerifyFmt = view.findViewById(R.id.spinner_verify_format)
        cbEcc = view.findViewById(R.id.cb_verify_ecc)

        spVerifyFmt.adapter = ArrayAdapter(
            requireContext(),
            android.R.layout.simple_spinner_dropdown_item,
            PsxFormat.supportedEntries.map { it.displayName }
        )

        view.findViewById<Button>(R.id.btn_settings_refresh).setOnClickListener { vm.refreshNativeStatus() }
        view.findViewById<Button>(R.id.btn_settings_verify).setOnClickListener { pickVerifyFile.launch(arrayOf("*/*")) }
        view.findViewById<Button>(R.id.btn_settings_selftest).setOnClickListener {
            vm.generateSelfTestSample()
            vm.selectTab(1)
        }
        view.findViewById<Button>(R.id.btn_settings_sample_video).setOnClickListener {
            vm.addSampleVideoToEncoder()
            vm.selectTab(1)
        }
        view.findViewById<Button>(R.id.btn_settings_about).setOnClickListener {
            AboutActivity.launch(requireContext())
        }

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
                launch {
                    vm.buildInfo.collect { info ->
                        tvBuild.text = buildString {
                            append("libpsxavenc.so: ${if (info.loaded) "LOADED" else "NOT LOADED"}\n")
                            append("Upstream:       ${info.upstreamRepo}\n")
                            append("Commit:         ${info.upstreamCommit.take(12)} (tag ${info.upstreamTag})\n")
                            append("ABI:            ${info.abi}\n")
                            append("FFmpeg:         ${info.ffmpegVersion}\n")
                            append("libavformat:    ${info.libavformat}\n")
                            append("libavcodec:     ${info.libavcodec}\n")
                            append("libavutil:      ${info.libavutil}\n")
                            append("libswresample:  ${info.libswresample}\n")
                            append("libswscale:     ${info.libswscale}\n")
                            append("ADP / STRV:     YES / YES\n")
                            append("STRSPU:         NO (unimplemented upstream)\n")
                            if (info.loadError.isNotBlank()) append("Load error:     ${info.loadError}")
                        }
                    }
                }
                launch {
                    vm.verifyReport.collect { rep ->
                        issuesBox.removeAllViews()
                        if (rep == null) return@collect
                        tvSummary.text = rep.summary
                        tvSummary.setTextColor(
                            ContextCompat.getColor(requireContext(), if (rep.passed) R.color.holo_green else R.color.holo_red)
                        )
                        val inf = LayoutInflater.from(requireContext())
                        rep.issues.forEach { issue ->
                            val row = inf.inflate(R.layout.item_verify_issue, issuesBox, false)
                            val hdr = row.findViewById<TextView>(R.id.tv_issue_header)
                            hdr.text = "[${issue.severity}] ${issue.code} @ offset ${issue.offset}"
                            hdr.setTextColor(
                                ContextCompat.getColor(
                                    requireContext(),
                                    if (issue.severity == "ERROR") R.color.holo_red else R.color.holo_amber
                                )
                            )
                            row.findViewById<TextView>(R.id.tv_issue_msg).text = issue.message
                            issuesBox.addView(row)
                        }
                    }
                }
            }
        }
    }
}
