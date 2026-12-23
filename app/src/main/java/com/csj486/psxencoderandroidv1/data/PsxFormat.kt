package com.csj486.psxencoderandroidv1.data

/**
 * Mirrors John-Spier/psxavenc-adp args.h format_t (0..11).
 * Note: STRSPU (8) is explicitly flagged unsupported because upstream asserts false when audio is present.
 */
enum class PsxFormat(
    val id: Int,
    val cliName: String,
    val displayName: String,
    val extension: String,
    val mimeType: String,
    val hasVideo: Boolean,
    val hasAudio: Boolean,
    val supported: Boolean,
    val description: String
) {
    XA(0, "xa", "XA (2336B/sector)", ".xa", "application/octet-stream", false, true, true,
        "CD-ROM XA ADPCM audio without sync/header (2336 B/sector)"),
    XACD(1, "xacd", "XACD (2352B/sector)", ".xa", "application/octet-stream", false, true, true,
        "Raw CD-ROM Mode 2 Form 2 XA audio with sync & EDC (2352 B/sector)"),
    SPU(2, "spu", "SPU (raw ADPCM)", ".spu", "application/octet-stream", false, true, true,
        "Headerless mono SPU-ADPCM stream (16 B / 28 samples)"),
    VAG(3, "vag", "VAG (VAGp mono)", ".vag", "application/octet-stream", false, true, true,
        "Sony PlayStation mono VAGp ADPCM file with 48-byte header"),
    SPUI(4, "spui", "SPUI (interleaved SPU)", ".spu", "application/octet-stream", false, true, true,
        "Headerless interleaved multi-channel SPU-ADPCM"),
    VAGI(5, "vagi", "VAGI (VAGi interleaved)", ".vag", "application/octet-stream", false, true, true,
        "Interleaved multi-channel VAGi ADPCM with header"),
    STR(6, "str", "STR (2336B/sector)", ".str", "application/octet-stream", true, true, true,
        "PSX STR video/XA stream without sync/header (2336 B/sector)"),
    STRCD(7, "strcd", "STRCD (2352B/sector)", ".str", "application/octet-stream", true, true, true,
        "Raw CD-ROM Mode 2 STR video/XA stream with sync/EDC/ECC (2352 B/sector)"),
    STRSPU(8, "strspu", "STRSPU (UNIMPLEMENTED)", ".str", "application/octet-stream", true, true, false,
        "Unimplemented upstream in psxavenc-adp (assert(false) on audio)"),
    STRV(9, "strv", "STRV (2048B video-only)", ".str", "application/octet-stream", true, false, true,
        "Video-only STR stream (2048 B/sector payload)"),
    SBS(10, "sbs", "SBS (raw BS frames)", ".bs", "application/octet-stream", true, false, true,
        "Fixed-alignment raw MDEC BS v2/v3 video frames"),
    ADP(11, "adp", "ADP (AIFF-APCM)", ".adp", "audio/aiff", false, true, true,
        "AIFF-APCM container wrapping 2324-byte XA-ADPCM blocks");

    companion object {
        fun fromId(id: Int): PsxFormat = entries.firstOrNull { it.id == id } ?: STRCD
        val supportedEntries: List<PsxFormat> get() = entries.filter { it.supported }
    }
}

enum class BsCodec(val id: Int, val cliName: String, val label: String) {
    V2(0, "v2", "BS v2 (Standard PS1)"),
    V3(1, "v3", "BS v3 (Delta DC Huffman)"),
    V3DC(2, "v3dc", "BS v3dc (Wrapping DC Delta)");

    companion object {
        fun fromId(id: Int): BsCodec = entries.firstOrNull { it.id == id } ?: V2
    }
}

enum class OutputContainer(
    val key: String,
    val muxerName: String,
    val extension: String,
    val mimeType: String,
    val audioOnly: Boolean,
    val defaultVideoCodec: String,
    val defaultAudioCodec: String,
    val label: String
) {
    MP4("mp4", "mp4", ".mp4", "video/mp4", false, "mpeg4", "aac", "MP4 (.mp4)"),
    MKV("mkv", "matroska", ".mkv", "video/x-matroska", false, "mpeg4", "aac", "MKV (.mkv)"),
    MOV("mov", "mov", ".mov", "video/quicktime", false, "mpeg4", "aac", "MOV (.mov)"),
    AVI("avi", "avi", ".avi", "video/x-msvideo", false, "mpeg4", "mp2", "AVI (.avi)"),
    WEBM("webm", "webm", ".webm", "video/webm", false, "libvpx", "opus", "WebM (.webm — req. libvpx)"),
    MPEGTS("mpegts", "mpegts", ".ts", "video/mp2t", false, "mpeg2video", "mp2", "MPEG-TS (.ts)"),
    WAV("wav", "wav", ".wav", "audio/wav", true, "", "pcm_s16le", "WAV (.wav)"),
    FLAC("flac", "flac", ".flac", "audio/flac", true, "", "flac", "FLAC (.flac)"),
    MP3("mp3", "mp3", ".mp3", "audio/mpeg", true, "", "libmp3lame", "MP3 (.mp3 — req. libmp3lame)"),
    AAC("aac", "adts", ".aac", "audio/aac", true, "", "aac", "AAC ADTS (.aac)"),
    M4A("m4a", "ipod", ".m4a", "audio/mp4", true, "", "aac", "M4A (.m4a)"),
    OGG("ogg", "ogg", ".ogg", "audio/ogg", true, "", "vorbis", "OGG Vorbis (.ogg)"),
    OPUS("opus", "opus", ".opus", "audio/ogg", true, "", "opus", "Opus (.opus)"),
    AIFF("aiff", "aiff", ".aiff", "audio/aiff", true, "", "pcm_s16be", "AIFF (.aiff)");
}

object PsxFlags {
    const val FLAG_QUIET = 1 shl 1
    const val FLAG_HIDE_PROGRESS = 1 shl 2
    const val FLAG_OVERRIDE_LOOP_POINT = 1 shl 5
    const val FLAG_SPU_ENABLE_LOOP = 1 shl 6
    const val FLAG_SPU_NO_LEADING_DUMMY = 1 shl 7
    const val FLAG_BS_IGNORE_ASPECT = 1 shl 8
    const val FLAG_STR_TRAILING_AUDIO = 1 shl 9
}
