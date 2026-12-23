package com.csj486.psxencoderandroidv1.pimp

import java.io.File
import java.io.FileInputStream
import java.security.MessageDigest

/**
 * Validators for PiMP assets (STR/STRCD/STRV movies, PS-X EXE player executable, system.cnf,
 * opaque 37,632-byte info*.dat files, and SHA-256 disc_manifest.txt integrity reporting).
 */
object PimpValidator {

    private val CD_SYNC_PATTERN = byteArrayOf(
        0x00, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0x00
    )
    private val PSX_EXE_MAGIC = "PS-X EXE".toByteArray(Charsets.US_ASCII)
    private const val STR_VIDEO_MAGIC_LE = 0x0160
    private val BS_MAGIC_BYTES = byteArrayOf(0x00, 0x38) // little-endian 0x3800 at offset +6 of BS header

    fun sha256Hex(bytes: ByteArray): String {
        val md = MessageDigest.getInstance("SHA-256")
        return md.digest(bytes).joinToString("") { "%02x".format(it) }
    }

    fun sha256Hex(file: File): String {
        val md = MessageDigest.getInstance("SHA-256")
        val buf = ByteArray(64 * 1024)
        FileInputStream(file).use { input ->
            while (true) {
                val read = input.read(buf)
                if (read <= 0) break
                md.update(buf, 0, read)
            }
        }
        return md.digest().joinToString("") { "%02x".format(it) }
    }

    fun hasCdSync(data: ByteArray, offset: Int = 0): Boolean {
        if (offset < 0 || offset + 12 > data.size) return false
        for (i in 0 until 12) {
            if (data[offset + i] != CD_SYNC_PATTERN[i]) return false
        }
        return true
    }

    fun probeStrFile(file: File, computeHash: Boolean = true): PimpStrProbe {
        if (!file.exists() || !file.isFile) {
            return PimpStrProbe(
                kind = PimpStrFormatKind.UNKNOWN,
                fileSizeBytes = 0L,
                sectorCount = 0,
                issues = listOf(
                    PimpValidationIssue(
                        PimpValidationSeverity.ERROR,
                        "STR_MISSING",
                        "File does not exist: ${file.name}"
                    )
                )
            )
        }
        val size = file.length()
        if (size == 0L) {
            return PimpStrProbe(
                kind = PimpStrFormatKind.ZERO_LENGTH,
                fileSizeBytes = 0L,
                sectorCount = 0,
                sha256 = if (computeHash) sha256Hex(ByteArray(0)) else null,
                issues = listOf(
                    PimpValidationIssue(
                        PimpValidationSeverity.WARNING,
                        "STR_ZERO_LENGTH",
                        "Zero-length file (0 B). The original PiMP player reports \"Zero Size!\"."
                    )
                )
            )
        }
        val sampleSize = minOf(size, 64L * 1024L).toInt()
        val sample = ByteArray(sampleSize)
        FileInputStream(file).use { input ->
            var off = 0
            while (off < sampleSize) {
                val r = input.read(sample, off, sampleSize - off)
                if (r <= 0) break
                off += r
            }
        }
        val sha = if (computeHash) sha256Hex(file) else null
        return probeStrSample(sample, size, sha)
    }

    fun probeStrBytes(bytes: ByteArray, computeHash: Boolean = true): PimpStrProbe {
        if (bytes.isEmpty()) {
            return PimpStrProbe(
                kind = PimpStrFormatKind.ZERO_LENGTH,
                fileSizeBytes = 0L,
                sectorCount = 0,
                sha256 = if (computeHash) sha256Hex(bytes) else null,
                issues = listOf(
                    PimpValidationIssue(
                        PimpValidationSeverity.WARNING,
                        "STR_ZERO_LENGTH",
                        "Zero-length STR placeholder (0 B)."
                    )
                )
            )
        }
        return probeStrSample(bytes, bytes.size.toLong(), if (computeHash) sha256Hex(bytes) else null)
    }

    private fun probeStrSample(sample: ByteArray, totalSize: Long, sha256: String?): PimpStrProbe {
        val issues = mutableListOf<PimpValidationIssue>()
        val isRaw2352 = sample.size >= PimpConstants.SECTOR_SIZE_RAW &&
            hasCdSync(sample, 0) &&
            (sample[15].toInt() and 0xFF) == 0x02

        if (isRaw2352) {
            if (totalSize % PimpConstants.SECTOR_SIZE_RAW != 0L) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.ERROR,
                    "STR_RAW_ALIGNMENT",
                    "Raw Mode 2 file size ($totalSize B) is not a multiple of 2,352 bytes."
                )
            }
            val sectorCount = (totalSize / PimpConstants.SECTOR_SIZE_RAW).toInt()
            val sampleSectors = sample.size / PimpConstants.SECTOR_SIZE_RAW
            var width: Int? = null
            var height: Int? = null
            var bsVersion: Int? = null
            var frameCount: Int? = null
            var hasXaAudio = false
            var foundVideoHeader = false

