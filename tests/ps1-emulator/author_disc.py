#!/usr/bin/env python3
"""Build a bootable PlayStation Mode 2 XA CUE/BIN disc with full IEC-60908 EDC and P/Q ECC."""
import os
import struct
import sys

SYNC_PATTERN = b"\x00" + (b"\xFF" * 10) + b"\x00"

# Precompute EDC CRC-32 LUT (reflected polynomial 0xD8018001)
_EDC_LUT = []
for _i in range(256):
    _c = _i
    for _ in range(8):
        _c = (_c >> 1) ^ 0xD8018001 if (_c & 1) else (_c >> 1)
    _EDC_LUT.append(_c)

# Precompute GF(2^8) log/exp for ECMA-130 / IEC-60908 RS-PC (P & Q parity)
_GF_LOG = [0] * 256
_GF_EXP = [0] * 512
_x = 1
for _i in range(255):
    _GF_EXP[_i] = _x
    _GF_LOG[_x] = _i
    _x <<= 1
    if _x & 0x100:
        _x ^= 0x11D
for _i in range(255, 512):
    _GF_EXP[_i] = _GF_EXP[_i - 255]
_GF_INV3 = _GF_EXP[255 - _GF_LOG[3]]


def calc_edc(data: bytes) -> int:
    crc = 0
    for b in data:
        crc = (crc >> 8) ^ _EDC_LUT[(crc ^ b) & 0xFF]
    return crc


def gf_mul(a: int, b: int) -> int:
    if a == 0 or b == 0:
        return 0
    return _GF_EXP[(_GF_LOG[a] + _GF_LOG[b]) % 255]


def rs_parity(col):
    s0 = 0
    s1 = 0
    for b in col:
        s0 ^= b
        s1 = gf_mul(s1 ^ b, 2)
    s1 = gf_mul(s1, 2)
    p0 = gf_mul(s1 ^ s0, _GF_INV3)
    return p0, s0 ^ p0


def compute_pq_ecc(sector: bytearray) -> bytes:
    buf = bytearray(sector)
    buf[12:16] = b"\x00\x00\x00\x00"  # Zero header during P/Q calculation
    buf[2076:2352] = b"\x00" * 276

    for j in range(86):
        p0, p1 = rs_parity([buf[12 + i * 86 + j] for i in range(24)])
        buf[2076 + j] = p0
        buf[2076 + 86 + j] = p1

    for j in range(26):
        for plane in range(2):
            diag = [buf[12 + ((i * 44 + j * 43) % (26 * 43)) * 2 + plane] for i in range(43)]
            q0, q1 = rs_parity(diag)
            buf[2248 + j * 2 + plane] = q0
            buf[2248 + 52 + j * 2 + plane] = q1

    return bytes(buf[2076:2352])


