# Third-Party Notices

## 1. psxavenc-adp (`John-Spier/psxavenc-adp`)
- **Repository**: `https://github.com/John-Spier/psxavenc-adp`
- **Pinned Commit**: `d014a2f322238f31ae46304f37f6dc69241372a6` (tag `0.3.2`)
- **License**: zlib-style license (preserved verbatim in `third_party/psxavenc-adp/LICENSE` and `app/src/main/cpp/psxavenc-adp/LICENSE`):
  - Copyright (c) 2019 Ben "GreaseMonkey" Russell
  - Copyright (c) 2019, 2020, 2023 Adrian "asie" Siekierka
  - Copyright (c) 2023, 2025 spicyjpeg
- **Modifications**: Pristine upstream files are kept in `third_party/psxavenc-adp/`. Android-ported copies in `app/src/main/cpp/psxavenc-adp/` are marked with top `ANDROID-PORT` notices and inline `// ANDROID-PORT:` comments for reentrant JNI execution, custom `AVIOContext` descriptor I/O, checked buffer bounds, bug fixes (XA buffer offset, NV21 stride, `avformat_close_input`), and cancellation hooks.

## 2. FFmpeg 8.0.1
- **Source**: `https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz`
- **Upstream Script Reference**: `third_party/psxavenc-adp/.github/scripts/build.sh` originally configured FFmpeg `8.0.1` with `--enable-gpl --enable-version3` and encoders/muxers disabled.
- **Android Build Configuration**: `tools/build-ffmpeg-android.sh` configures FFmpeg `8.0.1` as static libraries with **`--disable-gpl --disable-nonfree`** (GNU LGPL v2.1+) and enables required demuxers, decoders, parsers, built-in LGPL encoders, and muxers for offline encoding and reverse conversion.
- **External Codec License Note**: External encoder libraries are **NOT** bundled in the default LGPL build:
  - `libx264` (H.264): GPL v2+ — excluded.
  - `libmp3lame` (MP3 encoding): LGPL — external dependency, not built in default script.
  - `libvpx` (VP8/VP9 encoding for WebM): BSD — external dependency, not built in default script.
  - Built-in FFmpeg LGPL encoders enabled instead: `mpeg4`, `mjpeg`, `mpeg1video`, `mpeg2video`, `ffv1`, `rawvideo`, `png`, `aac`, `flac`, `opus`, `vorbis`, `alac`, `mp2`, `pcm_s16le`, `pcm_s16be`, `pcm_s24le`, `pcm_s24be`, `pcm_s32le`, `pcm_f32le`, `pcm_u8`.
- **LGPL Compliance Reminder**: When distributing binaries statically linked with LGPL FFmpeg, retain copyright notices, expose the exact FFmpeg configure flags (shown in Settings -> Native Build Info), provide corresponding FFmpeg source code, and support relinking with modified FFmpeg libraries. (Informational notice, not legal advice.)
