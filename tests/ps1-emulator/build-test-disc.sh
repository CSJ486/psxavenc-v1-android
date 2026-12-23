#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PS1_DIR="${ROOT_DIR}/tests/ps1-emulator"
FIX_DIR="${PS1_DIR}/fixtures"
RES_DIR="${PS1_DIR}/results"

mkdir -p "${RES_DIR}"

if [ ! -f "${FIX_DIR}/TESTCD.STR" ] || [ ! -f "${FIX_DIR}/TESTXA.XA" ]; then
  echo "Fixtures missing; running generate-fixtures.sh..."
  "${PS1_DIR}/generate-fixtures.sh"
fi

echo "=== Building PS1 test player executable (PLAYER.EXE) ==="
make -C "${PS1_DIR}/test-player" clean all

echo "=== Authoring bootable Mode 2 CUE/BIN disc ==="
python3 "${PS1_DIR}/author_disc.py" \
  "${PS1_DIR}/test-player/PLAYER.EXE" \
  "${FIX_DIR}" \
  "${RES_DIR}/test-disc.bin" \
  "${RES_DIR}/test-disc.cue"
