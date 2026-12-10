package app.pigeon.ui.theme

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

enum class PigeonThemeMode(val label: String) {
    System("System"),
    Dark("Dark"),
    Light("Light"),
}

@Immutable
data class PigeonColors(
    val bgCanvas: Color,
    val bgSurface: Color,
    val bgElevated: Color,
    val borderSubtle: Color,
    val borderStrong: Color,
    val textPrimary: Color,
    val textSecondary: Color,
    val textMuted: Color,
    val accent: Color,
    val accentMuted: Color,
    val textOnAccent: Color,
    val statusActive: Color,
    val statusWarning: Color,
    val statusError: Color,
    val isDark: Boolean,
)

private val DarkPigeonColors = PigeonColors(
    bgCanvas = Color(0xFF141619),
    bgSurface = Color(0xFF1C1F24),
    bgElevated = Color(0xFF252930),
    borderSubtle = Color(0xFF2E333C),
    borderStrong = Color(0xFF434955),
    textPrimary = Color(0xFFECEEF2),
    textSecondary = Color(0xFFA8AEBA),
    textMuted = Color(0xFF7B8290),
    accent = Color(0xFF2A72DA),
    accentMuted = Color(0xFF1E3252),
    textOnAccent = Color(0xFFFFFFFF),
    statusActive = Color(0xFF4DC462),
    statusWarning = Color(0xFFE5A93B),
    statusError = Color(0xFFEC6363),
    isDark = true,
)

private val LightPigeonColors = PigeonColors(
    bgCanvas = Color(0xFFF5F6F8),
    bgSurface = Color(0xFFFFFFFF),
    bgElevated = Color(0xFFEAECEF),
    borderSubtle = Color(0xFFDCDFE5),
    borderStrong = Color(0xFFB8BFC9),
    textPrimary = Color(0xFF16181D),
    textSecondary = Color(0xFF4E5460),
    textMuted = Color(0xFF727986),
    accent = Color(0xFF1A6ED8),
    accentMuted = Color(0xFFDDEAF9),
    textOnAccent = Color(0xFFFFFFFF),
    statusActive = Color(0xFF248436),
    statusWarning = Color(0xFFB56E0C),
    statusError = Color(0xFFC92E2E),
    isDark = false,
)

val LocalPigeonColors = staticCompositionLocalOf { DarkPigeonColors }

object PigeonPalette {
    val current: PigeonColors
        @Composable get() = LocalPigeonColors.current
}

private val DarkColorScheme = darkColorScheme(
    primary = DarkPigeonColors.accent,
    onPrimary = DarkPigeonColors.textOnAccent,
    primaryContainer = DarkPigeonColors.accentMuted,
    onPrimaryContainer = DarkPigeonColors.textPrimary,
    secondary = DarkPigeonColors.accent,
    onSecondary = DarkPigeonColors.textOnAccent,
    secondaryContainer = DarkPigeonColors.accentMuted,
    onSecondaryContainer = DarkPigeonColors.textPrimary,
    tertiary = DarkPigeonColors.statusActive,
    onTertiary = DarkPigeonColors.bgCanvas,
    background = DarkPigeonColors.bgCanvas,
    onBackground = DarkPigeonColors.textPrimary,
    surface = DarkPigeonColors.bgSurface,
    onSurface = DarkPigeonColors.textPrimary,
    surfaceVariant = DarkPigeonColors.bgElevated,
    onSurfaceVariant = DarkPigeonColors.textSecondary,
    surfaceContainerLowest = DarkPigeonColors.bgCanvas,
    surfaceContainerLow = DarkPigeonColors.bgSurface,
    surfaceContainer = DarkPigeonColors.bgSurface,
    surfaceContainerHigh = DarkPigeonColors.bgElevated,
    surfaceContainerHighest = DarkPigeonColors.bgElevated,
    outline = DarkPigeonColors.borderStrong,
    outlineVariant = DarkPigeonColors.borderSubtle,
    error = DarkPigeonColors.statusError,
    onError = DarkPigeonColors.textOnAccent,
)

