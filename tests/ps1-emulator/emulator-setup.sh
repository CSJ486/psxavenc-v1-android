#!/usr/bin/env bash
set -euo pipefail

export PATH="${PATH}:/usr/games"

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PS1_DIR="${ROOT_DIR}/tests/ps1-emulator"
CACHE_DIR="${PS1_DIR}/.cache"
OPENBIOS_PATH="${CACHE_DIR}/openbios.bin"
PCSX_APPDIR="${CACHE_DIR}/pcsx-redux"

mkdir -p "${CACHE_DIR}"

SUDO=""
if [ "$(id -u)" -ne 0 ] && command -v sudo >/dev/null 2>&1; then
  SUDO="sudo"
fi

MISSING_PKGS=()
command -v mednafen >/dev/null 2>&1 || MISSING_PKGS+=(mednafen)
command -v xvfb-run >/dev/null 2>&1 || MISSING_PKGS+=(xvfb)
command -v ffmpeg >/dev/null 2>&1 || MISSING_PKGS+=(ffmpeg)
MIPSEL_GCC="$(command -v mipsel-linux-gnu-gcc || command -v mipsel-linux-gnu-gcc-14 || command -v mipsel-linux-gnu-gcc-12 || true)"
if [ -z "${MIPSEL_GCC}" ]; then
  if apt-cache policy gcc-mipsel-linux-gnu 2>/dev/null | grep -E "Candidate:\s+[^(\s]" >/dev/null; then
    MISSING_PKGS+=(gcc-mipsel-linux-gnu)
  else
    MISSING_PKGS+=(gcc-14-mipsel-linux-gnu binutils-mipsel-linux-gnu)
  fi
fi
command -v make >/dev/null 2>&1 || MISSING_PKGS+=(make)
command -v python3 >/dev/null 2>&1 || MISSING_PKGS+=(python3)
command -v curl >/dev/null 2>&1 || MISSING_PKGS+=(curl)
command -v unzip >/dev/null 2>&1 || MISSING_PKGS+=(unzip)
if ! dpkg-query -W -f='${Status}' libgl1-mesa-dri 2>/dev/null | grep -q "install ok installed"; then
  MISSING_PKGS+=(libgl1-mesa-dri)
fi
if ! command -v pkg-config >/dev/null 2>&1 || \
   ! pkg-config --exists libavformat libavcodec libavutil libswresample libswscale >/dev/null 2>&1; then
  command -v pkg-config >/dev/null 2>&1 || MISSING_PKGS+=(pkg-config)
  MISSING_PKGS+=(libavformat-dev libavcodec-dev libavutil-dev libswresample-dev libswscale-dev)
fi

