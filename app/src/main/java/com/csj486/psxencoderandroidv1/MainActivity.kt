package com.csj486.psxencoderandroidv1

import android.content.Intent
import android.content.res.Configuration
import android.os.Bundle
import android.view.View
import android.view.ViewGroup
import android.widget.HorizontalScrollView
import android.widget.ImageButton
import android.widget.LinearLayout
import android.widget.TextView
import androidx.core.content.ContextCompat
import androidx.fragment.app.Fragment
import androidx.fragment.app.FragmentActivity
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.csj486.psxencoderandroidv1.about.AboutActivity
import com.csj486.psxencoderandroidv1.about.AboutFragment
import com.csj486.psxencoderandroidv1.pimp.PimpFragment
import com.csj486.psxencoderandroidv1.preview.PreviewFragment
import com.csj486.psxencoderandroidv1.ui.ConverterFragment
import com.csj486.psxencoderandroidv1.ui.EncoderFragment
import com.csj486.psxencoderandroidv1.ui.HomeFragment
import com.csj486.psxencoderandroidv1.ui.MainViewModel
import com.csj486.psxencoderandroidv1.ui.SettingsFragment
import kotlinx.coroutines.launch

/**
 * Classic Android Holo Dark shell using FragmentActivity (NOT AppCompatActivity,
 * because AppCompat requires Theme.AppCompat and rejects @android:style/Theme.Holo).
 *
 * Supports 7 adaptive destinations:
 * 0: Home, 1: Encoder, 2: Converter, 3: Preview, 4: PiMP, 5: Settings, 6: About.
 */
class MainActivity : FragmentActivity() {

    lateinit var viewModel: MainViewModel
        private set

    private lateinit var tabViews: List<Triple<LinearLayout, TextView, View>>
    private lateinit var tvNativePill: TextView
    private var fullScreenChromeHidden = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        viewModel = ViewModelProvider(this)[MainViewModel::class.java]
        tvNativePill = findViewById(R.id.tv_native_pill)
        findViewById<ImageButton>(R.id.btn_action_info).setOnClickListener {
            AboutActivity.launch(this)
        }

        tabViews = listOf(
            Triple(findViewById(R.id.tab_home), findViewById(R.id.tab_home_text), findViewById(R.id.tab_home_indicator)),
            Triple(findViewById(R.id.tab_encoder), findViewById(R.id.tab_encoder_text), findViewById(R.id.tab_encoder_indicator)),
            Triple(findViewById(R.id.tab_converter), findViewById(R.id.tab_converter_text), findViewById(R.id.tab_converter_indicator)),
            Triple(findViewById(R.id.tab_preview), findViewById(R.id.tab_preview_text), findViewById(R.id.tab_preview_indicator)),
            Triple(findViewById(R.id.tab_pimp), findViewById(R.id.tab_pimp_text), findViewById(R.id.tab_pimp_indicator)),
            Triple(findViewById(R.id.tab_settings), findViewById(R.id.tab_settings_text), findViewById(R.id.tab_settings_indicator)),
            Triple(findViewById(R.id.tab_about), findViewById(R.id.tab_about_text), findViewById(R.id.tab_about_indicator))
        )

        tabViews.forEachIndexed { idx, (container, _, _) ->
            container.setOnClickListener { viewModel.selectTab(idx) }
        }

        if (savedInstanceState == null) {
            if (!handleIncomingMediaIntent(intent)) {
                showTab(0)
            }
        }

