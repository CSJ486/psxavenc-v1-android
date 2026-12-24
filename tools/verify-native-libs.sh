#!/usr/bin/env bash
set -euo pipefail

# Validates compiled Android libpsxavenc.so binaries for all 4 ABIs using Android NDK LLVM tools:
#   - llvm-readelf (ELF class, DYN type, machine arch, NEEDED deps, PT_LOAD 16 KB alignment)
#   - llvm-nm      (exported JNI_OnLoad, zero unresolved internal/FFmpeg symbols, Preview/Decoder symbols)
#   - llvm-objdump (dynamic header inspection)
#   - llvm-strings (RegisterNatives JNI class & method identifiers)
#   - sha256sum    (distinctness across ABIs + SHA256SUMS.txt generation)

usage() {
    cat <<'EOF'
Usage: tools/verify-native-libs.sh --stripped-dir <dir> [--unstripped-dir <dir>] [--output-dir <dir>] [--abi <abi>]

Expected layout inside --stripped-dir (and optional --unstripped-dir):
  <dir>/<abi>/libpsxavenc.so
  OR AGP intermediate layout containing <abi>/libpsxavenc.so anywhere beneath <dir>.
EOF
}

STRIPPED_DIR=""
UNSTRIPPED_DIR=""
OUTPUT_DIR=""
ONLY_ABI=""

while [ "$#" -gt 0 ]; do
    case "$1" in
        --stripped-dir) STRIPPED_DIR="$2"; shift 2 ;;
        --unstripped-dir) UNSTRIPPED_DIR="$2"; shift 2 ;;
        --output-dir) OUTPUT_DIR="$2"; shift 2 ;;
        --abi) ONLY_ABI="$2"; shift 2 ;;
        --help|-h) usage; exit 0 ;;
        *) echo "ERROR: Unknown argument '$1'" >&2; usage >&2; exit 2 ;;
    esac
done

if [ -z "${STRIPPED_DIR}" ] || [ ! -d "${STRIPPED_DIR}" ]; then
    echo "ERROR: --stripped-dir must point to an existing directory." >&2
    exit 2
fi

NDK_ROOT="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [ -z "${NDK_ROOT}" ] && [ -n "${ANDROID_SDK_ROOT:-}" ] && [ -d "${ANDROID_SDK_ROOT}/ndk" ]; then
    NDK_ROOT="$(find "${ANDROID_SDK_ROOT}/ndk" -mindepth 1 -maxdepth 1 -type d | sort -V | tail -n 1 || true)"
fi

LLVM_BIN=""
if [ -n "${NDK_ROOT}" ] && [ -d "${NDK_ROOT}/toolchains/llvm/prebuilt/linux-x86_64/bin" ]; then
    LLVM_BIN="${NDK_ROOT}/toolchains/llvm/prebuilt/linux-x86_64/bin"
fi

find_tool() {
    local name="$1"
    if [ -n "${LLVM_BIN}" ] && [ -x "${LLVM_BIN}/${name}" ]; then
        echo "${LLVM_BIN}/${name}"
        return 0
    fi
    command -v "${name}" || true
}

LLVM_READELF="$(find_tool llvm-readelf)"
LLVM_NM="$(find_tool llvm-nm)"
LLVM_OBJDUMP="$(find_tool llvm-objdump)"
LLVM_STRINGS="$(find_tool llvm-strings)"

for req_tool in "${LLVM_READELF}" "${LLVM_NM}" "${LLVM_OBJDUMP}" "${LLVM_STRINGS}"; do
    if [ -z "${req_tool}" ] || [ ! -x "${req_tool}" ]; then
        echo "ERROR: Required Android NDK LLVM tool missing (need llvm-readelf, llvm-nm, llvm-objdump, llvm-strings). Set ANDROID_NDK_HOME." >&2
        exit 1
    fi
done

if [ -n "${ONLY_ABI}" ]; then
    ABIS=("${ONLY_ABI}")
else
    ABIS=(armeabi-v7a arm64-v8a x86 x86_64)
fi

expected_class() {
    case "$1" in
        armeabi-v7a|x86) echo "ELF32" ;;
        arm64-v8a|x86_64) echo "ELF64" ;;
    esac
}

expected_machine() {
    case "$1" in
        armeabi-v7a) echo "ARM" ;;
        arm64-v8a) echo "AArch64" ;;
        x86) echo "Intel 80386" ;;
        x86_64) echo "Advanced Micro Devices X86-64" ;;
    esac
}

find_so() {
    local base="$1"
    local abi="$2"
    if [ -f "${base}/${abi}/libpsxavenc.so" ]; then
        echo "${base}/${abi}/libpsxavenc.so"
        return 0
    fi
    find "${base}" -type f -path "*/${abi}/libpsxavenc.so" | head -n 1 || true
}

