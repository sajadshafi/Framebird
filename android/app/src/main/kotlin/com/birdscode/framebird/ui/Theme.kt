package com.birdscode.framebird.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

/** Colours shared with the desktop and iPhone apps. */
object Brand {
    val Background = Color(0xFF141D26)
    val Preview = Color(0xFF000000)
    val Surface = Color(0xFF18232C)
    val Raised = Color(0xFF23313A)
    val Stroke = Color(0xFF34434C)
    val TextPrimary = Color(0xFFEEF4F3)
    val TextSecondary = Color(0xFFA9C3BC)
    val Accent = Color(0xFF46C5AE)
    val OnAccent = Color(0xFF102B29)
    val Ready = Color(0xFF54D6AD)
    val Warning = Color(0xFFE6BD68)
    val Error = Color(0xFFF27770)
}

@Composable
fun FramebirdTheme(content: @Composable () -> Unit) = MaterialTheme(
    colorScheme = darkColorScheme(
        primary = Brand.Accent, onPrimary = Brand.OnAccent,
        primaryContainer = Brand.Raised, onPrimaryContainer = Brand.TextPrimary,
        secondary = Brand.Accent, onSecondary = Brand.OnAccent,
        secondaryContainer = Brand.Accent, onSecondaryContainer = Brand.OnAccent,
        background = Brand.Background, onBackground = Brand.TextPrimary,
        surface = Brand.Background, onSurface = Brand.TextPrimary,
        surfaceVariant = Brand.Raised, onSurfaceVariant = Brand.TextSecondary,
        surfaceContainerLowest = Brand.Background, surfaceContainerLow = Brand.Surface,
        surfaceContainer = Brand.Surface, surfaceContainerHigh = Brand.Surface, surfaceContainerHighest = Brand.Raised,
        outline = Brand.TextSecondary, outlineVariant = Brand.Stroke,
        error = Brand.Error, onError = Brand.OnAccent,
    ),
    content = content,
)
