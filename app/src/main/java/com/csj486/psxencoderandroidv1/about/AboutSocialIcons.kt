package com.csj486.psxencoderandroidv1.about

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.dp

@Composable
fun SocialPlatformBadge(
    platformId: String,
    modifier: Modifier = Modifier
) {
    val bgColor = when (platformId) {
        "youtube" -> Color(0xFFFF0033)
        "discord" -> Color(0xFF5865F2)
        "deviantart" -> Color(0xFF00E59B)
        "internet_archive" -> Color(0xFF2B2B2B)
        "x_twitter" -> Color(0xFF14171A)
        else -> Color(0xFF24292F)
    }
    val fgColor = if (platformId == "deviantart") Color(0xFF092218) else Color.White

    Box(
        modifier = modifier
            .size(38.dp)
            .clip(CircleShape)
            .background(bgColor),
        contentAlignment = Alignment.Center
    ) {
        Canvas(modifier = Modifier.size(20.dp)) {
            val w = size.width
            val h = size.height
            when (platformId) {
                "youtube" -> {
                    val path = Path().apply {
                        moveTo(w * 0.34f, h * 0.24f)
                        lineTo(w * 0.78f, h * 0.50f)
                        lineTo(w * 0.34f, h * 0.76f)
                        close()
                    }
                    drawPath(path, color = fgColor)
                }
                "discord" -> {
                    drawRoundRect(
                        color = fgColor,
                        topLeft = Offset(w * 0.14f, h * 0.24f),
                        size = Size(w * 0.72f, h * 0.50f),
                        cornerRadius = CornerRadius(w * 0.22f, w * 0.22f)
                    )
                    drawCircle(
                        color = bgColor,
                        radius = w * 0.08f,
                        center = Offset(w * 0.37f, h * 0.49f)
                    )
                    drawCircle(
                        color = bgColor,
                        radius = w * 0.08f,
                        center = Offset(w * 0.63f, h * 0.49f)
                    )
                }
                "deviantart" -> {
                    val path = Path().apply {
                        moveTo(w * 0.62f, h * 0.15f)
                        lineTo(w * 0.78f, h * 0.15f)
                        lineTo(w * 0.48f, h * 0.74f)
                        lineTo(w * 0.78f, h * 0.74f)
                        lineTo(w * 0.78f, h * 0.86f)
                        lineTo(w * 0.26f, h * 0.86f)
                        lineTo(w * 0.22f, h * 0.74f)
                        lineTo(w * 0.52f, h * 0.26f)
                        lineTo(w * 0.24f, h * 0.26f)
                        lineTo(w * 0.24f, h * 0.15f)
                        close()
                    }
                    drawPath(path, color = fgColor)
                }
                "internet_archive" -> {
                    // Classical pediment + columns glyph
                    val roof = Path().apply {
                        moveTo(w * 0.12f, h * 0.34f)
                        lineTo(w * 0.50f, h * 0.14f)
                        lineTo(w * 0.88f, h * 0.34f)
                        close()
                    }
                    drawPath(roof, color = fgColor)
                    val cols = listOf(0.24f, 0.41f, 0.59f, 0.76f)
                    cols.forEach { cx ->
                        drawLine(
                            color = fgColor,
                            start = Offset(w * cx, h * 0.40f),
                            end = Offset(w * cx, h * 0.78f),
                            strokeWidth = w * 0.10f,
                            cap = StrokeCap.Butt
                        )
                    }
                    drawLine(
                        color = fgColor,
                        start = Offset(w * 0.12f, h * 0.84f),
                        end = Offset(w * 0.88f, h * 0.84f),
                        strokeWidth = w * 0.10f
                    )
                }
                "x_twitter" -> {
                    val stroke = w * 0.12f
                    drawLine(
                        color = fgColor,
                        start = Offset(w * 0.20f, h * 0.20f),
                        end = Offset(w * 0.80f, h * 0.80f),
                        strokeWidth = stroke,
                        cap = StrokeCap.Round
                    )
                    drawLine(
                        color = fgColor,
                        start = Offset(w * 0.80f, h * 0.20f),
                        end = Offset(w * 0.20f, h * 0.80f),
                        strokeWidth = stroke,
                        cap = StrokeCap.Round
                    )
                }
                else -> {
                    // GitHub octocat silhouette / branch emblem
                    drawCircle(
                        color = fgColor,
                        radius = w * 0.34f,
                        center = Offset(w * 0.50f, h * 0.54f)
                    )
                    val earL = Path().apply {
                        moveTo(w * 0.22f, h * 0.40f)
                        lineTo(w * 0.24f, h * 0.16f)
                        lineTo(w * 0.40f, h * 0.28f)
                        close()
                    }
                    val earR = Path().apply {
                        moveTo(w * 0.78f, h * 0.40f)
                        lineTo(w * 0.76f, h * 0.16f)
                        lineTo(w * 0.60f, h * 0.28f)
                        close()
                    }
                    drawPath(earL, color = fgColor)
                    drawPath(earR, color = fgColor)
                    drawCircle(
                        color = bgColor,
                        radius = w * 0.18f,
                        center = Offset(w * 0.50f, h * 0.58f),
                        style = Stroke(width = w * 0.06f)
                    )
                }
            }
        }
    }
}
