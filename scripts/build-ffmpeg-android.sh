#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
LOCK_FILE="${REPO_ROOT}/tools/ffmpeg.lock"

if [ ! -f "${LOCK_FILE}" ]; then
    echo "ERROR: Missing lock file at ${LOCK_FILE}" >&2
    exit 1
fi

# shellcheck source=../tools/ffmpeg.lock
source "${LOCK_FILE}"

SUPPORTED_ABIS=(armeabi-v7a arm64-v8a x86 x86_64)
REQUIRED_LIBS=(libavformat.a libavcodec.a libswresample.a libswscale.a libavutil.a)

BUILD_ROOT="${FFMPEG_BUILD_ROOT:-${REPO_ROOT}/.build/ffmpeg}"
DOWNLOAD_DIR="${BUILD_ROOT}/downloads"
SOURCE_DIR="${BUILD_ROOT}/source"
WORK_ROOT="${BUILD_ROOT}/work"

REQUESTED_VERSION="${FFMPEG_VERSION}"
TARGET_ABIS=()
DO_ALL=0
DO_CLEAN=0
DO_VERIFY=0
DO_VERIFY_LIBS=0
DO_DOWNLOAD_ONLY=0
JOBS=""

usage() {
    cat <<'EOF'
Usage: scripts/build-ffmpeg-android.sh [OPTIONS]

Cross-compile static LGPL FFmpeg 8.0.1 libraries for Android ABIs using NDK LLVM.
Outputs are written outside Git tracking under .build/ffmpeg/<abi>/{include,lib}.

Options:
  --all             Build all four ABIs (armeabi-v7a, arm64-v8a, x86, x86_64)
  --abi ABI         Build a single ABI (armeabi-v7a | arm64-v8a | x86 | x86_64)
  --version VER     Expected FFmpeg version (must match tools/ffmpeg.lock, e.g. 8.0.1)
  --clean           Remove extracted source, intermediate work dirs, and ABI outputs
  --download-only   Download and verify the pinned source archive without building
  --verify          Verify downloaded archive SHA-256/GPG and validate built ABI libraries
  --verify-libs     Validate built ABI headers, static libraries, and ELF arch (offline)
  --jobs N          Parallel make jobs (default: nproc)
  --help            Show this help message and exit

Environment overrides:
  ANDROID_SDK_ROOT / ANDROID_HOME   Android SDK path
  ANDROID_NDK_HOME / ANDROID_NDK_ROOT Android NDK path (prefers 30.0.16248370)
  FFMPEG_BUILD_ROOT                 Output root (default: <repo>/.build/ffmpeg)
EOF
}

is_valid_abi() {
    local candidate="$1"
    for a in "${SUPPORTED_ABIS[@]}"; do
        if [ "${a}" = "${candidate}" ]; then
            return 0
        fi
    done
    return 1
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --all)
            DO_ALL=1
            shift
            ;;
        --abi)
            if [ "$#" -lt 2 ] || [ -z "${2:-}" ]; then
                echo "ERROR: --abi requires a value." >&2
                exit 2
            fi
            if ! is_valid_abi "$2"; then
                echo "ERROR: Unsupported ABI '$2'. Expected one of: ${SUPPORTED_ABIS[*]}" >&2
                exit 2
            fi
            TARGET_ABIS+=("$2")
            shift 2
            ;;
        --version)
            if [ "$#" -lt 2 ] || [ -z "${2:-}" ]; then
                echo "ERROR: --version requires a value." >&2
                exit 2
            fi
            REQUESTED_VERSION="$2"
            shift 2
            ;;
        --clean)
            DO_CLEAN=1
            shift
            ;;
        --download-only)
            DO_DOWNLOAD_ONLY=1
            shift
            ;;
        --verify)
            DO_VERIFY=1
            shift
            ;;
        --verify-libs)
            DO_VERIFY_LIBS=1
            shift
            ;;
        --jobs)
            if [ "$#" -lt 2 ] || ! [[ "${2:-}" =~ ^[1-9][0-9]*$ ]]; then
                echo "ERROR: --jobs requires a positive integer." >&2
                exit 2
            fi
            JOBS="$2"
            shift 2
            ;;
        --help|-h)
            usage
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option '$1'" >&2
            usage >&2
            exit 2
            ;;
    esac
done

