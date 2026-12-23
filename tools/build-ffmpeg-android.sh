#!/usr/bin/env bash
set -euo pipefail

# Compatibility wrapper delegating to the authoritative build script under scripts/.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

if [ "$#" -lt 1 ]; then
    exec "${REPO_ROOT}/scripts/build-ffmpeg-android.sh" --help
fi

case "$1" in
    --*)
        exec "${REPO_ROOT}/scripts/build-ffmpeg-android.sh" "$@"
        ;;
    *)
        exec "${REPO_ROOT}/scripts/build-ffmpeg-android.sh" --abi "$@"
        ;;
esac
