package com.csj486.psxencoderandroidv1.preview

import com.csj486.psxencoderandroidv1.data.PsxFormat
import kotlin.math.pow

/**
 * Pure-Kotlin content-based inspector for PlayStation 1 audio/video formats.
 * Mirrors native psxavenc_preview.c detection so playlist probing, manual-config prompts,
 * and JVM unit tests can classify files reliably without copying large files into memory.
 */
object PreviewFormatInspector {

    private val CD_SYNC = byteArrayOf(
        0x00, 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte(),
        0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0x00
    )

    private const val XA_SUBMODE_AUDIO = 0x04

    private fun u8(b: ByteArray, off: Int): Int = b[off].toInt() and 0xFF
    private fun le16(b: ByteArray, off: Int): Int = u8(b, off) or (u8(b, off + 1) shl 8)
    private fun be16(b: ByteArray, off: Int): Int = (u8(b, off) shl 8) or u8(b, off + 1)
    private fun be32(b: ByteArray, off: Int): Long =
        (u8(b, off).toLong() shl 24) or (u8(b, off + 1).toLong() shl 16) or
            (u8(b, off + 2).toLong() shl 8) or u8(b, off + 3).toLong()
    private fun le32(b: ByteArray, off: Int): Long =
        u8(b, off).toLong() or (u8(b, off + 1).toLong() shl 8) or
            (u8(b, off + 2).toLong() shl 16) or (u8(b, off + 3).toLong() shl 24)

    private fun matchesAscii(b: ByteArray, off: Int, ascii: String): Boolean {
        if (off < 0 || off + ascii.length > b.size) return false
        for (i in ascii.indices) {
            if (b[off + i] != ascii[i].code.toByte()) return false
        }
        return true
    }

    private fun matchesSync(b: ByteArray, off: Int): Boolean {
        if (off < 0 || off + 12 > b.size) return false
        for (i in 0 until 12) {
            if (b[off + i] != CD_SYNC[i]) return false
        }
        return true
    }

    private fun decodeIeeeExtended80(b: ByteArray, off: Int): Int {
        if (off + 10 > b.size) return 0
        val expon = ((u8(b, off) and 0x7F) shl 8) or u8(b, off + 1)
        val hiMant = be32(b, off + 2)
        val loMant = be32(b, off + 6)
        if (expon == 0 && hiMant == 0L && loMant == 0L) return 0
        if (expon == 0x7FFF) return 0
        val exp = expon - 16383
        val value = hiMant.toDouble() * 2.0.pow((exp - 31).toDouble()) +
            loMant.toDouble() * 2.0.pow((exp - 63).toDouble())
        return if (value.isFinite() && value > 0.0 && value < 200_000.0) value.toInt() else 0
    }

