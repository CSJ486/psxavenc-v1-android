package com.csj486.psxencoderandroidv1.pimp

import android.net.Uri

/**
 * PlayStation console region & video system presets matching PiMP v0.1.9B reference scripts
 * (movieusa.cti / movieeur.cti / moviejap.cti).
 *
 * Video-system timing (NTSC 60 Hz / PAL 50 Hz) is tracked separately from console region
 * authentication (NTSC-U / PAL / NTSC-J). Reference SHA-256 values are recorded solely so the
 * validator can verify user-supplied opaque 37,632-byte info*.dat files without bundling them.
 */
enum class PimpRegion(
    val id: String,
    val displayName: String,
    val consoleRegion: String,
    val videoSystem: String,
    val refreshRateHz: String,
    val referenceExeName: String,
    val ctiFileName: String,
    val infoDataFileName: String,
    val expectedInfoDataBytes: Int,
    val referenceInfoDataSha256: String,
    val compatibilityWarning: String
) {
    USA(
        id = "usa",
        displayName = "USA (NTSC-U)",
        consoleRegion = "NTSC-U (North America)",
        videoSystem = "NTSC",
        refreshRateHz = "59.94 Hz / 240p (480i)",
        referenceExeName = "ntsc.exe",
        ctiFileName = "movieusa.cti",
        infoDataFileName = "infousa.dat",
        expectedInfoDataBytes = PimpConstants.INFO_DATA_SIZE_BYTES,
        referenceInfoDataSha256 = "d97f57b34c8bfe87f5910c9897453fd6800d808685497e9c206fce6809722ccd",
        compatibilityWarning = "Video system NTSC (60 Hz) is separate from NTSC-U console region checks. " +
            "Note: in the reference PiMP v0.1.9B archive, ntsc.exe still carries an internal " +
            "\"for Europe area\" header string. Unmodified NTSC-U consoles require authentic Sony " +
            "disc media and license sectors; homebrew images are intended for emulators or modded hardware."
    ),
    EUROPE(
        id = "europe",
        displayName = "Europe (PAL)",
        consoleRegion = "PAL (Europe / Oceania)",
        videoSystem = "PAL",
        refreshRateHz = "50.00 Hz / 288p (576i)",
        referenceExeName = "pal.exe",
        ctiFileName = "movieeur.cti",
        infoDataFileName = "infoeur.dat",
        expectedInfoDataBytes = PimpConstants.INFO_DATA_SIZE_BYTES,
        referenceInfoDataSha256 = "4fbfad96f19290173cb24d02bb72ea218102193a5ea3cac068a7f4f083654fab",
        compatibilityWarning = "Video system PAL (50 Hz) is separate from PAL console region checks. " +
            "Playing NTSC-encoded STR clips under a PAL player may affect speed or borders. " +
            "Unmodified PAL consoles require authentic Sony disc media and license sectors."
    ),
    JAPAN(
        id = "japan",
        displayName = "Japan (NTSC-J)",
        consoleRegion = "NTSC-J (Japan / Asia)",
        videoSystem = "NTSC",
        refreshRateHz = "59.94 Hz / 240p (480i)",
        referenceExeName = "ntsc.exe",
        ctiFileName = "moviejap.cti",
        infoDataFileName = "infojap.dat",
        expectedInfoDataBytes = PimpConstants.INFO_DATA_SIZE_BYTES,
        referenceInfoDataSha256 = "2ce93572e0aeef51180bd35e354ae0e0e9ba5cdf28288637d76c335a8cd77437",
        compatibilityWarning = "Video system NTSC (60 Hz) is separate from NTSC-J console region checks. " +
            "Note: reference PiMP v0.1.9B reuses ntsc.exe for Japan, whose internal PS-X EXE header " +
            "still reads \"for Europe area\". Unmodified NTSC-J consoles require authentic Sony disc " +
            "media and license sectors."
    )
}

enum class PimpImageFormat(
    val id: String,
    val displayName: String,
    val sectorSize: Int,
    val description: String
) {
    BIN_CUE_MODE2_2352(
        id = "bin_cue_2352",
        displayName = "BIN/CUE (MODE2/2352)",
        sectorSize = 2352,
        description = "Raw Mode 2 XA CD image with 12B sync, MSF header, subheaders, EDC, and P/Q ECC. " +
            "Required to preserve XA audio/video STRCD streams and matches PiMP movie.bin + movie.cue."
    ),
    ISO_2048(
        id = "iso_2048",
        displayName = "Standard ISO 9660 (2048B)",
        sectorSize = 2048,
        description = "Plain 2048-byte user-data logical sectors only. Cannot store raw 2352-byte XA " +
            "subheaders or Mode 2 Form 2 audio directly; raw STRCD inputs are rejected rather than " +
            "silently renamed from .bin to .iso."
    )
}

