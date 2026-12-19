# Third-Party Notices

## 1. psxavenc-hd (upstream)

- Repository: https://github.com/ggieggie/psxavenc-hd
- Pinned commit: `510b11ba44725037ce0b8ab043819fab6b16a33c` (2025-02-18)
- License: zlib-style license (preserved verbatim at `app/src/main/cpp/psxavenc-hd/LICENSE`)
- Authors named in upstream headers: Ben "GreaseMonkey" Russell, Adrian "asie" Siekierka, spicyjpeg
- Altered files (`libpsxav/adpcm.c`, `psxavenc/common.h`, `psxavenc/decoding.c`, `psxavenc/filefmt.c`, `psxavenc/mdec.c`, `psxavenc/psxavenc.c`, `meson.build`) carry top alteration notices and `// ANDROID-PORT:` comments marking each change.

```text
Copyright (c) 2019 Ben "GreaseMonkey" Russell
Copyright (c) 2019, 2020, 2023 Adrian "asie" Siekierka

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

## 2. FFmpeg

- Tag: `n7.1.6`
- Commit: `bfc1195a2bc9b3d88cd4d1fddfb23193a6ef08ee`
- Repository: https://github.com/FFmpeg/FFmpeg
- Intended configuration: `--disable-gpl --disable-nonfree` (no `--enable-version3`), producing static LGPL v2.1+ libraries (`libavformat`, `libavcodec`, `libswresample`, `libswscale`, `libavutil`) linked statically into `libpsxavenc.so`.

### Distribution & LGPL Notice (Informational, Not Legal Advice)

If binary builds of this application containing statically linked FFmpeg libraries are distributed to third parties, LGPL v2.1+ obligations apply:
1. Retain all FFmpeg copyright notices and distribute a copy of the GNU LGPL v2.1+ text.
2. Provide or offer the corresponding FFmpeg source code and exact configure options recorded in `app/src/main/cpp/ffmpeg-android/<abi>/BUILD_INFO.txt` and runtime `psxavenc_build_info()`.
3. Provide a mechanism allowing recipients to relink the application or native library with a modified version of FFmpeg (for example, releasing relinkable object archives or Gradle/CMake build inputs). How relinking is provided for distribution is a decision for the repository owner.