    fun inspect(
        header: ByteArray,
        fileSize: Long,
        fileName: String,
        manualConfig: PreviewManualConfig = PreviewManualConfig()
    ): PreviewMediaInfo {
        if (header.size < 16 || fileSize <= 0L) {
            return PreviewMediaInfo(
                ok = false,
                error = "File is empty or too small to identify.",
                fileName = fileName,
                fileSize = fileSize
            )
        }
        val hint = manualConfig.formatHintId

        // 1. ADP (AIFF-APCM)
        if ((hint < 0 || hint == PsxFormat.ADP.id) &&
            header.size >= 54 &&
            matchesAscii(header, 0, "FORM") &&
            matchesAscii(header, 8, "AIFF") &&
            matchesAscii(header, 12, "COMM") &&
            matchesAscii(header, 38, "APCM")
        ) {
            val ch = be16(header, 20).coerceIn(1, 2)
            val frames = be32(header, 22)
            val bps = be16(header, 26)
            val sr = decodeIeeeExtended80(header, 28)
            val block = be32(header, 50).toInt().let { if (it in 24..8192) it else 2324 }
            val durMs = if (sr > 0) (frames * 1000L) / sr else 0L
            return PreviewMediaInfo(
                ok = true,
                fileName = fileName,
                formatName = "PSX ADP",
                psxFormatId = PsxFormat.ADP.id,
                fileSize = fileSize,
                hasAudio = true,
                audioCodec = "APCM ($bps-bit)",
                sampleRate = sr,
                channels = ch,
                bitsPerSample = bps,
                sectorSize = block,
                durationMs = durMs,
                isSeekable = durMs > 0L,
                containerLabel = "AIFF-APCM"
            )
        }

        // 2. VAGp / VAGi
        if ((hint < 0 || hint == PsxFormat.VAG.id || hint == PsxFormat.VAGI.id) &&
            header.size >= 0x30 &&
            matchesAscii(header, 0, "VAG") &&
            (header[3] == 'p'.code.toByte() || header[3] == 'i'.code.toByte())
        ) {
            val isInterleaved = header[3] == 'i'.code.toByte()
            val interleave = if (isInterleaved) le32(header, 0x08).toInt() else 0
            val lenPerCh = be32(header, 0x0C)
            val sr = be32(header, 0x10).toInt()
            val ch = if (isInterleaved) u8(header, 0x1E).let { if (it in 1..8) it else 2 } else 1
            val durMs = if (sr > 0 && lenPerCh > 0L) ((lenPerCh / 16L) * 28L * 1000L) / sr else 0L
            return PreviewMediaInfo(
                ok = true,
                fileName = fileName,
                formatName = if (isInterleaved) "PSX VAGI" else "PSX VAG",
                psxFormatId = if (isInterleaved) PsxFormat.VAGI.id else PsxFormat.VAG.id,
                fileSize = fileSize,
                hasAudio = true,
                audioCodec = "SPU-ADPCM",
                sampleRate = sr,
                channels = ch,
                bitsPerSample = 4,
                sectorSize = 16,
                interleave = interleave,
                durationMs = durMs,
                isSeekable = durMs > 0L,
                containerLabel = if (isInterleaved) "VAGi" else "VAGp"
            )
        }

        // 3. Raw CD Mode 2 (2352 B/sector): STRCD / XACD
        if (header.size >= 2352 && matchesSync(header, 0) && (fileSize % 2352L) == 0L) {
            var hasVideo = false
            var hasAudio = false
            var width = 0
            var height = 0
            var frameCount = 0
            var bsVer = 0
            var ch = 0
            var sr = 0
            var bps = 0
            var i = 0
            while (i < 4 && (i * 2352 + 64) <= header.size) {
                val base = i * 2352
                val submode = u8(header, base + 18)
                val coding = u8(header, base + 19)
                if ((submode and XA_SUBMODE_AUDIO) != 0) {
                    hasAudio = true
                    ch = if ((coding and 1) != 0) 2 else 1
                    sr = if ((coding and 4) != 0) 18900 else 37800
                    bps = if ((coding and 16) != 0) 8 else 4
                } else if (u8(header, base + 24) == 0x60 && u8(header, base + 25) == 0x01) {
                    hasVideo = true
                    frameCount = le16(header, base + 24 + 8)
                    width = le16(header, base + 24 + 16)
                    height = le16(header, base + 24 + 18)
                    bsVer = u8(header, base + 24 + 26)
                }
                i++
            }
            if (hasVideo || hasAudio) {
                val durMs = ((fileSize / 2352L) * 1000L) / 150L
                return PreviewMediaInfo(
                    ok = true,
                    fileName = fileName,
                    formatName = if (hasVideo) "PSX STRCD" else "PSX XACD",
                    psxFormatId = if (hasVideo) PsxFormat.STRCD.id else PsxFormat.XACD.id,
                    fileSize = fileSize,
                    hasVideo = hasVideo,
                    hasAudio = hasAudio,
                    videoCodec = if (hasVideo) "MDEC (BS v$bsVer)" else "",
                    audioCodec = if (hasAudio) "XA-ADPCM" else "",
                    width = width,
                    height = height,
                    fpsNum = if (hasVideo) 15 else 0,
                    fpsDen = 1,
                    bsVersion = bsVer,
                    frameCount = frameCount,
                    sampleRate = sr,
                    channels = ch,
                    bitsPerSample = bps,
                    sectorSize = 2352,
                    durationMs = durMs,
                    isSeekable = durMs > 0L,
                    containerLabel = "CD Mode 2 (2352B)"
                )
            }
        }

        // 4. 2336-byte Mode 2 XA: STR / XA
        if (header.size >= 2336 && (fileSize % 2336L) == 0L &&
            header[0] == header[4] && header[1] == header[5] &&
            header[2] == header[6] && header[3] == header[7]
        ) {
            var hasVideo = false
            var hasAudio = false
            var width = 0
            var height = 0
            var frameCount = 0
            var bsVer = 0
            var ch = 0
            var sr = 0
            var bps = 0
            var i = 0
            while (i < 4 && (i * 2336 + 64) <= header.size) {
                val base = i * 2336
                val submode = u8(header, base + 2)
                val coding = u8(header, base + 3)
                if ((submode and XA_SUBMODE_AUDIO) != 0) {
                    hasAudio = true
                    ch = if ((coding and 1) != 0) 2 else 1
                    sr = if ((coding and 4) != 0) 18900 else 37800
                    bps = if ((coding and 16) != 0) 8 else 4
                } else if (u8(header, base + 8) == 0x60 && u8(header, base + 9) == 0x01) {
                    hasVideo = true
                    frameCount = le16(header, base + 8 + 8)
                    width = le16(header, base + 8 + 16)
                    height = le16(header, base + 8 + 18)
                    bsVer = u8(header, base + 8 + 26)
                }
                i++
            }
            if (hasVideo || hasAudio) {
                val durMs = ((fileSize / 2336L) * 1000L) / 150L
                return PreviewMediaInfo(
                    ok = true,
                    fileName = fileName,
                    formatName = if (hasVideo) "PSX STR" else "PSX XA",
                    psxFormatId = if (hasVideo) PsxFormat.STR.id else PsxFormat.XA.id,
                    fileSize = fileSize,
                    hasVideo = hasVideo,
                    hasAudio = hasAudio,
                    videoCodec = if (hasVideo) "MDEC (BS v$bsVer)" else "",
                    audioCodec = if (hasAudio) "XA-ADPCM" else "",
                    width = width,
                    height = height,
                    fpsNum = if (hasVideo) 15 else 0,
                    fpsDen = 1,
                    bsVersion = bsVer,
                    frameCount = frameCount,
                    sampleRate = sr,
                    channels = ch,
                    bitsPerSample = bps,
                    sectorSize = 2336,
                    durationMs = durMs,
                    isSeekable = durMs > 0L,
                    containerLabel = "Mode 2 XA (2336B)"
                )
            }
        }

        // 5. 2048-byte STRV (video-only)
        if ((hint < 0 || hint == PsxFormat.STRV.id) &&
            header.size >= 2048 && (fileSize % 2048L) == 0L &&
            u8(header, 0) == 0x60 && u8(header, 1) == 0x01
        ) {
            val frameCount = le16(header, 8)
            val width = le16(header, 16)
            val height = le16(header, 18)
            val bsVer = u8(header, 26)
            val durMs = ((fileSize / 2048L) * 1000L) / 150L
            return PreviewMediaInfo(
                ok = true,
                fileName = fileName,
                formatName = "PSX STRV",
                psxFormatId = PsxFormat.STRV.id,
                fileSize = fileSize,
                hasVideo = true,
                videoCodec = "MDEC (BS v$bsVer)",
                width = width,
                height = height,
                fpsNum = 15,
                fpsDen = 1,
                bsVersion = bsVer,
                frameCount = frameCount,
                sectorSize = 2048,
                durationMs = durMs,
                isSeekable = durMs > 0L,
                containerLabel = "STRV (2048B)"
            )
        }

        // 6. SBS concatenated MDEC BS frames
        if ((hint < 0 || hint == PsxFormat.SBS.id) &&
            header.size >= 8 && u8(header, 3) == 0x38 &&
            (u8(header, 6) == 0x02 || u8(header, 6) == 0x03)
        ) {
            val bsVer = u8(header, 6)
            val align = manualConfig.sbsAlign.coerceAtLeast(1024)
            val seekable = (fileSize % align.toLong()) == 0L
            val fc = if (seekable) (fileSize / align.toLong()).toInt() else 0
            val durMs = if (seekable) (fc * 1000L) / 15L else 0L
            return PreviewMediaInfo(
                ok = true,
                fileName = fileName,
                formatName = "PSX SBS",
                psxFormatId = PsxFormat.SBS.id,
                fileSize = fileSize,
                hasVideo = true,
                videoCodec = "MDEC (BS v$bsVer)",
                width = manualConfig.width.coerceAtLeast(16),
                height = manualConfig.height.coerceAtLeast(16),
                fpsNum = 15,
                fpsDen = 1,
                bsVersion = bsVer,
                frameCount = fc,
                sectorSize = align,
                durationMs = durMs,
                isSeekable = seekable,
                isHeaderlessFallback = true,
                containerLabel = "Raw BS Stream"
            )
        }

        // 7. Explicit headerless SPU / SPUI when hinted by user
        if ((hint == PsxFormat.SPU.id || hint == PsxFormat.SPUI.id) &&
            fileSize > 0L && (fileSize % 16L) == 0L
        ) {
            val isInterleaved = hint == PsxFormat.SPUI.id
            val sr = manualConfig.sampleRate.coerceIn(4000, 96000)
            val ch = if (isInterleaved) manualConfig.channels.coerceIn(1, 2) else 1
            val ilv = if (isInterleaved) manualConfig.interleave.coerceAtLeast(16) else 0
            val durMs = ((fileSize / (16L * ch)) * 28L * 1000L) / sr
            return PreviewMediaInfo(
                ok = true,
                fileName = fileName,
                formatName = if (isInterleaved) "PSX SPUI" else "PSX SPU",
                psxFormatId = hint,
                fileSize = fileSize,
                hasAudio = true,
                audioCodec = "SPU-ADPCM",
                sampleRate = sr,
                channels = ch,
                bitsPerSample = 4,
                sectorSize = 16,
                interleave = ilv,
                durationMs = durMs,
                isSeekable = durMs > 0L,
                isHeaderlessFallback = true,
                containerLabel = "Headerless SPU"
            )
        }

        return PreviewMediaInfo(
            ok = false,
            error = "Unrecognized PSX header. For headerless SPU/SPUI or custom SBS, open Manual Config.",
            fileName = fileName,
            fileSize = fileSize
        )
    }

    fun isLikelyHeaderlessSpuExtension(fileName: String): Boolean {
        val lower = fileName.lowercase()
        return lower.endsWith(".spu") || lower.endsWith(".spui") || lower.endsWith(".vb")
    }
}
