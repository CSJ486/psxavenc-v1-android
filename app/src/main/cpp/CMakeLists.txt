cmake_minimum_required(VERSION 3.22.1)
project(psxavenc C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(FFMPEG_ANDROID_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ffmpeg-android/${ANDROID_ABI}")
set(FFMPEG_INCLUDE_DIR "${FFMPEG_ANDROID_DIR}/include")
set(FFMPEG_LIB_DIR "${FFMPEG_ANDROID_DIR}/lib")

if(NOT EXISTS "${FFMPEG_INCLUDE_DIR}/libavformat/avformat.h" OR NOT EXISTS "${FFMPEG_LIB_DIR}/libavformat.a")
    message(FATAL_ERROR "Missing prebuilt static FFmpeg for ${ANDROID_ABI} at ${FFMPEG_ANDROID_DIR}. Run tools/build-ffmpeg-android.sh ${ANDROID_ABI} before compiling native code.")
endif()

add_library(psxav STATIC
    psxavenc-hd/libpsxav/adpcm.c
    psxavenc-hd/libpsxav/cdrom.c
)

target_include_directories(psxav PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/psxavenc-hd/libpsxav"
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
    psxavenc-hd/psxavenc/cdrom.c
    psxavenc-hd/psxavenc/decoding.c
    psxavenc-hd/psxavenc/filefmt.c
    psxavenc-hd/psxavenc/mdec.c
    android/psxavenc_api.c
    android/psxavenc_avio.c
    android/psxavenc_log.c
    android/psxavenc_plan.c
    android/psxavenc_verify.c
    android/psxavenc_jni.c
)

target_include_directories(psxavenc PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/android"
    "${CMAKE_CURRENT_SOURCE_DIR}/psxavenc-hd/psxavenc"
    "${CMAKE_CURRENT_SOURCE_DIR}/psxavenc-hd/libpsxav"
    "${FFMPEG_INCLUDE_DIR}"
)

target_compile_definitions(psxavenc PRIVATE
    _POSIX_C_SOURCE=201112L
    _FILE_OFFSET_BITS=64
    PSXAVENC_UPSTREAM_COMMIT="510b11ba44725037ce0b8ab043819fab6b16a33c"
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
find_library(ZLIB_LIB z REQUIRED)
find_library(MATH_LIB m REQUIRED)

target_link_libraries(psxavenc PRIVATE
    psxav
    "${FFMPEG_LIB_DIR}/libavformat.a"
    "${FFMPEG_LIB_DIR}/libavcodec.a"
    "${FFMPEG_LIB_DIR}/libswresample.a"
    "${FFMPEG_LIB_DIR}/libswscale.a"
    "${FFMPEG_LIB_DIR}/libavutil.a"
    ${ZLIB_LIB}
    ${MATH_LIB}
    ${ANDROID_LOG_LIB}
)
