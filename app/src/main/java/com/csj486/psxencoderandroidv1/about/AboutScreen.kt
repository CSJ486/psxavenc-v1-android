package com.csj486.psxencoderandroidv1.about

import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Image
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material.icons.automirrored.outlined.OpenInNew
import androidx.compose.material.icons.outlined.Build
import androidx.compose.material.icons.outlined.Code
import androidx.compose.material.icons.outlined.FavoriteBorder
import androidx.compose.material.icons.outlined.Gavel
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.outlined.Layers
import androidx.compose.material.icons.outlined.Person
import androidx.compose.material.icons.outlined.PrivacyTip
import androidx.compose.material.icons.outlined.Public
import androidx.compose.material.icons.outlined.VerifiedUser
import androidx.compose.material3.AssistChip
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ElevatedCard
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedCard
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.core.graphics.drawable.toBitmap
import com.csj486.psxencoderandroidv1.BuildConfig
import com.csj486.psxencoderandroidv1.R
import com.csj486.psxencoderandroidv1.nativebridge.NativeBuildInfo
import com.csj486.psxencoderandroidv1.nativebridge.NativePsxAvEnc
import kotlinx.coroutines.launch

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AboutScreen(
    onCloseActivity: () -> Unit,
    initialDestination: AboutDestination = AboutDestination.Home
) {
    val context = LocalContext.current
    val versionMeta = remember { AboutCatalog.resolveAppVersionMetadata(context) }
    val nativeInfo = remember { NativePsxAvEnc.safeGetBuildInfo() }
    val backStack = remember { mutableStateListOf(initialDestination) }
    val currentDest = backStack.lastOrNull() ?: AboutDestination.Home

    val snackbarHostState = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()
    val linkErrorText = stringResource(R.string.about_open_link_failed)

    fun navigateTo(dest: AboutDestination) {
        backStack.add(dest)
    }

    fun navigateBack() {
        if (backStack.size > 1) {
            backStack.removeAt(backStack.lastIndex)
        } else {
            onCloseActivity()
        }
    }

    fun handleExternalLink(url: String) {
        val opened = AboutCatalog.openExternalUrl(context, url)
        if (!opened) {
            scope.launch { snackbarHostState.showSnackbar(linkErrorText) }
        }
    }

    BackHandler(enabled = backStack.size > 1) {
        navigateBack()
    }

    val topBarTitle = when (currentDest) {
        is AboutDestination.Home -> stringResource(R.string.about_title)
        is AboutDestination.AppLicense -> "Application License"
        is AboutDestination.OpenSourceLicenses -> "Open Source Licenses"
        is AboutDestination.LicenseDocument -> currentDest.entry.title
        is AboutDestination.PrivacyPolicy -> "Privacy Policy"
        is AboutDestination.TrademarksLegal -> "Trademarks & Legal"
    }

    Scaffold(
        topBar = {
            TopAppBar(
                title = {
                    Text(
                        text = topBarTitle,
                        maxLines = 1
                    )
                },
                navigationIcon = {
                    IconButton(
                        onClick = { navigateBack() },
                        modifier = Modifier.testTag("about_nav_back")
                    ) {
                        Icon(
                            imageVector = Icons.AutoMirrored.Filled.ArrowBack,
                            contentDescription = "Back"
                        )
                    }
                },
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = MaterialTheme.colorScheme.surface,
                    titleContentColor = MaterialTheme.colorScheme.onSurface
                )
            )
        },
        snackbarHost = { SnackbarHost(snackbarHostState) }
    ) { innerPadding ->
        Box(
            modifier = Modifier
                .fillMaxSize()
                .padding(innerPadding),
            contentAlignment = Alignment.TopCenter
        ) {
            AnimatedContent(
                targetState = currentDest,
                transitionSpec = {
                    fadeIn(tween(180)) togetherWith fadeOut(tween(140))
                },
                modifier = Modifier
                    .fillMaxWidth()
                    .widthIn(max = 680.dp),
                label = "about_navigation"
            ) { dest ->
                when (dest) {
                    is AboutDestination.Home -> AboutHomeContent(
                        versionMeta = versionMeta,
                        nativeInfo = nativeInfo,
                        onOpenSocialUrl = ::handleExternalLink,
                        onNavigate = ::navigateTo
                    )
                    is AboutDestination.AppLicense -> ApplicationLicenseSubPage()
                    is AboutDestination.OpenSourceLicenses -> OpenSourceLicensesSubPage(
                        onOpenDocument = { entry -> navigateTo(AboutDestination.LicenseDocument(entry)) }
                    )
                    is AboutDestination.LicenseDocument -> LicenseDocumentViewerSubPage(entry = dest.entry)
                    is AboutDestination.PrivacyPolicy -> PrivacyPolicySubPage()
                    is AboutDestination.TrademarksLegal -> TrademarksLegalSubPage()
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun AboutHomeContent(
    versionMeta: AppVersionMetadata,
    nativeInfo: NativeBuildInfo,
    onOpenSocialUrl: (String) -> Unit,
    onNavigate: (AboutDestination) -> Unit
) {
    val context = LocalContext.current
    val launcherBitmap = remember(context) {
        runCatching {
            context.packageManager.getApplicationIcon(context.packageName).toBitmap(144, 144).asImageBitmap()
        }.getOrNull()
    }

    Column(
        modifier = Modifier
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 12.dp)
            .testTag("about_home_scroll"),
        verticalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        // Header Card
        ElevatedCard(
            colors = CardDefaults.elevatedCardColors(
                containerColor = MaterialTheme.colorScheme.primaryContainer
            ),
            modifier = Modifier
                .fillMaxWidth()
                .testTag("about_header_card")
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(18.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(14.dp)
            ) {
                if (launcherBitmap != null) {
                    Image(
                        bitmap = launcherBitmap,
                        contentDescription = stringResource(R.string.desc_app_logo),
                        modifier = Modifier
                            .size(64.dp)
                            .clip(RoundedCornerShape(14.dp))
                    )
                }
                Column(
                    modifier = Modifier.weight(1f),
                    verticalArrangement = Arrangement.spacedBy(4.dp)
                ) {
                    Text(
                        text = AboutCatalog.APP_DISPLAY_NAME,
                        style = MaterialTheme.typography.headlineSmall,
                        color = MaterialTheme.colorScheme.onPrimaryContainer
                    )
                    Text(
                        text = versionMeta.applicationId,
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = 0.85f)
                    )
                    Text(
                        text = "Version ${versionMeta.versionName} (code ${versionMeta.versionCode}) • ${versionMeta.buildType}",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onPrimaryContainer
                    )
                }
            }
        }

        // 1. Application Information
        SectionCard(
            title = "Application Information",
            icon = Icons.Outlined.Info,
            testTag = "section_app_info"
        ) {
            InfoRow("Application Name", AboutCatalog.APP_DISPLAY_NAME)
            InfoRow("Application ID", versionMeta.applicationId, monospace = true)
            InfoRow("Installed Version", "${versionMeta.versionName} (build ${versionMeta.versionCode})")
            InfoRow("Build Variant", "${versionMeta.buildType} (minSdk 23 / targetSdk 28)")
            InfoRow("Multimedia Core", "FFmpeg ${BuildConfig.FFMPEG_VERSION} (static LGPL v2.1+, offline)")
            InfoRow(
                "Native Bridge",
                if (nativeInfo.loaded) "Loaded (${nativeInfo.abi})" else "Not loaded (${nativeInfo.loadError.ifBlank { "check ABI" }})"
            )
            InfoRow("Upstream Engine", "John-Spier/psxavenc-adp (${BuildConfig.UPSTREAM_COMMIT.take(12)})", monospace = true)
        }

        // 2. Created Using
        SectionCard(
            title = "Created Using",
            icon = Icons.Outlined.Build,
            testTag = "section_created_using"
        ) {
            Text(
                text = "This application was created using:",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Spacer(modifier = Modifier.height(6.dp))
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                AboutCatalog.CREATED_USING_TOOLS.forEach { tool ->
                    Surface(
                        color = MaterialTheme.colorScheme.secondaryContainer,
                        shape = RoundedCornerShape(10.dp)
                    ) {
                        Text(
                            text = tool,
                            style = MaterialTheme.typography.bodySmall,
                            fontWeight = FontWeight.Medium,
                            color = MaterialTheme.colorScheme.onSecondaryContainer,
                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 7.dp)
                        )
                    }
                }
            }
        }

        // 3. Created By
        SectionCard(
            title = "Created By",
            icon = Icons.Outlined.Person,
            testTag = "section_created_by"
        ) {
            InfoRow("Creator", AboutCatalog.CREATOR_NAME)
            InfoRow("Also known as", AboutCatalog.CREATOR_ALIASES)
            InfoRow("Project", AboutCatalog.APP_DISPLAY_NAME)
            InfoRow("Version", "${versionMeta.versionName} (${versionMeta.versionCode})")
        }

        // 4. Find Me on Social Media
        SectionCard(
            title = "Find Me on Social Media",
            icon = Icons.Outlined.Public,
            testTag = "section_social_media"
        ) {
            AboutCatalog.SOCIAL_LINKS.forEachIndexed { index, entry ->
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 56.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .clickable { onOpenSocialUrl(entry.url) }
                        .padding(horizontal = 8.dp, vertical = 8.dp)
                        .testTag("social_link_${entry.id}"),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    SocialPlatformBadge(platformId = entry.id)
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = entry.label,
                            style = MaterialTheme.typography.titleMedium,
                            color = MaterialTheme.colorScheme.onSurface
                        )
                        Text(
                            text = "${entry.platform} • ${entry.url}",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1
                        )
                    }
                    Icon(
                        imageVector = Icons.AutoMirrored.Outlined.OpenInNew,
                        contentDescription = "Open ${entry.label}",
                        tint = MaterialTheme.colorScheme.primary
                    )
                }
                if (index < AboutCatalog.SOCIAL_LINKS.lastIndex) {
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f))
                }
            }
        }

        // 5–8. Legal, Licenses & Privacy Navigation Rows
        SectionCard(
            title = "Legal, Licenses & Privacy",
            icon = Icons.Outlined.Gavel,
            testTag = "section_legal_nav"
        ) {
            AboutNavigationRow(
                icon = Icons.Outlined.VerifiedUser,
                title = "Trademarks & Legal",
                subtitle = "PlayStation / PS1 trademarks & independent utility notice",
                testTag = "nav_trademarks_legal",
                onClick = { onNavigate(AboutDestination.TrademarksLegal) }
            )
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f))
            AboutNavigationRow(
                icon = Icons.Outlined.Gavel,
                title = "App Licenses",
                subtitle = AboutCatalog.APP_LICENSE_STATUS,
                testTag = "nav_app_license",
                onClick = { onNavigate(AboutDestination.AppLicense) }
            )
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f))
            AboutNavigationRow(
                icon = Icons.Outlined.Code,
                title = "Open Source Licenses",
                subtitle = "psxavenc-adp (zlib), FFmpeg 8.0.1 (LGPL v2.1+), AndroidX (Apache 2.0)",
                testTag = "nav_oss_licenses",
                onClick = { onNavigate(AboutDestination.OpenSourceLicenses) }
            )
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f))
            AboutNavigationRow(
                icon = Icons.Outlined.PrivacyTip,
                title = "Privacy Policy",
                subtitle = "100% offline processing, SAF-only file access, no analytics or ads",
                testTag = "nav_privacy_policy",
                onClick = { onNavigate(AboutDestination.PrivacyPolicy) }
            )
        }

        // 9. Third-Party Software
        SectionCard(
            title = "Third-Party Software",
            icon = Icons.Outlined.Layers,
            testTag = "section_third_party"
        ) {
            Text(
                text = "Bundled Native & Kotlin Components:",
                style = MaterialTheme.typography.titleSmall,
                color = MaterialTheme.colorScheme.primary
            )
            Spacer(modifier = Modifier.height(4.dp))
            InfoRow("psxavenc-adp / libpsxav", "zlib License • commit d014a2f32223 (tag 0.3.2)")
            InfoRow("FFmpeg ${BuildConfig.FFMPEG_VERSION}", "GNU LGPL v2.1+ (--disable-gpl --disable-nonfree)")
            InfoRow("Excluded Codecs", "libx264, libmp3lame, libvpx are NOT bundled")
            InfoRow("AndroidX / Jetpack / Kotlin", "Apache License 2.0 (runtime + Material 3 Compose)")
            InfoRow("Test-Only Dependencies", "JUnit 4 (EPL-1.0), Robolectric (MIT), Espresso (Apache 2.0)")
            Spacer(modifier = Modifier.height(6.dp))
            AssistChip(
                onClick = { onNavigate(AboutDestination.OpenSourceLicenses) },
                label = { Text("View Full License Texts") }
            )
        }

        // 10. Acknowledgements
        SectionCard(
            title = "Acknowledgements",
            icon = Icons.Outlined.FavoriteBorder,
            testTag = "section_acknowledgements"
        ) {
            Text(
                text = "Thanks to John-Spier (psxavenc-adp), Ben \"GreaseMonkey\" Russell, Adrian \"asie\" Siekierka, and spicyjpeg for the psxavenc/libpsxav toolchain; the FFmpeg contributors for the LGPL multimedia libraries; and the retro PlayStation preservation & homebrew development community (including PSXDEV, Mednafen, PCSX-Redux, and OpenBIOS contributors).",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }

        Spacer(modifier = Modifier.height(16.dp))
    }
}

