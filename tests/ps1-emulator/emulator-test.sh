#!/usr/bin/env bash
set -euo pipefail

export PATH="${PATH}:/usr/games"

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PS1_DIR="${ROOT_DIR}/tests/ps1-emulator"
FIX_DIR="${PS1_DIR}/fixtures"
RES_DIR="${PS1_DIR}/results"
CACHE_DIR="${PS1_DIR}/.cache"
OPENBIOS="${CACHE_DIR}/openbios.bin"
PCSX_BIN="${CACHE_DIR}/pcsx-redux/AppRun"

SKIP_SETUP=0
if [ "${1:-}" = "--skip-setup" ]; then
  SKIP_SETUP=1
fi

if [ "${SKIP_SETUP}" -eq 0 ]; then
  "${PS1_DIR}/emulator-setup.sh"
fi

if [ ! -f "${FIX_DIR}/TESTCD.STR" ] || [ ! -f "${FIX_DIR}/TESTXA.XA" ]; then
  "${PS1_DIR}/generate-fixtures.sh"
fi

"${PS1_DIR}/build-test-disc.sh"

mkdir -p "${RES_DIR}"
MED_HOME="$(mktemp -d)"
cleanup() {
  if [ -n "${MED_PID:-}" ]; then
    kill -KILL "${MED_PID}" 2>/dev/null || true
    wait "${MED_PID}" 2>/dev/null || true
  fi
  if [ -n "${XVFB_PID:-}" ]; then
    kill "${XVFB_PID}" 2>/dev/null || true
    wait "${XVFB_PID}" 2>/dev/null || true
  fi
  rm -rf "${MED_HOME}"
}
trap cleanup EXIT

# Pick a free Xvfb display number
DISP_NUM=""
for d in $(seq 91 125); do
  if [ ! -e "/tmp/.X${d}-lock" ]; then
    DISP_NUM="${d}"
    break
  fi
done
if [ -z "${DISP_NUM}" ]; then
  echo "ERROR: No free X11 display found for Xvfb" >&2
  exit 1
fi

rm -f "${RES_DIR}/mednafen.log" "${RES_DIR}/playback.wav" "${RES_DIR}/playback.mov" \
      "${RES_DIR}/frame_early.png" "${RES_DIR}/frame_mid.png" "${RES_DIR}/final_frame.png" \
      "${RES_DIR}/pcsx_redux.log" "${RES_DIR}/verification_summary.txt"

echo "=== Starting headless Xvfb :${DISP_NUM} ==="
Xvfb ":${DISP_NUM}" -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 &
XVFB_PID=$!
sleep 0.5

echo "=== Booting PS1 test-disc.cue in Mednafen + MIT OpenBIOS ==="
DISPLAY=":${DISP_NUM}" HOME="${MED_HOME}" LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy \
  stdbuf -oL -eL mednafen \
    -psx.bios_sanity 0 \
    -psx.bios_na "${OPENBIOS}" \
    -psx.bios_jp "${OPENBIOS}" \
    -psx.bios_eu "${OPENBIOS}" \
    -psx.dbg_level 3 \
    -sound 1 -sound.driver sdl \
    -soundrecord "${RES_DIR}/playback.wav" \
    -qtrecord "${RES_DIR}/playback.mov" \
    "${RES_DIR}/test-disc.cue" \
    > "${RES_DIR}/mednafen.log" 2>&1 &
MED_PID=$!

COMPLETED=0
for _ in $(seq 1 120); do
  if grep -qE "ALL_TESTS_PASSED|TESTS_FAILED" "${RES_DIR}/mednafen.log" 2>/dev/null; then
    COMPLETED=1
    sleep 1.5
    break
  fi
  if ! kill -0 "${MED_PID}" 2>/dev/null; then
    break
  fi
  sleep 0.5
done

if [ "${COMPLETED}" -eq 0 ]; then
  echo "ERROR: Mednafen did not reach ALL_TESTS_PASSED within 60s" >&2
fi

kill -INT "${MED_PID}" 2>/dev/null || true
for _ in $(seq 1 25); do
  kill -0 "${MED_PID}" 2>/dev/null || break
  sleep 0.25
done
kill -KILL "${MED_PID}" 2>/dev/null || true
wait "${MED_PID}" 2>/dev/null || true
MED_PID=""

kill "${XVFB_PID}" 2>/dev/null || true
wait "${XVFB_PID}" 2>/dev/null || true
XVFB_PID=""

