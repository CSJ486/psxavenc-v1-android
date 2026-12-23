#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
FIX_DIR="${ROOT_DIR}/tests/ps1-emulator/fixtures"
RES_DIR="${ROOT_DIR}/tests/ps1-emulator/results"
BUILD_HOST="${ROOT_DIR}/build-host"

mkdir -p "${FIX_DIR}" "${RES_DIR}" "${BUILD_HOST}"

echo "=== Building host encoder/verifier/converter CLI (ASan + UBSan + LSan) ==="
printf '#define PSXAVENC_VERSION "0.3.2-d014a2f"\n' > "${BUILD_HOST}/host_config.h"
cc -std=c11 -O1 -g -fsanitize=address,undefined -D_POSIX_C_SOURCE=201112L -ffast-math \
  -I"${BUILD_HOST}" \
  -I"${ROOT_DIR}/app/src/main/cpp/android" \
  -I"${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/libpsxav" \
  -I"${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/psxavenc" \
  $(pkg-config --cflags libavformat libavcodec libavutil libswresample libswscale) \
  "${ROOT_DIR}/app/src/main/cpp/host/psxavenc_host_cli.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_api.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_avio.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_convert.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_log.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_plan.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_psxdec.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_verify.c" \
  "${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/libpsxav/adpcm.c" \
  "${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/libpsxav/cdrom.c" \
  "${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/psxavenc/decoding.c" \
  "${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/psxavenc/filefmt.c" \
  "${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/psxavenc/mdec.c" \
  $(pkg-config --libs libavformat libavcodec libavutil libswresample libswscale) -lm \
  -o "${BUILD_HOST}/psxavenc-host-cli"

echo "=== Generating deterministic synthetic Y4M + WAV + MKV test inputs ==="
python3 - "${FIX_DIR}" <<'PY'
import math, os, struct, sys

fix_dir = sys.argv[1]
w, h, n_frames, fps = 160, 128, 30, 15  # 2.0 seconds @ 15fps