ALLOWED_NEEDED_REGEX='^(liblog\.so|libandroid\.so|libEGL\.so|libGLESv2\.so|libz\.so|libm\.so|libc\.so|libdl\.so)$'
REQUIRED_JNI_STRINGS=(
    "com/csj486/psxencoderandroidv1/nativebridge/NativePsxAvEnc"
    "nativeGetBuildInfoJson"
    "nativeGetConverterCapsJson"
    "nativeEncodeFd"
    "nativeConvertFd"
    "nativeVerifyFd"
    "nativeCreatePreview"
    "nativeOpenPreview"
    "nativeStartPreview"
    "nativePausePreview"
    "nativeResumePreview"
    "nativeStopPreview"
    "nativeSeekPreview"
    "nativeReadPreviewAudio"
    "nativeSetPreviewSurface"
    "nativeGetPreviewStatistics"
    "nativeReleasePreview"
)
REQUIRED_INTERNAL_SYMBOLS=(
    "psx_preview_create"
    "psx_preview_destroy"
    "psx_preview_open_fd"
    "psx_preview_start"
    "psx_preview_pause"
    "psx_preview_resume"
    "psx_preview_stop"
    "psx_preview_seek"
    "psx_preview_cancel"
    "psx_preview_read_audio_pcm"
    "psx_gl_render_yuv420p"
    "psxdec_mdec_decode_bs_to_yuv420p"
    "psxdec_xa_decode_payload"
    "psxdec_spu_decode_block"
    "psxavenc_run_fd"
    "psxavenc_verify_fd"
    "psxavenc_convert_fd"
)

if [ -n "${OUTPUT_DIR}" ]; then
    mkdir -p "${OUTPUT_DIR}"
    REPORT_FILE="${OUTPUT_DIR}/VALIDATION_REPORT.txt"
    SHA_FILE="${OUTPUT_DIR}/SHA256SUMS.txt"
else
    REPORT_FILE="$(mktemp)"
    SHA_FILE="$(mktemp)"
fi
: > "${REPORT_FILE}"
: > "${SHA_FILE}"

{
    echo "PSX/PS1 Video Encoder & Converter — Native Library Validation Report"
    echo "NDK LLVM tools: ${LLVM_READELF}, ${LLVM_NM}, ${LLVM_OBJDUMP}, ${LLVM_STRINGS}"
    echo "--------------------------------------------------------------------"
} >> "${REPORT_FILE}"

declare -A SEEN_HASHES=()

