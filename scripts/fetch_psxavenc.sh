#!/usr/bin/env bash
set -euo pipefail

REPO_URL="https://github.com/John-Spier/psxavenc-adp.git"
PINNED_COMMIT="d014a2f322238f31ae46304f37f6dc69241372a6"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
DEST_DIR="${1:-${REPO_ROOT}/third_party/psxavenc-adp}"

REQUIRED_FILES=(
  "LICENSE"
  "README.md"
  "meson.build"
  ".github/scripts/build.sh"
  "libpsxav/adpcm.c"
  "libpsxav/cdrom.c"
  "libpsxav/libpsxav.h"
  "psxavenc/args.c"
  "psxavenc/args.h"
  "psxavenc/decoding.c"
  "psxavenc/decoding.h"
  "psxavenc/filefmt.c"
  "psxavenc/filefmt.h"
  "psxavenc/main.c"
  "psxavenc/mdec.c"
  "psxavenc/mdec.h"
)

verify_checksums() {
  local target_dir="$1"
  for f in "${REQUIRED_FILES[@]}"; do
    if [ ! -f "${target_dir}/${f}" ]; then
      echo "ERROR: Missing required file in ${target_dir}: ${f}" >&2
      exit 1
    fi
  done
  (
    cd "${target_dir}"
    sha256sum -c <<'EOF'
2ddfd918bdb56267df95e15e92a82e909ab6ef6156eef85d0a1a79f0fedd3431  LICENSE
6de1974610855f484baf95c5b041c8c104250bffbb6e4fc1d009679a3afcf101  README.md
f2925c199d8dec0d9c3df9ffe1dcb50ddf4c3bff27cdaa143b8fc1c81a029b3b  meson.build
15e3ac993a6e87bce44d63b91f6df9e95bc07baf43c6854c897b146d476f08ed  .github/scripts/build.sh
073c1481d51d507e3659538e5a88c6531645c3a24dc75410d87a511dd52771b9  libpsxav/adpcm.c
fd9b7965547c2a600013ee36b07f7e66fd48973f19e84bd0aca1a664de5097b5  libpsxav/cdrom.c
ea004b786f039e43cb91fe3401924c34219de6505da662ebb171401e88a6cd2c  libpsxav/libpsxav.h
52741b315f4e860cb4250041946e7a844789b361f93d362f666b43683664a2da  psxavenc/args.c
65ce1c4ac507fb7926fc9ccb11275d4d51ce025162a13e0c5c8c2178d201cfbe  psxavenc/args.h
a3886ffa74ad0e3256ede111451e25735c0f0ef4f18996cb1e8c98d58cf78f79  psxavenc/decoding.c
86346a4804aed2e898e40b53fe8dfce232674c14fbbba480c9d9d58ecc634c2c  psxavenc/decoding.h
74e92985ce99f7c265e0d6568904cc5cef8c361bd641b7889d3924d277709189  psxavenc/filefmt.c
51b859584866bc3cbcae35db026dac0aa93c3c6c81cca67d2a14751a79be6ab7  psxavenc/filefmt.h
8bd787affd2479469ba2e90aefecbba759c6fedee3b1ef8ab0e21b6d6e4906e5  psxavenc/main.c
22effd792a69ae7e8dc319b61c0fef8bdc1dbc69e82c6fe69a2317aeb3f38e14  psxavenc/mdec.c
b08819e63fb65a6995cfcb1d6c14ce9980c160eabd36d7d5051ab79b2c122de4  psxavenc/mdec.h
EOF
  )
}

if [ "${1:-}" = "--verify" ]; then
  TARGET_DIR="${2:-${REPO_ROOT}/third_party/psxavenc-adp}"
  verify_checksums "${TARGET_DIR}"
  echo "Verified existing psxavenc-adp snapshot in ${TARGET_DIR} (commit ${PINNED_COMMIT})"
  exit 0
fi

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT

echo "Cloning ${REPO_URL}..."
git clone "${REPO_URL}" "${TMP_DIR}/src"
git -C "${TMP_DIR}/src" checkout "${PINNED_COMMIT}"

ACTUAL_COMMIT="$(git -C "${TMP_DIR}/src" rev-parse HEAD)"
if [ "${ACTUAL_COMMIT}" != "${PINNED_COMMIT}" ]; then
  echo "ERROR: Commit mismatch! Expected ${PINNED_COMMIT}, got ${ACTUAL_COMMIT}" >&2
  exit 1
fi

verify_checksums "${TMP_DIR}/src"

rm -rf "${DEST_DIR}"
mkdir -p "${DEST_DIR}"
cp -a "${TMP_DIR}/src/." "${DEST_DIR}/"
rm -rf "${DEST_DIR}/.git"

echo "Successfully fetched and verified psxavenc-adp @ ${ACTUAL_COMMIT} into ${DEST_DIR}"