if [ "${REQUESTED_VERSION}" != "${FFMPEG_VERSION}" ]; then
    echo "ERROR: Requested FFmpeg version '${REQUESTED_VERSION}' does not match pinned lock version '${FFMPEG_VERSION}' in tools/ffmpeg.lock." >&2
    exit 1
fi

if [ "${DO_ALL}" -eq 1 ] && [ "${#TARGET_ABIS[@]}" -gt 0 ]; then
    echo "ERROR: Do not combine --all and --abi." >&2
    exit 2
fi

if [ "${DO_DOWNLOAD_ONLY}" -eq 1 ]; then
    :
elif [ "${DO_ALL}" -eq 1 ]; then
    TARGET_ABIS=("${SUPPORTED_ABIS[@]}")
elif [ "${#TARGET_ABIS[@]}" -eq 0 ] && { [ "${DO_VERIFY}" -eq 1 ] || [ "${DO_VERIFY_LIBS}" -eq 1 ] || [ "${DO_CLEAN}" -eq 1 ]; }; then
    TARGET_ABIS=("${SUPPORTED_ABIS[@]}")
elif [ "${#TARGET_ABIS[@]}" -eq 0 ]; then
    echo "ERROR: Specify --all, --abi <ABI>, --download-only, --verify, --verify-libs, or --clean." >&2
    usage >&2
    exit 2
fi

detect_download_tools() {
    for req in sha256sum; do
        if ! command -v "${req}" >/dev/null 2>&1; then
            echo "ERROR: Required dependency '${req}' is missing." >&2
            exit 1
        fi
    done
    if ! command -v curl >/dev/null 2>&1 && ! command -v wget >/dev/null 2>&1; then
        echo "ERROR: Neither curl nor wget is available to download FFmpeg ${FFMPEG_VERSION}." >&2
        exit 1
    fi
}

detect_tools_and_sdk() {
    local require_build_tools="${1:-1}"
    BIN_DIR=""
    SYSROOT=""

    SDK_ROOT="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"
    if [ -z "${SDK_ROOT}" ]; then
        for candidate in /opt/android/sdk /usr/local/lib/android/sdk "${HOME:-/root}/Android/Sdk"; do
            if [ -d "${candidate}" ]; then
                SDK_ROOT="${candidate}"
                break
            fi
        done
    fi

    NDK_ROOT="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
    if [ -z "${NDK_ROOT}" ] && [ -n "${SDK_ROOT}" ] && [ -d "${SDK_ROOT}/ndk/${FFMPEG_NDK_VERSION}" ]; then
        NDK_ROOT="${SDK_ROOT}/ndk/${FFMPEG_NDK_VERSION}"
    fi
    if [ -z "${NDK_ROOT}" ] && [ -n "${SDK_ROOT}" ] && [ -d "${SDK_ROOT}/ndk" ]; then
        NDK_ROOT="$(find "${SDK_ROOT}/ndk" -mindepth 1 -maxdepth 1 -type d | sort -V | tail -n 1 || true)"
    fi

    if [ "${require_build_tools}" -eq 1 ]; then
        if [ -z "${SDK_ROOT}" ] || [ ! -d "${SDK_ROOT}" ]; then
            echo "ERROR: Android SDK not found. Set ANDROID_SDK_ROOT or ANDROID_HOME." >&2
            exit 1
        fi
        if [ -z "${NDK_ROOT}" ] || [ ! -d "${NDK_ROOT}" ]; then
            echo "ERROR: Android NDK not found. Set ANDROID_NDK_HOME or ANDROID_NDK_ROOT." >&2
            exit 1
        fi
    fi

    HOST_TAG="linux-x86_64"
    if [ -n "${NDK_ROOT}" ] && [ -d "${NDK_ROOT}/toolchains/llvm/prebuilt/${HOST_TAG}" ]; then
        TOOLCHAIN="${NDK_ROOT}/toolchains/llvm/prebuilt/${HOST_TAG}"
        BIN_DIR="${TOOLCHAIN}/bin"
        SYSROOT="${TOOLCHAIN}/sysroot"
    fi

    if [ "${require_build_tools}" -eq 1 ]; then
        if [ -z "${BIN_DIR}" ] || [ ! -d "${BIN_DIR}" ] || [ ! -d "${SYSROOT}" ]; then
            echo "ERROR: Android NDK LLVM toolchain not found under ${NDK_ROOT}" >&2
            exit 1
        fi

        CMAKE_BIN="$(command -v cmake || true)"
        if [ -z "${CMAKE_BIN}" ] && [ -d "${SDK_ROOT}/cmake" ]; then
            CMAKE_BIN="$(find "${SDK_ROOT}/cmake" -maxdepth 3 -type f -name cmake 2>/dev/null | sort -V | tail -n 1 || true)"
        fi
        if [ -z "${CMAKE_BIN}" ] || [ ! -x "${CMAKE_BIN}" ]; then
            echo "ERROR: CMake not found in PATH or ${SDK_ROOT}/cmake." >&2
            exit 1
        fi

        MAKE_BIN="$(command -v make || true)"
        if [ -z "${MAKE_BIN}" ] && [ -x "${NDK_ROOT}/prebuilt/${HOST_TAG}/bin/make" ]; then
            MAKE_BIN="${NDK_ROOT}/prebuilt/${HOST_TAG}/bin/make"
        fi
        if [ -z "${MAKE_BIN}" ] || [ ! -x "${MAKE_BIN}" ]; then
            echo "ERROR: GNU make not found in PATH or ${NDK_ROOT}/prebuilt/${HOST_TAG}/bin." >&2
            exit 1
        fi

        HOST_CC="$(command -v gcc || command -v cc || command -v clang || true)"
        if [ -z "${HOST_CC}" ]; then
            echo "ERROR: Host C compiler (gcc, cc, or clang) not found for FFmpeg configure tools." >&2
            exit 1
        fi

        for req in tar python3; do
            if ! command -v "${req}" >/dev/null 2>&1; then
                echo "ERROR: Required build dependency '${req}' is missing." >&2
                exit 1
            fi
        done
        detect_download_tools

        echo "Detected SDK:       ${SDK_ROOT}"
        echo "Detected NDK:       ${NDK_ROOT}"
        echo "Detected CMake:     ${CMAKE_BIN}"
        echo "Detected LLVM bin:  ${BIN_DIR}"
        echo "Detected make:      ${MAKE_BIN}"
        echo "Detected host cc:   ${HOST_CC}"
    else
        echo "Detected SDK:       ${SDK_ROOT:-<none>}"
        echo "Detected NDK:       ${NDK_ROOT:-<none>}"
        echo "Detected LLVM bin:  ${BIN_DIR:-<none>}"
    fi
}

