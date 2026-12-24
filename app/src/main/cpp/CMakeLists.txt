cmake_minimum_required(VERSION 3.22.1)
project(psxavenc C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(PSXAVENC_UPSTREAM_COMMIT "d014a2f322238f31ae46304f37f6dc69241372a6" CACHE STRING "Pinned upstream psxavenc-adp commit SHA")
set(FFMPEG_VERSION_STR "8.0.1" CACHE STRING "Expected FFmpeg version")

if(DEFINED ENV{FFMPEG_ROOT} AND NOT "$ENV{FFMPEG_ROOT}" STREQUAL "")
    set(_DEFAULT_FFMPEG_ROOT "$ENV{FFMPEG_ROOT}")
else()
    get_filename_component(_DEFAULT_FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.build/ffmpeg" ABSOLUTE)
endif()

set(FFMPEG_ROOT "${_DEFAULT_FFMPEG_ROOT}" CACHE PATH "Root directory containing compiled FFmpeg <abi>/{include,lib}")
set(FFMPEG_ANDROID_DIR "${FFMPEG_ROOT}/${ANDROID_ABI}")
set(FFMPEG_INCLUDE_DIR "${FFMPEG_ANDROID_DIR}/include")
set(FFMPEG_LIB_DIR "${FFMPEG_ANDROID_DIR}/lib")

foreach(_fflib avformat avcodec swresample swscale avutil)
    if(NOT EXISTS "${FFMPEG_LIB_DIR}/lib${_fflib}.a")
        message(FATAL_ERROR "Missing prebuilt static FFmpeg ${FFMPEG_VERSION_STR} library lib${_fflib}.a for ${ANDROID_ABI} at ${FFMPEG_ANDROID_DIR}. Run ./scripts/build-ffmpeg-android.sh --abi ${ANDROID_ABI} (or --all) first.")
    endif()
endforeach()

if(NOT EXISTS "${FFMPEG_INCLUDE_DIR}/libavformat/avformat.h")
    message(FATAL_ERROR "Missing FFmpeg ${FFMPEG_VERSION_STR} headers for ${ANDROID_ABI} at ${FFMPEG_INCLUDE_DIR}. Run ./scripts/build-ffmpeg-android.sh --abi ${ANDROID_ABI} (or --all) first.")
endif()

add_library(psxav STATIC
    psxavenc-adp/libpsxav/adpcm.c
    psxavenc-adp/libpsxav/cdrom.c
)

target_include_directories(psxav PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/psxavenc-adp/libpsxav"
)

target_compile_options(psxav PRIVATE
    -D_POSIX_C_SOURCE=201112L
    -D_FILE_OFFSET_BITS=64
    -O2
    -fvisibility=hidden
    -ffunction-sections
    -fdata-sections
    -Werror=implicit-function-declaration
)

add_library(psxavenc SHARED
    psxavenc-adp/psxavenc/decoding.c
    psxavenc-adp/psxavenc/filefmt.c
    psxavenc-adp/psxavenc/mdec.c
    android/psxavenc_api.c
    android/psxavenc_avio.c
    android/psxavenc_log.c
    android/psxavenc_plan.c
    android/psxavenc_verify.c
    android/psxavenc_psxdec.c
    android/psxavenc_convert.c
    android/psxavenc_gl.c
    android/psxavenc_preview.c
    android/psxavenc_preview_ff.c
    android/psxavenc_jni.c
)

target_include_directories(psxavenc PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/android"
    "${CMAKE_CURRENT_SOURCE_DIR}/psxavenc-adp/psxavenc"
    "${CMAKE_CURRENT_SOURCE_DIR}/psxavenc-adp/libpsxav"
    "${FFMPEG_INCLUDE_DIR}"
)

target_compile_definitions(psxavenc PRIVATE
    _POSIX_C_SOURCE=201112L
    _FILE_OFFSET_BITS=64
    PSXAVENC_UPSTREAM_COMMIT="${PSXAVENC_UPSTREAM_COMMIT}"
    PSXAVENC_FFMPEG_VERSION="${FFMPEG_VERSION_STR}"
    PSXAVENC_ABI="${ANDROID_ABI}"
)

target_compile_options(psxavenc PRIVATE
    -O2
    -fvisibility=hidden
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wextra
    -Werror=implicit-function-declaration
)

target_link_options(psxavenc PRIVATE
    -Wl,--gc-sections
    -Wl,--exclude-libs,ALL
    -Wl,-z,max-page-size=16384
)

find_library(ANDROID_LOG_LIB log REQUIRED)
find_library(ANDROID_SYS_LIB android REQUIRED)
find_library(EGL_LIB EGL REQUIRED)
find_library(GLESV2_LIB GLESv2 REQUIRED)
find_library(ZLIB_LIB z REQUIRED)
find_library(MATH_LIB m REQUIRED)

target_link_libraries(psxavenc PRIVATE
    psxav
    "${FFMPEG_LIB_DIR}/libavformat.a"
    "${FFMPEG_LIB_DIR}/libavcodec.a"
    "${FFMPEG_LIB_DIR}/libswresample.a"
    "${FFMPEG_LIB_DIR}/libswscale.a"
    "${FFMPEG_LIB_DIR}/libavutil.a"
    ${ANDROID_SYS_LIB}
    ${EGL_LIB}
    ${GLESV2_LIB}
    ${ZLIB_LIB}
    ${MATH_LIB}
    ${ANDROID_LOG_LIB}
)
