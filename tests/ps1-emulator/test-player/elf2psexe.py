#!/usr/bin/env python3
"""Convert a flat MIPS ELF (.elf + .bin) into a 2048-aligned PS-X EXE."""
import struct
import sys


def main():
    if len(sys.argv) != 4:
        print(f"Usage: {sys.argv[0]} <input.elf> <input.bin> <output.exe>", file=sys.stderr)
        sys.exit(2)

    elf_path, bin_path, exe_path = sys.argv[1], sys.argv[2], sys.argv[3]
    with open(elf_path, "rb") as f:
        elf = f.read(64)
    if elf[:4] != b"\x7fELF":
        raise ValueError("Not an ELF file")

    e_entry = struct.unpack_from("<I", elf, 24)[0]
    with open(bin_path, "rb") as f:
        payload = f.read()

    pad = (-len(payload)) % 2048
    padded = payload + (b"\x00" * pad)

    hdr = bytearray(2048)
    hdr[0:8] = b"PS-X EXE"
    struct.pack_into("<I", hdr, 0x10, e_entry)      # initial PC
    struct.pack_into("<I", hdr, 0x14, 0)            # initial GP
    struct.pack_into("<I", hdr, 0x18, 0x80010000)   # text base address
    struct.pack_into("<I", hdr, 0x1C, len(padded))  # text size (2048-byte multiple)
    struct.pack_into("<I", hdr, 0x30, 0x801FFF00)   # initial SP
    ascii_id = b"Sony Computer Entertainment Inc. for North America area"
    hdr[0x4C:0x4C + len(ascii_id)] = ascii_id

    with open(exe_path, "wb") as f:
        f.write(hdr)
        f.write(padded)


if __name__ == "__main__":
    main()
