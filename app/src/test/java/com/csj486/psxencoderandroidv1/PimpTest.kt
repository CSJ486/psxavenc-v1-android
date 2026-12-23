package com.csj486.psxencoderandroidv1

import com.csj486.psxencoderandroidv1.pimp.PimpConstants
import com.csj486.psxencoderandroidv1.pimp.PimpDiscAuthor
import com.csj486.psxencoderandroidv1.pimp.PimpDiscBuildOptions
import com.csj486.psxencoderandroidv1.pimp.PimpImageFormat
import com.csj486.psxencoderandroidv1.pimp.PimpMovieSlot
import com.csj486.psxencoderandroidv1.pimp.PimpNamesDocument
import com.csj486.psxencoderandroidv1.pimp.PimpRegion
import com.csj486.psxencoderandroidv1.pimp.PimpStrFormatKind
import com.csj486.psxencoderandroidv1.pimp.PimpValidationSeverity
import com.csj486.psxencoderandroidv1.pimp.PimpValidator
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

class PimpTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun namesDocumentPreserves2048ByteLayoutAndReservedByte() {
        val doc = PimpNamesDocument.createDefault()
        val raw = doc.toBytes()
        assertEquals(2048, raw.size)
        assertTrue(doc.validate().none { it.severity == PimpValidationSeverity.ERROR })

        val edited = doc
            .withSlotName(0, "INTRO MOVIE")
            .withSlotName(9, "123456789012345")
        val editedBytes = edited.toBytes()
        assertEquals(2048, editedBytes.size)
        assertEquals("INTRO MOVIE", edited.getSlotName(0))
        assertEquals("123456789012345", edited.getSlotName(9))
        assertEquals(0x00.toByte(), edited.getReservedByte(0))
        assertEquals(0x00.toByte(), edited.getReservedByte(9))

