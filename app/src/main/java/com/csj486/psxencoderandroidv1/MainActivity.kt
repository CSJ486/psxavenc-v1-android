package com.csj486.psxencoderandroidv1

import android.os.Bundle
import android.view.View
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
import com.csj486.psxencoderandroidv1.R
import com.csj486.psxencoderandroidv1.about.AboutActivity
import com.csj486.psxencoderandroidv1.pimp.PimpFragment
import com.csj486.psxencoderandroidv1.ui.ConverterFragment
import com.csj486.psxencoderandroidv1.ui.EncoderFragment
import com.csj486.psxencoderandroidv1.ui.HomeFragment
import com.csj486.psxencoderandroidv1.ui.MainViewModel
import com.csj486.psxencoderandroidv1.ui.SettingsFragment
import kotlinx.coroutines.launch

/**
 * Classic Android Holo Dark shell using FragmentActivity (NOT AppCompatActivity,
 * because AppCompat requires Theme.AppCompat and rejects @android:style/Theme.Holo).
 */
class MainActivity : FragmentActivity() {

    lateinit var viewModel: MainViewModel
        private set

    private lateinit var tabViews: List<Triple<LinearLayout, TextView, View>>
    private lateinit var tvNativePill: TextView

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
            Triple(findViewById(R.id.tab_pimp), findViewById(R.id.tab_pimp_text), findViewById(R.id.tab_pimp_indicator)),
            Triple(findViewById(R.id.tab_settings), findViewById(R.id.tab_settings_text), findViewById(R.id.tab_settings_indicator))
        )

        tabViews.forEachIndexed { idx, (container, _, _) ->
            container.setOnClickListener { viewModel.selectTab(idx) }
        }

        if (savedInstanceState == null) {
            showTab(0)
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
            3 -> PimpFragment()
            else -> SettingsFragment()
        }
        fm.beginTransaction().replace(R.id.fragment_container, frag, tag).commit()
    }
}