            for (s in 0 until sampleSectors) {
                val base = s * PimpConstants.SECTOR_SIZE_RAW
                val submode = sample[base + 18].toInt() and 0xFF
                if ((submode and 0x04) != 0) {
                    hasXaAudio = true
                }
                if ((submode and 0x20) == 0 && (submode and 0x02) != 0 || (submode and 0x20) == 0) {
                    val userOff = base + 24
                    if (userOff + 32 <= sample.size) {
                        val magic = readU16Le(sample, userOff)
                        if (magic == STR_VIDEO_MAGIC_LE) {
                            foundVideoHeader = true
                            if (frameCount == null) frameCount = readU16Le(sample, userOff + 8)
                            if (width == null) width = readU16Le(sample, userOff + 16)
                            if (height == null) height = readU16Le(sample, userOff + 18)
                            if (bsVersion == null && sample[userOff + 32 + 6] == BS_MAGIC_BYTES[0] &&
                                sample[userOff + 32 + 7] == BS_MAGIC_BYTES[1]
                            ) {
                                bsVersion = readU16Le(sample, userOff + 32 + 4)
                            }
                        }
                    }
                }
            }

            if (!foundVideoHeader) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.WARNING,
                    "STR_NO_VIDEO_HDR",
                    "Raw 2352-byte Mode 2 stream detected, but no 0x0160 STR video header found in first 64 KB."
                )
            }
            if (width != null && height != null && (width % 16 != 0 || height % 16 != 0)) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.WARNING,
                    "STR_DIM_ALIGN",
                    "Detected STR resolution ${width}x${height} is not a multiple of 16."
                )
            }
            return PimpStrProbe(
                kind = PimpStrFormatKind.STR_CD_2352,
                fileSizeBytes = totalSize,
                sectorCount = sectorCount,
                bsVersion = bsVersion,
                width = width,
                height = height,
                frameCount = frameCount,
                hasXaAudio = hasXaAudio,
                sha256 = sha256,
                issues = issues
            )
        }

        // 2336-byte Mode 2 XA STR check (8-byte repeated subheader + payload + EDC/ECC, no 16B sync/header)
        if (sample.size >= PimpConstants.SECTOR_SIZE_STR_2336 &&
            totalSize % PimpConstants.SECTOR_SIZE_STR_2336 == 0L &&
            sample[0] == sample[4] && sample[1] == sample[5] &&
            sample[2] == sample[6] && sample[3] == sample[7]
        ) {
            val sectorCount = (totalSize / PimpConstants.SECTOR_SIZE_STR_2336).toInt()
            val sampleSectors = sample.size / PimpConstants.SECTOR_SIZE_STR_2336
            var width: Int? = null
            var height: Int? = null
            var bsVersion: Int? = null
            var frameCount: Int? = null
            var hasXaAudio = false
            var foundVideoHeader = false

            for (s in 0 until sampleSectors) {
                val base = s * PimpConstants.SECTOR_SIZE_STR_2336
                val submode = sample[base + 2].toInt() and 0xFF
                if ((submode and 0x04) != 0) hasXaAudio = true
                if ((submode and 0x20) == 0) {
                    val userOff = base + 8
                    if (userOff + 32 <= sample.size && readU16Le(sample, userOff) == STR_VIDEO_MAGIC_LE) {
                        foundVideoHeader = true
                        if (frameCount == null) frameCount = readU16Le(sample, userOff + 8)
                        if (width == null) width = readU16Le(sample, userOff + 16)
                        if (height == null) height = readU16Le(sample, userOff + 18)
                        if (bsVersion == null && userOff + 40 <= sample.size &&
                            sample[userOff + 38] == BS_MAGIC_BYTES[0] &&
                            sample[userOff + 39] == BS_MAGIC_BYTES[1]
                        ) {
                            bsVersion = readU16Le(sample, userOff + 36)
                        }
                    }
                }
            }
            if (foundVideoHeader || hasXaAudio) {
                if (!foundVideoHeader) {
                    issues += PimpValidationIssue(
                        PimpValidationSeverity.WARNING,
                        "STR_NO_VIDEO_HDR",
                        "2336-byte Mode 2 stream detected, but no 0x0160 STR video header found in first 64 KB."
                    )
                }
                return PimpStrProbe(
                    kind = PimpStrFormatKind.STR_2336,
                    fileSizeBytes = totalSize,
                    sectorCount = sectorCount,
                    bsVersion = bsVersion,
                    width = width,
                    height = height,
                    frameCount = frameCount,
                    hasXaAudio = hasXaAudio,
                    sha256 = sha256,
                    issues = issues
                )
            }
        }

        // Plain 2048-byte STRV check
        if (sample.size >= 32 && readU16Le(sample, 0) == STR_VIDEO_MAGIC_LE) {
            val remainder = totalSize % PimpConstants.SECTOR_SIZE_USER
            if (remainder != 0L) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.WARNING,
                    "STRV_ALIGNMENT",
                    "STRV file size ($totalSize B) is not a multiple of 2,048 bytes (remainder $remainder B)."
                )
            }
            val width = readU16Le(sample, 16)
            val height = readU16Le(sample, 18)
            val frames = readU16Le(sample, 8)
            val bsVersion = if (sample.size >= 40 &&
                sample[38] == BS_MAGIC_BYTES[0] && sample[39] == BS_MAGIC_BYTES[1]
            ) {
                readU16Le(sample, 36)
            } else {
                null
            }
            if (width % 16 != 0 || height % 16 != 0) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.WARNING,
                    "STR_DIM_ALIGN",
                    "Detected STR resolution ${width}x${height} is not a multiple of 16."
                )
            }
            return PimpStrProbe(
                kind = PimpStrFormatKind.STR_V_2048,
                fileSizeBytes = totalSize,
                sectorCount = ((totalSize + 2047) / 2048).toInt(),
                bsVersion = bsVersion,
                width = width,
                height = height,
                frameCount = frames,
                hasXaAudio = false,
                sha256 = sha256,
                issues = issues
            )
        }

        issues += PimpValidationIssue(
            PimpValidationSeverity.ERROR,
            "STR_UNRECOGNIZED",
            "File is not a valid 2352-byte STRCD, 2336-byte Mode 2 STR, or 2048-byte STRV video header (0x0160)."
        )
        return PimpStrProbe(
            kind = PimpStrFormatKind.UNKNOWN,
            fileSizeBytes = totalSize,
            sectorCount = 0,
            sha256 = sha256,
            issues = issues
        )
    }

    fun inspectPsxExe(file: File, selectedRegion: PimpRegion): PimpExeInfo {
        val bytes = file.readBytes()
        return inspectPsxExeBytes(file.name, file.absolutePath, bytes, selectedRegion)
    }

    fun inspectPsxExeBytes(
        fileName: String,
        localCachePath: String,
        bytes: ByteArray,
        selectedRegion: PimpRegion
    ): PimpExeInfo {
        val issues = mutableListOf<PimpValidationIssue>()
        val sha = sha256Hex(bytes)

        if (bytes.size >= 2 && bytes[0] == 'M'.code.toByte() && bytes[1] == 'Z'.code.toByte()) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "EXE_IS_WINDOWS_MZ",
                "Rejected '$fileName': this is a DOS/Windows MZ/PE executable (e.g. buildcd.exe/stripiso.exe), not a PlayStation PS-X EXE."
            )
            return PimpExeInfo(
                sourceFileName = fileName,
                localCachePath = localCachePath,
                sizeBytes = bytes.size.toLong(),
                isValidPsxExe = false,
                magic = "MZ",
                pc0 = 0L,
                gp0 = 0L,
                loadAddress = 0L,
                textSize = 0L,
                spBase = 0L,
                regionText = "",
                sha256 = sha,
                issues = issues
            )
        }

        if (bytes.size < 2048) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "EXE_TOO_SMALL",
                "PS-X EXE '$fileName' must be at least 2,048 bytes for the header (got ${bytes.size} B)."
            )
            return PimpExeInfo(
                fileName, localCachePath, bytes.size.toLong(), false,
                "", 0L, 0L, 0L, 0L, 0L, "", sha, issues
            )
        }

        val magicOk = PSX_EXE_MAGIC.indices.all { bytes[it] == PSX_EXE_MAGIC[it] }
        val magicStr = String(bytes.copyOfRange(0, 8), Charsets.ISO_8859_1)
        if (!magicOk) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "EXE_BAD_MAGIC",
                "Expected 'PS-X EXE' header magic at offset 0, got '$magicStr'."
            )
        }

        val pc0 = readU32Le(bytes, 0x10)
        val gp0 = readU32Le(bytes, 0x14)
        val loadAddress = readU32Le(bytes, 0x18)
        val textSize = readU32Le(bytes, 0x1C)
        val spBase = readU32Le(bytes, 0x30)
        val regionBytes = bytes.copyOfRange(0x4C, minOf(0x4C + 64, bytes.size))
        val nulIdx = regionBytes.indexOf(0)
        val regionText = String(
            if (nulIdx >= 0) regionBytes.copyOfRange(0, nulIdx) else regionBytes,
            Charsets.US_ASCII
        ).trim()

        if (magicOk && textSize > bytes.size - 2048L) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.WARNING,
                "EXE_SIZE_MISMATCH",
                "Header textSize ($textSize B) exceeds file body (${bytes.size - 2048L} B)."
            )
        }

        if (magicOk && textSize == 0L) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.WARNING,
                "EXE_EMPTY_BODY",
                "PS-X EXE header declares 0 bytes of executable text."
            )
        }

        if (magicOk && regionText.isNotEmpty()) {
            val expectedSub = when (selectedRegion) {
                PimpRegion.USA -> "North America"
                PimpRegion.EUROPE -> "Europe"
                PimpRegion.JAPAN -> "Japan"
            }
            if (!regionText.contains(expectedSub, ignoreCase = true)) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.WARNING,
                    "EXE_REGION_TEXT_MISMATCH",
                    "EXE header region string reads \"$regionText\", which differs from ${selectedRegion.displayName}. " +
                        "Emulators may still boot it, and original PiMP ntsc.exe also carries \"for Europe area\"."
                )
            }
        }

        return PimpExeInfo(
            sourceFileName = fileName,
            localCachePath = localCachePath,
            sizeBytes = bytes.size.toLong(),
            isValidPsxExe = magicOk && issues.none { it.severity == PimpValidationSeverity.ERROR },
            magic = magicStr,
            pc0 = pc0,
            gp0 = gp0,
            loadAddress = loadAddress,
            textSize = textSize,
            spBase = spBase,
            regionText = regionText,
            sha256 = sha,
            issues = issues
        )
    }

    fun validateSystemCnf(text: String): List<PimpValidationIssue> {
        val issues = mutableListOf<PimpValidationIssue>()
        val normalized = text.replace("\r\n", "\n")
        if (!normalized.contains("BOOT", ignoreCase = true) ||
            !normalized.contains("cdrom:\\PSX.EXE;1", ignoreCase = true)
        ) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "CNF_BOOT_LINE",
                "system.cnf must contain 'BOOT = cdrom:\\PSX.EXE;1'."
            )
        }
        if (!normalized.contains("TCB", ignoreCase = true)) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.WARNING,
                "CNF_TCB_MISSING",
                "system.cnf is missing a TCB entry (reference uses TCB = 4)."
            )
        }
        if (!normalized.contains("EVENT", ignoreCase = true)) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.WARNING,
                "CNF_EVENT_MISSING",
                "system.cnf is missing an EVENT entry (reference uses EVENT = 16)."
            )
        }
        return issues
    }

    fun validateInfoData(file: File, region: PimpRegion): PimpInfoDataState =
        validateInfoDataBytes(file.name, file.absolutePath, file.readBytes(), region)

    fun validateInfoDataBytes(
        fileName: String,
        localCachePath: String,
        bytes: ByteArray,
        region: PimpRegion
    ): PimpInfoDataState {
        val issues = mutableListOf<PimpValidationIssue>()
        val sha = sha256Hex(bytes)
        val sizeOk = bytes.size == region.expectedInfoDataBytes
        val hasSync = bytes.size >= 16 && hasCdSync(bytes, 0) && (bytes[15].toInt() and 0xFF) == 0x02
        val matchesHash = sha.equals(region.referenceInfoDataSha256, ignoreCase = true)

        if (!sizeOk) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "INFO_DATA_SIZE",
                "Expected exactly ${region.expectedInfoDataBytes} bytes (16 x 2,352 sectors) for " +
                    "${region.infoDataFileName}, got ${bytes.size} bytes."
            )
        }
        if (!hasSync) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "INFO_DATA_HEADER",
                "File does not begin with a valid Mode 2 raw sector sync header."
            )
        }
        if (sizeOk && !matchesHash) {
            val otherRegion = PimpRegion.entries.firstOrNull {
                it != region && sha.equals(it.referenceInfoDataSha256, ignoreCase = true)
            }
            if (otherRegion != null) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.ERROR,
                    "INFO_DATA_WRONG_REGION",
                    "This file matches ${otherRegion.infoDataFileName} (${otherRegion.displayName}), " +
                        "not ${region.infoDataFileName} (${region.displayName}). Refusing to substitute another region."
                )
            } else {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.WARNING,
                    "INFO_DATA_CUSTOM_HASH",
                    "SHA-256 does not match the reference ${region.infoDataFileName} hash; file will be embedded verbatim if you proceed."
                )
            }
        }
        return PimpInfoDataState(
            sourceFileName = fileName,
            localCachePath = localCachePath,
            sizeBytes = bytes.size.toLong(),
            sha256 = sha,
            matchesSelectedRegionHash = matchesHash,
            hasMode2SyncHeader = hasSync,
            isValid = sizeOk && hasSync && issues.none { it.severity == PimpValidationSeverity.ERROR },
            issues = issues
        )
    }

    fun buildDiscManifest(
        options: PimpDiscBuildOptions,
        exeInfo: PimpExeInfo?,
        infoData: PimpInfoDataState?,
        namesSha256: String,
        systemCnfSha256: String,
        slots: List<PimpMovieSlot>,
        imageFileName: String,
        imageSha256: String,
        imageBytes: Long,
        cueFileName: String?,
        cueSha256: String?
    ): String = buildString {
        appendLine("PiMP Movie Disc Integrity Manifest (SHA-256)")
        appendLine("============================================")
        appendLine("NOTE: This manifest verifies homebrew/authoring file integrity only.")
        appendLine("It does NOT forge or replace authentic Sony PlayStation disc authentication.")
        appendLine()
        appendLine("Region Preset: ${options.region.displayName}")
        appendLine("Console Region: ${options.region.consoleRegion}")
        appendLine("Video System: ${options.region.videoSystem} (${options.region.refreshRateHz})")
        appendLine("Reference CTI: ${options.region.ctiFileName}")
        appendLine("Image Format: ${options.imageFormat.displayName} (${options.imageFormat.sectorSize} B/sector)")
        appendLine("Volume Identifier: ${options.volumeIdentifier}")
        appendLine("Data Preparer: ${options.dataPreparer}")
        appendLine()
        appendLine("[Disc Image]")
        appendLine("$imageSha256  $imageFileName  ($imageBytes bytes)")
        if (cueFileName != null && cueSha256 != null) {
            appendLine("$cueSha256  $cueFileName")
        }
        appendLine()
        appendLine("[Core Files]")
        appendLine("$systemCnfSha256  system.cnf")
        appendLine("$namesSha256  names.txt  (${PimpConstants.NAMES_FILE_SIZE_BYTES} bytes)")
        if (exeInfo != null) {
            appendLine("${exeInfo.sha256}  PSX.EXE  (source: ${exeInfo.sourceFileName}, ${exeInfo.sizeBytes} bytes)")
        } else {
            appendLine("(none)  PSX.EXE  (not supplied — image is NOT bootable on console/emulator)")
        }
        if (infoData != null) {
            appendLine("${infoData.sha256}  system-area/${options.region.infoDataFileName}  (${infoData.sizeBytes} bytes, user-supplied)")
        } else {
            appendLine("(zeroed)  system-area/LBA0-15  (no regional info*.dat supplied)")
        }
        appendLine()
        appendLine("[Movie Slots 0.str - 9.str]")
        for (slot in slots.sortedBy { it.slotIndex }) {
            val h = slot.probe?.sha256 ?: sha256Hex(ByteArray(0))
            val label = slot.sourceFileName ?: "(empty placeholder)"
            appendLine("$h  ${slot.targetFileName}  (${slot.sizeBytes} bytes, source: $label)")
        }
    }

    internal fun readU16Le(data: ByteArray, offset: Int): Int =
        (data[offset].toInt() and 0xFF) or ((data[offset + 1].toInt() and 0xFF) shl 8)

    internal fun readU32Le(data: ByteArray, offset: Int): Long =
        (data[offset].toLong() and 0xFF) or
            ((data[offset + 1].toLong() and 0xFF) shl 8) or
            ((data[offset + 2].toLong() and 0xFF) shl 16) or
            ((data[offset + 3].toLong() and 0xFF) shl 24)
}
