package com.example.psxvideoencoder.data

import java.util.Locale

object FileNaming {

    fun stripExtension(filename: String): String {
        val cleaned = filename.trim().substringAfterLast('/')
        if (cleaned.isEmpty()) return "output"
        val dot = cleaned.lastIndexOf('.')
        return if (dot > 0) cleaned.substring(0, dot) else cleaned
    }

    fun suggestOutputName(inputDisplayName: String, format: PsxFormat): String {
        val base = stripExtension(inputDisplayName)
        return "$base.${format.defaultExtension}"
    }

    fun inferVerifyFormatFromName(filename: String): PsxFormat {
        val lower = filename.trim().lowercase(Locale.ROOT)
        return when {
            lower.endsWith(".xa") -> PsxFormat.XACD
            lower.endsWith(".spu") || lower.endsWith(".snd") -> PsxFormat.SPU
            lower.endsWith(".vag") -> PsxFormat.VAG
            lower.endsWith(".sbs") -> PsxFormat.SBS2
            lower.endsWith(".str") -> PsxFormat.STR2CD
            else -> PsxFormat.STR2CD
        }
    }

    fun formatBytes(bytes: Long): String {
        if (bytes < 0) return "0 B"
        if (bytes < 1024L) return "$bytes B"
        val kb = bytes / 1024.0
        if (kb < 1024.0) return String.format(Locale.US, "%.1f KB", kb)
        val mb = kb / 1024.0
        if (mb < 1024.0) return String.format(Locale.US, "%.2f MB", mb)
        val gb = mb / 1024.0
        return String.format(Locale.US, "%.2f GB", gb)
    }

    fun formatDurationUs(durationUs: Long): String {
        if (durationUs < 0) return "Unknown"
        val totalSeconds = durationUs / 1_000_000L
        val millis = (durationUs % 1_000_000L) / 10_000L
        val mins = totalSeconds / 60L
        val secs = totalSeconds % 60L
        val hrs = mins / 60L
        return if (hrs > 0) {
            String.format(Locale.US, "%d:%02d:%02d.%02d", hrs, mins % 60L, secs, millis)
        } else {
            String.format(Locale.US, "%02d:%02d.%02d", mins, secs, millis)
        }
    }

    fun parseFps(text: String): Pair<Int, Int>? {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) return null
        val slash = trimmed.indexOf('/')
        return if (slash >= 0) {
            val num = trimmed.substring(0, slash).trim().toIntOrNull() ?: return null
            val den = trimmed.substring(slash + 1).trim().toIntOrNull() ?: return null
            num to den
        } else {
            val num = trimmed.toIntOrNull() ?: return null
            num to 1
        }
    }
}