download_file() {
    local url="$1"
    local dest="$2"
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL --retry 3 --connect-timeout 20 "${url}" -o "${dest}"
    else
        wget -q --tries=3 --timeout=20 "${url}" -O "${dest}"
    fi
}

ensure_archive_verified() {
    mkdir -p "${DOWNLOAD_DIR}"
    local archive="${DOWNLOAD_DIR}/${FFMPEG_TARBALL}"
    local asc_file="${DOWNLOAD_DIR}/${FFMPEG_TARBALL}.asc"

    if [ -f "${archive}" ]; then
        local existing_sha
        existing_sha="$(sha256sum "${archive}" | awk '{print $1}')"
        if [ "${existing_sha}" != "${FFMPEG_SHA256}" ]; then
            echo "Cached ${FFMPEG_TARBALL} checksum mismatch (${existing_sha}); removing corrupted file." >&2
            rm -f "${archive}"
        fi
    fi

    if [ ! -f "${archive}" ]; then
        echo "Downloading FFmpeg ${FFMPEG_VERSION} from ${FFMPEG_URL} ..."
        download_file "${FFMPEG_URL}" "${archive}.tmp"
        mv "${archive}.tmp" "${archive}"
    else
        echo "Using cached archive: ${archive}"
    fi

    local actual_sha
    actual_sha="$(sha256sum "${archive}" | awk '{print $1}')"
    if [ "${actual_sha}" != "${FFMPEG_SHA256}" ]; then
        echo "ERROR: SHA-256 verification failed for ${archive}!" >&2
        echo "  Expected: ${FFMPEG_SHA256}" >&2
        echo "  Actual:   ${actual_sha}" >&2
        exit 1
    fi
    echo "SHA-256 verified (${FFMPEG_TARBALL}): ${actual_sha}"

    if [ ! -f "${asc_file}" ]; then
        download_file "${FFMPEG_ASC_URL}" "${asc_file}" || true
    fi
    if [ -f "${asc_file}" ] && command -v gpg >/dev/null 2>&1; then
        local gpg_home
        gpg_home="$(mktemp -d)"
        local gpg_key="${gpg_home}/ffmpeg-devel.asc"
        if download_file "${FFMPEG_GPG_URL}" "${gpg_key}" 2>/dev/null; then
            local gpg_status=""
            if GNUPGHOME="${gpg_home}" gpg --batch --quiet --import "${gpg_key}" 2>/dev/null; then
                gpg_status="$(GNUPGHOME="${gpg_home}" gpg --batch --status-fd 1 --verify "${asc_file}" "${archive}" 2>/dev/null || true)"
            fi
            if printf '%s\n' "${gpg_status}" | grep "VALIDSIG ${FFMPEG_GPG_FINGERPRINT}" >/dev/null; then
                echo "PGP signature verified against key ${FFMPEG_GPG_FINGERPRINT}."
            else
                echo "NOTE: GPG signature verification did not match online key; SHA-256 lock remains authoritative."
            fi
        fi
        rm -rf "${gpg_home}"
    fi
}