        val reparsed = PimpNamesDocument.parse(editedBytes).getOrThrow()
        assertArrayEquals(editedBytes, reparsed.toBytes())
        assertEquals("INTRO MOVIE", reparsed.getSlotName(0))
        assertEquals("123456789012345", reparsed.getSlotName(9))
    }

    @Test
    fun namesDocumentDetectsNonZeroReservedByteAndNormalizes() {
        val raw = PimpNamesDocument.createDefault().toBytes()
        // Simulate original PiMP v0.1.9B slot 9 having 0x20 instead of 0x00 before ']'
        raw[PimpNamesDocument.slotOffset(9) + 17] = 0x20
        val parsed = PimpNamesDocument.parse(raw).getOrThrow()
        assertEquals(0x20.toByte(), parsed.getReservedByte(9))
        assertTrue(parsed.validate().any { it.code == "NAMES_RESERVED_BYTE" })

        val normalized = parsed.normalizeReservedBytes()
        assertEquals(0x00.toByte(), normalized.getReservedByte(9))
        assertTrue(normalized.validate().isEmpty())
    }

    @Test
    fun validatorRejectsWindowsMzAndAcceptsPsxExe() {
        val mzBytes = ByteArray(4096).apply {
            this[0] = 'M'.code.toByte()
            this[1] = 'Z'.code.toByte()
        }
        val mzInfo = PimpValidator.inspectPsxExeBytes("buildcd.exe", "/tmp/buildcd.exe", mzBytes, PimpRegion.USA)
        assertFalse(mzInfo.isValidPsxExe)
        assertTrue(mzInfo.issues.any { it.code == "EXE_IS_WINDOWS_MZ" })

        val psxExe = buildSyntheticPsxExe("Sony Computer Entertainment Inc. for Europe area")
        val usaCheck = PimpValidator.inspectPsxExeBytes("ntsc.exe", "/tmp/ntsc.exe", psxExe, PimpRegion.USA)
        assertTrue(usaCheck.isValidPsxExe)
        assertEquals(0x8002B6DCL, usaCheck.pc0)
        // Should warn that header region string says Europe while preset is USA
        assertTrue(usaCheck.issues.any { it.code == "EXE_REGION_TEXT_MISMATCH" })

        val eurCheck = PimpValidator.inspectPsxExeBytes("pal.exe", "/tmp/pal.exe", psxExe, PimpRegion.EUROPE)
        assertTrue(eurCheck.isValidPsxExe)
        assertTrue(eurCheck.issues.none { it.code == "EXE_REGION_TEXT_MISMATCH" })
    }

    @Test
    fun validatorChecksInfoDataSizeAndHeader() {
        val badSize = ByteArray(1024)
        val resBad = PimpValidator.validateInfoDataBytes("bad.dat", "/tmp/bad.dat", badSize, PimpRegion.USA)
        assertFalse(resBad.isValid)
        assertTrue(resBad.issues.any { it.code == "INFO_DATA_SIZE" })

        val validShape = ByteArray(PimpConstants.INFO_DATA_SIZE_BYTES)
        validShape[0] = 0x00
        for (i in 1..10) validShape[i] = 0xFF.toByte()
        validShape[11] = 0x00
        validShape[15] = 0x02
        val resShape = PimpValidator.validateInfoDataBytes("custom.dat", "/tmp/custom.dat", validShape, PimpRegion.JAPAN)
        assertTrue(resShape.isValid)
        assertFalse(resShape.matchesSelectedRegionHash)
        assertTrue(resShape.issues.any { it.code == "INFO_DATA_CUSTOM_HASH" })
    }

    @Test
    fun validatorProbesRawStrcdAndStrvAndZeroLength() {
        assertEquals(PimpStrFormatKind.ZERO_LENGTH, PimpValidator.probeStrBytes(ByteArray(0)).kind)

        val strv = ByteArray(2048)
        putU16Le(strv, 0, 0x0160)
        putU16Le(strv, 8, 12)
        putU16Le(strv, 16, 320)
        putU16Le(strv, 18, 240)
        putU16Le(strv, 36, 2)
        strv[38] = 0x00
        strv[39] = 0x38
        val pv = PimpValidator.probeStrBytes(strv)
        assertEquals(PimpStrFormatKind.STR_V_2048, pv.kind)
        assertEquals(320, pv.width)
        assertEquals(240, pv.height)
        assertEquals(2, pv.bsVersion)

        val strcd = buildSyntheticRawStrcdSector()
        val pc = PimpValidator.probeStrBytes(strcd)
        assertEquals(PimpStrFormatKind.STR_CD_2352, pc.kind)
        assertEquals(320, pc.width)
        assertEquals(240, pc.height)
        assertTrue(pc.isValidForDisc)
    }

    @Test
    fun discAuthorBuildsAndValidatesMode2BinCueAndManifest() {
        val outDir = tempFolder.newFolder("PiMP_Movie_Disc")
        val exeFile = tempFolder.newFile("PSX.EXE").apply {
            writeBytes(buildSyntheticPsxExe("Sony Computer Entertainment Inc. for North America area"))
        }
        val str0File = tempFolder.newFile("clip0.str").apply {
            writeBytes(buildSyntheticRawStrcdSector())
        }
        val str1File = tempFolder.newFile("clip1.str").apply {
            writeBytes(ByteArray(2048).apply {
                putU16Le(this, 0, 0x0160)
                putU16Le(this, 16, 320)
                putU16Le(this, 18, 240)
            })
        }

        val exeInfo = PimpValidator.inspectPsxExe(exeFile, PimpRegion.USA)
        val namesDoc = PimpNamesDocument.createDefault()
            .withSlotName(0, "TEST STRCD")
            .withSlotName(1, "TEST STRV")

        val slots = (0 until PimpConstants.SLOT_COUNT).map { idx ->
            when (idx) {
                0 -> PimpMovieSlot(idx, sourceFileName = "clip0.str", localCachePath = str0File.absolutePath, sizeBytes = str0File.length(), probe = PimpValidator.probeStrFile(str0File))
                1 -> PimpMovieSlot(idx, sourceFileName = "clip1.str", localCachePath = str1File.absolutePath, sizeBytes = str1File.length(), probe = PimpValidator.probeStrFile(str1File))
                else -> PimpMovieSlot(idx)
            }
        }

        val result = PimpDiscAuthor.buildDisc(
            outputDir = outDir,
            options = PimpDiscBuildOptions(
                region = PimpRegion.USA,
                imageFormat = PimpImageFormat.BIN_CUE_MODE2_2352,
                volumeIdentifier = "PIMP",
                includeManifest = true,
                includeEmptyPlaceholderSlots = true
            ),
            namesDoc = namesDoc,
            systemCnfText = PimpConstants.DEFAULT_SYSTEM_CNF_BODY,
            exeInfo = exeInfo,
            infoData = null,
            slots = slots
        )

        assertTrue("Expected build success: ${result.summary} / ${result.issues}", result.success)
        val binFile = File(result.imageFilePath!!)
        val cueFile = File(result.cueFilePath!!)
        val manifestFile = File(result.manifestFilePath!!)
        assertTrue(binFile.exists() && binFile.length() % 2352L == 0L)
        assertTrue(cueFile.exists() && cueFile.readText().contains("MODE2/2352"))
        assertTrue(manifestFile.exists() && manifestFile.readText().contains("SHA-256"))

        val valReport = result.validation!!
        assertTrue(valReport.passed)
        assertEquals("PLAYSTATION", valReport.pvdSystemId)
        assertEquals("PIMP", valReport.pvdVolumeId)
        assertTrue(valReport.cuePaired)
        assertEquals(0, valReport.syncErrors)
        assertEquals(0, valReport.edcErrors)
        assertTrue(valReport.filesFound.contains("SYSTEM.CNF;1"))
        assertTrue(valReport.filesFound.contains("PSX.EXE;1"))
        assertTrue(valReport.filesFound.contains("NAMES.TXT;1"))
        assertTrue(valReport.filesFound.contains("0.STR;1"))
        assertTrue(valReport.filesFound.contains("9.STR;1"))

        // Verify raw Mode 2 CD-XA attributes, Form 1 EOF/EOR submode (0x89), and PVD ASCII timestamp
        val binBytes = binFile.readBytes()
        fun sectorAt(lba: Int) = binBytes.copyOfRange(lba * 2352, (lba + 1) * 2352)

        val pvdSec = sectorAt(16)
        assertEquals(0x09, pvdSec[18].toInt() and 0xFF)
        val pvdTimestamp = String(pvdSec, 24 + 813, 16, Charsets.US_ASCII)
        assertTrue("Expected 16-digit PVD timestamp, got '$pvdTimestamp'", pvdTimestamp.matches(Regex("\\d{16}")))
        assertEquals(0x89, sectorAt(17)[18].toInt() and 0xFF)
        assertEquals(0x89, sectorAt(19)[18].toInt() and 0xFF)
        assertEquals(0x89, sectorAt(21)[18].toInt() and 0xFF)
        assertEquals(0x89, sectorAt(23)[18].toInt() and 0xFF)

        val rootUser = sectorAt(23).copyOfRange(24, 24 + 2048)
        var pos = 0
        val attrsByName = mutableMapOf<String, Pair<Int, Int>>()
        val extentByName = mutableMapOf<String, Pair<Int, Int>>()
        while (pos < rootUser.size) {
            val recLen = rootUser[pos].toInt() and 0xFF
            if (recLen == 0) break
            val nameLen = rootUser[pos + 32].toInt() and 0xFF
            val name = String(rootUser, pos + 33, nameLen, Charsets.US_ASCII)
            val fileLba = ByteBuffer.wrap(rootUser, pos + 2, 4).order(ByteOrder.LITTLE_ENDIAN).int
            val fileSize = ByteBuffer.wrap(rootUser, pos + 10, 4).order(ByteOrder.LITTLE_ENDIAN).int
            val baseLen = 33 + nameLen
            val pad = if (baseLen % 2 != 0) 1 else 0
            val su = pos + baseLen + pad
            if (su + 14 <= pos + recLen && rootUser[su + 6] == 'X'.code.toByte() && rootUser[su + 7] == 'A'.code.toByte()) {
                val attrs = ((rootUser[su + 4].toInt() and 0xFF) shl 8) or (rootUser[su + 5].toInt() and 0xFF)
                val xaFileNum = rootUser[su + 8].toInt() and 0xFF
                attrsByName[name] = attrs to xaFileNum
                extentByName[name] = fileLba to fileSize
            }
            pos += recLen
        }

        // 0.STR;1 (raw STRCD) must NOT set bit 14 (0x4000 CD-DA audio); expects 0x3D55 and XA file #1
        assertEquals(0x3D55 to 0x01, attrsByName["0.STR;1"])
        // Form 1 files must use 0x0D55, XA file #0, and EOF|Data|EOR (0x89) on last sector
        for (f1 in listOf("SYSTEM.CNF;1", "PSX.EXE;1", "NAMES.TXT;1")) {
            assertEquals(0x0D55 to 0x00, attrsByName[f1])
            val (lba, size) = extentByName.getValue(f1)
            val nsec = maxOf(1, (size + 2047) / 2048)
            assertEquals("Expected 0x89 EOF|Data|EOR on last sector of $f1", 0x89, sectorAt(lba + nsec - 1)[18].toInt() and 0xFF)
        }
    }

    @Test
    fun iso2048RejectsRawStrcdInsteadOfRenamingBin() {
        val outDir = tempFolder.newFolder("PiMP_ISO_Reject")
        val str0File = tempFolder.newFile("raw.str").apply {
            writeBytes(buildSyntheticRawStrcdSector())
        }
        val slots = (0 until PimpConstants.SLOT_COUNT).map { idx ->
            if (idx == 0) PimpMovieSlot(idx, sourceFileName = "raw.str", localCachePath = str0File.absolutePath, sizeBytes = str0File.length(), probe = PimpValidator.probeStrFile(str0File))
            else PimpMovieSlot(idx)
        }
        val res = PimpDiscAuthor.buildDisc(
            outputDir = outDir,
            options = PimpDiscBuildOptions(imageFormat = PimpImageFormat.ISO_2048),
            namesDoc = PimpNamesDocument.createDefault(),
            systemCnfText = PimpConstants.DEFAULT_SYSTEM_CNF_BODY,
            exeInfo = null,
            infoData = null,
            slots = slots
        )
        assertFalse(res.success)
        assertTrue(res.issues.any { it.code == "ISO_REJECTS_RAW_XA" })
    }

    @Test
    fun iso2048BuildsValidPlainImageForStrvOnly() {
        val outDir = tempFolder.newFolder("PiMP_ISO_Valid")
        val strvFile = tempFolder.newFile("video.str").apply {
            writeBytes(ByteArray(2048).apply {
                putU16Le(this, 0, 0x0160)
                putU16Le(this, 16, 320)
                putU16Le(this, 18, 240)
            })
        }
        val slots = (0 until PimpConstants.SLOT_COUNT).map { idx ->
            if (idx == 0) PimpMovieSlot(idx, sourceFileName = "video.str", localCachePath = strvFile.absolutePath, sizeBytes = strvFile.length(), probe = PimpValidator.probeStrFile(strvFile))
            else PimpMovieSlot(idx)
        }
        val res = PimpDiscAuthor.buildDisc(
            outputDir = outDir,
            options = PimpDiscBuildOptions(imageFormat = PimpImageFormat.ISO_2048),
            namesDoc = PimpNamesDocument.createDefault(),
            systemCnfText = PimpConstants.DEFAULT_SYSTEM_CNF_BODY,
            exeInfo = null,
            infoData = null,
            slots = slots
        )
        assertTrue(res.success)
        val isoFile = File(res.imageFilePath!!)
        assertEquals(0L, isoFile.length() % 2048L)
        val validation = requireNotNull(res.validation)
        assertEquals(PimpImageFormat.ISO_2048, validation.imageFormat)
        assertTrue(validation.passed)
        assertTrue(res.issues.any { it.code == "BOOT_MISSING_PSX_EXE" })
        assertTrue(res.summary.contains("NOT BOOTABLE"))
    }

    @Test
    fun str2336IsProbedWrappedIntoBinCueAndRejectedInIso2048() {
        val str2336Bytes = buildSyntheticRawStrcdSector().copyOfRange(16, 2352)
        assertEquals(2336, str2336Bytes.size)
        val probe = PimpValidator.probeStrBytes(str2336Bytes)
        assertEquals(PimpStrFormatKind.STR_2336, probe.kind)
        assertEquals(320, probe.width)
        assertEquals(240, probe.height)
        assertTrue(probe.isValidForDisc)

        val strFile = tempFolder.newFile("encoder_out.str").apply { writeBytes(str2336Bytes) }
        val slots = (0 until PimpConstants.SLOT_COUNT).map { idx ->
            if (idx == 0) PimpMovieSlot(idx, sourceFileName = "encoder_out.str", localCachePath = strFile.absolutePath, sizeBytes = strFile.length(), probe = PimpValidator.probeStrFile(strFile))
            else PimpMovieSlot(idx)
        }

        val binOut = tempFolder.newFolder("PiMP_STR2336_Bin")
        val binRes = PimpDiscAuthor.buildDisc(
            outputDir = binOut,
            options = PimpDiscBuildOptions(imageFormat = PimpImageFormat.BIN_CUE_MODE2_2352),
            namesDoc = PimpNamesDocument.createDefault(),
            systemCnfText = PimpConstants.DEFAULT_SYSTEM_CNF_BODY,
            exeInfo = null,
            infoData = null,
            slots = slots
        )
        assertTrue("Expected BIN/CUE success for 2336B STR: ${binRes.issues}", binRes.success)
        val report = requireNotNull(binRes.validation)
        assertTrue(report.passed)
        assertEquals(0, report.syncErrors)
        assertEquals(0, report.edcErrors)
        assertTrue(binRes.issues.any { it.code == "BOOT_MISSING_PSX_EXE" })
        assertTrue(binRes.summary.contains("NOT BOOTABLE"))

        val isoOut = tempFolder.newFolder("PiMP_STR2336_Iso")
        val isoRes = PimpDiscAuthor.buildDisc(
            outputDir = isoOut,
            options = PimpDiscBuildOptions(imageFormat = PimpImageFormat.ISO_2048),
            namesDoc = PimpNamesDocument.createDefault(),
            systemCnfText = PimpConstants.DEFAULT_SYSTEM_CNF_BODY,
            exeInfo = null,
            infoData = null,
            slots = slots
        )
        assertFalse(isoRes.success)
        assertTrue(isoRes.issues.any { it.code == "ISO_REJECTS_RAW_XA" })
    }

    private fun buildSyntheticPsxExe(regionString: String): ByteArray {
        val buf = ByteArray(4096)
        "PS-X EXE".toByteArray(Charsets.US_ASCII).copyInto(buf, 0)
        val bb = ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(0x10, 0x8002B6DC.toInt()) // pc0
        bb.putInt(0x14, 0) // gp0
        bb.putInt(0x18, 0x80018000.toInt()) // t_addr
        bb.putInt(0x1C, 2048) // t_size
        bb.putInt(0x30, 0x801FFFF0.toInt()) // sp_base
        regionString.toByteArray(Charsets.US_ASCII).copyInto(buf, 0x4C)
        return buf
    }

    private fun buildSyntheticRawStrcdSector(): ByteArray {
        val sec = ByteArray(2352)
        sec[0] = 0x00
        for (i in 1..10) sec[i] = 0xFF.toByte()
        sec[11] = 0x00
        sec[15] = 0x02 // Mode 2
        sec[18] = 0x48 // Form 1 video data submode
        sec[22] = 0x48
        putU16Le(sec, 24, 0x0160) // STR video magic
        putU16Le(sec, 24 + 8, 1) // frame count
        putU16Le(sec, 24 + 16, 320) // width
        putU16Le(sec, 24 + 18, 240) // height
        putU16Le(sec, 24 + 36, 2) // BS v2
        sec[24 + 38] = 0x00
        sec[24 + 39] = 0x38
        return sec
    }

    private fun putU16Le(data: ByteArray, offset: Int, value: Int) {
        data[offset] = (value and 0xFF).toByte()
        data[offset + 1] = ((value ushr 8) and 0xFF).toByte()
    }
}
