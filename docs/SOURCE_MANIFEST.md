# Upstream Source Manifest

## Repository
- **URL**: `https://github.com/John-Spier/psxavenc-adp.git`
- **Pinned Commit SHA**: `d014a2f322238f31ae46304f37f6dc69241372a6`
- **Tag**: `0.3.2` (`Add support for ADP`)
- **Retrieval Status**: **PASSED** — cloned directly from GitHub via `git clone` and checked out to exact commit `d014a2f322238f31ae46304f37f6dc69241372a6` into `third_party/psxavenc-adp/`.
- **Pristine Upstream Copy**: `third_party/psxavenc-adp/` preserves original upstream files unaltered (`.git/` removed so it can be committed cleanly inside the Android project repo).
- **Android Integration Copy**: `app/src/main/cpp/psxavenc-adp/` contains the Android-ported copy; altered files carry top `ANDROID-PORT` modification notices and inline `// ANDROID-PORT:` markers while preserving all original zlib copyright headers.

## Retrieved Files & Verified SHA-256 Checksums

| File | SHA-256 |
| :--- | :--- |
| `.editorconfig` | `1835e2b35602b9670e45b41948bea486630fec8ad18d37672846e2dceadac0ac` |
| `.github/scripts/build.sh` | `15e3ac993a6e87bce44d63b91f6df9e95bc07baf43c6854c897b146d476f08ed` |
| `.github/scripts/mingw-cross.txt` | `7d83c89904bbd901a6f65a7c0520640d1a42b6a9ead3c1ffb85c444efbfd34ab` |
| `.github/workflows/build.yml` | `edbe4d96793d4518f7a117e7263a42fcc2b4abde8aaf8a58fc870b5ce6f48436` |
| `.gitignore` | `8fe115f97ea78c184660e510a7361c38928e1d87c50cde079ca5411abe78f66d` |
| `LICENSE` | `2ddfd918bdb56267df95e15e92a82e909ab6ef6156eef85d0a1a79f0fedd3431` |
| `README.md` | `6de1974610855f484baf95c5b041c8c104250bffbb6e4fc1d009679a3afcf101` |
| `meson.build` | `f2925c199d8dec0d9c3df9ffe1dcb50ddf4c3bff27cdaa143b8fc1c81a029b3b` |
| `libpsxav/adpcm.c` | `073c1481d51d507e3659538e5a88c6531645c3a24dc75410d87a511dd52771b9` |
| `libpsxav/cdrom.c` | `fd9b7965547c2a600013ee36b07f7e66fd48973f19e84bd0aca1a664de5097b5` |
| `libpsxav/libpsxav.h` | `ea004b786f039e43cb91fe3401924c34219de6505da662ebb171401e88a6cd2c` |
| `psxavenc/args.c` | `52741b315f4e860cb4250041946e7a844789b361f93d362f666b43683664a2da` |
| `psxavenc/args.h` | `65ce1c4ac507fb7926fc9ccb11275d4d51ce025162a13e0c5c8c2178d201cfbe` |
| `psxavenc/decoding.c` | `a3886ffa74ad0e3256ede111451e25735c0f0ef4f18996cb1e8c98d58cf78f79` |
| `psxavenc/decoding.h` | `86346a4804aed2e898e40b53fe8dfce232674c14fbbba480c9d9d58ecc634c2c` |
| `psxavenc/filefmt.c` | `74e92985ce99f7c265e0d6568904cc5cef8c361bd641b7889d3924d277709189` |
| `psxavenc/filefmt.h` | `51b859584866bc3cbcae35db026dac0aa93c3c6c81cca67d2a14751a79be6ab7` |
| `psxavenc/main.c` | `8bd787affd2479469ba2e90aefecbba759c6fedee3b1ef8ab0e21b6d6e4906e5` |
| `psxavenc/mdec.c` | `22effd792a69ae7e8dc319b61c0fef8bdc1dbc69e82c6fe69a2317aeb3f38e14` |
| `psxavenc/mdec.h` | `b08819e63fb65a6995cfcb1d6c14ce9980c160eabd36d7d5051ab79b2c122de4` |

## Upstream Bugs Noted & Patched in `app/src/main/cpp/psxavenc-adp/`
1. `libpsxav/adpcm.c`: `psx_audio_xa_encode()` wrote at `output - xa_offset` (underflowing the caller buffer by 16 bytes for `FORMAT_XA`), and `psx_audio_xa_encode_finalize()` subtracted `PSX_CDROM_SECTOR_SIZE` (2352) instead of `xa_sector_size` (2336 for `FORMAT_XA`). Patched safely with `// ANDROID-PORT:` marker to stage Mode 2 sectors in a 2352-byte aligned copy or use `xa_sector_size`.
2. `psxavenc/mdec.c`: `encode_sector_str()` used `frame_size = width * height * 2` instead of NV21's actual `3 * width * height / 2`, and `flush_bits()` did not guard the second byte write. Patched with `// ANDROID-PORT:` marker.
3. `psxavenc/decoding.c`: `close_av_data()` called `avformat_free_context()` instead of `avformat_close_input()`, and omitted `avcodec_free_context(&video_codec_context)` and `sws_freeContext(scaler)`. Fixed in the Android port.
4. `psxavenc/filefmt.c`: `encode_file_strspu()` has `assert(false)` when `audio_stream != NULL` (because `strspu` is unimplemented upstream); `FORMAT_STRV` (video-only) works safely, and `FORMAT_STRSPU` is rejected honestly before encoding.

## FFmpeg Baseline
- **Version**: `8.0.1` (`https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz`)
- **Upstream script reference**: `third_party/psxavenc-adp/.github/scripts/build.sh` used `--enable-gpl --enable-version3` with encoders/muxers disabled.
- **Android cross-compile script**: `tools/build-ffmpeg-android.sh` builds FFmpeg `8.0.1` with `--disable-gpl --disable-nonfree` (LGPL v2.1+ configuration) and enables required decoders, parsers, demuxers, built-in LGPL encoders, and muxers for offline operation.