@Composable
private fun SectionCard(
    title: String,
    icon: ImageVector,
    testTag: String,
    content: @Composable () -> Unit
) {
    OutlinedCard(
        modifier = Modifier
            .fillMaxWidth()
            .testTag(testTag)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Icon(
                    imageVector = icon,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(20.dp)
                )
                Text(
                    text = title,
                    style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.primary
                )
            }
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
            content()
        }
    }
}

@Composable
private fun InfoRow(
    label: String,
    value: String,
    monospace: Boolean = false
) {
    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        Text(
            text = value,
            style = if (monospace) {
                MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Monospace)
            } else {
                MaterialTheme.typography.bodyMedium
            },
            color = MaterialTheme.colorScheme.onSurface
        )
    }
}

@Composable
private fun AboutNavigationRow(
    icon: ImageVector,
    title: String,
    subtitle: String,
    testTag: String,
    onClick: () -> Unit
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 56.dp)
            .clip(RoundedCornerShape(10.dp))
            .clickable(onClick = onClick)
            .padding(horizontal = 6.dp, vertical = 10.dp)
            .testTag(testTag),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.primary
        )
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = title,
                style = MaterialTheme.typography.titleMedium,
                color = MaterialTheme.colorScheme.onSurface
            )
            Text(
                text = subtitle,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        Icon(
            imageVector = Icons.AutoMirrored.Filled.KeyboardArrowRight,
            contentDescription = title,
            tint = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}
