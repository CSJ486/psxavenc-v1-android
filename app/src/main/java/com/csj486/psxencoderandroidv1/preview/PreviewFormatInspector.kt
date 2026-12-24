package com.csj486.psxencoderandroidv1.preview

import com.csj486.psxencoderandroidv1.data.PsxFormat
import kotlin.math.abs
import kotlin.math.pow
import kotlin.math.roundToInt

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

    private fun xaFramesPerSector(bitsPerSample: Int, channels: Int): Long {
        val perSg = if (bitsPerSample == 8) 112L else 224L
        val adj = if (channels >= 2) perSg / 2L else perSg
        return adj * 18L
    }

    private fun xaExpected1xInterleave(sampleRate: Int, bitsPerSample: Int, channels: Int): Int {
        var interleave = if (channels >= 2) 2 else 4
        if (sampleRate == 18900) interleave = interleave shl 1
        if (bitsPerSample == 4) interleave = interleave shl 1
        return interleave
    }

    private val STD_FPS = arrayOf(
        Triple(10.0, 10, 1),
        Triple(12.0, 12, 1),
        Triple(15.0, 15, 1),
        Triple(20.0, 20, 1),
        Triple(23.976024, 24000, 1001),
        Triple(24.0, 24, 1),
        Triple(25.0, 25, 1),
        Triple(29.970030, 30000, 1001),
        Triple(30.0, 30, 1),
        Triple(50.0, 50, 1),
        Triple(59.940060, 60000, 1001),
        Triple(60.0, 60, 1)
    )

    private fun snapFps(rawFps: Double): Pair<Int, Int> {
        if (!rawFps.isFinite() || rawFps <= 1.0 || rawFps > 65.0) return 15 to 1
        var bestIdx = -1
        var bestDiff = Double.MAX_VALUE
        for (i in STD_FPS.indices) {
            val d = abs(rawFps - STD_FPS[i].first)
            if (d < bestDiff) {
                bestDiff = d
                bestIdx = i
            }
        }
        if (bestIdx >= 0 && bestDiff <= 0.85) {
            return STD_FPS[bestIdx].second to STD_FPS[bestIdx].third
        }
        val num = (rawFps * 1000.0).roundToInt().coerceAtLeast(1000)
        return num to 1000
    }

    private data class Mode2Probe(
        val hasVideo: Boolean,
        val hasAudio: Boolean,
        val width: Int,
        val height: Int,
        val headerFrameCount: Int,
        val bsVersion: Int,
        val channels: Int,
        val sampleRate: Int,
        val bitsPerSample: Int,
        val fpsNum: Int,
        val fpsDen: Int,
        val durationMs: Long
    )

    private fun probeMode2(header: ByteArray, fileSize: Long, sectorSize: Int): Mode2Probe {
        val totalSectors = fileSize / sectorSize.toLong()
        val subOff = if (sectorSize == 2352) 16 else 0
        val dataOff = when (sectorSize) {
            2352 -> 24
            2336 -> 8
            else -> 0
        }

        var hasVideo = false
        var hasAudio = false
        var width = 0
        var height = 0
        var headerFrameCount = 0
        var bsVer = 0
        var ch = 0
        var sr = 0
        var bps = 0

        var scannedSectors = 0
        var audioSectors = 0
        var hasPrimary = false
        var primFile = 0
        var primChan = 0
        var prevPrimAudioIdx = -1
        var audioGapSum = 0L
        var audioGapCount = 0L
        var videoFrames = 0
        var firstVFrameIdx = -1
        var lastVFrameIdx = -1

        val maxSectors = header.size / sectorSize
        var i = 0
        while (i < maxSectors) {
            val base = i * sectorSize
            if (sectorSize >= 2336 && base + subOff + 4 <= header.size) {
                val subFile = u8(header, base + subOff)
                val subChan = u8(header, base + subOff + 1)
                val submode = u8(header, base + subOff + 2)
                val coding = u8(header, base + subOff + 3)
                if ((submode and XA_SUBMODE_AUDIO) != 0) {
                    hasAudio = true
                    audioSectors++
                    if (ch == 0) {
                        ch = if ((coding and 1) != 0) 2 else 1
                        sr = if ((coding and 4) != 0) 18900 else 37800
                        bps = if ((coding and 16) != 0) 8 else 4
                    }
                    if (!hasPrimary) {
                        hasPrimary = true
                        primFile = subFile
                        primChan = subChan
                    }
                    if (subFile == primFile && subChan == primChan) {
                        if (prevPrimAudioIdx >= 0) {
                            audioGapSum += (i - prevPrimAudioIdx).toLong()
                            audioGapCount++
                        }
                        prevPrimAudioIdx = i
                    }
                    scannedSectors++
                    i++
                    continue
                }
            }
            if (base + dataOff + 32 <= header.size &&
                u8(header, base + dataOff) == 0x60 &&
                u8(header, base + dataOff + 1) == 0x01
            ) {
                if (!hasVideo) {
                    hasVideo = true
                    headerFrameCount = le16(header, base + dataOff + 8)
                    width = le16(header, base + dataOff + 16)
                    height = le16(header, base + dataOff + 18)
                    bsVer = u8(header, base + dataOff + 26)
                }
                if (le16(header, base + dataOff + 4) == 0) {
                    if (firstVFrameIdx < 0) firstVFrameIdx = i
                    lastVFrameIdx = i
                    videoFrames++
                }
            }
            scannedSectors++
            i++
        }

        var cdSps = 150
        if (hasAudio && sr > 0 && audioGapCount >= 1L) {
            val exp1x = xaExpected1xInterleave(sr, bps, ch)
            val avgGap = audioGapSum.toDouble() / audioGapCount.toDouble()
            cdSps = if (avgGap < exp1x * 1.5 && avgGap >= exp1x * 0.75) 75 else 150
        }

        val durationMs: Long
        val fpsNum: Int
        val fpsDen: Int
        if (!hasVideo && hasAudio && sr > 0) {
            val framesPerSector = xaFramesPerSector(bps, ch)
            val estAudioSectors = if (scannedSectors > 0 && audioSectors > 0) {
                if (scannedSectors.toLong() == totalSectors) {
                    audioSectors.toLong()
                } else {
                    ((totalSectors * audioSectors.toLong()) / scannedSectors.toLong()).coerceAtLeast(1L)
                }
            } else {
                totalSectors
            }
            durationMs = (estAudioSectors * framesPerSector * 1000L) / sr.toLong()
            fpsNum = 0
            fpsDen = 1
        } else {
            durationMs = (totalSectors * 1000L) / cdSps.toLong()
            val snapped = if (videoFrames >= 2 && lastVFrameIdx > firstVFrameIdx) {
                val spanSectors = (lastVFrameIdx - firstVFrameIdx).toDouble()
                val rawFps = ((videoFrames - 1).toDouble() * cdSps.toDouble()) / spanSectors
                snapFps(rawFps)
            } else {
                15 to 1
            }
            fpsNum = snapped.first
            fpsDen = snapped.second
        }

        return Mode2Probe(
            hasVideo = hasVideo,
            hasAudio = hasAudio,
            width = width,
            height = height,
            headerFrameCount = headerFrameCount,
            bsVersion = bsVer,
            channels = ch,
            sampleRate = sr,
            bitsPerSample = bps,
            fpsNum = fpsNum,
            fpsDen = fpsDen,
            durationMs = durationMs
        )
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
            val pr = probeMode2(header, fileSize, 2352)
            if (pr.hasVideo || pr.hasAudio) {
                return PreviewMediaInfo(
                    ok = true,
                    fileName = fileName,
                    formatName = if (pr.hasVideo) "PSX STRCD" else "PSX XACD",
                    psxFormatId = if (pr.hasVideo) PsxFormat.STRCD.id else PsxFormat.XACD.id,
                    fileSize = fileSize,
                    hasVideo = pr.hasVideo,
                    hasAudio = pr.hasAudio,
                    videoCodec = if (pr.hasVideo) "MDEC (BS v${pr.bsVersion})" else "",
                    audioCodec = if (pr.hasAudio) "XA-ADPCM" else "",
                    width = pr.width,
                    height = pr.height,
                    fpsNum = pr.fpsNum,
                    fpsDen = pr.fpsDen,
                    bsVersion = pr.bsVersion,
                    frameCount = pr.headerFrameCount,
                    sampleRate = pr.sampleRate,
                    channels = pr.channels,
                    bitsPerSample = pr.bitsPerSample,
                    sectorSize = 2352,
                    durationMs = pr.durationMs,
                    isSeekable = pr.durationMs > 0L,
                    containerLabel = "CD Mode 2 (2352B)"
                )
            }
        }

        // 4. 2336-byte Mode 2 XA: STR / XA
        if (header.size >= 2336 && (fileSize % 2336L) == 0L &&
            header[0] == header[4] && header[1] == header[5] &&
            header[2] == header[6] && header[3] == header[7]
        ) {
            val pr = probeMode2(header, fileSize, 2336)
            if (pr.hasVideo || pr.hasAudio) {
                return PreviewMediaInfo(
                    ok = true,
                    fileName = fileName,
                    formatName = if (pr.hasVideo) "PSX STR" else "PSX XA",
                    psxFormatId = if (pr.hasVideo) PsxFormat.STR.id else PsxFormat.XA.id,
                    fileSize = fileSize,
                    hasVideo = pr.hasVideo,
                    hasAudio = pr.hasAudio,
                    videoCodec = if (pr.hasVideo) "MDEC (BS v${pr.bsVersion})" else "",
                    audioCodec = if (pr.hasAudio) "XA-ADPCM" else "",
                    width = pr.width,
                    height = pr.height,
                    fpsNum = pr.fpsNum,
                    fpsDen = pr.fpsDen,
                    bsVersion = pr.bsVersion,
                    frameCount = pr.headerFrameCount,
                    sampleRate = pr.sampleRate,
                    channels = pr.channels,
                    bitsPerSample = pr.bitsPerSample,
                    sectorSize = 2336,
                    durationMs = pr.durationMs,
                    isSeekable = pr.durationMs > 0L,
                    containerLabel = "Mode 2 XA (2336B)"
                )
            }
        }

        // 5. 2048-byte STRV (video-only)
        if ((hint < 0 || hint == PsxFormat.STRV.id) &&
            header.size >= 2048 && (fileSize % 2048L) == 0L &&
            u8(header, 0) == 0x60 && u8(header, 1) == 0x01
        ) {
            val pr = probeMode2(header, fileSize, 2048)
            return PreviewMediaInfo(
                ok = true,
                fileName = fileName,
                formatName = "PSX STRV",
                psxFormatId = PsxFormat.STRV.id,
                fileSize = fileSize,
                hasVideo = true,
                videoCodec = "MDEC (BS v${pr.bsVersion})",
                width = if (pr.width > 0) pr.width else le16(header, 16),
                height = if (pr.height > 0) pr.height else le16(header, 18),
                fpsNum = pr.fpsNum,
                fpsDen = pr.fpsDen,
                bsVersion = if (pr.bsVersion > 0) pr.bsVersion else u8(header, 26),
                frameCount = if (pr.headerFrameCount > 0) pr.headerFrameCount else le16(header, 8),
                sectorSize = 2048,
                durationMs = pr.durationMs,
                isSeekable = pr.durationMs > 0L,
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