def to_bcd(v: int) -> int:
    return ((v // 10) << 4) | (v % 10)


def lba_to_msf_bytes(lba: int) -> bytes:
    abs_f = lba + 150
    m = abs_f // 4500
    rem = abs_f % 4500
    s = rem // 75
    f = rem % 75
    return bytes([to_bcd(m), to_bcd(s), to_bcd(f)])


def make_form1_sector(lba: int, user2048: bytes, submode: int = 0x08) -> bytes:
    assert len(user2048) == 2048
    sec = bytearray(2352)
    sec[0:12] = SYNC_PATTERN
    sec[12:15] = lba_to_msf_bytes(lba)
    sec[15] = 0x02  # Mode 2
    subhdr = bytes([0x00, 0x00, submode, 0x00])
    sec[16:20] = subhdr
    sec[20:24] = subhdr
    sec[24:2072] = user2048
    struct.pack_into("<I", sec, 2072, calc_edc(sec[16:2072]))
    sec[2076:2352] = compute_pq_ecc(sec)
    return bytes(sec)


def patch_raw_xa_sector(lba: int, raw2352: bytes) -> bytes:
    assert len(raw2352) == 2352
    sec = bytearray(raw2352)
    sec[0:12] = SYNC_PATTERN
    sec[12:15] = lba_to_msf_bytes(lba)
    sec[15] = 0x02
    submode = sec[18]
    if submode & 0x20:
        # Mode 2 Form 2 (XA audio / video stream payload 2324B + 4B EDC)
        struct.pack_into("<I", sec, 2348, calc_edc(sec[16:2348]))
    else:
        # Mode 2 Form 1 (STR video / data payload 2048B + 4B EDC + 276B ECC)
        struct.pack_into("<I", sec, 2072, calc_edc(sec[16:2072]))
        sec[2076:2352] = compute_pq_ecc(sec)
    return bytes(sec)


def iso_both_u32(val: int) -> bytes:
    return struct.pack("<II", val, val)[0:4] + struct.pack(">I", val)


def iso_both_u16(val: int) -> bytes:
    return struct.pack("<H", val) + struct.pack(">H", val)


def make_dir_record(name_bytes: bytes, lba: int, size: int, is_dir: bool) -> bytes:
    rec = bytearray(33 + len(name_bytes))
    rec[2:10] = iso_both_u32(lba)
    rec[10:18] = iso_both_u32(size)
    # Recording date: 2026-12-22 00:00:00 GMT
    rec[18:25] = bytes([126, 12, 22, 0, 0, 0, 0])
    rec[25] = 0x02 if is_dir else 0x00
    rec[28:32] = iso_both_u16(1)
    rec[32] = len(name_bytes)
    rec[33:33 + len(name_bytes)] = name_bytes
    if len(rec) % 2 != 0:
        rec.append(0)
    rec[0] = len(rec)
    return bytes(rec)


def main():
    if len(sys.argv) != 5:
        print(f"Usage: {sys.argv[0]} <PLAYER.EXE> <fixtures_dir> <out.bin> <out.cue>", file=sys.stderr)
        sys.exit(2)

    player_path, fix_dir, out_bin, out_cue = sys.argv[1:5]

    system_cnf = (
        "BOOT = cdrom:\\PLAYER.EXE;1\r\n"
        "TCB = 4\r\n"
        "EVENT = 10\r\n"
        "STACK = 801FFF00\r\n"
    ).encode("ascii")

    # Files to place on disc (name, path_or_bytes, is_raw_2352)
    entries_spec = [
        ("PLAYER.EXE;1", open(player_path, "rb").read(), False),
        ("SYSTEM.CNF;1", system_cnf, False),
        ("TESTADP.ADP;1", open(os.path.join(fix_dir, "TESTADP.ADP"), "rb").read(), False),
        ("TESTCD.STR;1", open(os.path.join(fix_dir, "TESTCD.STR"), "rb").read(), True),
        ("TESTSBS.BS;1", open(os.path.join(fix_dir, "TESTSBS.BS"), "rb").read(), False),
        ("TESTSPU.SPU;1", open(os.path.join(fix_dir, "TESTSPU.SPU"), "rb").read(), False),
        ("TESTV.STR;1", open(os.path.join(fix_dir, "TESTV.STR"), "rb").read(), False),
        ("TESTVAG.VAG;1", open(os.path.join(fix_dir, "TESTVAG.VAG"), "rb").read(), False),
        ("TESTXA.XA;1", open(os.path.join(fix_dir, "TESTXA.XA"), "rb").read(), True),
    ]
    entries_spec.sort(key=lambda x: x[0])

    # Reserve LBA 0..23 for system area, PVD/VDT, path tables, and root directory
    cur_lba = 24
    laid_out = []
    for name, data, is_raw in entries_spec:
        if is_raw:
            assert len(data) % 2352 == 0, f"{name} not multiple of 2352"
            nsec = len(data) // 2352
            iso_size = nsec * 2048
        else:
            nsec = (len(data) + 2047) // 2048
            iso_size = len(data)
        laid_out.append((name, data, is_raw, cur_lba, nsec, iso_size))
        cur_lba += nsec

    postgap_sectors = 150
    total_sectors = cur_lba + postgap_sectors

    # Build Root Directory (LBA 23, 2048 bytes)
    root_dir = bytearray()
    root_dir += make_dir_record(b"\x00", 23, 2048, True)
    root_dir += make_dir_record(b"\x01", 23, 2048, True)
    for name, _, _, start_lba, _, iso_size in laid_out:
        rec = make_dir_record(name.encode("ascii"), start_lba, iso_size, False)
        if len(root_dir) + len(rec) > 2048:
            raise RuntimeError("Root directory exceeds 1 sector")
        root_dir += rec
    root_dir_sec = bytes(root_dir).ljust(2048, b"\x00")

    # Build L-Path (LBA 19) and M-Path (LBA 21) tables
    l_path = struct.pack("<BBIBBB", 1, 0, 23, 1, 0, 0).ljust(2048, b"\x00")
    m_path = struct.pack(">BBIBB", 1, 0, 23, 1, 0)
    m_path = (m_path + b"\x00").ljust(2048, b"\x00")

    # Build PVD (LBA 16)
    pvd = bytearray(2048)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[8:40] = b"PLAYSTATION".ljust(32, b" ")
    pvd[40:72] = b"PSX_EMULATOR_TEST".ljust(32, b" ")
    pvd[80:88] = iso_both_u32(total_sectors)
    pvd[120:124] = iso_both_u16(1)
    pvd[124:128] = iso_both_u16(1)
    pvd[128:132] = iso_both_u16(2048)
    pvd[132:140] = iso_both_u32(10)
    struct.pack_into("<I", pvd, 140, 19)
    struct.pack_into(">I", pvd, 148, 21)
    root_entry = make_dir_record(b"\x00", 23, 2048, True)
    pvd[156:156 + len(root_entry)] = root_entry
    pvd[881] = 1

    # Build VDT (LBA 17)
    vdt = bytearray(2048)
    vdt[0] = 0xFF
    vdt[1:6] = b"CD001"
    vdt[6] = 1

    # Build License Sector (LBA 4)
    lic_sec = bytearray(2048)
    lic_text = b"          Licensed  by          Sony Computer Entertainment Amer. "
    lic_sec[0:len(lic_text)] = lic_text

    zero2048 = b"\x00" * 2048

    with open(out_bin, "wb") as f:
        for lba in range(24):
            if lba == 4:
                f.write(make_form1_sector(lba, bytes(lic_sec)))
            elif lba == 16:
                f.write(make_form1_sector(lba, bytes(pvd)))
            elif lba == 17:
                f.write(make_form1_sector(lba, bytes(vdt)))
            elif lba == 19:
                f.write(make_form1_sector(lba, l_path))
            elif lba == 21:
                f.write(make_form1_sector(lba, m_path))
            elif lba == 23:
                f.write(make_form1_sector(lba, root_dir_sec))
            else:
                f.write(make_form1_sector(lba, zero2048))

        for name, data, is_raw, start_lba, nsec, _ in laid_out:
            print(f"  disc layout: {name:14s} LBA={start_lba:4d} sectors={nsec:4d} ({'RAW-XA' if is_raw else 'MODE2-F1'})")
            for i in range(nsec):
                lba = start_lba + i
                if is_raw:
                    f.write(patch_raw_xa_sector(lba, data[i * 2352:(i + 1) * 2352]))
                else:
                    chunk = data[i * 2048:(i + 1) * 2048].ljust(2048, b"\x00")
                    f.write(make_form1_sector(lba, chunk))

        for i in range(postgap_sectors):
            f.write(make_form1_sector(cur_lba + i, zero2048))

    bin_name = os.path.basename(out_bin)
    with open(out_cue, "w", encoding="ascii") as f:
        f.write(f'FILE "{bin_name}" BINARY\n')
        f.write("  TRACK 01 MODE2/2352\n")
        f.write("    INDEX 01 00:00:00\n")

    print(f"Built {out_bin} ({total_sectors} sectors, {total_sectors * 2352} bytes) and {out_cue}")


if __name__ == "__main__":
    main()
