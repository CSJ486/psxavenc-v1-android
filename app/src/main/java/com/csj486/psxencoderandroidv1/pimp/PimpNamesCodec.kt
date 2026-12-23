package com.csj486.psxencoderandroidv1.pimp

/**
 * Binary-accurate parser, editor, and serializer for the PiMP v0.1.9B 2,048-byte `names.txt`.
 *
 * Verified byte layout from reference `names.txt` (2,048 bytes):
 * - Slots 0..9 occupy bytes 0..209 (21 bytes per line):
 *     `<digit>[<15 editable bytes><reserved byte>]<CR><LF>`
 * - Lines 10..14 (bytes 210..376) contain the original PiMP instructions.
 * - Bytes 377..2047 contain ASCII space (0x20) padding to reach exactly 2,048 bytes.
 *
 * Note: the original reference `names.txt` has 0x20 instead of 0x00 in the reserved byte before `]`
 * on slot 9 even though its own instruction line states "The letter before ] must stay 00".
 * This codec preserves untouched raw bytes verbatim and writes 0x00 for edited slots (plus an
 * explicit [normalizeReservedBytes] helper).
 */
class PimpNamesDocument private constructor(
    private val rawBytes: ByteArray
) {
    init {
        require(rawBytes.size == PimpConstants.NAMES_FILE_SIZE_BYTES) {
            "names.txt must be exactly ${PimpConstants.NAMES_FILE_SIZE_BYTES} bytes (got ${rawBytes.size})"
        }
    }

    fun getSlotName(slotIndex: Int): String {
        require(slotIndex in 0 until PimpConstants.SLOT_COUNT)
        val start = slotOffset(slotIndex) + 2
        val slice = rawBytes.copyOfRange(start, start + PimpConstants.NAMES_MAX_EDITABLE_CHARS)
        return String(slice, Charsets.ISO_8859_1).trimEnd(' ', '\u0000')
    }

    fun getAllSlotNames(): List<String> =
        (0 until PimpConstants.SLOT_COUNT).map { getSlotName(it) }

    fun getReservedByte(slotIndex: Int): Byte {
        require(slotIndex in 0 until PimpConstants.SLOT_COUNT)
        return rawBytes[slotOffset(slotIndex) + RESERVED_BYTE_RELATIVE_OFFSET]
    }

    fun withSlotName(slotIndex: Int, newName: String): PimpNamesDocument {
        require(slotIndex in 0 until PimpConstants.SLOT_COUNT)
        require(newName.length <= PimpConstants.NAMES_MAX_EDITABLE_CHARS) {
            "Movie name for slot $slotIndex exceeds ${PimpConstants.NAMES_MAX_EDITABLE_CHARS} characters"
        }
        val copy = rawBytes.copyOf()
        val off = slotOffset(slotIndex)
        val encoded = newName.toByteArray(Charsets.ISO_8859_1)
        for (i in 0 until PimpConstants.NAMES_MAX_EDITABLE_CHARS) {
            copy[off + 2 + i] = if (i < encoded.size) encoded[i] else SPACE_BYTE
        }
        // Keep the reserved byte immediately before ']' as 0x00 on edited slots.
        copy[off + RESERVED_BYTE_RELATIVE_OFFSET] = 0x00
        return PimpNamesDocument(copy)
    }

    fun withAllSlotNames(names: List<String>): PimpNamesDocument {
        require(names.size == PimpConstants.SLOT_COUNT)
        var doc = this
        for (i in 0 until PimpConstants.SLOT_COUNT) {
            if (names[i] != doc.getSlotName(i)) {
                doc = doc.withSlotName(i, names[i])
            }
        }
        return doc
    }

    fun normalizeReservedBytes(): PimpNamesDocument {
        val copy = rawBytes.copyOf()
        for (i in 0 until PimpConstants.SLOT_COUNT) {
            copy[slotOffset(i) + RESERVED_BYTE_RELATIVE_OFFSET] = 0x00
        }
        return PimpNamesDocument(copy)
    }

    fun toBytes(): ByteArray = rawBytes.copyOf()

    fun validate(): List<PimpValidationIssue> {
        val issues = mutableListOf<PimpValidationIssue>()
        if (rawBytes.size != PimpConstants.NAMES_FILE_SIZE_BYTES) {
            issues += PimpValidationIssue(
                PimpValidationSeverity.ERROR,
                "NAMES_SIZE",
                "Expected ${PimpConstants.NAMES_FILE_SIZE_BYTES} bytes, got ${rawBytes.size}"
            )
            return issues
        }
        for (slot in 0 until PimpConstants.SLOT_COUNT) {
            val off = slotOffset(slot)
            val expectedDigit = ('0'.code + slot).toByte()
            if (rawBytes[off] != expectedDigit || rawBytes[off + 1] != '['.code.toByte() ||
                rawBytes[off + 18] != ']'.code.toByte()
            ) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.ERROR,
                    "NAMES_SLOT_MARKER",
                    "Slot $slot is missing expected '$slot[...]' markers",
                    off.toLong()
                )
            }
            if (rawBytes[off + 19] != '\r'.code.toByte() || rawBytes[off + 20] != '\n'.code.toByte()) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.ERROR,
                    "NAMES_CRLF",
                    "Slot $slot does not end with CRLF (0x0D 0x0A)",
                    (off + 19).toLong()
                )
            }
            val reserved = rawBytes[off + RESERVED_BYTE_RELATIVE_OFFSET]
            if (reserved != 0x00.toByte()) {
                issues += PimpValidationIssue(
                    PimpValidationSeverity.WARNING,
                    "NAMES_RESERVED_BYTE",
                    "Slot $slot reserved byte before ']' is 0x${(reserved.toInt() and 0xFF).toString(16).uppercase().padStart(2, '0')} " +
                        "(recommended 0x00; note original PiMP v0.1.9B has 0x20 on slot 9)",
                    (off + RESERVED_BYTE_RELATIVE_OFFSET).toLong()
                )
            }
            for (i in 0 until PimpConstants.NAMES_MAX_EDITABLE_CHARS) {
                val b = rawBytes[off + 2 + i].toInt() and 0xFF
                if (b != 0 && (b < 0x20 || b > 0x7E)) {
                    issues += PimpValidationIssue(
                        PimpValidationSeverity.WARNING,
                        "NAMES_NON_ASCII",
                        "Slot $slot byte $i (0x${b.toString(16).uppercase()}) is outside printable ASCII 0x20..0x7E",
                        (off + 2 + i).toLong()
                    )
                    break
                }
            }
        }
        return issues
    }

    companion object {
        private const val LINE_STRIDE = 21
        private const val RESERVED_BYTE_RELATIVE_OFFSET = 17
        private const val SPACE_BYTE: Byte = 0x20

        private val TRAILER_LINES = listOf(
            "When editing this file...    \r\n",
            "You can change the first 15 letters after [    \r\n",
            "The letter before ] must stay 00    \r\n",
            "When saved this file should be 2048 bytes    \r\n",
            "\r\n"
        )

        fun slotOffset(slotIndex: Int): Int = slotIndex * LINE_STRIDE

        fun sanitizeName(input: String): String {
            val sb = StringBuilder(PimpConstants.NAMES_MAX_EDITABLE_CHARS)
            for (ch in input) {
                if (sb.length >= PimpConstants.NAMES_MAX_EDITABLE_CHARS) break
                val code = ch.code
                sb.append(if (code in 0x20..0x7E) ch else ' ')
            }
            return sb.toString()
        }

        fun createDefault(): PimpNamesDocument {
            val buf = ByteArray(PimpConstants.NAMES_FILE_SIZE_BYTES) { SPACE_BYTE }
            var pos = 0
            for (slot in 0 until PimpConstants.SLOT_COUNT) {
                buf[pos++] = ('0'.code + slot).toByte()
                buf[pos++] = '['.code.toByte()
                repeat(PimpConstants.NAMES_MAX_EDITABLE_CHARS) { buf[pos++] = SPACE_BYTE }
                buf[pos++] = 0x00
                buf[pos++] = ']'.code.toByte()
                buf[pos++] = '\r'.code.toByte()
                buf[pos++] = '\n'.code.toByte()
            }
            for (line in TRAILER_LINES) {
                val bytes = line.toByteArray(Charsets.ISO_8859_1)
                System.arraycopy(bytes, 0, buf, pos, bytes.size)
                pos += bytes.size
            }
            return PimpNamesDocument(buf)
        }

        fun parse(bytes: ByteArray): Result<PimpNamesDocument> {
            if (bytes.size != PimpConstants.NAMES_FILE_SIZE_BYTES) {
                return Result.failure(
                    IllegalArgumentException(
                        "Invalid names.txt size: expected ${PimpConstants.NAMES_FILE_SIZE_BYTES} bytes, got ${bytes.size} bytes."
                    )
                )
            }
            val doc = PimpNamesDocument(bytes.copyOf())
            val fatal = doc.validate().firstOrNull { it.severity == PimpValidationSeverity.ERROR }
            return if (fatal != null) {
                Result.failure(IllegalArgumentException(fatal.message))
            } else {
                Result.success(doc)
            }
        }
    }
}