extract_source_if_needed() {
    local archive="${DOWNLOAD_DIR}/${FFMPEG_TARBALL}"
    local marker="${SOURCE_DIR}/.verified_${FFMPEG_VERSION}"

    if [ -f "${marker}" ] && [ -x "${SOURCE_DIR}/configure" ]; then
        echo "Using cached verified FFmpeg ${FFMPEG_VERSION} source at ${SOURCE_DIR}"
        return 0
    fi

    echo "Extracting ${FFMPEG_TARBALL} into ${SOURCE_DIR} ..."
    rm -rf "${SOURCE_DIR}"
    mkdir -p "${SOURCE_DIR}"
    if command -v xz >/dev/null 2>&1; then
        tar -xJf "${archive}" -C "${SOURCE_DIR}" --strip-components=1
    else
        python3 - "${archive}" "${SOURCE_DIR}" <<'PYEOF'
import lzma, sys, tarfile
src_tar, dst = sys.argv[1], sys.argv[2]
with lzma.open(src_tar) as xz:
    with tarfile.open(fileobj=xz) as tf:
        for member in tf.getmembers():
            parts = member.name.split("/", 1)
            if len(parts) == 2 and parts[1]:
                member.name = parts[1]
                tf.extract(member, dst)
PYEOF
    fi
    if [ ! -x "${SOURCE_DIR}/configure" ]; then
        echo "ERROR: Extracted FFmpeg source missing configure script at ${SOURCE_DIR}" >&2
        exit 1
    fi
    printf '%s\n' "${FFMPEG_SHA256}" > "${marker}"
}

expected_elf_machine() {
    case "$1" in
        arm64-v8a) echo "AArch64" ;;
        armeabi-v7a) echo "ARM" ;;
        x86) echo "Intel 80386" ;;
        x86_64) echo "Advanced Micro Devices X86-64" ;;
    esac
}

