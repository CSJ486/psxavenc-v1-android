package com.csj486.psxencoderandroidv1.about

import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.ViewCompositionStrategy
import androidx.fragment.app.Fragment
import androidx.lifecycle.ViewModelProvider
import com.csj486.psxencoderandroidv1.ui.MainViewModel

/**
 * Hosts the Material 3 Compose About & Legal screen as a top-level destination in MainActivity.
 * Keeps AboutActivity intact for action-bar info icon and Settings "About" entry compatibility.
 */
class AboutFragment : Fragment() {

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        val mainViewModel = ViewModelProvider(requireActivity())[MainViewModel::class.java]
        return ComposeView(requireContext()).apply {
            setViewCompositionStrategy(ViewCompositionStrategy.DisposeOnViewTreeLifecycleDestroyed)
            setContent {
                PsxAboutTheme(dynamicColor = false) {
                    AboutScreen(
                        onCloseActivity = { mainViewModel.selectTab(0) }
                    )
                }
            }
        }
    }
}