object PimpConstants {
    const val SLOT_COUNT = 10
    const val NAMES_FILE_SIZE_BYTES = 2048
    const val NAMES_MAX_EDITABLE_CHARS = 15
    const val INFO_DATA_SIZE_BYTES = 37632 // 16 * 2352 raw Mode 2 sectors
    const val SECTOR_SIZE_RAW = 2352
    const val SECTOR_SIZE_STR_2336 = 2336
    const val SECTOR_SIZE_USER = 2048
    const val DEFAULT_DISC_DIR_NAME = "PiMP_Movie_Disc"
    const val DEFAULT_BIN_NAME = "movie.bin"
    const val DEFAULT_CUE_NAME = "movie.cue"
    const val DEFAULT_ISO_NAME = "movie.iso"
    const val DEFAULT_MANIFEST_NAME = "disc_manifest.txt"
    const val DEFAULT_SYSTEM_CNF_NAME = "system.cnf"
    const val DEFAULT_PSX_EXE_NAME = "PSX.EXE"
    const val DEFAULT_NAMES_TXT_NAME = "names.txt"
    const val DEFAULT_VOLUME_ID = "PIMP"
    const val DEFAULT_SYSTEM_ID = "PLAYSTATION"
    const val DEFAULT_DATA_PREPARER = "CEDDY"
    const val DEFAULT_APPLICATION_ID = "PIMP"
    const val DEFAULT_SYSTEM_CNF_BODY = "BOOT = cdrom:\\PSX.EXE;1\r\nTCB = 4\r\nEVENT = 16\r\n\r\n"

    fun slotFileName(slotIndex: Int): String = "$slotIndex.str"
}

enum class PimpValidationSeverity {
    INFO, WARNING, ERROR
}

data class PimpValidationIssue(
    val severity: PimpValidationSeverity,
    val code: String,
    val message: String,
    val offset: Long? = null
)

enum class PimpStrFormatKind(val label: String) {
    EMPTY("Empty / Unassigned"),
    STR_CD_2352("STRCD (2352B Mode 2 XA)"),
    STR_2336("STR (2336B Mode 2 XA)"),
    STR_V_2048("STRV (2048B User Data)"),
    ZERO_LENGTH("Zero-length placeholder (0 B)"),
    UNKNOWN("Unknown / Invalid")
}

data class PimpStrProbe(
    val kind: PimpStrFormatKind,
    val fileSizeBytes: Long,
    val sectorCount: Int,
    val bsVersion: Int? = null,
    val width: Int? = null,
    val height: Int? = null,
    val frameCount: Int? = null,
    val hasXaAudio: Boolean = false,
    val sha256: String? = null,
    val issues: List<PimpValidationIssue> = emptyList()
) {
    val isValidForDisc: Boolean
        get() = kind == PimpStrFormatKind.STR_CD_2352 ||
            kind == PimpStrFormatKind.STR_2336 ||
            kind == PimpStrFormatKind.STR_V_2048
}

data class PimpMovieSlot(
    val slotIndex: Int,
    val uri: Uri? = null,
    val sourceFileName: String? = null,
    val localCachePath: String? = null,
    val sizeBytes: Long = 0L,
    val probe: PimpStrProbe? = null,
    val displayTitle: String = ""
) {
    val targetFileName: String get() = PimpConstants.slotFileName(slotIndex)
    val isAssigned: Boolean get() = localCachePath != null && sizeBytes > 0L
}

data class PimpExeInfo(
    val sourceFileName: String,
    val localCachePath: String,
    val sizeBytes: Long,
    val isValidPsxExe: Boolean,
    val magic: String,
    val pc0: Long,
    val gp0: Long,
    val loadAddress: Long,
    val textSize: Long,
    val spBase: Long,
    val regionText: String,
    val sha256: String,
    val issues: List<PimpValidationIssue>
)

data class PimpInfoDataState(
    val sourceFileName: String,
    val localCachePath: String,
    val sizeBytes: Long,
    val sha256: String,
    val matchesSelectedRegionHash: Boolean,
    val hasMode2SyncHeader: Boolean,
    val isValid: Boolean,
    val issues: List<PimpValidationIssue>
)

data class PimpDiscBuildOptions(
    val region: PimpRegion = PimpRegion.USA,
    val imageFormat: PimpImageFormat = PimpImageFormat.BIN_CUE_MODE2_2352,
    val volumeIdentifier: String = PimpConstants.DEFAULT_VOLUME_ID,
    val dataPreparer: String = PimpConstants.DEFAULT_DATA_PREPARER,
    val includeManifest: Boolean = true,
    val includeEmptyPlaceholderSlots: Boolean = true
)

data class PimpDiscValidationReport(
    val imageFileName: String,
    val imageFormat: PimpImageFormat,
    val fileSizeBytes: Long,
    val totalSectors: Int,
    val pvdSystemId: String,
    val pvdVolumeId: String,
    val cuePaired: Boolean,
    val syncErrors: Int,
    val edcErrors: Int,
    val filesFound: List<String>,
    val sha256: String,
    val issues: List<PimpValidationIssue>
) {
    val passed: Boolean
        get() = issues.none { it.severity == PimpValidationSeverity.ERROR }
}

data class PimpDiscBuildResult(
    val success: Boolean,
    val outputDirPath: String,
    val imageFilePath: String?,
    val cueFilePath: String?,
    val manifestFilePath: String?,
    val namesFilePath: String?,
    val systemCnfFilePath: String?,
    val exportedToSafTree: Boolean,
    val imageFormat: PimpImageFormat,
    val totalSectors: Int,
    val totalBytes: Long,
    val validation: PimpDiscValidationReport?,
    val summary: String,
    val issues: List<PimpValidationIssue>
)

sealed class PimpBuildStatus {
    data object Idle : PimpBuildStatus()
    data class Running(val stage: String, val progressPercent: Int) : PimpBuildStatus()
    data class Completed(val result: PimpDiscBuildResult) : PimpBuildStatus()
    data class Failed(val message: String) : PimpBuildStatus()
}
