package com.csj486.psxencoderandroidv1.pimp

import java.io.BufferedOutputStream
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Calendar
import java.util.TimeZone

/**
 * Native Kotlin replacement for the legacy DOS/Windows `buildcd.exe` + `stripiso.exe` pipeline.
 *
 * - Primary output: raw **MODE2/2352** BIN + CUE (`movie.bin` + `movie.cue`) with IEC-60908 EDC
 *   CRC-32 (0xD8018001) and ECMA-130 RS-PC P/Q ECC parity matching `tests/ps1-emulator/author_disc.py`
 *   and the original PiMP `movie*.cti` ISO 9660 + XA directory layout.
 * - Optional output: plain **2048-byte ISO 9660** (`movie.iso`) strictly containing 2048-byte
 *   logical sectors. Raw 2352-byte XA `STRCD` files are rejected in ISO 2048 mode rather than
 *   silently renamed from `.bin` to `.iso`.
 * - System area (LBA 0..15): embeds a user-supplied opaque 37,632-byte `info*.dat` verbatim when
 *   explicitly provided and validated; otherwise writes zeroed Mode 2 Form 1 sectors (never
 *   forging Sony copyright/license data).
 */
object PimpDiscAuthor {

    private val SYNC_PATTERN = byteArrayOf(
        0x00, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0x00
    )

    private val EDC_LUT = IntArray(256) { i ->
        var c = i
        repeat(8) {
            c = if ((c and 1) != 0) (c ushr 1) xor 0xD8018001.toInt() else c ushr 1
        }
        c
    }

    private val GF_LOG = IntArray(256)
    private val GF_EXP = IntArray(512)
    private val GF_INV3: Int

    init {
        var x = 1
        for (i in 0 until 255) {
            GF_EXP[i] = x
            GF_LOG[x] = i
            x = x shl 1
            if ((x and 0x100) != 0) x = x xor 0x11D
        }
        for (i in 255 until 512) {
            GF_EXP[i] = GF_EXP[i - 255]
        }
        GF_INV3 = GF_EXP[255 - GF_LOG[3]]
    }

    private data class DiscEntrySpec(
        val isoName: String,
        val file: File?,
        val inMemoryBytes: ByteArray?,
        val isRaw2352: Boolean,
        val isStr2336: Boolean = false,
        val forceForm1ForSlot9: Boolean = false
    )

    private data class LaidOutEntry(
        val spec: DiscEntrySpec,
        val startLba: Int,
        val sectorCount: Int,
        val isoSizeBytes: Int,
        val isXaStream: Boolean
    )

    fun calcEdc(data: ByteArray, offset: Int, length: Int): Int {
        var crc = 0
        for (i in offset until offset + length) {
            crc = (crc ushr 8) xor EDC_LUT[(crc xor (data[i].toInt() and 0xFF)) and 0xFF]
        }
        return crc
    }

    private fun gfMul(a: Int, b: Int): Int {
        if (a == 0 || b == 0) return 0
        return GF_EXP[(GF_LOG[a] + GF_LOG[b]) % 255]
    }

    private fun computePqEcc(sector: ByteArray) {
        val buf = sector.copyOf()
        // Zero MSF header + mode during P/Q calculation
        for (i in 12 until 16) buf[i] = 0
        for (i in 2076 until 2352) buf[i] = 0

        // P parity (86 columns x 24 bytes)
        for (j in 0 until 86) {
            var s0 = 0
            var s1 = 0
            for (i in 0 until 24) {
                val b = buf[12 + i * 86 + j].toInt() and 0xFF
                s0 = s0 xor b
                s1 = gfMul(s1 xor b, 2)
            }
            s1 = gfMul(s1, 2)
            val p0 = gfMul(s1 xor s0, GF_INV3)
            val p1 = s0 xor p0
            buf[2076 + j] = p0.toByte()
            buf[2076 + 86 + j] = p1.toByte()
        }

        // Q parity (26 diagonals x 2 planes x 43 bytes)
        for (j in 0 until 26) {
            for (plane in 0 until 2) {
                var s0 = 0
                var s1 = 0
                for (i in 0 until 43) {
                    val idx = ((i * 44 + j * 43) % (26 * 43)) * 2 + plane
                    val b = buf[12 + idx].toInt() and 0xFF
                    s0 = s0 xor b
                    s1 = gfMul(s1 xor b, 2)
                }
                s1 = gfMul(s1, 2)
                val q0 = gfMul(s1 xor s0, GF_INV3)
                val q1 = s0 xor q0
                buf[2248 + j * 2 + plane] = q0.toByte()
                buf[2248 + 52 + j * 2 + plane] = q1.toByte()
            }
        }

        System.arraycopy(buf, 2076, sector, 2076, 276)
    }

    private fun toBcd(v: Int): Byte = (((v / 10) shl 4) or (v % 10)).toByte()

    private fun writeMsf(sector: ByteArray, lba: Int) {
        val absFrame = lba + 150
        val m = absFrame / 4500
        val rem = absFrame % 4500
        val s = rem / 75
        val f = rem % 75
        sector[12] = toBcd(m)
        sector[13] = toBcd(s)
        sector[14] = toBcd(f)
        sector[15] = 0x02 // Mode 2
    }

    private fun writeU32Le(buf: ByteArray, off: Int, value: Int) {
        buf[off] = (value and 0xFF).toByte()
        buf[off + 1] = ((value ushr 8) and 0xFF).toByte()
        buf[off + 2] = ((value ushr 16) and 0xFF).toByte()
        buf[off + 3] = ((value ushr 24) and 0xFF).toByte()
    }