validate_abi_outputs() {
    local abi="$1"
    local prefix="${BUILD_ROOT}/${abi}"
    local expected_mach
    expected_mach="$(expected_elf_machine "${abi}")"

    for hdr in libavformat/avformat.h libavcodec/avcodec.h libavutil/avutil.h libswresample/swresample.h libswscale/swscale.h; do
        if [ ! -f "${prefix}/include/${hdr}" ]; then
            echo "ERROR: Missing header ${prefix}/include/${hdr} for ${abi}" >&2
            return 1
        fi
    done

    local readelf_bin=""
    if [ -n "${BIN_DIR:-}" ] && [ -x "${BIN_DIR}/llvm-readelf" ]; then
        readelf_bin="${BIN_DIR}/llvm-readelf"
    elif command -v readelf >/dev/null 2>&1; then
        readelf_bin="$(command -v readelf)"
    elif command -v llvm-readelf >/dev/null 2>&1; then
        readelf_bin="$(command -v llvm-readelf)"
    fi
    for lib in "${REQUIRED_LIBS[@]}"; do
        local lib_path="${prefix}/lib/${lib}"
        if [ ! -s "${lib_path}" ]; then
            echo "ERROR: Missing or empty library ${lib_path} for ${abi}" >&2
            return 1
        fi
        if [ -n "${readelf_bin}" ] && [ -x "${readelf_bin}" ]; then
            local mach_line
            mach_line="$("${readelf_bin}" -h "${lib_path}" 2>/dev/null | grep -m1 "Machine:" || true)"
            if [ -n "${mach_line}" ] && ! printf '%s\n' "${mach_line}" | grep -F "${expected_mach}" >/dev/null; then
                echo "ERROR: Architecture mismatch in ${lib_path}: expected '${expected_mach}', got '${mach_line}'" >&2
                return 1
            fi
        fi
    done

    if [ ! -f "${prefix}/BUILD_INFO.txt" ]; then
        echo "ERROR: Missing ${prefix}/BUILD_INFO.txt for ${abi}" >&2
        return 1
    fi
    if ! grep -qxF "FFMPEG_VERSION=${FFMPEG_VERSION}" "${prefix}/BUILD_INFO.txt"; then
        echo "ERROR: FFmpeg version mismatch in ${prefix}/BUILD_INFO.txt (expected ${FFMPEG_VERSION})" >&2
        return 1
    fi
    if ! grep -qxF "FFMPEG_SHA256=${FFMPEG_SHA256}" "${prefix}/BUILD_INFO.txt"; then
        echo "ERROR: FFmpeg source SHA-256 mismatch in ${prefix}/BUILD_INFO.txt (expected ${FFMPEG_SHA256})" >&2
        return 1
    fi

    local nm_bin=""
    if [ -n "${BIN_DIR:-}" ] && [ -x "${BIN_DIR}/llvm-nm" ]; then
        nm_bin="${BIN_DIR}/llvm-nm"
    elif command -v llvm-nm >/dev/null 2>&1; then
        nm_bin="$(command -v llvm-nm)"
    elif command -v nm >/dev/null 2>&1; then
        nm_bin="$(command -v nm)"
    fi
    if [ -n "${nm_bin}" ] && [ -x "${nm_bin}" ]; then
        local avc_syms avf_syms
        avc_syms="$("${nm_bin}" --defined-only "${prefix}/lib/libavcodec.a" 2>/dev/null || true)"
        avf_syms="$("${nm_bin}" --defined-only "${prefix}/lib/libavformat.a" 2>/dev/null || true)"
        for sym in ff_mdec_decoder ff_adpcm_xa_decoder ff_adpcm_psx_decoder; do
            if ! printf '%s\n' "${avc_syms}" | grep -E "[[:space:]]${sym}$" >/dev/null; then
                echo "ERROR: Missing required decoder symbol '${sym}' in ${prefix}/lib/libavcodec.a" >&2
                return 1
            fi
        done
        for sym in ff_str_demuxer ff_xa_demuxer; do
            if ! printf '%s\n' "${avf_syms}" | grep -E "[[:space:]]${sym}$" >/dev/null; then
                echo "ERROR: Missing required demuxer symbol '${sym}' in ${prefix}/lib/libavformat.a" >&2
                return 1
            fi
        done
    fi

    echo "VALIDATED [${abi}]: all 5 static libraries, headers, SHA-256 lock, and PSX decoders/demuxers verified (${expected_mach})"
}