# Moving colored bars YUV420P (distinct Y/U/V per frame so MDEC frame sequence is visibly non-static)
y4m_path = os.path.join(fix_dir, "src_video.y4m")
with open(y4m_path, "wb") as f:
    f.write(f"YUV4MPEG2 W{w} H{h} F{fps}:1 Ip A1:1 C420\n".encode())
    for fr in range(n_frames):
        f.write(b"FRAME\n")
        shift = (fr * 11) % w
        y_plane = bytearray(w * h)
        u_plane = bytearray((w // 2) * (h // 2))
        v_plane = bytearray((w // 2) * (h // 2))
        for y in range(h):
            row_off = y * w
            for x in range(w):
                band = ((x + shift + (y // 2)) // 32) % 4
                if band == 0:
                    y_plane[row_off + x] = 210
                elif band == 1:
                    y_plane[row_off + x] = 150
                elif band == 2:
                    y_plane[row_off + x] = 85
                else:
                    y_plane[row_off + x] = 35
        for y in range(h // 2):
            for x in range(w // 2):
                band = (((x * 2) + shift + y) // 32) % 4
                if band == 0:
                    u_plane[y * (w // 2) + x] = 60
                    v_plane[y * (w // 2) + x] = 220
                elif band == 1:
                    u_plane[y * (w // 2) + x] = 210
                    v_plane[y * (w // 2) + x] = 65
                elif band == 2:
                    u_plane[y * (w // 2) + x] = 90
                    v_plane[y * (w // 2) + x] = 90
                else:
                    u_plane[y * (w // 2) + x] = 180
                    v_plane[y * (w // 2) + x] = 190
        f.write(y_plane)
        f.write(u_plane)
        f.write(v_plane)

# 2.0 seconds 440 Hz stereo 37800 Hz sine WAV (bright clean tone for XA + SPU verification)
sr, ch, dur = 37800, 2, 2
frames = sr * dur
data_sz = frames * ch * 2
wav_path = os.path.join(fix_dir, "src_tone.wav")
with open(wav_path, "wb") as f:
    f.write(b"RIFF" + struct.pack("<I", 36 + data_sz) + b"WAVEfmt ")
    f.write(struct.pack("<IHHIIHH", 16, 1, ch, sr, sr * ch * 2, ch * 2, 16))
    f.write(b"data" + struct.pack("<I", data_sz))
    for i in range(frames):
        s = int(math.sin(2.0 * math.pi * 440.0 * i / sr) * 20000.0)
        f.write(struct.pack("<hh", s, s))
PY

# Combined lossless MKV (rawvideo + pcm_s16le) for STRCD encoding
ffmpeg -y -v error \
  -i "${FIX_DIR}/src_video.y4m" \
  -i "${FIX_DIR}/src_tone.wav" \
  -c:v ffv1 -c:a pcm_s16le -shortest \
  "${FIX_DIR}/src_av.mkv"

CLI="${BUILD_HOST}/psxavenc-host-cli"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"

echo "=== Encoding PSX fixtures with ported native engine ==="
"${CLI}" encode strcd "${FIX_DIR}/src_av.mkv" "${FIX_DIR}/TESTCD.STR" 160 128 15 37800 2
"${CLI}" encode strv  "${FIX_DIR}/src_video.y4m" "${FIX_DIR}/TESTV.STR" 160 128 15
"${CLI}" encode sbs   "${FIX_DIR}/src_video.y4m" "${FIX_DIR}/TESTSBS.BS" 160 128 15
"${CLI}" encode xacd  "${FIX_DIR}/src_tone.wav" "${FIX_DIR}/TESTXA.XA" 160 128 15 37800 2
"${CLI}" encode spu   "${FIX_DIR}/src_tone.wav" "${FIX_DIR}/TESTSPU.SPU" 160 128 15 37800 1
"${CLI}" encode vag   "${FIX_DIR}/src_tone.wav" "${FIX_DIR}/TESTVAG.VAG" 160 128 15 37800 1
"${CLI}" encode adp   "${FIX_DIR}/src_tone.wav" "${FIX_DIR}/TESTADP.ADP" 160 128 15 37800 2

echo "=== Independent structure + MDEC + XA-ADPCM + SPU-ADPCM decode verification ==="
"${CLI}" decode-verify strcd "${FIX_DIR}/TESTCD.STR" 160 128
"${CLI}" decode-verify strv  "${FIX_DIR}/TESTV.STR" 160 128
"${CLI}" decode-verify sbs   "${FIX_DIR}/TESTSBS.BS" 160 128 65536
"${CLI}" decode-verify xacd  "${FIX_DIR}/TESTXA.XA"
"${CLI}" decode-verify spu   "${FIX_DIR}/TESTSPU.SPU"
"${CLI}" decode-verify vag   "${FIX_DIR}/TESTVAG.VAG"
"${CLI}" decode-verify adp   "${FIX_DIR}/TESTADP.ADP"

echo "=== Converter roundtrip (PSX -> MP4/WAV) + ffprobe validation ==="
"${CLI}" convert strcd "${FIX_DIR}/TESTCD.STR" mp4 "${RES_DIR}/conv_strcd.mp4" mpeg4 aac
"${CLI}" convert strv  "${FIX_DIR}/TESTV.STR"  mp4 "${RES_DIR}/conv_strv.mp4"  mpeg4 aac
"${CLI}" convert xacd  "${FIX_DIR}/TESTXA.XA"  wav "${RES_DIR}/conv_xa.wav"
"${CLI}" convert vag   "${FIX_DIR}/TESTVAG.VAG" wav "${RES_DIR}/conv_vag.wav"
"${CLI}" convert adp   "${FIX_DIR}/TESTADP.ADP" wav "${RES_DIR}/conv_adp.wav"

ffprobe -v error -show_entries stream=codec_type,codec_name,width,height,sample_rate -of compact "${RES_DIR}/conv_strcd.mp4"
ffprobe -v error -show_entries stream=codec_type,codec_name,sample_rate,channels -of compact "${RES_DIR}/conv_xa.wav"
ls -lh "${FIX_DIR}"
