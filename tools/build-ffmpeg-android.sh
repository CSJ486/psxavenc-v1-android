#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 1 ]; then
    echo "Usage: $0 <arm64-v8a|armeabi-v7a|x86|x86_64>" >&2
    exit 2
fi

ABI="$1"
FFMPEG_TAG="n7.1.6"
PINNED_COMMIT="bfc1195a2bc9b3d88cd4d1fddfb23193a6ef08ee"
API_LEVEL=24

if [ -z "${ANDROID_NDK_HOME:-}" ]; then
    echo "ERROR: ANDROID_NDK_HOME is not set." >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
WORK_DIR="${REPO_ROOT}/.ffmpeg-build/${ABI}"
SRC_DIR="${REPO_ROOT}/.ffmpeg-src"
PREFIX_DIR="${REPO_ROOT}/app/src/main/cpp/ffmpeg-android/${ABI}"

TOOLCHAIN="${ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64"
BIN_DIR="${TOOLCHAIN}/bin"
SYSROOT="${TOOLCHAIN}/sysroot"

if [ ! -d "${BIN_DIR}" ] || [ ! -d "${SYSROOT}" ]; then
    echo "ERROR: Android NDK LLVM toolchain not found at ${TOOLCHAIN}" >&2
    exit 1
fi

case "${ABI}" in
    arm64-v8a)
        ARCH="aarch64"
        CPU_FLAG="--cpu=armv8-a"
        ASM_FLAGS=()
        CC_BIN="${BIN_DIR}/aarch64-linux-android${API_LEVEL}-clang"
        EXTRA_CFLAGS=""
        ;;
    armeabi-v7a)
        ARCH="arm"
        CPU_FLAG="--cpu=armv7-a"
        ASM_FLAGS=(--enable-neon)
        CC_BIN="${BIN_DIR}/armv7a-linux-androideabi${API_LEVEL}-clang"
        EXTRA_CFLAGS="-march=armv7-a -mfpu=neon -mfloat-abi=softfp"
        ;;
    x86)
        ARCH="x86"
        CPU_FLAG="--cpu=i686"
        ASM_FLAGS=(--disable-asm)
        CC_BIN="${BIN_DIR}/i686-linux-android${API_LEVEL}-clang"
        EXTRA_CFLAGS=""
        ;;
    x86_64)
        ARCH="x86_64"
        CPU_FLAG=""
        ASM_FLAGS=(--disable-asm)
        CC_BIN="${BIN_DIR}/x86_64-linux-android${API_LEVEL}-clang"
        EXTRA_CFLAGS=""
        ;;
    *)
        echo "ERROR: Unsupported ABI '${ABI}'" >&2
        exit 2
        ;;
esac

if [ ! -d "${SRC_DIR}/.git" ]; then
    mkdir -p "${SRC_DIR}"
    git clone --depth 1 --branch "${FFMPEG_TAG}" https://github.com/FFmpeg/FFmpeg.git "${SRC_DIR}"
fi

ACTUAL_COMMIT="$(git -C "${SRC_DIR}" rev-parse HEAD)"
if [ "${ACTUAL_COMMIT}" != "${PINNED_COMMIT}" ]; then
    echo "ERROR: FFmpeg HEAD (${ACTUAL_COMMIT}) does not match pinned commit (${PINNED_COMMIT})." >&2
    exit 1
fi

rm -rf "${WORK_DIR}" "${PREFIX_DIR}"
mkdir -p "${WORK_DIR}" "${PREFIX_DIR}"

CONFIGURE_ARGS=(
    "--prefix=${PREFIX_DIR}"
    "--enable-cross-compile"
    "--target-os=android"
    "--arch=${ARCH}"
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
    "--disable-postproc"
    "--disable-network"
    "--disable-gpl"
    "--disable-nonfree"
    "--enable-zlib"
    "--enable-protocol=file"
    "--enable-demuxer=aac,ac3,aiff,amr,asf,avi,caf,dts,eac3,flac,flv,gif,h264,hevc,ivf,m4v,matroska,mov,mp3,mpegps,mpegts,mpegvideo,ogg,rm,wav,yuv4mpegpipe,dv"
    "--enable-decoder=cinepak,dvvideo,ffv1,flv,gif,h263,h263p,h264,hevc,huffyuv,indeo3,indeo4,indeo5,mjpeg,mpeg1video,mpeg2video,mpeg4,msmpeg4v1,msmpeg4v2,msmpeg4v3,msrle,msvideo1,png,qtrle,rawvideo,rpza,svq1,svq3,theora,vc1,vp6,vp6f,vp8,vp9,wmv1,wmv2,wmv3,utvideo,aac,aac_latm,ac3,adpcm_ima_qt,adpcm_ima_wav,adpcm_ms,adpcm_swf,alac,amrnb,amrwb,cook,dca,eac3,flac,mp1,mp1float,mp2,mp2float,mp3,mp3float,opus,pcm_alaw,pcm_f32le,pcm_f64le,pcm_mulaw,pcm_s16be,pcm_s16le,pcm_s24be,pcm_s24le,pcm_s32be,pcm_s32le,pcm_u8,ra_144,ra_288,vorbis,wmapro,wmav1,wmav2"
    "--enable-parser=aac,aac_latm,ac3,dca,flac,h263,h264,hevc,mjpeg,mpeg4video,mpegaudio,mpegvideo,opus,png,vc1,vorbis,vp8,vp9"
    "--cc=${CC_BIN}"
    "--ar=${BIN_DIR}/llvm-ar"
    "--nm=${BIN_DIR}/llvm-nm"
    "--ranlib=${BIN_DIR}/llvm-ranlib"
    "--strip=${BIN_DIR}/llvm-strip"
    "--sysroot=${SYSROOT}"
)

if [ -n "${CPU_FLAG}" ]; then
    CONFIGURE_ARGS+=("${CPU_FLAG}")
fi
CONFIGURE_ARGS+=("${ASM_FLAGS[@]}")
if [ -n "${EXTRA_CFLAGS}" ]; then
    CONFIGURE_ARGS+=("--extra-cflags=${EXTRA_CFLAGS}")
fi

pushd "${WORK_DIR}" >/dev/null
if ! "${SRC_DIR}/configure" "${CONFIGURE_ARGS[@]}"; then
    echo "ERROR: FFmpeg configure failed for ${ABI}. Tail of ffbuild/config.log:" >&2
    if [ -f "ffbuild/config.log" ]; then
        tail -n 60 ffbuild/config.log >&2 || true
    fi
    exit 1
fi

NPROC="$(nproc 2>/dev/null || echo 4)"
make -j"${NPROC}"
make install
popd >/dev/null

{
    echo "ABI=${ABI}"
    echo "FFMPEG_TAG=${FFMPEG_TAG}"
    echo "FFMPEG_COMMIT=${ACTUAL_COMMIT}"
    echo "ANDROID_NDK_HOME=${ANDROID_NDK_HOME}"
    echo "CONFIGURE=${CONFIGURE_ARGS[*]}"
} > "${PREFIX_DIR}/BUILD_INFO.txt"

echo "Built static FFmpeg (${ABI}) at ${PREFIX_DIR}"