build_abi() {
    local abi="$1"
    local arch cpu_flag extra_cflags cc_bin
    local asm_flags=()

    case "${abi}" in
        arm64-v8a)
            arch="aarch64"
            cpu_flag="--cpu=armv8-a"
            cc_bin="${BIN_DIR}/aarch64-linux-android${ANDROID_API_LEVEL}-clang"
            extra_cflags=""
            ;;
        armeabi-v7a)
            arch="arm"
            cpu_flag="--cpu=armv7-a"
            asm_flags=(--enable-neon)
            cc_bin="${BIN_DIR}/armv7a-linux-androideabi${ANDROID_API_LEVEL}-clang"
            extra_cflags="-march=armv7-a -mfpu=neon -mfloat-abi=softfp"
            ;;
        x86)
            arch="x86"
            cpu_flag="--cpu=i686"
            asm_flags=(--disable-asm)
            cc_bin="${BIN_DIR}/i686-linux-android${ANDROID_API_LEVEL}-clang"
            extra_cflags=""
            ;;
        x86_64)
            arch="x86_64"
            cpu_flag=""
            asm_flags=(--disable-asm)
            cc_bin="${BIN_DIR}/x86_64-linux-android${ANDROID_API_LEVEL}-clang"
            extra_cflags=""
            ;;
    esac

    if [ ! -x "${cc_bin}" ]; then
        echo "ERROR: NDK compiler not found at ${cc_bin}" >&2
        exit 1
    fi

    local work_dir="${WORK_ROOT}/${abi}"
    local prefix_dir="${BUILD_ROOT}/${abi}"
    rm -rf "${work_dir}" "${prefix_dir}"
    mkdir -p "${work_dir}" "${prefix_dir}"

    # Minimal LGPL v2.1+ configuration tailored to PSX Encoder + Reverse Converter.
    # External third-party GPL/external libs (libx264, libmp3lame, libvpx) are NOT enabled here.
    local configure_args=(
        "--prefix=${prefix_dir}"
        "--enable-cross-compile"
        "--target-os=android"
        "--arch=${arch}"
        "--enable-static"
        "--disable-shared"
        "--enable-pic"
        "--disable-everything"
        "--disable-autodetect"
        "--disable-programs"
        "--disable-doc"
        "--disable-debug"
        "--disable-avdevice"
        "--disable-avfilter"
        "--disable-network"
        "--disable-gpl"
        "--disable-nonfree"
        "--enable-zlib"
        "--enable-swresample"
        "--enable-swscale"
        "--enable-protocol=file,pipe"
        "--enable-demuxer=aac,ac3,aiff,amr,asf,avi,caf,dts,dv,eac3,flac,flv,gif,h264,hevc,ivf,m4v,matroska,mov,mp3,mpegps,mpegts,mpegvideo,ogg,rm,str,vag,wav,xa,yuv4mpegpipe"
        "--enable-decoder=cinepak,dvvideo,ffv1,flv,gif,h263,h263p,h264,hevc,huffyuv,indeo3,indeo4,indeo5,mdec,mjpeg,mpeg1video,mpeg2video,mpeg4,msmpeg4v1,msmpeg4v2,msmpeg4v3,msrle,msvideo1,png,qtrle,rawvideo,rpza,svq1,svq3,theora,vc1,vp6,vp6f,vp8,vp9,wmv1,wmv2,wmv3,utvideo,aac,aac_latm,ac3,adpcm_ima_qt,adpcm_ima_wav,adpcm_ms,adpcm_psx,adpcm_swf,adpcm_xa,alac,amrnb,amrwb,cook,dca,eac3,flac,mp1,mp1float,mp2,mp2float,mp3,mp3float,opus,pcm_alaw,pcm_f32le,pcm_f64le,pcm_mulaw,pcm_s16be,pcm_s16le,pcm_s24be,pcm_s24le,pcm_s32be,pcm_s32le,pcm_u8,ra_144,ra_288,vorbis,wmapro,wmav1,wmav2"
        "--enable-parser=aac,aac_latm,ac3,dca,flac,h263,h264,hevc,mjpeg,mpeg4video,mpegaudio,mpegvideo,opus,png,vc1,vorbis,vp8,vp9"
        "--enable-bsf=aac_adtstoasc,extract_extradata,h264_mp4toannexb,hevc_mp4toannexb,null"
        "--enable-encoder=mpeg4,mjpeg,mpeg1video,mpeg2video,ffv1,rawvideo,png,aac,flac,opus,vorbis,alac,mp2,pcm_s16le,pcm_s16be"
        "--enable-muxer=mp4,matroska,mov,avi,webm,mpegts,wav,flac,mp3,adts,ipod,ogg,opus,aiff"
        "--cc=${cc_bin}"
        "--host-cc=${HOST_CC}"
        "--ar=${BIN_DIR}/llvm-ar"
        "--nm=${BIN_DIR}/llvm-nm"
        "--ranlib=${BIN_DIR}/llvm-ranlib"
        "--strip=${BIN_DIR}/llvm-strip"
        "--sysroot=${SYSROOT}"
    )

    if [ -n "${cpu_flag}" ]; then
        configure_args+=("${cpu_flag}")
    fi
    if [ "${#asm_flags[@]}" -gt 0 ]; then
        configure_args+=("${asm_flags[@]}")
    fi
    if [ -n "${extra_cflags}" ]; then
        configure_args+=("--extra-cflags=${extra_cflags}")
    fi

    local job_count="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
    echo "=== Building FFmpeg ${FFMPEG_VERSION} for ${abi} (API ${ANDROID_API_LEVEL}, -j${job_count}) ==="

    pushd "${work_dir}" >/dev/null
    if ! "${SOURCE_DIR}/configure" "${configure_args[@]}"; then
        echo "ERROR: FFmpeg configure failed for ${abi}. Tail of ffbuild/config.log:" >&2
        if [ -f "ffbuild/config.log" ]; then
            tail -n 60 ffbuild/config.log >&2 || true
        fi
        popd >/dev/null
        exit 1
    fi

    "${MAKE_BIN}" -j"${job_count}"
    "${MAKE_BIN}" install
    popd >/dev/null

    {
        echo "ABI=${abi}"
        echo "FFMPEG_VERSION=${FFMPEG_VERSION}"
        echo "FFMPEG_TAG=${FFMPEG_TAG}"
        echo "FFMPEG_SHA256=${FFMPEG_SHA256}"
        echo "ANDROID_API_LEVEL=${ANDROID_API_LEVEL}"
        echo "ANDROID_NDK_HOME=${NDK_ROOT}"
        echo "CONFIGURE=${configure_args[*]}"
    } > "${prefix_dir}/BUILD_INFO.txt"

    # Remove intermediate object tree after install so .build stays compact
    rm -rf "${work_dir}"
    validate_abi_outputs "${abi}"
}

