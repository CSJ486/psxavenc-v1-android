package com.example.psxvideoencoder.ui

import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.fragment.app.Fragment
import androidx.lifecycle.ViewModelProvider
import com.example.databinding.FragmentAboutBinding

class AboutFragment : Fragment() {

    private var _binding: FragmentAboutBinding? = null
    private val binding get() = _binding!!
    private lateinit var viewModel: MainViewModel

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentAboutBinding.inflate(inflater, container, false)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        viewModel = ViewModelProvider(requireActivity())[MainViewModel::class.java]
        binding.tvAboutBuildInfo.text = viewModel.readNativeBuildInfo()
        binding.tvAboutUpstreamLicense.text = UPSTREAM_ZLIB_LICENSE
        binding.tvAboutAppLicense.text = APP_WRAPPER_LICENSE_NOTICE
    }

    override fun onDestroyView() {
        super.onDestroyView()
        _binding = null
    }

    companion object {
        private const val UPSTREAM_ZLIB_LICENSE =
            "psxavenc-hd (https://github.com/ggieggie/psxavenc-hd, commit 510b11ba44725037ce0b8ab043819fab6b16a33c)\n\n" +
                "Copyright (c) 2019 Ben \"GreaseMonkey\" Russell\n" +
                "Copyright (c) 2019, 2020, 2023 Adrian \"asie\" Siekierka\n\n" +
                "This software is provided 'as-is', without any express or implied warranty. " +
                "In no event will the authors be held liable for any damages arising from the use of this software.\n\n" +
                "Permission is granted to anyone to use this software for any purpose, including commercial applications, " +
                "and to alter it and redistribute it freely, subject to the following restrictions:\n" +
                "1. The origin of this software must not be misrepresented; you must not claim that you wrote the original software.\n" +
                "2. Altered source versions must be plainly marked as such, and must not be misrepresented as being the original software.\n" +
                "3. This notice may not be removed or altered from any source distribution."

        private const val APP_WRAPPER_LICENSE_NOTICE =
            "No license has been chosen yet by the repository owner for the Android wrapper source code in this project (see LICENSE-APP.txt)."
    }
}
