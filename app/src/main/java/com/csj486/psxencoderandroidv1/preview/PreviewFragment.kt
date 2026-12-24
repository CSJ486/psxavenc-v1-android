package com.csj486.psxencoderandroidv1.preview

import android.content.Intent
import android.content.res.Configuration
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.ViewCompositionStrategy
import androidx.fragment.app.Fragment
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.csj486.psxencoderandroidv1.ui.MainViewModel
import kotlinx.coroutines.launch

/**
 * Hosts the Material 3 Compose Preview player inside MainActivity's tab container.
 * Uses SAF OpenDocument / OpenMultipleDocuments without copying large movies into RAM.
 */
class PreviewFragment : Fragment() {

    private lateinit var previewViewModel: PreviewViewModel
    private lateinit var mainViewModel: MainViewModel

    private val pickSingleLauncher = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri != null) {
            takeReadPermissionSafely(uri)
            previewViewModel.openUri(uri, addToPlaylist = true)
        }
    }

    private val pickMultipleLauncher = registerForActivityResult(
        ActivityResultContracts.OpenMultipleDocuments()
    ) { uris ->
        if (uris.isNotEmpty()) {
            uris.forEach { takeReadPermissionSafely(it) }
            previewViewModel.addFilesToPlaylist(uris)
        }
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        previewViewModel = ViewModelProvider(requireActivity())[PreviewViewModel::class.java]
        mainViewModel = ViewModelProvider(requireActivity())[MainViewModel::class.java]

        viewLifecycleOwner.lifecycleScope.launch {
            viewLifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
                mainViewModel.pendingPreviewUri.collect { uri ->
                    if (uri != null) {
                        mainViewModel.consumePendingPreviewUri()
                        previewViewModel.openUri(uri, addToPlaylist = true)
                    }
                }
            }
        }

        val isLandscape = resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
        if (isLandscape && previewViewModel.uiState.value.settings.autoFullscreenLandscape &&
            previewViewModel.uiState.value.mediaInfo?.hasVideo == true
        ) {
            previewViewModel.setFullScreen(true)
        }

        return ComposeView(requireContext()).apply {
            setViewCompositionStrategy(ViewCompositionStrategy.DisposeOnViewTreeLifecycleDestroyed)
            setContent {
                PreviewScreen(
                    viewModel = previewViewModel,
                    onPickSingleFile = { pickSingleLauncher.launch(arrayOf("*/*")) },
                    onPickMultipleFiles = { pickMultipleLauncher.launch(arrayOf("*/*")) }
                )
            }
        }
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        if (!::previewViewModel.isInitialized) return
        val cur = previewViewModel.uiState.value
        if (cur.settings.autoFullscreenLandscape && cur.mediaInfo?.hasVideo == true) {
            val isLandscape = newConfig.orientation == Configuration.ORIENTATION_LANDSCAPE
            if (isLandscape && !cur.isFullScreen) {
                previewViewModel.setFullScreen(true)
            } else if (!isLandscape && cur.isFullScreen) {
                previewViewModel.setFullScreen(false)
            }
        }
    }

    override fun onPause() {
        if (::previewViewModel.isInitialized) {
            previewViewModel.onHostPause()
        }
        super.onPause()
    }

    override fun onResume() {
        super.onResume()
        if (::previewViewModel.isInitialized) {
            previewViewModel.onHostResume()
        }
    }

    override fun onDestroyView() {
        (activity as? com.csj486.psxencoderandroidv1.MainActivity)?.setFullScreenChromeHidden(false)
        super.onDestroyView()
    }

    private fun takeReadPermissionSafely(uri: android.net.Uri) {
        try {
            requireContext().contentResolver.takePersistableUriPermission(
                uri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION
            )
        } catch (_: SecurityException) {
            // Non-persistable URI grants (e.g., ACTION_VIEW or transient pickers) are still readable.
        }
    }
}
