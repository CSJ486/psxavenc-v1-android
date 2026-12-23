package com.csj486.psxencoderandroidv1.data

object FileNaming {
    fun buildOutputName(inputName: String, format: PsxFormat, existing: Set<String> = emptySet()): String {
        val base = stripExtension(sanitize(inputName))
        var candidate = "$base${format.extension}"
        var index = 2
        while (existing.contains(candidate.lowercase())) {
            candidate = "${base}_$index${format.extension}"
            index++
        }
        return candidate
    }

    fun buildConvertedOutputName(
        inputName: String,
        container: OutputContainer,
        existing: Set<String> = emptySet()
    ): String {
        val base = stripExtension(sanitize(inputName))
        var candidate = "${base}_conv${container.extension}"
        var index = 2
        while (existing.contains(candidate.lowercase())) {
            candidate = "${base}_conv_$index${container.extension}"
            index++
        }
        return candidate
    }

    fun stripExtension(name: String): String {
        val dot = name.lastIndexOf('.')
        return if (dot > 0) name.substring(0, dot) else name
    }

    fun sanitize(raw: String): String {
        val cleaned = raw.replace(Regex("[\\\\/:*?\"<>|\\p{Cntrl}]"), "_").trim()
        return if (cleaned.isEmpty()) "output" else cleaned
    }

    fun formatBytes(bytes: Long): String {
        if (bytes < 1024L) return "$bytes B"
        val kb = bytes / 1024.0
        if (kb < 1024.0) return String.format("%.1f KB", kb)
        val mb = kb / 1024.0
        return String.format("%.2f MB", mb)
    }

    fun isEvenMultipleOf16(v: Int): Boolean = v in 16..640 && (v % 16) == 0

    fun roundUp16(v: Int): Int = ((v.coerceAtLeast(16) + 15) and 15.inv())
}