if [ "${#MISSING_PKGS[@]}" -gt 0 ]; then
  echo "Installing missing PS1 emulator/toolchain dependencies: ${MISSING_PKGS[*]}"
  APT_OPTS=(-o Acquire::Retries=3 -o Acquire::ForceIPv4=true -o Acquire::http::Timeout=20 -o Acquire::https::Timeout=20)
  if ! timeout 120 ${SUDO} apt-get "${APT_OPTS[@]}" update -qq; then
    ${SUDO} sed -i 's|https\?://azure\.archive\.ubuntu\.com/ubuntu|http://archive.ubuntu.com/ubuntu|g' \
      /etc/apt/apt-mirrors.txt /etc/apt/sources.list /etc/apt/sources.list.d/*.list /etc/apt/sources.list.d/*.sources 2>/dev/null || true
    ${SUDO} apt-get "${APT_OPTS[@]}" update -qq
  fi
  if ! timeout 300 env DEBIAN_FRONTEND=noninteractive ${SUDO} apt-get "${APT_OPTS[@]}" install -y --no-install-recommends -qq "${MISSING_PKGS[@]}"; then
    ${SUDO} dpkg --configure -a 2>/dev/null || true
    ${SUDO} sed -i 's|https\?://azure\.archive\.ubuntu\.com/ubuntu|http://archive.ubuntu.com/ubuntu|g' \
      /etc/apt/apt-mirrors.txt /etc/apt/sources.list /etc/apt/sources.list.d/*.list /etc/apt/sources.list.d/*.sources 2>/dev/null || true
    ${SUDO} apt-get "${APT_OPTS[@]}" update -qq
    DEBIAN_FRONTEND=noninteractive ${SUDO} apt-get "${APT_OPTS[@]}" install -y --no-install-recommends -qq "${MISSING_PKGS[@]}"
  fi
fi

MIPSEL_GCC="$(command -v mipsel-linux-gnu-gcc || command -v mipsel-linux-gnu-gcc-14 || command -v mipsel-linux-gnu-gcc-12)"
echo "Verified Mednafen: $(command -v mednafen)"
mednafen --version 2>/dev/null | head -n 2 || true
echo "Verified MIPS cross-compiler: $(${MIPSEL_GCC} --version | head -n 1)"
echo "Verified FFmpeg: $(ffmpeg -version | head -n 1)"

# Obtain official MIT-licensed PCSX-Redux OpenBIOS (never copyrighted Sony BIOS)
GLIBC_VER="$(ldd --version 2>/dev/null | head -n 1 | grep -oE '[0-9]+\.[0-9]+$' || echo '0.0')"
echo "Detected host glibc: ${GLIBC_VER}"

NEED_PCSX_EXTRACT=0
if [ ! -f "${OPENBIOS_PATH}" ] || [ "$(wc -c < "${OPENBIOS_PATH}")" -ne 524288 ]; then
  if [ -f "/tmp/pcsx-redux-test/squashfs-root/usr/share/pcsx-redux/resources/openbios.bin" ]; then
    cp "/tmp/pcsx-redux-test/squashfs-root/usr/share/pcsx-redux/resources/openbios.bin" "${OPENBIOS_PATH}"
  else
    NEED_PCSX_EXTRACT=1
  fi
fi

# Also prepare extracted PCSX-Redux AppImage if host glibc >= 2.38 (e.g., Ubuntu 24.04 CI runners)
GLIBC_OK="$(python3 -c '
v = tuple(int(x) for x in "'"${GLIBC_VER}"'".split(".")[:2])
print(1 if v >= (2, 38) else 0)
')"
if [ "${GLIBC_OK}" -eq 1 ] && [ ! -x "${PCSX_APPDIR}/AppRun" ]; then
  NEED_PCSX_EXTRACT=1
fi

if [ "${NEED_PCSX_EXTRACT}" -eq 1 ]; then
  echo "Fetching official PCSX-Redux dev-linux-x64 package (for MIT OpenBIOS / emulator)..."
  TMP_WORK="$(mktemp -d)"
  trap 'rm -rf "${TMP_WORK}"' EXIT
  BASE_MANIFEST_URL="https://distrib.app/storage/manifests/pcsx-redux/dev-linux-x64"
  DL_URL=""
  CATALOG_JSON=""
  if CATALOG_JSON="$(curl -fsSL --retry 3 --connect-timeout 20 "${BASE_MANIFEST_URL}/manifest.json")"; then
    BUILD_IDS="$(printf '%s' "${CATALOG_JSON}" | python3 -c '
import json, sys
catalog = json.load(sys.stdin)
builds = catalog.get("builds", [])
builds.sort(key=lambda b: (int(b.get("createdAt", 0)), int(b.get("id", 0))), reverse=True)
for item in builds[:5]:
    bid = item.get("id")
    if bid is not None:
        print(bid)
')"
    for BID in ${BUILD_IDS}; do
      if BUILD_META="$(curl -fsSL --retry 2 --connect-timeout 20 "${BASE_MANIFEST_URL}/manifest-${BID}.json")"; then
        RESOLVED_PATH="$(printf '%s' "${BUILD_META}" | python3 -c '
import json, sys
meta = json.load(sys.stdin)
print(meta.get("path", ""))
')"
        if [ -n "${RESOLVED_PATH}" ]; then
          if [[ "${RESOLVED_PATH}" == http* ]]; then
            DL_URL="${RESOLVED_PATH}"
          else
            DL_URL="https://distrib.app${RESOLVED_PATH}"
          fi
          break
        fi
      else
        echo "WARN: Failed to fetch ${BASE_MANIFEST_URL}/manifest-${BID}.json" >&2
      fi
    done
  else
    echo "WARN: Failed to fetch catalog ${BASE_MANIFEST_URL}/manifest.json" >&2
  fi

  if [ -z "${DL_URL}" ]; then
    echo "WARN: Could not resolve PCSX-Redux download URL from ${BASE_MANIFEST_URL}/manifest.json" >&2
  else
    echo "Downloading ${DL_URL} ..."
    if curl -fsSL --retry 3 --connect-timeout 20 "${DL_URL}" -o "${TMP_WORK}/pcsx-redux.zip" && \
       unzip -q -o "${TMP_WORK}/pcsx-redux.zip" -d "${TMP_WORK}"; then
      APPIMAGE="$(find "${TMP_WORK}" -maxdepth 2 -name '*PCSX-Redux*.AppImage' | head -n 1 || true)"
      if [ -n "${APPIMAGE}" ]; then
        chmod +x "${APPIMAGE}"
        if (cd "${TMP_WORK}" && "${APPIMAGE}" --appimage-extract >/dev/null 2>&1); then
          EXTRACTED_OPENBIOS="$(find "${TMP_WORK}/squashfs-root" -name 'openbios.bin' | head -n 1 || true)"
          if [ -n "${EXTRACTED_OPENBIOS}" ]; then
            cp "${EXTRACTED_OPENBIOS}" "${OPENBIOS_PATH}"
          fi
          if [ "${GLIBC_OK}" -eq 1 ] && [ -x "${TMP_WORK}/squashfs-root/AppRun" ]; then
            rm -rf "${PCSX_APPDIR}"
            mv "${TMP_WORK}/squashfs-root" "${PCSX_APPDIR}"
          fi
        else
          echo "WARN: Failed to extract PCSX-Redux AppImage." >&2
        fi
      else
        echo "WARN: PCSX-Redux AppImage not found inside downloaded archive." >&2
      fi
    else
      echo "WARN: Could not download optional PCSX-Redux package from ${DL_URL}." >&2
    fi
  fi
fi

if [ ! -f "${OPENBIOS_PATH}" ] || [ "$(wc -c < "${OPENBIOS_PATH}")" -ne 524288 ]; then
  echo "ERROR: OpenBIOS missing or invalid at ${OPENBIOS_PATH}" >&2
  exit 1
fi

echo "OpenBIOS ready: ${OPENBIOS_PATH} ($(sha256sum "${OPENBIOS_PATH}" | awk '{print $1}'))"
if [ -x "${PCSX_APPDIR}/AppRun" ]; then
  echo "PCSX-Redux ready (glibc ${GLIBC_VER} >= 2.38): ${PCSX_APPDIR}/AppRun"
elif [ "${GLIBC_OK}" -eq 1 ]; then
  echo "PCSX-Redux unavailable on host (glibc ${GLIBC_VER} >= 2.38); using Mednafen + OpenBIOS."
else
  echo "PCSX-Redux skipped on host (glibc ${GLIBC_VER} < 2.38 requires >= 2.38); using Mednafen + OpenBIOS."
fi
