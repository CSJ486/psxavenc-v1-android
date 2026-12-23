package com.csj486.psxencoderandroidv1.about

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import com.csj486.psxencoderandroidv1.BuildConfig

data class AppVersionMetadata(
    val applicationId: String,
    val versionName: String,
    val versionCode: Long,
    val buildType: String
)

data class SocialLinkEntry(
    val id: String,
    val platform: String,
    val label: String,
    val url: String
)

data class LicenseDocumentEntry(
    val id: String,
    val title: String,
    val subtitle: String,
    val licenseTag: String,
    val assetPath: String
)

sealed class AboutDestination {
    data object Home : AboutDestination()
    data object AppLicense : AboutDestination()
    data object OpenSourceLicenses : AboutDestination()
    data class LicenseDocument(val entry: LicenseDocumentEntry) : AboutDestination()
    data object PrivacyPolicy : AboutDestination()
    data object TrademarksLegal : AboutDestination()
}

object AboutCatalog {
    const val APP_DISPLAY_NAME = "PSX/PS1 Video Encoder & Converter"
    const val APP_ID = "com.csj486.psxencoderandroidv1"
    const val CREATOR_NAME = "RiziqMaulana"
    const val CREATOR_ALIASES = "CSJArchive / CSJA / CSJ486"
    const val APP_LICENSE_STATUS = "Application License: Not yet specified."
    const val PRIVACY_POLICY_ASSET = "privacy/PRIVACY_POLICY.md"
    const val APP_LICENSE_ASSET = "licenses/LICENSE-APPLICATION.txt"

    val CREATED_USING_TOOLS = listOf(
        "Google Helium",
        "Google Hydrogen",
        "Google AI Studio"
    )

    val SOCIAL_LINKS = listOf(
        SocialLinkEntry(
            id = "youtube",
            platform = "YouTube",
            label = "My YouTube Channels",
            url = "https://m.youtube.com/@csjarchive"
        ),
        SocialLinkEntry(
            id = "discord",
            platform = "Discord",
            label = "My Discord Server",
            url = "https://discord.gg/mB2n8tQGCq"
        ),
        SocialLinkEntry(
            id = "deviantart",
            platform = "DeviantArt",
            label = "My DeviantArt",
            url = "https://www.deviantart.com/riziqmaulana"
        ),
        SocialLinkEntry(
            id = "internet_archive",
            platform = "Internet Archive",
            label = "Internet Archive",
            url = "https://archive.org/details/@riziq_maulana"
        ),
        SocialLinkEntry(
            id = "x_twitter",
            platform = "X (formerly Twitter)",
            label = "My X (Twitter)",
            url = "https://x.com/RMaulana52881"
        ),
        SocialLinkEntry(
            id = "github",
            platform = "GitHub",
            label = "GitHub",
            url = "https://github.com/CSJ486/"
        )
    )

    val OPEN_SOURCE_ENTRIES = listOf(
        LicenseDocumentEntry(
            id = "psxavenc",
            title = "psxavenc-adp / libpsxav",
            subtitle = "Upstream commit d014a2f322238f31ae46304f37f6dc69241372a6 (tag 0.3.2)",
            licenseTag = "zlib License",
            assetPath = "licenses/LICENSE-PSXAVENC.txt"
        ),
        LicenseDocumentEntry(
            id = "ffmpeg",
            title = "FFmpeg 8.0.1 (n8.0.1)",
            subtitle = "Static Android LGPL build (--disable-gpl --disable-nonfree --disable-network)",
            licenseTag = "GNU LGPL v2.1+",
            assetPath = "licenses/LICENSE-FFMPEG.txt"
        ),
        LicenseDocumentEntry(
            id = "third_party_summary",
            title = "Third-Party Notices & Inventory",
            subtitle = "Bundled runtime & test-only dependency license accounting",
            licenseTag = "Summary",
            assetPath = "licenses/LICENSE-THIRD-PARTY.txt"
        ),
        LicenseDocumentEntry(
            id = "apache2",
            title = "AndroidX, Jetpack Compose & Kotlin",
            subtitle = "Core, Activity, Lifecycle, ConstraintLayout, Compose Material 3, Coroutines",
            licenseTag = "Apache 2.0",
            assetPath = "licenses/third-party/APACHE-2.0.txt"
        ),
        LicenseDocumentEntry(
            id = "zlib",
            title = "zlib License Reference Text",
            subtitle = "Full upstream permissive license terms for psxavenc-adp / libpsxav",
            licenseTag = "zlib",
            assetPath = "licenses/third-party/ZLIB-NOTICE.txt"
        ),
        LicenseDocumentEntry(
            id = "app_license",
            title = "Application Wrapper License Notice",
            subtitle = "Repository wrapper code status notice",
            licenseTag = "Not Yet Specified",
            assetPath = APP_LICENSE_ASSET
        )
    )

    fun resolveAppVersionMetadata(context: Context): AppVersionMetadata {
        return try {
            val pm = context.packageManager
            val pkgInfo = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                pm.getPackageInfo(context.packageName, PackageManager.PackageInfoFlags.of(0L))
            } else {
                @Suppress("DEPRECATION")
                pm.getPackageInfo(context.packageName, 0)
            }
            val code = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                pkgInfo.longVersionCode
            } else {
                @Suppress("DEPRECATION")
                pkgInfo.versionCode.toLong()
            }
            AppVersionMetadata(
                applicationId = context.packageName.ifBlank { BuildConfig.APPLICATION_ID },
                versionName = pkgInfo.versionName ?: BuildConfig.VERSION_NAME,
                versionCode = if (code > 0L) code else BuildConfig.VERSION_CODE.toLong(),
                buildType = BuildConfig.BUILD_TYPE
            )
        } catch (_: Throwable) {
            AppVersionMetadata(
                applicationId = BuildConfig.APPLICATION_ID,
                versionName = BuildConfig.VERSION_NAME,
                versionCode = BuildConfig.VERSION_CODE.toLong(),
                buildType = BuildConfig.BUILD_TYPE
            )
        }
    }

    fun readAssetText(context: Context, assetPath: String): String {
        return runCatching {
            context.assets.open(assetPath).bufferedReader(Charsets.UTF_8).use { it.readText() }
        }.getOrElse { err ->
            "Unable to load bundled document ($assetPath): ${err.message ?: "unknown error"}"
        }
    }

    fun buildExternalLinkIntent(url: String): Intent {
        return Intent(Intent.ACTION_VIEW, Uri.parse(url)).apply {
            addCategory(Intent.CATEGORY_BROWSABLE)
        }
    }

    fun openExternalUrl(context: Context, url: String): Boolean {
        return try {
            context.startActivity(buildExternalLinkIntent(url))
            true
        } catch (_: Throwable) {
            false
        }
    }
}