clean_outputs() {
    echo "Cleaning FFmpeg work/source/ABI outputs under ${BUILD_ROOT} ..."
    rm -rf "${WORK_ROOT}" "${SOURCE_DIR}"
    for abi in "${TARGET_ABIS[@]}"; do
        rm -rf "${BUILD_ROOT}/${abi}"
    done
    # Remove any legacy repo-tracked FFmpeg build directories if present
    rm -rf "${REPO_ROOT}/.ffmpeg-build" "${REPO_ROOT}/.ffmpeg-src" "${REPO_ROOT}/app/src/main/cpp/ffmpeg-android"
}

if [ "${DO_DOWNLOAD_ONLY}" -eq 1 ]; then
    detect_download_tools
    ensure_archive_verified
    echo "FFmpeg ${FFMPEG_VERSION} source archive ready under ${DOWNLOAD_DIR}"
    exit 0
fi

if [ "${DO_VERIFY_LIBS}" -eq 1 ]; then
    detect_tools_and_sdk 0
    for abi in "${TARGET_ABIS[@]}"; do
        validate_abi_outputs "${abi}"
    done
    echo "FFmpeg ${FFMPEG_VERSION} static libraries verified for: ${TARGET_ABIS[*]}"
    exit 0
fi

if [ "${DO_CLEAN}" -eq 1 ] && [ "${DO_ALL}" -eq 0 ] && [ "${DO_VERIFY}" -eq 0 ]; then
    clean_outputs
    echo "Clean complete (cached tarball in ${DOWNLOAD_DIR} preserved)."
    exit 0
fi

if [ "${DO_VERIFY}" -eq 1 ]; then
    detect_download_tools
    detect_tools_and_sdk 0
    ensure_archive_verified
    for abi in "${TARGET_ABIS[@]}"; do
        validate_abi_outputs "${abi}"
    done
    echo "FFmpeg ${FFMPEG_VERSION} source archive and libraries verified for: ${TARGET_ABIS[*]}"
    exit 0
fi

detect_tools_and_sdk 1

if [ "${DO_CLEAN}" -eq 1 ]; then
    clean_outputs
fi

ensure_archive_verified
extract_source_if_needed

for abi in "${TARGET_ABIS[@]}"; do
    build_abi "${abi}"
done

# Clean extracted source after a full --all build unless KEEP_FFMPEG_SOURCE=1
if [ "${DO_ALL}" -eq 1 ] && [ "${KEEP_FFMPEG_SOURCE:-0}" != "1" ]; then
    rm -rf "${SOURCE_DIR}" "${WORK_ROOT}"
    echo "Cleaned temporary extracted source directory (${SOURCE_DIR})."
fi

echo "SUCCESS: FFmpeg ${FFMPEG_VERSION} static libraries ready under ${BUILD_ROOT} for: ${TARGET_ABIS[*]}"
