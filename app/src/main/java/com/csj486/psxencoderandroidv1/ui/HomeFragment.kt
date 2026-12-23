package com.csj486.psxencoderandroidv1.ui

import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.TextView
import androidx.core.content.ContextCompat
import androidx.fragment.app.Fragment
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.csj486.psxencoderandroidv1.MainActivity
import com.csj486.psxencoderandroidv1.R
import kotlinx.coroutines.launch

class HomeFragment : Fragment() {
    override fun onCreateView(inflater: LayoutInflater, container: ViewGroup?, savedInstanceState: Bundle?): View {
        return inflater.inflate(R.layout.fragment_home, container, false)
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        val vm = (requireActivity() as MainActivity).viewModel
        val tvState = view.findViewById<TextView>(R.id.tv_home_native_state)
        val tvQueues = view.findViewById<TextView>(R.id.tv_home_queue_summary)
        val tvMatrix = view.findViewById<TextView>(R.id.tv_home_converter_matrix)

        view.findViewById<Button>(R.id.btn_go_encoder).setOnClickListener { vm.selectTab(1) }
        view.findViewById<Button>(R.id.btn_go_converter).setOnClickListener { vm.selectTab(2) }

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
                launch {
                    vm.buildInfo.collect { info ->
                        if (info.loaded) {
                            tvState.text = "READY: libpsxavenc.so (${info.abi}) | FFmpeg ${info.ffmpegVersion}"
                            tvState.setTextColor(ContextCompat.getColor(requireContext(), R.color.holo_green))
                        } else {
                            tvState.text = "NOT LOADED: libpsxavenc.so missing (build via NDK + FFmpeg 8.0.1)\n${info.loadError}"
                            tvState.setTextColor(ContextCompat.getColor(requireContext(), R.color.holo_amber))
                        }
                    }
                }
                launch {
                    vm.encQueue.collect { q ->
                        tvQueues.text = "Encoder queue: ${q.size} | Converter queue: ${vm.convQueue.value.size}"
                    }
                }
                launch {
                    vm.convQueue.collect { q ->
                        tvQueues.text = "Encoder queue: ${vm.encQueue.value.size} | Converter queue: ${q.size}"
                    }
                }
                launch {
                    vm.converterCaps.collect { caps ->
                        if (caps.loaded) {
                            tvMatrix.text = caps.formatMatrix()
                        }
                    }
                }
            }
        }
    }
}
