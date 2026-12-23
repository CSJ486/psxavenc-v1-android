package com.csj486.psxencoderandroidv1

import android.content.Context
import android.content.Intent
import android.view.View
import android.widget.Button
import android.widget.ImageButton
import android.widget.LinearLayout
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.test.core.app.ApplicationProvider
import com.csj486.psxencoderandroidv1.about.AboutActivity
import com.csj486.psxencoderandroidv1.about.AboutCatalog
import com.csj486.psxencoderandroidv1.about.AboutScreen
import com.csj486.psxencoderandroidv1.about.PsxAboutTheme
import com.csj486.psxencoderandroidv1.service.EncodeService
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [36])
class AboutAndIdentityTest {

    @get:Rule
    val composeRule = createComposeRule()

    private fun context(): Context = ApplicationProvider.getApplicationContext()

    @Test
    fun `version metadata resolves dynamically from PackageManager`() {
        val ctx = context()
        val meta = AboutCatalog.resolveAppVersionMetadata(ctx)
        assertEquals("com.csj486.psxencoderandroidv1", meta.applicationId)
        assertEquals(BuildConfig.VERSION_NAME, meta.versionName)
        assertEquals(BuildConfig.VERSION_CODE.toLong(), meta.versionCode)
        assertEquals("com.csj486.psxencoderandroidv1.CANCEL", EncodeService.ACTION_CANCEL)
    }

    @Test
    fun `creator, tools, social links, and license notice match exact specifications`() {
        assertEquals("RiziqMaulana", AboutCatalog.CREATOR_NAME)
        assertEquals("CSJArchive / CSJA / CSJ486", AboutCatalog.CREATOR_ALIASES)
        assertEquals(
            listOf("Google Helium", "Google Hydrogen", "Google AI Studio"),
            AboutCatalog.CREATED_USING_TOOLS
        )
        assertEquals("Application License: Not yet specified.", AboutCatalog.APP_LICENSE_STATUS)

        val expectedLinks = mapOf(
            "My YouTube Channels" to "https://m.youtube.com/@csjarchive",
            "My Discord Server" to "https://discord.gg/mB2n8tQGCq",
            "My DeviantArt" to "https://www.deviantart.com/riziqmaulana",
            "Internet Archive" to "https://archive.org/details/@riziq_maulana",
            "My X (Twitter)" to "https://x.com/RMaulana52881",
            "GitHub" to "https://github.com/CSJ486/"
        )
        assertEquals(expectedLinks.size, AboutCatalog.SOCIAL_LINKS.size)
        AboutCatalog.SOCIAL_LINKS.forEach { link ->
            assertEquals(expectedLinks[link.label], link.url)
            val intent = AboutCatalog.buildExternalLinkIntent(link.url)
            assertEquals(Intent.ACTION_VIEW, intent.action)
            assertTrue(intent.categories.contains(Intent.CATEGORY_BROWSABLE))
            assertEquals(link.url, intent.dataString)
        }
    }

    @Test
    fun `all bundled license and privacy policy assets are readable offline`() {
        val ctx = context()
        val appLicense = AboutCatalog.readAssetText(ctx, AboutCatalog.APP_LICENSE_ASSET)
        assertTrue(appLicense.contains("Application License: Not yet specified."))
        assertTrue(appLicense.contains("RiziqMaulana"))

        val privacy = AboutCatalog.readAssetText(ctx, AboutCatalog.PRIVACY_POLICY_ASSET)
        assertTrue(privacy.contains("com.csj486.psxencoderandroidv1"))
        assertTrue(privacy.contains("Storage Access Framework"))
        assertTrue(privacy.contains("android.permission.INTERNET"))
        assertTrue(privacy.contains("--disable-network"))
        assertTrue(privacy.contains("[Privacy Contact Pending"))

        AboutCatalog.OPEN_SOURCE_ENTRIES.forEach { entry ->
            val doc = AboutCatalog.readAssetText(ctx, entry.assetPath)
            assertTrue("Expected non-empty asset ${entry.assetPath}", doc.length > 50)
        }
    }

    @Test
    fun `MainActivity action bar info button and Settings button launch AboutActivity`() {
        val controller = Robolectric.buildActivity(MainActivity::class.java).setup()
        val activity = controller.get()

        val infoBtn = activity.findViewById<ImageButton>(R.id.btn_action_info)
        assertNotNull(infoBtn)
        infoBtn.performClick()

        val firstIntent = Shadows.shadowOf(activity).nextStartedActivity
        assertNotNull("Expected AboutActivity from top bar info button", firstIntent)
        assertEquals(AboutActivity::class.java.name, firstIntent.component?.className)

        // Switch to Settings tab and tap About, Licenses & Privacy button
        activity.findViewById<LinearLayout>(R.id.tab_settings).performClick()
        Shadows.shadowOf(android.os.Looper.getMainLooper()).idle()
        val settingsBtn = activity.findViewById<Button>(R.id.btn_settings_about)
        assertNotNull(settingsBtn)
        assertEquals(View.VISIBLE, settingsBtn.visibility)
        settingsBtn.performClick()

        val secondIntent = Shadows.shadowOf(activity).nextStartedActivity
        assertNotNull("Expected AboutActivity from Settings button", secondIntent)
        assertEquals(AboutActivity::class.java.name, secondIntent.component?.className)
    }

    @Test
    fun `Compose AboutScreen renders sections and navigates to App License, OSS Licenses, and Privacy subpages`() {
        composeRule.setContent {
            PsxAboutTheme(dynamicColor = false) {
                AboutScreen(onCloseActivity = {})
            }
        }

        composeRule.onNodeWithTag("about_header_card").assertIsDisplayed()
        composeRule.onNodeWithTag("section_created_using").performScrollTo().assertIsDisplayed()
        composeRule.onNodeWithText("Google Helium").assertIsDisplayed()
        composeRule.onNodeWithText("Google Hydrogen").assertIsDisplayed()
        composeRule.onNodeWithText("Google AI Studio").assertIsDisplayed()

        composeRule.onNodeWithTag("section_created_by").performScrollTo().assertIsDisplayed()
        composeRule.onNodeWithText("RiziqMaulana").assertIsDisplayed()

        // Open App License subpage and navigate back
        composeRule.onNodeWithTag("nav_app_license").performScrollTo().performClick()
        composeRule.onNodeWithTag("subpage_app_license").assertIsDisplayed()
        composeRule.onNodeWithTag("app_license_status_text").assertIsDisplayed()
        composeRule.onNodeWithTag("about_nav_back").performClick()

        // Open Open Source Licenses subpage -> FFmpeg document viewer -> navigate back twice
        composeRule.onNodeWithTag("nav_oss_licenses").performScrollTo().performClick()
        composeRule.onNodeWithTag("subpage_oss_licenses").assertIsDisplayed()
        composeRule.onNodeWithTag("oss_entry_ffmpeg").performClick()
        composeRule.onNodeWithTag("subpage_license_doc_ffmpeg").assertIsDisplayed()
        composeRule.onNodeWithTag("about_nav_back").performClick()
        composeRule.onNodeWithTag("about_nav_back").performClick()

        // Open Privacy Policy subpage
        composeRule.onNodeWithTag("nav_privacy_policy").performScrollTo().performClick()
        composeRule.onNodeWithTag("subpage_privacy_policy").assertIsDisplayed()
    }
}
