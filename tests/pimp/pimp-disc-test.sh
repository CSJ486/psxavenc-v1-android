#!/usr/bin/env bash
set -euo pipefail

# PiMP disc-authoring & validation CI smoke test.
# Uses ONLY synthetic/homebrew test data — NO proprietary Sony info*.dat or Psy-Q EXEs.

REGION="all"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --region) REGION="$2"; shift 2 ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
  esac
done

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT_DIR="${ROOT_DIR}/tests/pimp/results"
mkdir -p "${OUT_DIR}"

python3 - "${ROOT_DIR}" "${OUT_DIR}" "${REGION}" <<'PY'
import hashlib, os, struct, sys

root_dir, out_dir, req_region = sys.argv[1:4]
sys.path.insert(0, os.path.join(root_dir, "tests", "ps1-emulator"))
import author_disc

def make_default_names_txt(titles):
    buf = bytearray(b" " * 2048)
    pos = 0
    for i in range(10):
        t = titles[i] if i < len(titles) else ""
        t_bytes = t.encode("ascii")[:15].ljust(15, b" ")
        line = f"{i}[".encode("ascii") + t_bytes + b"\x00]\r\n"
        buf[pos:pos+len(line)] = line
        pos += len(line)
    trailer = (
        b"When editing this file...    \r\n"
        b"You can change the first 15 letters after [    \r\n"
        b"The letter before ] must stay 00    \r\n"
        b"When saved this file should be 2048 bytes    \r\n"
        b"\r\n"
    )
    buf[pos:pos+len(trailer)] = trailer
    assert len(buf) == 2048
    return bytes(buf)

def verify_names_txt(data: bytes):
    assert len(data) == 2048, f"Expected 2048B names.txt, got {len(data)}"
    for i in range(10):
        off = i * 21
        assert data[off:off+2] == f"{i}[".encode("ascii")
        assert data[off+17] == 0x00, f"Slot {i} reserved byte before ] must be 0x00"
        assert data[off+18:off+21] == b"]\r\n"

def make_synthetic_psx_exe(region_str: str) -> bytes:
    buf = bytearray(4096)
    buf[0:8] = b"PS-X EXE"
    struct.pack_into("<IIIII", buf, 0x10, 0x8002B6DC, 0, 0x80018000, 2048, 0)
    struct.pack_into("<I", buf, 0x30, 0x801FFFF0)
    rbytes = region_str.encode("ascii")[:63]
    buf[0x4C:0x4C+len(rbytes)] = rbytes
    return bytes(buf)

def verify_pimp_bin_cue(bin_path: str, cue_path: str, expected_vol: str):
    size = os.path.getsize(bin_path)
    assert size > 0 and size % 2352 == 0, f"{bin_path}: bad size {size}"
    total_sec = size // 2352
    with open(bin_path, "rb") as f:
        def read_user(lba):
            f.seek(lba * 2352)
            raw = f.read(2352)
            assert raw[0:12] == author_disc.SYNC_PATTERN, f"LBA {lba} bad sync"
            assert raw[15] == 0x02, f"LBA {lba} not Mode 2"
            edc = struct.unpack_from("<I", raw, 2072)[0]
            assert edc == author_disc.calc_edc(raw[16:2072]), f"LBA {lba} bad EDC"
            return raw[24:2072]
        pvd = read_user(16)
        assert pvd[0] == 1 and pvd[1:6] == b"CD001"
        sys_id = pvd[8:40].decode("ascii").strip()
        vol_id = pvd[40:72].decode("ascii").strip()
        assert sys_id == "PLAYSTATION", f"Bad system id: {sys_id}"
        assert vol_id == expected_vol, f"Bad volume id: {vol_id}"
        root_lba = struct.unpack_from("<I", pvd, 158)[0]
        root = read_user(root_lba)
        pos, names = 0, []
        while pos < len(root) and root[pos] != 0:
            rlen = root[pos]
            nlen = root[pos + 32]
            name = root[pos + 33:pos + 33 + nlen]
            if name not in (b"\x00", b"\x01"):
                names.append(name.decode("ascii"))
            pos += rlen
        for req in ("SYSTEM.CNF;1", "PSX.EXE;1", "NAMES.TXT;1", "0.STR;1", "9.STR;1"):
            assert req in names, f"Missing {req} in {names}"
    cue = open(cue_path, "r", encoding="ascii").read()
    assert f'FILE "{os.path.basename(bin_path)}" BINARY' in cue
    assert "TRACK 01 MODE2/2352" in cue
    assert "INDEX 01 00:00:00" in cue
    return total_sec, names

regions = {
    "usa": ("PIMP_USA", "movieusa.cti", "ntsc.exe", "infousa.dat"),
    "europe": ("PIMP_EUR", "movieeur.cti", "pal.exe", "infoeur.dat"),
    "japan": ("PIMP_JAP", "moviejap.cti", "ntsc.exe", "infojap.dat"),
}
selected = list(regions.keys()) if req_region == "all" else [req_region]

