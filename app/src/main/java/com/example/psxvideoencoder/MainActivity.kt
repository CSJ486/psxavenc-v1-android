package com.example.psxvideoencoder

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.updatePadding
import androidx.fragment.app.Fragment
import com.example.R
import com.example.databinding.ActivityMainBinding
import com.example.psxvideoencoder.ui.AboutFragment
import com.example.psxvideoencoder.ui.EncodeFragment
import com.example.psxvideoencoder.ui.VerifyFragment

class MainActivity : AppCompatActivity() {

    private lateinit var binding: ActivityMainBinding

    private val requestNotifPermission = registerForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) { _ ->
        // Foreground service still runs and UI displays progress even if denied (A2).
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)

        ViewCompat.setOnApplyWindowInsetsListener(binding.rootCoordinator) { _, insets ->
            val sys = insets.getInsets(WindowInsetsCompat.Type.systemBars())
            binding.appBar.updatePadding(top = sys.top)
            binding.bottomNavigation.updatePadding(bottom = sys.bottom)
            insets
        }

        if (savedInstanceState == null) {
            showFragment(TAG_ENCODE) { EncodeFragment() }
            binding.bottomNavigation.selectedItemId = R.id.nav_encode
        }

        binding.bottomNavigation.setOnItemSelectedListener { item ->
            when (item.itemId) {
                R.id.nav_encode -> {
                    showFragment(TAG_ENCODE) { EncodeFragment() }
                    true
                }
                R.id.nav_verify -> {
                    showFragment(TAG_VERIFY) { VerifyFragment() }
                    true
                }
                R.id.nav_about -> {
                    showFragment(TAG_ABOUT) { AboutFragment() }
                    true
                }
                else -> false
            }
        }

        requestPostNotificationsIfNeeded()
    }

    fun switchToVerifyTab() {
        binding.bottomNavigation.selectedItemId = R.id.nav_verify
    }

    private fun showFragment(tag: String, factory: () -> Fragment) {
        val fm = supportFragmentManager
        val target = fm.findFragmentByTag(tag) ?: factory()
        val tx = fm.beginTransaction()
        for (existing in fm.fragments) {
            if (existing !== target) {
                tx.hide(existing)
            }
        }
        if (target.isAdded) {
            tx.show(target)
        } else {
            tx.add(R.id.fragment_container, target, tag)
        }
        tx.commit()
    }

    private fun requestPostNotificationsIfNeeded() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val granted = ContextCompat.checkSelfPermission(
                this,
                Manifest.permission.POST_NOTIFICATIONS
            ) == PackageManager.PERMISSION_GRANTED
            if (!granted) {
                requestNotifPermission.launch(Manifest.permission.POST_NOTIFICATIONS)
            }
        }
    }

    companion object {
        private const val TAG_ENCODE = "tab_encode"
        private const val TAG_VERIFY = "tab_verify"
        private const val TAG_ABOUT = "tab_about"
    }
}