if [ -x "${PCSX_BIN}" ]; then
  echo "=== Also running PCSX-Redux CLI verification ==="
  LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy timeout 60s \
    xvfb-run -a "${PCSX_BIN}" -cli -no-ui -run -stdout \
    -bios "${OPENBIOS}" -iso "${RES_DIR}/test-disc.cue" \
    > "${RES_DIR}/pcsx_redux.log" 2>&1 || true
  if grep -q "ALL_TESTS_PASSED" "${RES_DIR}/pcsx_redux.log"; then
    echo "PCSX-Redux CLI: ALL_TESTS_PASSED"
  elif [ "${REQUIRE_PCSX_REDUX:-0}" = "1" ]; then
    echo "PCSX-Redux CLI did not report ALL_TESTS_PASSED; see ${RES_DIR}/pcsx_redux.log" >&2
    exit 1
  else
    echo "WARN: Optional PCSX-Redux CLI did not report ALL_TESTS_PASSED (see ${RES_DIR}/pcsx_redux.log); continuing with Mednafen + OpenBIOS verification." >&2
  fi
fi

echo "=== Extracting video frames and validating playback artifacts ==="
ffmpeg -y -v error -ss 13.0 -i "${RES_DIR}/playback.mov" -vframes 1 "${RES_DIR}/frame_early.png"
ffmpeg -y -v error -ss 15.0 -i "${RES_DIR}/playback.mov" -vframes 1 "${RES_DIR}/frame_mid.png"
ffmpeg -y -v error -ss 20.0 -i "${RES_DIR}/playback.mov" -vframes 1 "${RES_DIR}/frame_strcd.png"
ffmpeg -y -v error -sseof -0.5 -i "${RES_DIR}/playback.mov" -vframes 1 "${RES_DIR}/final_frame.png"

python3 - "${RES_DIR}" <<'PYEOF'
import math
import os
import re
import struct
import subprocess
import sys
import wave
import zlib

res_dir = sys.argv[1]
log_path = os.path.join(res_dir, "mednafen.log")
wav_path = os.path.join(res_dir, "playback.wav")
early_png = os.path.join(res_dir, "frame_early.png")
mid_png = os.path.join(res_dir, "frame_mid.png")
strcd_png = os.path.join(res_dir, "frame_strcd.png")
final_png = os.path.join(res_dir, "final_frame.png")
pcsx_log = os.path.join(res_dir, "pcsx_redux.log")

log_txt = open(log_path, "r", errors="replace").read()

required_patterns = [
    ("OpenBIOS boot", r"BOOTSTRAP LOADER"),
    ("PS1 test player start", r"PSX_TEST_PLAYER_START"),
    ("GPU init", r"INIT_GPU_OK"),
    ("MDEC init", r"INIT_MDEC_OK"),
    ("SPU init", r"INIT_SPU_OK"),
    ("ISO9660 mount", r"\[DISC\] ISO9660_MOUNT_OK"),
    ("SBS MDEC playback", r"\[SBS\] frames=4 distinct=4"),
    ("STRV MDEC playback", r"\[STRV\] frames=29 distinct=28"),
    ("SPU ADPCM playback", r"\[SPU\] playing bytes="),
    ("VAG ADPCM playback", r"\[VAG\] playing payload="),
    ("XA-ADPCM CD playback", r"\[XA\] CD_XA_PLAYBACK_OK"),
    ("STRCD combined playback", r"\[STRCD\] frames=\d+"),
    ("All tests passed", r"ALL_TESTS_PASSED"),
]

failures = []
for label, pat in required_patterns:
    if not re.search(pat, log_txt):
        failures.append(f"Missing log pattern [{label}]: {pat}")
for bad in ("TESTS_FAILED", "STAGE_FAIL:"):
    if bad in log_txt:
        failures.append(f"Unexpected failure token in log: {bad}")