    private fun writeU32Be(buf: ByteArray, off: Int, value: Int) {
        buf[off] = ((value ushr 24) and 0xFF).toByte()
        buf[off + 1] = ((value ushr 16) and 0xFF).toByte()
        buf[off + 2] = ((value ushr 8) and 0xFF).toByte()
        buf[off + 3] = (value and 0xFF).toByte()
    }

    private fun writeBothU32(buf: ByteArray, off: Int, value: Int) {
        writeU32Le(buf, off, value)
        writeU32Be(buf, off + 4, value)
    }

    private fun writeBothU16(buf: ByteArray, off: Int, value: Int) {
        buf[off] = (value and 0xFF).toByte()
        buf[off + 1] = ((value ushr 8) and 0xFF).toByte()
        buf[off + 2] = ((value ushr 8) and 0xFF).toByte()
        buf[off + 3] = (value and 0xFF).toByte()
    }

    private fun makeForm1Sector(lba: Int, user2048: ByteArray, submode: Int = 0x08): ByteArray {
        val sec = ByteArray(PimpConstants.SECTOR_SIZE_RAW)
        System.arraycopy(SYNC_PATTERN, 0, sec, 0, 12)
        writeMsf(sec, lba)
        sec[16] = 0x00; sec[17] = 0x00; sec[18] = submode.toByte(); sec[19] = 0x00
        sec[20] = 0x00; sec[21] = 0x00; sec[22] = submode.toByte(); sec[23] = 0x00
        System.arraycopy(user2048, 0, sec, 24, PimpConstants.SECTOR_SIZE_USER)
        val edc = calcEdc(sec, 16, 2056)
        writeU32Le(sec, 2072, edc)
        computePqEcc(sec)
        return sec
    }

    private fun patchRawXaSector(lba: Int, raw2352: ByteArray): ByteArray {
        val sec = raw2352.copyOf()
        System.arraycopy(SYNC_PATTERN, 0, sec, 0, 12)
        writeMsf(sec, lba)
        val submode = sec[18].toInt() and 0xFF
        if ((submode and 0x20) != 0) {
            // Mode 2 Form 2: 2324B user data + 4B EDC (no ECC)
            val edc = calcEdc(sec, 16, 2332)
            writeU32Le(sec, 2348, edc)
        } else {
            // Mode 2 Form 1: 2048B user data + 4B EDC + 276B P/Q ECC
            val edc = calcEdc(sec, 16, 2056)
            writeU32Le(sec, 2072, edc)
            computePqEcc(sec)
        }
        return sec
    }

    private fun wrapStr2336Sector(lba: Int, sector2336: ByteArray): ByteArray {
        val sec = ByteArray(PimpConstants.SECTOR_SIZE_RAW)
        System.arraycopy(sector2336, 0, sec, 16, PimpConstants.SECTOR_SIZE_STR_2336)
        return patchRawXaSector(lba, sec)
    }

    private fun formatIsoTimestamp(cal: Calendar): ByteArray {
        val str = "%04d%02d%02d%02d%02d%02d00".format(
            cal.get(Calendar.YEAR),
            cal.get(Calendar.MONTH) + 1,
            cal.get(Calendar.DAY_OF_MONTH),
            cal.get(Calendar.HOUR_OF_DAY),
            cal.get(Calendar.MINUTE),
            cal.get(Calendar.SECOND)
        )
        return str.toByteArray(Charsets.US_ASCII) + byteArrayOf(0)
    }

    private fun zeroIsoTimestamp(): ByteArray =
        "0000000000000000".toByteArray(Charsets.US_ASCII) + byteArrayOf(0)

    private fun buildDirRecord(
        nameBytes: ByteArray,
        lba: Int,
        size: Int,
        isDir: Boolean,
        isXaRecord: Boolean,
        isForm2OrMixed: Boolean
    ): ByteArray {
        val baseLen = 33 + nameBytes.size
        val pad = if (baseLen % 2 != 0) 1 else 0
        val suLen = if (isXaRecord) 14 else 0
        val total = baseLen + pad + suLen
        val rec = ByteArray(total)
        rec[0] = total.toByte()
        writeBothU32(rec, 2, lba)
        writeBothU32(rec, 10, size)
        val cal = Calendar.getInstance(TimeZone.getTimeZone("UTC"))
        rec[18] = (cal.get(Calendar.YEAR) - 1900).toByte()
        rec[19] = (cal.get(Calendar.MONTH) + 1).toByte()
        rec[20] = cal.get(Calendar.DAY_OF_MONTH).toByte()
        rec[21] = cal.get(Calendar.HOUR_OF_DAY).toByte()
        rec[22] = cal.get(Calendar.MINUTE).toByte()
        rec[23] = cal.get(Calendar.SECOND).toByte()
        rec[24] = 0
        rec[25] = if (isDir) 0x02 else 0x00
        writeBothU16(rec, 28, 1)
        rec[32] = nameBytes.size.toByte()
        System.arraycopy(nameBytes, 0, rec, 33, nameBytes.size)
        if (isXaRecord) {
            val su = baseLen + pad
            // CD-ROM XA System Use Extension (14 bytes).
            // Never set bit 14 (0x4000 = CD-DA audio) on data or STR video/XA files.
            val attrs = when {
                isDir -> 0x8D55          // Directory | Form 1 | r-x
                isForm2OrMixed -> 0x3D55 // Interleaved | Form 2 | Form 1 | r-x
                else -> 0x0D55           // Form 1 data | r-x
            }
            rec[su + 4] = ((attrs ushr 8) and 0xFF).toByte()
            rec[su + 5] = (attrs and 0xFF).toByte()
            rec[su + 6] = 'X'.code.toByte()
            rec[su + 7] = 'A'.code.toByte()
            rec[su + 8] = if (isForm2OrMixed) 0x01 else 0x00 // XA file number
        }
        return rec
    }