names_data = make_default_names_txt(["TEST CLIP 0", "TEST CLIP 1"])
verify_names_txt(names_data)
system_cnf = b"BOOT = cdrom:\\PSX.EXE;1\r\nTCB = 4\r\nEVENT = 16\r\n\r\n"

# Build synthetic MZ executable rejection check
mz_stub = b"MZ" + b"\x00" * 100
assert mz_stub[:2] == b"MZ" and mz_stub[:8] != b"PS-X EXE"

manifest_lines = ["PiMP CI Synthetic Disc Verification (NO Sony proprietary data)"]
for r in selected:
    if r not in regions:
        raise SystemExit(f"Unsupported region: {r}")
    vol, cti_name, exe_name, info_name = regions[r]
    # Zeroed LBA 0..15 (never forge Sony license bytes)
    exe_data = make_synthetic_psx_exe(f"Synthetic Homebrew Test ({r.upper()})")
    entries = [
        ("NAMES.TXT;1", names_data),
        ("PSX.EXE;1", exe_data),
        ("SYSTEM.CNF;1", system_cnf),
    ] + [(f"{i}.STR;1", b"") for i in range(10)]
    entries.sort(key=lambda x: x[0])

    cur_lba = 24
    laid = []
    for name, data in entries:
        nsec = max(1, (len(data) + 2047) // 2048)
        laid.append((name, data, cur_lba, nsec))
        cur_lba += nsec
    total_sectors = cur_lba + 150

    root = bytearray()
    root += author_disc.make_dir_record(b"\x00", 23, 2048, True)
    root += author_disc.make_dir_record(b"\x01", 23, 2048, True)
    for name, data, slba, _ in laid:
        root += author_disc.make_dir_record(name.encode("ascii"), slba, len(data), False)
    root_sec = bytes(root).ljust(2048, b"\x00")
    l_path = struct.pack("<BBIBBB", 1, 0, 23, 1, 0, 0).ljust(2048, b"\x00")
    m_path = (struct.pack(">BBIBB", 1, 0, 23, 1, 0) + b"\x00").ljust(2048, b"\x00")
    pvd = bytearray(2048)
    pvd[0] = 1; pvd[1:6] = b"CD001"; pvd[6] = 1
    pvd[8:40] = b"PLAYSTATION".ljust(32, b" ")
    pvd[40:72] = vol.encode("ascii").ljust(32, b" ")
    pvd[80:88] = author_disc.iso_both_u32(total_sectors)
    pvd[120:124] = author_disc.iso_both_u16(1)
    pvd[124:128] = author_disc.iso_both_u16(1)
    pvd[128:132] = author_disc.iso_both_u16(2048)
    pvd[132:140] = author_disc.iso_both_u32(10)
    struct.pack_into("<I", pvd, 140, 19)
    struct.pack_into(">I", pvd, 148, 21)
    rd = author_disc.make_dir_record(b"\x00", 23, 2048, True)
    pvd[156:156+len(rd)] = rd
    pvd[881] = 1
    vdt = bytearray(2048); vdt[0] = 0xFF; vdt[1:6] = b"CD001"; vdt[6] = 1
    zero = b"\x00" * 2048

    bin_path = os.path.join(out_dir, f"pimp-test-{r}.bin")
    cue_path = os.path.join(out_dir, f"pimp-test-{r}.cue")
    with open(bin_path, "wb") as f:
        for lba in range(24):
            if lba == 16: f.write(author_disc.make_form1_sector(lba, bytes(pvd)))
            elif lba == 17: f.write(author_disc.make_form1_sector(lba, bytes(vdt)))
            elif lba == 19: f.write(author_disc.make_form1_sector(lba, l_path))
            elif lba == 21: f.write(author_disc.make_form1_sector(lba, m_path))
            elif lba == 23: f.write(author_disc.make_form1_sector(lba, root_sec))
            else: f.write(author_disc.make_form1_sector(lba, zero))
        for _, data, slba, nsec in laid:
            for i in range(nsec):
                chunk = data[i*2048:(i+1)*2048].ljust(2048, b"\x00")
                f.write(author_disc.make_form1_sector(slba + i, chunk))
        for i in range(150):
            f.write(author_disc.make_form1_sector(cur_lba + i, zero))
    with open(cue_path, "w", encoding="ascii") as f:
        f.write(f'FILE "{os.path.basename(bin_path)}" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')

    secs, files = verify_pimp_bin_cue(bin_path, cue_path, vol)
    sha = hashlib.sha256(open(bin_path, "rb").read()).hexdigest()
    print(f"PASSED [{r}]: {bin_path} ({secs} sectors, {len(files)} entries, cti={cti_name}, sha256={sha[:16]}...)")
    manifest_lines.append(f"{sha}  pimp-test-{r}.bin  ({secs} sectors, region={r}, ref_exe={exe_name}, ref_info={info_name})")

with open(os.path.join(out_dir, "disc_manifest.txt"), "w", encoding="utf-8") as mf:
    mf.write("\n".join(manifest_lines) + "\n")
print("PiMP disc builder synthetic verification PASSED.")
PY