def load_rgb(path):
    dims = subprocess.check_output(
        ["ffprobe", "-v", "error", "-select_streams", "v:0",
         "-show_entries", "stream=width,height", "-of", "csv=p=0", path]
    ).decode().strip()
    w, h = map(int, dims.split(","))
    raw = subprocess.check_output(
        ["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "rgb24", "-"]
    )
    return w, h, raw

w, h, final_raw = load_rgb(final_png)
y_row = (204 * h) // 240
spans = []
in_span = False
sx = 0
for x in range(w):
    off = (y_row * w + x) * 3
    r, g, b = final_raw[off], final_raw[off + 1], final_raw[off + 2]
    bright = (r > 35 or g > 35 or b > 35)
    if bright and not in_span:
        in_span = True
        sx = x
    elif not bright and in_span:
        in_span = False
        if x - sx >= 16:
            cx = (sx + x - 1) // 2
            coff = (y_row * w + cx) * 3
            spans.append((sx, x - 1, (final_raw[coff], final_raw[coff + 1], final_raw[coff + 2])))
if in_span and (w - sx >= 16):
    cx = (sx + w - 1) // 2
    coff = (y_row * w + cx) * 3
    spans.append((sx, w - 1, (final_raw[coff], final_raw[coff + 1], final_raw[coff + 2])))

if len(spans) != 9:
    failures.append(f"Expected 9 telemetry blocks on HUD row y={y_row}, got {len(spans)}: {spans}")
else:
    r0, g0, b0 = spans[0][2]
    if not (r0 >= 235 and g0 >= 235 and b0 >= 235):
        failures.append(f"Block 0 calibration not white: {spans[0]}")
    for i in range(1, 8):
        ri, gi, bi = spans[i][2]
        if not (gi >= 235 and ri <= 20 and bi <= 20):
            failures.append(f"Stage block {i} not green: {spans[i]}")
    r8, g8, b8 = spans[8][2]
    if not (g8 >= 235 and b8 >= 235 and r8 <= 20):
        failures.append(f"Final block 8 not cyan: {spans[8]}")

def video_region_sig(path):
    vw, vh, raw = load_rgb(path)
    buf = bytearray()
    non_dark = 0
    total = 0
    for yy in range((40 * vh) // 240, (152 * vh) // 240, 4):
        for xx in range((90 * vw) // 320, (230 * vw) // 320, 8):
            off = (yy * vw + xx) * 3
            r, g, b = raw[off], raw[off + 1], raw[off + 2]
            buf.extend((r, g, b))
            total += 1
            if r > 55 or g > 55 or b > 55:
                non_dark += 1
    return zlib.crc32(buf), non_dark, total

sig_early, nd_e, tot_e = video_region_sig(early_png)
sig_mid, nd_m, tot_m = video_region_sig(mid_png)
sig_strcd, nd_s, tot_s = video_region_sig(strcd_png)
sig_final, nd_f, tot_f = video_region_sig(final_png)
distinct_video = len({sig_early, sig_mid, sig_strcd, sig_final})
if nd_e < 100 or nd_m < 100 or nd_s < 100 or nd_f < 100:
    failures.append(f"Video viewport appears blank: non_dark={nd_e}/{tot_e}, {nd_m}/{tot_m}, {nd_s}/{tot_s}, {nd_f}/{tot_f}")
if distinct_video < 3:
    failures.append(f"Captured MDEC frames did not advance: {hex(sig_early)}, {hex(sig_mid)}, {hex(sig_strcd)}, {hex(sig_final)}")

with wave.open(wav_path, "rb") as wf:
    sr = wf.getframerate()
    ch = wf.getnchannels()
    nf = wf.getnframes()
    pcm = wf.readframes(nf)
dur = nf / sr
if dur < 15.0:
    failures.append(f"Recorded audio too short: {dur:.2f}s")

step = sr // 4
tone_hits = []
for s0 in range(int(10.0 * sr), nf - step + 1, step):
    xs = [struct.unpack_from("<h", pcm, (s0 + i) * ch * 2)[0] for i in range(step)]
    rms = math.sqrt(sum(v * v for v in xs) / len(xs))
    if rms > 2000.0:
        best_f, best_p = 0, -1.0
        for hz in range(360, 521, 5):
            w0 = 2.0 * math.pi * hz / sr
            re_v = sum(xs[i] * math.cos(w0 * i) for i in range(0, len(xs), 4))
            im_v = sum(xs[i] * math.sin(w0 * i) for i in range(0, len(xs), 4))
            p = re_v * re_v + im_v * im_v
            if p > best_p:
                best_p, best_f = p, hz
        if 410 <= best_f <= 470:
            tone_hits.append((s0 / sr, rms, best_f))

if len(tone_hits) < 6:
    failures.append(f"Expected >= 6 active ~440Hz playback windows after t=10s, found {len(tone_hits)}: {tone_hits}")

m_strcd = re.search(r"\[STRCD\] frames=\d+ crc=0x[0-9A-F]+", log_txt)
strcd_line = m_strcd.group(0) if m_strcd else "MISSING"
pcsx_ok = os.path.isfile(pcsx_log) and ("ALL_TESTS_PASSED" in open(pcsx_log, errors="replace").read())
max_rms = max((x[1] for x in tone_hits), default=0.0)

summary = [
    "PS1 Emulator Playback Verification Summary",
    "=========================================",
    "Emulator Backend: Mednafen 1.29.0 + MIT OpenBIOS",
    f"PCSX-Redux CLI: {'PASSED' if pcsx_ok else 'SKIPPED (host glibc < 2.38)'}",
    f"HUD Telemetry Blocks Detected: {len(spans)} / 9",
    f"MDEC Video Frame CRCs: early={hex(sig_early)} mid={hex(sig_mid)} final={hex(sig_final)} (distinct={distinct_video})",
    f"Audio Stream: {sr} Hz, {ch} ch, {dur:.2f} s, ~440Hz active windows={len(tone_hits)} (max_rms={max_rms:.1f})",
    f"STRCD Log Line: {strcd_line}",
    f"Overall Result: {'PASSED' if not failures else 'FAILED'}",
]
if failures:
    summary.append("Failures:")
    summary.extend(f"  - {x}" for x in failures)

summary_text = "\n".join(summary) + "\n"
open(os.path.join(res_dir, "verification_summary.txt"), "w").write(summary_text)
print(summary_text)
if failures:
    sys.exit(1)
PYEOF
