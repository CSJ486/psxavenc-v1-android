package com.csj486.psxencoderandroidv1.about

import android.os.Build
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

private val PsxDarkColorScheme = darkColorScheme(
    primary = Color(0xFF56CCF2),
    onPrimary = Color(0xFF002635),
    primaryContainer = Color(0xFF004C69),
    onPrimaryContainer = Color(0xFFBDE9FF),
    secondary = Color(0xFF8ECAE6),
    onSecondary = Color(0xFF0C2A38),
    secondaryContainer = Color(0xFF203A48),
    onSecondaryContainer = Color(0xFFCDE7F6),
    tertiary = Color(0xFF7BE495),
    onTertiary = Color(0xFF00391B),
    tertiaryContainer = Color(0xFF14522D),
    onTertiaryContainer = Color(0xFFC8F7D4),
    background = Color(0xFF0E1318),
    onBackground = Color(0xFFE3E8EE),
    surface = Color(0xFF12181F),
    onSurface = Color(0xFFE3E8EE),
    surfaceVariant = Color(0xFF1D2630),
    onSurfaceVariant = Color(0xFFB4C0CC),
    outline = Color(0xFF3E4B59),
    outlineVariant = Color(0xFF28333F)
)

private val PsxLightColorScheme = lightColorScheme(
    primary = Color(0xFF00648A),
    onPrimary = Color(0xFFFFFFFF),
    primaryContainer = Color(0xFFC4E7FF),
    onPrimaryContainer = Color(0xFF001E2C),
    secondary = Color(0xFF4B616E),
    onSecondary = Color(0xFFFFFFFF),
    secondaryContainer = Color(0xFFCEE6F5),
    onSecondaryContainer = Color(0xFF071E29),
    tertiary = Color(0xFF1D6B3C),
    onTertiary = Color(0xFFFFFFFF),
    tertiaryContainer = Color(0xFFA6F2BC),
    onTertiaryContainer = Color(0xFF00210D),
    background = Color(0xFFF6F9FC),
    onBackground = Color(0xFF161C22),
    surface = Color(0xFFFDFEFF),
    onSurface = Color(0xFF161C22),
    surfaceVariant = Color(0xFFE2EAF1),
    onSurfaceVariant = Color(0xFF414C57),
    outline = Color(0xFF727E8A),
    outlineVariant = Color(0xFFC5CFD8)
)

private val AboutTypography = Typography(
    headlineSmall = TextStyle(
        fontFamily = FontFamily.SansSerif,
        fontWeight = FontWeight.Bold,
        fontSize = 22.sp,
        lineHeight = 28.sp
    ),
    titleMedium = TextStyle(
        fontFamily = FontFamily.SansSerif,
        fontWeight = FontWeight.SemiBold,
        fontSize = 16.sp,
        lineHeight = 22.sp
    ),
    titleSmall = TextStyle(
        fontFamily = FontFamily.SansSerif,
        fontWeight = FontWeight.SemiBold,
        fontSize = 13.sp,
        lineHeight = 18.sp,
        letterSpacing = 0.25.sp
    ),
    bodyMedium = TextStyle(
        fontFamily = FontFamily.SansSerif,
        fontWeight = FontWeight.Normal,
        fontSize = 14.sp,
        lineHeight = 20.sp
    ),
    bodySmall = TextStyle(
        fontFamily = FontFamily.SansSerif,
        fontWeight = FontWeight.Normal,
        fontSize = 12.sp,
        lineHeight = 17.sp
    ),
    labelMedium = TextStyle(
        fontFamily = FontFamily.Monospace,
        fontWeight = FontWeight.Medium,
        fontSize = 12.sp,
        lineHeight = 16.sp
    )
)

@Composable
fun PsxAboutTheme(
    darkTheme: Boolean = isSystemInDarkTheme(),
    dynamicColor: Boolean = true,
    content: @Composable () -> Unit
) {
    val context = LocalContext.current
    val colorScheme = when {
        dynamicColor && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S -> {
            if (darkTheme) dynamicDarkColorScheme(context) else dynamicLightColorScheme(context)
        }
        darkTheme -> PsxDarkColorScheme
        else -> PsxLightColorScheme
    }

    MaterialTheme(
        colorScheme = colorScheme,
        typography = AboutTypography,
        content = content
    )
}