private val LightColorScheme = lightColorScheme(
    primary = LightPigeonColors.accent,
    onPrimary = LightPigeonColors.textOnAccent,
    primaryContainer = LightPigeonColors.accentMuted,
    onPrimaryContainer = LightPigeonColors.textPrimary,
    secondary = LightPigeonColors.accent,
    onSecondary = LightPigeonColors.textOnAccent,
    secondaryContainer = LightPigeonColors.accentMuted,
    onSecondaryContainer = LightPigeonColors.textPrimary,
    tertiary = LightPigeonColors.statusActive,
    onTertiary = LightPigeonColors.textOnAccent,
    background = LightPigeonColors.bgCanvas,
    onBackground = LightPigeonColors.textPrimary,
    surface = LightPigeonColors.bgSurface,
    onSurface = LightPigeonColors.textPrimary,
    surfaceVariant = LightPigeonColors.bgElevated,
    onSurfaceVariant = LightPigeonColors.textSecondary,
    surfaceContainerLowest = LightPigeonColors.bgSurface,
    surfaceContainerLow = LightPigeonColors.bgSurface,
    surfaceContainer = LightPigeonColors.bgSurface,
    surfaceContainerHigh = LightPigeonColors.bgElevated,
    surfaceContainerHighest = LightPigeonColors.bgElevated,
    outline = LightPigeonColors.borderStrong,
    outlineVariant = LightPigeonColors.borderSubtle,
    error = LightPigeonColors.statusError,
    onError = LightPigeonColors.textOnAccent,
)

val PigeonTypography = Typography(
    titleLarge = TextStyle(
        fontSize = 20.sp,
        lineHeight = 26.sp,
        fontWeight = FontWeight.SemiBold,
        letterSpacing = (-0.2).sp,
    ),
    titleMedium = TextStyle(
        fontSize = 16.sp,
        lineHeight = 22.sp,
        fontWeight = FontWeight.SemiBold,
    ),
    titleSmall = TextStyle(
        fontSize = 14.sp,
        lineHeight = 20.sp,
        fontWeight = FontWeight.Medium,
    ),
    bodyLarge = TextStyle(
        fontSize = 15.sp,
        lineHeight = 22.sp,
        fontWeight = FontWeight.Normal,
    ),
    bodyMedium = TextStyle(
        fontSize = 14.sp,
        lineHeight = 20.sp,
        fontWeight = FontWeight.Normal,
    ),
    bodySmall = TextStyle(
        fontSize = 12.sp,
        lineHeight = 16.sp,
        fontWeight = FontWeight.Normal,
        fontFeatureSettings = "tnum",
    ),
    labelLarge = TextStyle(
        fontSize = 14.sp,
        lineHeight = 20.sp,
        fontWeight = FontWeight.Medium,
    ),
    labelMedium = TextStyle(
        fontSize = 12.sp,
        lineHeight = 16.sp,
        fontWeight = FontWeight.Medium,
        fontFeatureSettings = "tnum",
    ),
    labelSmall = TextStyle(
        fontSize = 11.sp,
        lineHeight = 14.sp,
        fontWeight = FontWeight.Medium,
        fontFeatureSettings = "tnum",
    ),
)

val MonoTextStyle = TextStyle(
    fontFamily = FontFamily.Monospace,
    fontSize = 12.sp,
    lineHeight = 16.sp,
    fontWeight = FontWeight.Normal,
    fontFeatureSettings = "tnum",
)

private val PigeonShapes = Shapes(
    extraSmall = RoundedCornerShape(4.dp),
    small = RoundedCornerShape(8.dp),
    medium = RoundedCornerShape(12.dp),
    large = RoundedCornerShape(16.dp),
    extraLarge = RoundedCornerShape(20.dp),
)

@Composable
fun PigeonTheme(
    themeMode: PigeonThemeMode = PigeonThemeMode.System,
    content: @Composable () -> Unit,
) {
    val isDark = when (themeMode) {
        PigeonThemeMode.System -> isSystemInDarkTheme()
        PigeonThemeMode.Dark -> true
        PigeonThemeMode.Light -> false
    }
    val colors = if (isDark) DarkPigeonColors else LightPigeonColors
    val scheme = if (isDark) DarkColorScheme else LightColorScheme

    CompositionLocalProvider(LocalPigeonColors provides colors) {
        MaterialTheme(
            colorScheme = scheme,
            typography = PigeonTypography,
            shapes = PigeonShapes,
            content = content,
        )
    }
}
