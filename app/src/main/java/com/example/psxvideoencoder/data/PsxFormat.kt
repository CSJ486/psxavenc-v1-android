package com.example.psxvideoencoder.data

enum class PsxFormat(
    val id: Int,
    val cliName: String,
    val defaultExtension: String,
    val description: String,
    val isXaFamily: Boolean,
    val isSpuFamily: Boolean,
    val isSpuInterleaved: Boolean,
    val isStrFamily: Boolean,
    val isSbs: Boolean
) {
    XA(0, "xa", "xa", "XA audio (2336 B)", true, false, false, false, false),
    XACD(1, "xacd", "xa", "XACD audio (2352 B)", true, false, false, false, false),
    SPU(2, "spu", "spu", "SPU mono raw", false, true, false, false, false),
    SPUI(3, "spui", "spu", "SPU interleaved", false, true, true, false, false),
    VAG(4, "vag", "vag", "VAG mono", false, true, false, false, false),
    VAGI(5, "vagi", "vag", "VAG interleaved", false, true, true, false, false),
    STR2(6, "str2", "str", "STR v2 video+audio (2336 B)", true, false, false, true, false),
    STR2CD(7, "str2cd", "str", "STR v2 video+audio (2352 B)", true, false, false, true, false),
    SBS2(8, "sbs2", "sbs", "SBS v2 video", false, false, false, false, true);

    val usesAudio: Boolean get() = !isSbs
    val usesVideo: Boolean get() = isStrFamily || isSbs

    companion object {
        fun fromId(id: Int): PsxFormat = entries.firstOrNull { it.id == id } ?: STR2CD

        fun fromCliName(name: String): PsxFormat =
            entries.firstOrNull { it.cliName.equals(name.trim(), ignoreCase = true) } ?: STR2CD
    }
}
