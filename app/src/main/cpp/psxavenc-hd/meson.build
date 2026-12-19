# ANDROID-PORT: Altered for Android port of ggieggie/psxavenc-hd.
# Updates source list to include shared planning, logging, AVIO, API, and
# builds host verifier tool psxavenc-verify (N18, N23).
project('psxavenc', 'c', default_options: ['c_std=c11'])

add_project_arguments(
  '-D_POSIX_C_SOURCE=201112L',
  '-DPSXAVENC_UPSTREAM_COMMIT="510b11ba44725037ce0b8ab043819fab6b16a33c"',
  '-DPSXAVENC_ABI="host"',
  language : 'c'
)

libm_dep = meson.get_compiler('c').find_library('m')
threads_dep = dependency('threads')

ffmpeg = [
  dependency('libavformat'),
  dependency('libavcodec'),
  dependency('libavutil'),
  dependency('libswresample'),
  dependency('libswscale')
]

libpsxav = static_library('psxav', [
  'libpsxav/adpcm.c',
  'libpsxav/cdrom.c',
  'libpsxav/libpsxav.h'
])
libpsxav_dep = declare_dependency(include_directories: include_directories('libpsxav'), link_with: libpsxav)

android_inc = include_directories('../android')

executable('psxavenc', [
  'psxavenc/cdrom.c',
  'psxavenc/decoding.c',
  'psxavenc/filefmt.c',
  'psxavenc/mdec.c',
  'psxavenc/psxavenc.c',
  '../android/psxavenc_plan.c',
  '../android/psxavenc_log.c',
  '../android/psxavenc_avio.c',
  '../android/psxavenc_api.c'
], include_directories: [android_inc, include_directories('psxavenc')],
   dependencies: [libm_dep, threads_dep, ffmpeg, libpsxav_dep], install: true)

executable('psxavenc-verify', [
  '../host/psxavenc_verify_main.c',
  '../android/psxavenc_verify.c',
  '../android/psxavenc_plan.c',
  '../android/psxavenc_log.c'
], include_directories: [android_inc],
   dependencies: [libm_dep, threads_dep, ffmpeg, libpsxav_dep], install: true)