        lifecycleScope.launch {
            repeatOnLifecycle(Lifecycle.State.STARTED) {
                launch {
                    viewModel.selectedTab.collect { showTab(it) }
                }
                launch {
                    viewModel.buildInfo.collect { info ->
                        if (info.loaded) {
                            tvNativePill.text = "NATIVE: OK"
                            tvNativePill.setTextColor(ContextCompat.getColor(this@MainActivity, R.color.holo_green))
                        } else {
                            tvNativePill.text = "NO .SO"
                            tvNativePill.setTextColor(ContextCompat.getColor(this@MainActivity, R.color.holo_amber))
                        }
                    }
                }
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleIncomingMediaIntent(intent)
    }

    private fun handleIncomingMediaIntent(intent: Intent?): Boolean {
        if (intent == null) return false
        val uri = when (intent.action) {
            Intent.ACTION_VIEW -> intent.data
            else -> null
        } ?: return false
        viewModel.enqueuePreviewUri(uri)
        showTab(3)
        return true
    }

    private fun showTab(index: Int) {
        val activeColor = ContextCompat.getColor(this, R.color.holo_text_primary)
        val inactiveColor = ContextCompat.getColor(this, R.color.holo_text_secondary)
        val holoBlue = ContextCompat.getColor(this, R.color.holo_blue)
        val transparent = ContextCompat.getColor(this, android.R.color.transparent)

        tabViews.forEachIndexed { i, (_, text, indicator) ->
            val selected = i == index
            text.setTextColor(if (selected) activeColor else inactiveColor)
            indicator.setBackgroundColor(if (selected) holoBlue else transparent)
        }

        val tag = "tab_$index"
        val fm = supportFragmentManager
        if (fm.findFragmentByTag(tag)?.isVisible == true) return

        val frag: Fragment = fm.findFragmentByTag(tag) ?: when (index) {
            0 -> HomeFragment()
            1 -> EncoderFragment()
            2 -> ConverterFragment()
            3 -> PreviewFragment()
            4 -> PimpFragment()
            5 -> SettingsFragment()
            else -> AboutFragment()
        }
        if (index != 3) {
            setFullScreenChromeHidden(false)
        }
        fm.beginTransaction().replace(R.id.fragment_container, frag, tag).commit()
        scrollSelectedTabIntoView(index)
    }

    override fun onResume() {
        super.onResume()
        if (fullScreenChromeHidden && viewModel.selectedTab.value != 3) {
            setFullScreenChromeHidden(false)
        }
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        if (!fullScreenChromeHidden) {
            refreshVisibleChromeLayout()
            scrollSelectedTabIntoView(viewModel.selectedTab.value)
        }
    }

    /**
     * Hides or restores the Holo action bar and tab bar/rail so landscape fullscreen
     * video in the Preview tab can occupy the full window on both phone and w720dp layouts.
     */
    fun setFullScreenChromeHidden(hidden: Boolean) {
        fullScreenChromeHidden = hidden
        val vis = if (hidden) View.GONE else View.VISIBLE
        findViewById<View>(R.id.holo_action_bar)?.visibility = vis
        findViewById<View>(R.id.holo_action_bar_divider)?.visibility = vis
        findViewById<View>(R.id.holo_tab_container)?.visibility = vis
        findViewById<View>(R.id.holo_tab_rail)?.visibility = vis
        findViewById<View>(R.id.holo_tab_divider)?.visibility = vis

        if (!hidden) {
            refreshVisibleChromeLayout()
            scrollSelectedTabIntoView(viewModel.selectedTab.value)
        }
    }

    private fun refreshVisibleChromeLayout() {
        val actionBar = findViewById<View>(R.id.holo_action_bar)
        val tabContainer = findViewById<View>(R.id.holo_tab_container)
        val tabScroll = findViewById<HorizontalScrollView>(R.id.holo_tab_scroll)
        val tabRail = findViewById<View>(R.id.holo_tab_rail)
        val tabBar = findViewById<ViewGroup>(R.id.holo_tab_bar)

        tabScroll?.visibility = View.VISIBLE
        if (tabBar != null) {
            tabBar.visibility = View.VISIBLE
            tabBar.alpha = 1f
            tabBar.translationX = 0f
            tabBar.translationY = 0f
            for (i in 0 until tabBar.childCount) {
                val child = tabBar.getChildAt(i)
                child.visibility = View.VISIBLE
                child.alpha = 1f
                child.translationX = 0f
                child.translationY = 0f
            }
            forceLayoutTree(tabBar)
            tabBar.invalidate()
        }
        if (tabScroll != null) {
            forceLayoutTree(tabScroll)
            tabScroll.invalidate()
        }
        tabContainer?.requestLayout()
        tabContainer?.invalidate()
        tabRail?.let {
            forceLayoutTree(it)
            it.invalidate()
        }
        actionBar?.let {
            forceLayoutTree(it)
            it.invalidate()
        }
        (actionBar?.parent as? View)?.let { root ->
            root.requestLayout()
            root.invalidate()
        }
    }

    private fun forceLayoutTree(view: View) {
        view.forceLayout()
        if (view is ViewGroup) {
            for (i in 0 until view.childCount) {
                forceLayoutTree(view.getChildAt(i))
            }
        }
    }

    private fun scrollSelectedTabIntoView(index: Int) {
        val tabScroll = findViewById<HorizontalScrollView>(R.id.holo_tab_scroll) ?: return
        val selectedTab = tabViews.getOrNull(index)?.first ?: return
        tabScroll.post {
            if (fullScreenChromeHidden || isFinishing || isDestroyed) return@post
            val tabBar = findViewById<View>(R.id.holo_tab_bar)
            if (tabBar != null && (tabBar.width == 0 || tabBar.height == 0)) {
                forceLayoutTree(tabScroll)
                tabScroll.requestLayout()
            }
            val scrollWidth = tabScroll.width
            if (scrollWidth > 0 && selectedTab.width > 0) {
                val targetX = (selectedTab.left - (scrollWidth - selectedTab.width) / 2).coerceAtLeast(0)
                tabScroll.scrollTo(targetX, 0)
            } else {
                tabScroll.scrollTo(0, 0)
            }
            tabBar?.invalidate()
            tabScroll.invalidate()
        }
    }
}