    private fun padAscii(text: String, length: Int): ByteArray {
        val out = ByteArray(length) { 0x20 }
        val raw = text.uppercase().toByteArray(Charsets.US_ASCII)
        System.arraycopy(raw, 0, out, 0, minOf(raw.size, length))
        return out
    }

    fun buildDisc(
        outputDir: File,
        options: PimpDiscBuildOptions,
        namesDoc: PimpNamesDocument,
        systemCnfText: String,
        exeInfo: PimpExeInfo?,
        infoData: PimpInfoDataState?,
        slots: List<PimpMovieSlot>,
        onProgress: (stage: String, percent: Int) -> Unit = { _, _ -> }
    ): PimpDiscBuildResult {
        val issues = mutableListOf<PimpValidationIssue>()
        outputDir.mkdirs()

        // Validate names.txt and system.cnf
        issues += namesDoc.validate()
        val cnfIssues = PimpValidator.validateSystemCnf(systemCnfText)
        issues += cnfIssues
        if (cnfIssues.any { it.severity == PimpValidationSeverity.ERROR }) {
            return PimpDiscBuildResult(
                false, outputDir.absolutePath, null, null, null, null, null, false,
                options.imageFormat, 0, 0L, null, "system.cnf validation failed.", issues
            )
        }

        val exeFile = exeInfo?.takeIf { it.isValidPsxExe }?.let { File(it.localCachePath) }?.takeIf { it.exists() }
        if (exeFile == null) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.WARNING,
                "NO_PLAYER_EXE",
                "No valid user-supplied PS-X EXE provided. Disc image will omit PSX.EXE and will NOT boot on hardware or emulators."
            )
        }

        val infoDataFile = infoData?.takeIf { it.isValid }?.let { File(it.localCachePath) }?.takeIf { it.exists() }
        if (infoDataFile == null) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.INFO,
                "NO_INFO_DATA",
                "No ${options.region.infoDataFileName} supplied. LBA 0..15 will be zeroed (no Sony license bytes fabricated)."
            )
        }

        val isRawMode2 = options.imageFormat == PimpImageFormat.BIN_CUE_MODE2_2352
        val namesBytes = namesDoc.toBytes()
        val cnfBytes = systemCnfText.toByteArray(Charsets.US_ASCII)

        // Write companion files into PiMP_Movie_Disc/
        val namesOutFile = File(outputDir, PimpConstants.DEFAULT_NAMES_TXT_NAME).apply { writeBytes(namesBytes) }
        val cnfOutFile = File(outputDir, PimpConstants.DEFAULT_SYSTEM_CNF_NAME).apply { writeBytes(cnfBytes) }

        val entries = mutableListOf<DiscEntrySpec>()
        entries += DiscEntrySpec("SYSTEM.CNF;1", cnfOutFile, cnfBytes, false)
        if (exeFile != null) {
            entries += DiscEntrySpec("PSX.EXE;1", exeFile, null, false)
        }
        entries += DiscEntrySpec("NAMES.TXT;1", namesOutFile, namesBytes, false)

        for (slot in slots.sortedBy { it.slotIndex }) {
            val f = slot.localCachePath?.let { File(it) }?.takeIf { it.exists() }
            if (f != null && f.length() > 0L) {
                val probe = slot.probe ?: PimpValidator.probeStrFile(f, computeHash = false)
                val raw2352 = probe.kind == PimpStrFormatKind.STR_CD_2352
                val str2336 = probe.kind == PimpStrFormatKind.STR_2336
                if (!isRawMode2 && (raw2352 || str2336)) {
                    issues += PimpValidationIssue(
                        PimpValidationSeverity.ERROR,
                        "ISO_REJECTS_RAW_XA",
                        "Slot ${slot.slotIndex} (${slot.sourceFileName}) is a Mode 2 XA STR stream. " +
                            "Use BIN/CUE (MODE2/2352) to preserve XA audio/subheaders — never rename BIN to ISO."
                    )
                    return PimpDiscBuildResult(
                        false, outputDir.absolutePath, null, null, null,
                        namesOutFile.absolutePath, cnfOutFile.absolutePath, false,
                        options.imageFormat, 0, 0L, null,
                        "Cannot write Mode 2 XA STR into a 2048-byte ISO 9660 image.", issues
                    )
                }
                entries += DiscEntrySpec(
                    isoName = "${slot.slotIndex}.STR;1",
                    file = f,
                    inMemoryBytes = null,
                    isRaw2352 = raw2352,
                    isStr2336 = str2336,
                    forceForm1ForSlot9 = (slot.slotIndex == 9)
                )
            } else if (options.includeEmptyPlaceholderSlots) {
                entries += DiscEntrySpec(
                    isoName = "${slot.slotIndex}.STR;1",
                    file = null,
                    inMemoryBytes = ByteArray(0),
                    isRaw2352 = false,
                    forceForm1ForSlot9 = (slot.slotIndex == 9)
                )
            }
        }

        // ISO 9660 requires directory entries sorted lexicographically by identifier
        entries.sortBy { it.isoName }

        // Reserve LBA 0..23: 0..15 system area, 16 PVD, 17 VDT, 19 L-path, 21 M-path, 23 root dir
        var curLba = 24
        val laidOut = mutableListOf<LaidOutEntry>()
        for (spec in entries) {
            val fileLen = spec.inMemoryBytes?.size?.toLong() ?: spec.file?.length() ?: 0L
            val nsec: Int
            val isoSize: Int
            when {
                spec.isRaw2352 -> {
                    if (fileLen % PimpConstants.SECTOR_SIZE_RAW != 0L) {
                        issues += PimpValidationIssue(
                            PimpValidationSeverity.ERROR,
                            "STR_BAD_SECTOR_SIZE",
                            "${spec.isoName} size ($fileLen B) is not a multiple of 2,352 bytes."
                        )
                        return PimpDiscBuildResult(
                            false, outputDir.absolutePath, null, null, null,
                            namesOutFile.absolutePath, cnfOutFile.absolutePath, false,
                            options.imageFormat, 0, 0L, null,
                            "Invalid raw sector size in ${spec.isoName}.", issues
                        )
                    }
                    nsec = (fileLen / PimpConstants.SECTOR_SIZE_RAW).toInt()
                    isoSize = nsec * PimpConstants.SECTOR_SIZE_USER
                }
                spec.isStr2336 -> {
                    if (fileLen % PimpConstants.SECTOR_SIZE_STR_2336 != 0L) {
                        issues += PimpValidationIssue(
                            PimpValidationSeverity.ERROR,
                            "STR_BAD_SECTOR_SIZE",
                            "${spec.isoName} size ($fileLen B) is not a multiple of 2,336 bytes."
                        )
                        return PimpDiscBuildResult(
                            false, outputDir.absolutePath, null, null, null,
                            namesOutFile.absolutePath, cnfOutFile.absolutePath, false,
                            options.imageFormat, 0, 0L, null,
                            "Invalid 2336-byte STR sector size in ${spec.isoName}.", issues
                        )
                    }
                    nsec = (fileLen / PimpConstants.SECTOR_SIZE_STR_2336).toInt()
                    isoSize = nsec * PimpConstants.SECTOR_SIZE_USER
                }
                else -> {
                    nsec = maxOf(1, ((fileLen + PimpConstants.SECTOR_SIZE_USER - 1) / PimpConstants.SECTOR_SIZE_USER).toInt())
                    isoSize = fileLen.toInt()
                }
            }
            laidOut += LaidOutEntry(
                spec = spec,
                startLba = curLba,
                sectorCount = nsec,
                isoSizeBytes = isoSize,
                isXaStream = (spec.isRaw2352 || spec.isStr2336) && !spec.forceForm1ForSlot9
            )
            curLba += nsec
        }

        val postGapSectors = if (isRawMode2) 150 else 0
        val totalSectors = curLba + postGapSectors

        // Build Root Directory (LBA 23)
        val rootDirBuf = ByteArray(PimpConstants.SECTOR_SIZE_USER)
        var rPos = 0
        val selfRec = buildDirRecord(byteArrayOf(0x00), 23, PimpConstants.SECTOR_SIZE_USER, true, isRawMode2, false)
        val parentRec = buildDirRecord(byteArrayOf(0x01), 23, PimpConstants.SECTOR_SIZE_USER, true, isRawMode2, false)
        System.arraycopy(selfRec, 0, rootDirBuf, rPos, selfRec.size); rPos += selfRec.size
        System.arraycopy(parentRec, 0, rootDirBuf, rPos, parentRec.size); rPos += parentRec.size
        for (item in laidOut) {
            val rec = buildDirRecord(
                nameBytes = item.spec.isoName.toByteArray(Charsets.US_ASCII),
                lba = item.startLba,
                size = item.isoSizeBytes,
                isDir = false,
                isXaRecord = isRawMode2,
                isForm2OrMixed = item.isXaStream
            )
            if (rPos + rec.size > PimpConstants.SECTOR_SIZE_USER) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.ERROR,
                    "ROOT_DIR_OVERFLOW",
                    "Root directory exceeded single 2,048-byte sector."
                )
                return PimpDiscBuildResult(
                    false, outputDir.absolutePath, null, null, null,
                    namesOutFile.absolutePath, cnfOutFile.absolutePath, false,
                    options.imageFormat, 0, 0L, null, "Root directory overflow.", issues
                )
            }
            System.arraycopy(rec, 0, rootDirBuf, rPos, rec.size)
            rPos += rec.size
        }

        // Build L-Path (LBA 19) & M-Path (LBA 21)
        val lPath = ByteArray(PimpConstants.SECTOR_SIZE_USER).apply {
            this[0] = 1; this[1] = 0
            writeU32Le(this, 2, 23)
            this[6] = 1; this[7] = 0
        }
        val mPath = ByteArray(PimpConstants.SECTOR_SIZE_USER).apply {
            this[0] = 1; this[1] = 0
            writeU32Be(this, 2, 23)
            this[6] = 0; this[7] = 1
        }

        // Build PVD (LBA 16)
        val pvd = ByteArray(PimpConstants.SECTOR_SIZE_USER)
        pvd[0] = 1
        "CD001".toByteArray(Charsets.US_ASCII).copyInto(pvd, 1)
        pvd[6] = 1
        padAscii(PimpConstants.DEFAULT_SYSTEM_ID, 32).copyInto(pvd, 8)
        padAscii(options.volumeIdentifier.ifBlank { PimpConstants.DEFAULT_VOLUME_ID }, 32).copyInto(pvd, 40)
        writeBothU32(pvd, 80, totalSectors)
        writeBothU16(pvd, 120, 1) // volume set size
        writeBothU16(pvd, 124, 1) // volume sequence number
        writeBothU16(pvd, 128, PimpConstants.SECTOR_SIZE_USER)
        writeBothU32(pvd, 132, 10) // path table size
        writeU32Le(pvd, 140, 19)
        writeU32Be(pvd, 148, 21)
        val pvdRoot = buildDirRecord(byteArrayOf(0x00), 23, PimpConstants.SECTOR_SIZE_USER, true, false, false)
        System.arraycopy(pvdRoot, 0, pvd, 156, pvdRoot.size)
        padAscii(options.volumeIdentifier.ifBlank { PimpConstants.DEFAULT_VOLUME_ID }, 128).copyInto(pvd, 190)
        padAscii("NONE", 128).copyInto(pvd, 318)
        padAscii(options.dataPreparer.ifBlank { PimpConstants.DEFAULT_DATA_PREPARER }, 128).copyInto(pvd, 446)
        padAscii(PimpConstants.DEFAULT_APPLICATION_ID, 128).copyInto(pvd, 574)
        val nowUtc = Calendar.getInstance(TimeZone.getTimeZone("UTC"))
        val pvdTs = formatIsoTimestamp(nowUtc)
        val zeroTs = zeroIsoTimestamp()
        pvdTs.copyInto(pvd, 813)
        pvdTs.copyInto(pvd, 830)
        zeroTs.copyInto(pvd, 847)
        zeroTs.copyInto(pvd, 864)
        pvd[881] = 1
        if (isRawMode2) {
            "CD-XA001".toByteArray(Charsets.US_ASCII).copyInto(pvd, 1024)
        }

        val vdt = ByteArray(PimpConstants.SECTOR_SIZE_USER).apply {
            this[0] = 0xFF.toByte()
            "CD001".toByteArray(Charsets.US_ASCII).copyInto(this, 1)
            this[6] = 1
        }
        val zero2048 = ByteArray(PimpConstants.SECTOR_SIZE_USER)

        val imageFileName = if (isRawMode2) PimpConstants.DEFAULT_BIN_NAME else PimpConstants.DEFAULT_ISO_NAME
        val imageFile = File(outputDir, imageFileName)
        val cueFile = if (isRawMode2) File(outputDir, PimpConstants.DEFAULT_CUE_NAME) else null

        onProgress("Writing ${options.imageFormat.displayName}…", 5)

        val infoBytes = if (isRawMode2 && infoDataFile != null && infoDataFile.length() == PimpConstants.INFO_DATA_SIZE_BYTES.toLong()) {
            infoDataFile.readBytes()
        } else {
            null
        }

        BufferedOutputStream(FileOutputStream(imageFile), 128 * 1024).use { out ->
            // LBA 0..23
            for (lba in 0 until 24) {
                if (isRawMode2) {
                    val sector = when {
                        lba < 16 && infoBytes != null -> {
                            infoBytes.copyOfRange(lba * PimpConstants.SECTOR_SIZE_RAW, (lba + 1) * PimpConstants.SECTOR_SIZE_RAW)
                        }
                        lba == 16 -> makeForm1Sector(lba, pvd, submode = 0x09)
                        lba == 17 -> makeForm1Sector(lba, vdt, submode = 0x89)
                        lba == 19 -> makeForm1Sector(lba, lPath, submode = 0x89)
                        lba == 21 -> makeForm1Sector(lba, mPath, submode = 0x89)
                        lba == 23 -> makeForm1Sector(lba, rootDirBuf, submode = 0x89)
                        else -> makeForm1Sector(lba, zero2048, submode = 0x08)
                    }
                    out.write(sector)
                } else {
                    val sector = when (lba) {
                        16 -> pvd
                        17 -> vdt
                        19 -> lPath
                        21 -> mPath
                        23 -> rootDirBuf
                        else -> zero2048
                    }
                    out.write(sector)
                }
            }

            // File extents
            var writtenSectors = 24
            val rawBuf = ByteArray(PimpConstants.SECTOR_SIZE_RAW)
            val str2336Buf = ByteArray(PimpConstants.SECTOR_SIZE_STR_2336)
            val userBuf = ByteArray(PimpConstants.SECTOR_SIZE_USER)

            for (item in laidOut) {
                val spec = item.spec
                if (spec.inMemoryBytes != null) {
                    val data = spec.inMemoryBytes
                    for (i in 0 until item.sectorCount) {
                        userBuf.fill(0)
                        val srcOff = i * PimpConstants.SECTOR_SIZE_USER
                        if (srcOff < data.size) {
                            val copyLen = minOf(PimpConstants.SECTOR_SIZE_USER, data.size - srcOff)
                            System.arraycopy(data, srcOff, userBuf, 0, copyLen)
                        }
                        if (isRawMode2) {
                            val sub = if (i == item.sectorCount - 1) 0x89 else 0x08
                            out.write(makeForm1Sector(item.startLba + i, userBuf, submode = sub))
                        } else {
                            out.write(userBuf)
                        }
                    }
                } else if (spec.file != null) {
                    FileInputStream(spec.file).use { input ->
                        for (i in 0 until item.sectorCount) {
                            val lba = item.startLba + i
                            when {
                                spec.isRaw2352 -> {
                                    readFully(input, rawBuf)
                                    out.write(patchRawXaSector(lba, rawBuf))
                                }
                                spec.isStr2336 -> {
                                    readFully(input, str2336Buf)
                                    out.write(wrapStr2336Sector(lba, str2336Buf))
                                }
                                else -> {
                                    userBuf.fill(0)
                                    val r = readUpTo(input, userBuf)
                                    if (r < 0 && i > 0) {
                                        // padded trailing sector
                                    }
                                    if (isRawMode2) {
                                        val sub = if (i == item.sectorCount - 1) 0x89 else 0x08
                                        out.write(makeForm1Sector(lba, userBuf, submode = sub))
                                    } else {
                                        out.write(userBuf)
                                    }
                                }
                            }
                        }
                    }
                }
                writtenSectors += item.sectorCount
                val pct = ((writtenSectors.toLong() * 85L) / maxOf(1, totalSectors)).toInt().coerceIn(5, 85)
                onProgress("Wrote ${spec.isoName} ($writtenSectors/$totalSectors sectors)", pct)
            }

            // Post-gap 150 sectors for MODE2/2352
            if (isRawMode2) {
                for (i in 0 until postGapSectors) {
                    val sub = if (i == postGapSectors - 1) 0x89 else 0x08
                    out.write(makeForm1Sector(curLba + i, zero2048, submode = sub))
                }
            }
            out.flush()
        }

        // Write CUE sheet for BIN/CUE mode
        var cueSha: String? = null
        if (cueFile != null) {
            val cueText = "FILE \"${imageFile.name}\" BINARY\r\n" +
                "  TRACK 01 MODE2/2352\r\n" +
                "    INDEX 01 00:00:00\r\n"
            cueFile.writeText(cueText, Charsets.US_ASCII)
            cueSha = PimpValidator.sha256Hex(cueFile)
        }

        onProgress("Reopening and validating disc image…", 90)
        val validation = validateDiscImage(
            imageFile = imageFile,
            cueFile = cueFile,
            expectedFormat = options.imageFormat
        )
        issues += validation.issues

        var manifestFile: File? = null
        if (options.includeManifest) {
            val manifestText = PimpValidator.buildDiscManifest(
                options = options,
                exeInfo = exeInfo?.takeIf { it.isValidPsxExe },
                infoData = infoData?.takeIf { it.isValid },
                namesSha256 = PimpValidator.sha256Hex(namesBytes),
                systemCnfSha256 = PimpValidator.sha256Hex(cnfBytes),
                slots = slots,
                imageFileName = imageFile.name,
                imageSha256 = validation.sha256,
                imageBytes = imageFile.length(),
                cueFileName = cueFile?.name,
                cueSha256 = cueSha
            )
            manifestFile = File(outputDir, PimpConstants.DEFAULT_MANIFEST_NAME).apply {
                writeText(manifestText, Charsets.UTF_8)
            }
        }

        onProgress("Done", 100)
        val hasExeInImage = validation.filesFound.any { it.equals("PSX.EXE;1", ignoreCase = true) }
        val ok = validation.passed && issues.none { it.severity == PimpValidationSeverity.ERROR }
        val summary = when {
            !ok -> "Build completed with validation errors (${issues.count { it.severity == PimpValidationSeverity.ERROR }} error(s))."
            !hasExeInImage -> "Built ${imageFile.name} (${validation.totalSectors} sectors) — NOT BOOTABLE: PSX.EXE is missing (emulator will stop at the PS1 logo)."
            else -> "Built and validated ${imageFile.name} (${validation.totalSectors} sectors, ${imageFile.length()} B, ${options.imageFormat.displayName})."
        }

        return PimpDiscBuildResult(
            success = ok,
            outputDirPath = outputDir.absolutePath,
            imageFilePath = imageFile.absolutePath,
            cueFilePath = cueFile?.absolutePath,
            manifestFilePath = manifestFile?.absolutePath,
            namesFilePath = namesOutFile.absolutePath,
            systemCnfFilePath = cnfOutFile.absolutePath,
            exportedToSafTree = false,
            imageFormat = options.imageFormat,
            totalSectors = validation.totalSectors,
            totalBytes = imageFile.length(),
            validation = validation,
            summary = summary,
            issues = issues
        )
    }

    /**
     * Reopens a generated or imported BIN/CUE or ISO 9660 image and validates its structure,
     * PVD (`CD001` / `PLAYSTATION`), root directory extents, core files, Mode 2 sync/EDC, and CUE pairing.
     */
    fun validateDiscImage(
        imageFile: File,
        cueFile: File? = null,
        expectedFormat: PimpImageFormat? = null
    ): PimpDiscValidationReport {
        val issues = mutableListOf<PimpValidationIssue>()
        if (!imageFile.exists() || !imageFile.isFile) {
            return PimpDiscValidationReport(
                imageFile.name, expectedFormat ?: PimpImageFormat.BIN_CUE_MODE2_2352, 0L, 0,
                "", "", false, 0, 0, emptyList(), "",
                listOf(PimpValidationIssue(PimpValidationSeverity.ERROR, "IMG_MISSING", "Image file missing: ${imageFile.name}"))
            )
        }

        val size = imageFile.length()
        val format = expectedFormat ?: when {
            imageFile.name.endsWith(".iso", ignoreCase = true) && size % PimpConstants.SECTOR_SIZE_USER == 0L && size % PimpConstants.SECTOR_SIZE_RAW != 0L ->
                PimpImageFormat.ISO_2048
            size % PimpConstants.SECTOR_SIZE_RAW == 0L -> PimpImageFormat.BIN_CUE_MODE2_2352
            else -> PimpImageFormat.ISO_2048
        }
        val sectorSize = format.sectorSize
        if (size == 0L || size % sectorSize != 0L) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "IMG_ALIGNMENT",
                "Image size ($size B) is not a valid non-zero multiple of $sectorSize bytes."
            )
        }
        val totalSectors = (size / sectorSize).toInt()
        if (totalSectors < 24) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "IMG_TOO_SHORT",
                "Image contains only $totalSectors sectors (minimum 24 required for ISO 9660 volume descriptors + root directory)."
            )
            return PimpDiscValidationReport(
                imageFile.name, format, size, totalSectors, "", "", false, 0, 0, emptyList(),
                PimpValidator.sha256Hex(imageFile), issues
            )
        }

        var syncErrors = 0
        var edcErrors = 0
        var pvdSystemId = ""
        var pvdVolumeId = ""
        val filesFound = mutableListOf<String>()

        RandomAccessFile(imageFile, "r").use { raf ->
            fun readUserSector(lba: Int): ByteArray {
                raf.seek(lba.toLong() * sectorSize)
                if (format == PimpImageFormat.BIN_CUE_MODE2_2352) {
                    val raw = ByteArray(PimpConstants.SECTOR_SIZE_RAW)
                    raf.readFully(raw)
                    if (!PimpValidator.hasCdSync(raw, 0) || (raw[15].toInt() and 0xFF) != 0x02) {
                        syncErrors++
                    } else {
                        val submode = raw[18].toInt() and 0xFF
                        if ((submode and 0x20) != 0) {
                            val expectedEdc = calcEdc(raw, 16, 2332)
                            val actualEdc = ByteBuffer.wrap(raw, 2348, 4).order(ByteOrder.LITTLE_ENDIAN).int
                            if (expectedEdc != actualEdc) edcErrors++
                        } else {
                            val expectedEdc = calcEdc(raw, 16, 2056)
                            val actualEdc = ByteBuffer.wrap(raw, 2072, 4).order(ByteOrder.LITTLE_ENDIAN).int
                            if (expectedEdc != actualEdc) edcErrors++
                        }
                    }
                    return raw.copyOfRange(24, 24 + PimpConstants.SECTOR_SIZE_USER)
                } else {
                    val user = ByteArray(PimpConstants.SECTOR_SIZE_USER)
                    raf.readFully(user)
                    return user
                }
            }

            // Detect renamed 2352-byte BIN disguised as .iso
            if (format == PimpImageFormat.ISO_2048) {
                val head = ByteArray(16)
                raf.seek(0)
                raf.readFully(head)
                if (PimpValidator.hasCdSync(head, 0)) {
                    issues += PimpValidationIssue(
                        PimpValidationSeverity.ERROR,
                        "ISO_IS_RAW_2352",
                        "File starts with a raw CD sync pattern (MODE2/2352) and must not be treated as a 2048-byte ISO."
                    )
                }
            }

            val pvd = readUserSector(16)
            val pvdId = String(pvd, 1, 5, Charsets.US_ASCII)
            if (pvd[0].toInt() != 1 || pvdId != "CD001") {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.ERROR,
                    "PVD_INVALID",
                    "Primary Volume Descriptor at LBA 16 missing 'CD001' signature."
                )
            } else {
                pvdSystemId = String(pvd, 8, 32, Charsets.US_ASCII).trim()
                pvdVolumeId = String(pvd, 40, 32, Charsets.US_ASCII).trim()
                if (pvdSystemId != PimpConstants.DEFAULT_SYSTEM_ID) {
                    issues += PimpValidationIssue(
                        PimpValidationSeverity.WARNING,
                        "PVD_SYSTEM_ID",
                        "System identifier is '$pvdSystemId' (PlayStation discs expect 'PLAYSTATION')."
                    )
                }
            }

            val rootLba = ByteBuffer.wrap(pvd, 156 + 2, 4).order(ByteOrder.LITTLE_ENDIAN).int
            if (rootLba !in 18 until totalSectors) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.ERROR,
                    "ROOT_LBA_OOB",
                    "Root directory LBA ($rootLba) is out of bounds ($totalSectors sectors)."
                )
            } else {
                val rootSec = readUserSector(rootLba)
                var pos = 0
                while (pos < rootSec.size) {
                    val recLen = rootSec[pos].toInt() and 0xFF
                    if (recLen == 0) break
                    if (pos + recLen > rootSec.size) {
                        issues += PimpValidationIssue(
                            PimpValidationSeverity.ERROR,
                            "DIR_REC_TRUNCATED",
                            "Truncated directory record at offset $pos."
                        )
                        break
                    }
                    val nameLen = rootSec[pos + 32].toInt() and 0xFF
                    val name = if (nameLen == 1 && rootSec[pos + 33].toInt() == 0) {
                        "."
                    } else if (nameLen == 1 && rootSec[pos + 33].toInt() == 1) {
                        ".."
                    } else {
                        String(rootSec, pos + 33, nameLen, Charsets.US_ASCII)
                    }
                    val fileLba = ByteBuffer.wrap(rootSec, pos + 2, 4).order(ByteOrder.LITTLE_ENDIAN).int
                    val fileSize = ByteBuffer.wrap(rootSec, pos + 10, 4).order(ByteOrder.LITTLE_ENDIAN).int
                    val fileSectors = (fileSize + PimpConstants.SECTOR_SIZE_USER - 1) / PimpConstants.SECTOR_SIZE_USER
                    if (fileLba < 0 || fileLba + fileSectors > totalSectors) {
                        issues += PimpValidationIssue(
                            PimpValidationSeverity.ERROR,
                            "EXTENT_OOB",
                            "File '$name' extent (LBA $fileLba, $fileSectors sectors) exceeds image bounds ($totalSectors)."
                        )
                    }
                    if (name != "." && name != "..") {
                        filesFound += name
                        // Check CD-XA system use record doesn't illegally mark data/STR files as CD-DA (0x4000)
                        if (format == PimpImageFormat.BIN_CUE_MODE2_2352) {
                            val baseLen = 33 + nameLen
                            val pad = if (baseLen % 2 != 0) 1 else 0
                            val su = pos + baseLen + pad
                            if (su + 14 <= pos + recLen &&
                                rootSec[su + 6] == 'X'.code.toByte() &&
                                rootSec[su + 7] == 'A'.code.toByte()
                            ) {
                                val attrs = ((rootSec[su + 4].toInt() and 0xFF) shl 8) or (rootSec[su + 5].toInt() and 0xFF)
                                if ((attrs and 0x4000) != 0) {
                                    issues += PimpValidationIssue(
                                        PimpValidationSeverity.ERROR,
                                        "XA_INVALID_CDDA_ATTR",
                                        "Directory entry '$name' has CD-DA attribute bit (0x4000) set (attrs=0x${attrs.toString(16)})."
                                    )
                                }
                            }
                        }
                        if (name.equals("NAMES.TXT;1", ignoreCase = true) && fileSize != PimpConstants.NAMES_FILE_SIZE_BYTES) {
                            issues += PimpValidationIssue(
                                PimpValidationSeverity.ERROR,
                                "NAMES_SIZE_IN_IMG",
                                "NAMES.TXT;1 size inside image is $fileSize B (expected ${PimpConstants.NAMES_FILE_SIZE_BYTES} B)."
                            )
                        }
                        if (name.equals("SYSTEM.CNF;1", ignoreCase = true) && fileLba in 24 until totalSectors) {
                            val cnfData = readUserSector(fileLba).copyOfRange(0, minOf(fileSize, PimpConstants.SECTOR_SIZE_USER))
                            issues += PimpValidator.validateSystemCnf(String(cnfData, Charsets.US_ASCII))
                        }
                        if (name.equals("PSX.EXE;1", ignoreCase = true) && fileLba in 24 until totalSectors) {
                            val exeHdr = readUserSector(fileLba)
                            val magic = String(exeHdr, 0, 8, Charsets.ISO_8859_1)
                            if (magic != "PS-X EXE") {
                                issues += PimpValidationIssue(
                                    PimpValidationSeverity.ERROR,
                                    "IMG_BAD_PSX_EXE",
                                    "PSX.EXE;1 inside image does not start with 'PS-X EXE' header."
                                )
                            } else {
                                val tSize = PimpValidator.readU32Le(exeHdr, 0x1C)
                                if (fileSize - 2048L < tSize) {
                                    issues += PimpValidationIssue(
                                        PimpValidationSeverity.ERROR,
                                        "IMG_TRUNCATED_PSX_EXE",
                                        "PSX.EXE;1 inside image is truncated (extent ${fileSize}B < header t_size ${tSize}B + 2048B)."
                                    )
                                }
                            }
                        }
                    }
                    pos += recLen
                }
                if (filesFound.none { it.equals("SYSTEM.CNF;1", ignoreCase = true) }) {
                    issues += PimpValidationIssue(
                        PimpValidationSeverity.ERROR,
                        "BOOT_MISSING_SYSTEM_CNF",
                        "SYSTEM.CNF;1 is missing from root directory."
                    )
                }
                if (filesFound.none { it.equals("PSX.EXE;1", ignoreCase = true) }) {
                    issues += PimpValidationIssue(
                        PimpValidationSeverity.WARNING,
                        "BOOT_MISSING_PSX_EXE",
                        "PSX.EXE;1 is missing from root directory — disc will stop at the PlayStation logo and cannot boot."
                    )
                }
            }

            // Sample first 16 system-area sectors and trailing sector in BIN/CUE mode
            if (format == PimpImageFormat.BIN_CUE_MODE2_2352) {
                for (lba in listOf(0, 4, 17, 19, 21, minOf(totalSectors - 1, 24), totalSectors - 1)) {
                    if (lba in 0 until totalSectors) {
                        readUserSector(lba)
                    }
                }
            }
        }

        if (syncErrors > 0) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "SYNC_ERRORS",
                "Detected $syncErrors sector(s) with invalid Mode 2 sync/header bytes."
            )
        }
        if (edcErrors > 0) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "EDC_ERRORS",
                "Detected $edcErrors sector(s) failing IEC-60908 Mode 2 EDC CRC-32 check."
            )
        }

        var cuePaired = false
        if (format == PimpImageFormat.BIN_CUE_MODE2_2352) {
            if (cueFile == null || !cueFile.exists()) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.WARNING,
                    "CUE_MISSING",
                    "No paired .cue sheet found alongside ${imageFile.name}."
                )
            } else {
                val cueText = cueFile.readText(Charsets.US_ASCII)
                val matchesFile = cueText.contains("FILE \"${imageFile.name}\" BINARY", ignoreCase = true)
                val hasMode2 = cueText.contains("MODE2/2352", ignoreCase = true)
                val hasIndex = cueText.contains("INDEX 01 00:00:00")
                cuePaired = matchesFile && hasMode2 && hasIndex
                if (!cuePaired) {
                    issues += PimpValidationIssue(
                        PimpValidationSeverity.ERROR,
                        "CUE_MISMATCH",
                        "CUE sheet '${cueFile.name}' does not properly reference '${imageFile.name}' with MODE2/2352 INDEX 01 00:00:00."
                    )
                }
            }
        }

        val sha = PimpValidator.sha256Hex(imageFile)
        return PimpDiscValidationReport(
            imageFileName = imageFile.name,
            imageFormat = format,
            fileSizeBytes = size,
            totalSectors = totalSectors,
            pvdSystemId = pvdSystemId,
            pvdVolumeId = pvdVolumeId,
            cuePaired = cuePaired,
            syncErrors = syncErrors,
            edcErrors = edcErrors,
            filesFound = filesFound,
            sha256 = sha,
            issues = issues
        )
    }

    private fun readFully(input: FileInputStream, dest: ByteArray) {
        var off = 0
        while (off < dest.size) {
            val r = input.read(dest, off, dest.size - off)
            if (r <= 0) {
                dest.fill(0, off, dest.size)
                return
            }
            off += r
        }
    }

    private fun readUpTo(input: FileInputStream, dest: ByteArray): Int {
        var off = 0
        while (off < dest.size) {
            val r = input.read(dest, off, dest.size - off)
            if (r <= 0) return if (off == 0) -1 else off
            off += r
        }
        return off
    }
}
