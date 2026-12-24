#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../../../../.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build-preview-test"

mkdir -p "${BUILD_DIR}"

echo "=== Compiling PSX Preview Native C Unit Test Suite (ASan + UBSan) ==="

FFMPEG_CFLAGS=""
FFMPEG_LIBS=""
if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists libavformat libavcodec libavutil libswresample; then
  FFMPEG_CFLAGS="$(pkg-config --cflags libavformat libavcodec libavutil libswresample libswscale)"
  FFMPEG_LIBS="$(pkg-config --libs libavformat libavcodec libavutil libswresample libswscale)"
fi

CC="${CC:-gcc}"
if ! command -v "${CC}" >/dev/null 2>&1; then
  CC="clang"
fi

if ! command -v "${CC}" >/dev/null 2>&1; then
  echo "Neither gcc nor clang found on host; cannot compile preview_queue_test on this machine."
  echo "This test is executed automatically in GitHub Actions CI (host-sanitizers job)."
  exit 0
fi

"${CC}" -std=c11 -O1 -g -D_POSIX_C_SOURCE=200809L -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
  -Wall -Wextra \
  -I"${SCRIPT_DIR}/include" \
  -I"${ROOT_DIR}/app/src/main/cpp/android" \
  -I"${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/libpsxav" \
  -I"${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/psxavenc" \
  ${FFMPEG_CFLAGS} \
  "${SCRIPT_DIR}/preview_queue_test.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_preview.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_preview_ff.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_psxdec.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_log.c" \
  "${ROOT_DIR}/app/src/main/cpp/android/psxavenc_avio.c" \
  "${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/libpsxav/cdrom.c" \
  "${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/libpsxav/adpcm.c" \
  "${ROOT_DIR}/app/src/main/cpp/psxavenc-adp/psxavenc/mdec.c" \
  ${FFMPEG_LIBS} -lm \
  -o "${BUILD_DIR}/preview_queue_test"

echo "=== Executing Preview Native C Unit Tests ==="
"${BUILD_DIR}/preview_queue_test"
echo "=== Preview Native C Unit Tests Finished Successfully ==="