for abi in "${ABIS[@]}"; do
    so="$(find_so "${STRIPPED_DIR}" "${abi}")"
    if [ -z "${so}" ] || [ ! -f "${so}" ]; then
        echo "ERROR: Missing libpsxavenc.so for ABI '${abi}' under ${STRIPPED_DIR}" >&2
        exit 1
    fi

    so_size="$(wc -c < "${so}" | tr -d '[:space:]')"
    if [ "${so_size}" -lt 102400 ]; then
        echo "ERROR: ${so} is suspiciously small (${so_size} bytes); expected a real linked libpsxavenc.so with static FFmpeg 8.0.1." >&2
        exit 1
    fi

    header="$("${LLVM_READELF}" -h "${so}")"
    exp_cls="$(expected_class "${abi}")"
    exp_mach="$(expected_machine "${abi}")"

    if ! printf '%s\n' "${header}" | grep -E "Class:[[:space:]]+${exp_cls}$" >/dev/null; then
        echo "ERROR: [${abi}] ELF class mismatch (expected ${exp_cls})" >&2
        printf '%s\n' "${header}" >&2
        exit 1
    fi
    if ! printf '%s\n' "${header}" | grep -E "Type:[[:space:]]+DYN " >/dev/null; then
        echo "ERROR: [${abi}] Expected ELF shared object (DYN)" >&2
        printf '%s\n' "${header}" >&2
        exit 1
    fi
    if ! printf '%s\n' "${header}" | grep -F "Machine:" >/dev/null || ! printf '%s\n' "${header}" | grep -E "Machine:[[:space:]]+${exp_mach}$" >/dev/null; then
        echo "ERROR: [${abi}] ELF machine mismatch (expected ${exp_mach})" >&2
        printf '%s\n' "${header}" >&2
        exit 1
    fi

    # Verify PT_LOAD alignment >= 16384 (16 KB page size compliance)
    while IFS= read -r line; do
        if [[ "${line}" =~ ^[[:space:]]*LOAD ]]; then
            align_token="$(awk '{print $NF}' <<< "${line}")"
            align_val=$((align_token))
            if [ "${align_val}" -lt 16384 ]; then
                echo "ERROR: [${abi}] PT_LOAD alignment ${align_token} < 0x4000 (16384)" >&2
                exit 1
            fi
        fi
    done < <("${LLVM_READELF}" -lW "${so}")

    # Verify NEEDED shared libraries (only Android system libs; FFmpeg must be static)
    dyn_sec="$("${LLVM_READELF}" -d "${so}")"
    needed_libs=()
    while IFS= read -r nlib; do
        [ -z "${nlib}" ] && continue
        needed_libs+=("${nlib}")
        if [[ ! "${nlib}" =~ ${ALLOWED_NEEDED_REGEX} ]]; then
            echo "ERROR: [${abi}] Unexpected DT_NEEDED library '${nlib}' (expected only Android system libs; FFmpeg must be statically linked)" >&2
            exit 1
        fi
    done < <(printf '%s\n' "${dyn_sec}" | sed -n 's/.*Shared library: \[\(.*\)\].*/\1/p')

    # Exported JNI_OnLoad
    if ! "${LLVM_NM}" -D --defined-only "${so}" | grep -E '[[:space:]][TW][[:space:]]+JNI_OnLoad$' >/dev/null; then
        echo "ERROR: [${abi}] Missing exported JNI_OnLoad symbol in ${so}" >&2
        exit 1
    fi

    # Ensure zero unresolved FFmpeg or internal project symbols
    bad_undef="$("${LLVM_NM}" -D -u "${so}" | grep -E '[[:space:]](avformat_|avcodec_|avutil_|swr_|sws_|psxavenc_|psx_preview_|psx_gl_|psxdec_)' || true)"
    if [ -n "${bad_undef}" ]; then
        echo "ERROR: [${abi}] Unresolved internal/FFmpeg dynamic symbols found:" >&2
        printf '%s\n' "${bad_undef}" >&2
        exit 1
    fi

    # Verify RegisterNatives strings exist in stripped binary
    strs="$("${LLVM_STRINGS}" "${so}")"
    for req_s in "${REQUIRED_JNI_STRINGS[@]}"; do
        if ! printf '%s\n' "${strs}" | grep -Fx "${req_s}" >/dev/null; then
            echo "ERROR: [${abi}] Missing JNI registration string '${req_s}' in ${so}" >&2
            exit 1
        fi
    done

    # Verify actual linked C implementation symbols via unstripped binary if available
    unstripped_status="not-provided"
    if [ -n "${UNSTRIPPED_DIR}" ]; then
        if [ ! -d "${UNSTRIPPED_DIR}" ]; then
            echo "ERROR: --unstripped-dir does not exist: ${UNSTRIPPED_DIR}" >&2
            exit 1
        fi
        uso="$(find_so "${UNSTRIPPED_DIR}" "${abi}")"
        if [ -z "${uso}" ] || [ ! -f "${uso}" ]; then
            echo "ERROR: [${abi}] Missing unstripped libpsxavenc.so under ${UNSTRIPPED_DIR}" >&2
            exit 1
        fi
        usyms="$("${LLVM_NM}" --defined-only "${uso}")"
        for sym in "${REQUIRED_INTERNAL_SYMBOLS[@]}"; do
            if ! printf '%s\n' "${usyms}" | grep -E "[[:space:]]${sym}$" >/dev/null; then
                echo "ERROR: [${abi}] Missing linked implementation symbol '${sym}' in unstripped ${uso}" >&2
                exit 1
            fi
        done
        unstripped_status="verified (${#REQUIRED_INTERNAL_SYMBOLS[@]} symbols)"
    fi

    # Inspect with llvm-objdump -p (verifies valid dynamic program headers)
    objdump_out="$("${LLVM_OBJDUMP}" -p "${so}")"
    if ! printf '%s\n' "${objdump_out}" | grep -F "Dynamic Section" >/dev/null; then
        echo "ERROR: [${abi}] llvm-objdump -p failed to inspect Dynamic Section in ${so}" >&2
        exit 1
    fi

    # Hash check & anti-duplication guard across ABIs
    hash="$(sha256sum "${so}" | awk '{print $1}')"
    if [ -n "${SEEN_HASHES[${hash}]+x}" ]; then
        echo "ERROR: [${abi}] libpsxavenc.so has identical SHA-256 (${hash}) as '${SEEN_HASHES[${hash}]}'! Cross-ABI duplication detected." >&2
        exit 1
    fi
    SEEN_HASHES["${hash}"]="${abi}"

    if [ -n "${OUTPUT_DIR}" ]; then
        mkdir -p "${OUTPUT_DIR}/${abi}"
        cp "${so}" "${OUTPUT_DIR}/${abi}/libpsxavenc.so"
    fi
    printf '%s  %s/libpsxavenc.so\n' "${hash}" "${abi}" >> "${SHA_FILE}"

    {
        echo "[${abi}] PASSED"
        echo "  size_bytes: ${so_size}"
        echo "  elf_class:  ${exp_cls}"
        echo "  machine:    ${exp_mach}"
        echo "  pt_load_align: >= 16384"
        echo "  needed:     ${needed_libs[*]}"
        echo "  jni_onload: exported"
        echo "  jni_strings: verified (${#REQUIRED_JNI_STRINGS[@]})"
        echo "  internal_symbols: ${unstripped_status}"
        echo "  sha256:     ${hash}"
    } >> "${REPORT_FILE}"

    echo "PASSED [${abi}]: ${exp_cls} / ${exp_mach}, ${so_size} bytes, SHA-256 ${hash}"
done

cat "${REPORT_FILE}"
if [ -z "${OUTPUT_DIR}" ]; then
    rm -f "${REPORT_FILE}" "${SHA_FILE}"
fi
