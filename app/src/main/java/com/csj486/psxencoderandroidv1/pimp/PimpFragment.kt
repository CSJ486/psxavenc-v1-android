package com.csj486.psxencoderandroidv1.pimp

import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.ViewCompositionStrategy
import androidx.fragment.app.Fragment
import androidx.lifecycle.ViewModelProvider
import com.csj486.psxencoderandroidv1.about.PsxAboutTheme

/**
 * Hosts the Material 3 Compose PiMP Movie Disc Builder as a top-level tab in MainActivity.
 */
class PimpFragment : Fragment() {

    private lateinit var pimpViewModel: PimpViewModel

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        pimpViewModel = ViewModelProvider(requireActivity())[PimpViewModel::class.java]
        return ComposeView(requireContext()).apply {
            setViewCompositionStrategy(ViewCompositionStrategy.DisposeOnViewTreeLifecycleDestroyed)
            setContent {
                PsxAboutTheme(dynamicColor = false) {
                    PimpScreen(viewModel = pimpViewModel)
                }
            }
        }
    }
}
