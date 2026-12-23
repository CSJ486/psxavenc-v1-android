# PSX/PS1 Video Encoder & Converter

Android Studio application built on the upstream [`John-Spier/psxavenc-adp`](https://github.com/John-Spier/psxavenc-adp) repository pinned at commit `d014a2f322238f31ae46304f37f6dc69241372a6` (tag `0.3.2`, "Add support for ADP").

- **Application ID:** `com.csj486.psxencoderandroidv1`
- **Creator:** `RiziqMaulana` (`CSJArchive` / `CSJA` / `CSJ486`)
- **UI Architecture:** Classic Android Holo Dark XML Views (`@android:style/Theme.Holo` + `androidx.fragment.app.FragmentActivity`) for **Home**, **Encoder**, **Converter**, and **Settings**, plus a dedicated **Material 3 Jetpack Compose** `AboutActivity` accessible from both the top action bar (`ⓘ`) and **Settings → About, Licenses & Privacy**.
- **SDK Configuration:** `minSdk = 23`, `targetSdk = 28`, `compileSdk = 36`.
- **Native Stack:** NDK `30.0.16248370`, CMake `3.22.1`, C11, JNI, static LGPL **FFmpeg `8.0.1`** (`n8.0.1`, commit `894da5ca7d742e4429ffb2af534fcda0103ef593`).
- **ABIs:** `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64` (16 KB ELF aligned via `-Wl,-z,max-page-size=16384`).
- **Privacy & Offline Guarantee:** Zero network permissions (`AndroidManifest.xml` omits `INTERNET`), FFmpeg built with `--disable-network`, SAF-only file access, and local cache cleanup (`PRIVACY_POLICY.md`).

## Application Identity, About, Licenses & Privacy

- **Application License Notice:** `licenses/LICENSE-APPLICATION.txt` & `LICENSE-APP.txt` (`Application License: Not yet specified.`).
- **Open-Source Licenses & Third-Party Notices:** `licenses/LICENSE-PSXAVENC.txt`, `licenses/LICENSE-FFMPEG.txt`, `licenses/LICENSE-THIRD-PARTY.txt`, `licenses/third-party/APACHE-2.0.txt`, `licenses/third-party/ZLIB-NOTICE.txt` (all bundled offline under `app/src/main/assets/licenses/`).
- **Privacy Policy:** `PRIVACY_POLICY.md` (bundled offline under `app/src/main/assets/privacy/PRIVACY_POLICY.md`).
- **Physical PS1 Hardware Verification Kit:** `docs/hardware-verification/README.md` & `HARDWARE_TEST_REPORT_TEMPLATE.md`.

## Source Provenance

- Pristine upstream snapshot: `third_party/psxavenc-adp/` (verified by `scripts/fetch_psxavenc.sh` and `docs/SOURCE_MANIFEST.md`).
- Android-ported C core: `app/src/main/cpp/psxavenc-adp/`.
- Licenses and notices: `docs/THIRD_PARTY_NOTICES.md` and `licenses/`.

## Supported Formats

### Encoder (Media → PSX)
11 working formats + 1 explicitly disabled format:

| Format | Sector / Container | Status |
|---|---|---|
| `XA` / `XACD` | 2336 B / 2352 B XA-ADPCM | Implemented |
| `ADP` | AIFF-APCM container (2324 B blocks) | Implemented |
| `SPU` / `SPUI` | Raw / interleaved SPU-ADPCM | Implemented |
| `VAG` / `VAGI` | VAGp / VAGi ADPCM with header | Implemented |
| `STR` / `STRCD` | 2336 B / 2352 B MDEC + XA-ADPCM | Implemented |
| `STRV` | 2048 B video-only STR | Implemented |
| `SBS` | Raw aligned MDEC BS frames | Implemented |
| `STRSPU` | STR + SPU-ADPCM | **UNIMPLEMENTED upstream** (`assert(false)` when audio is present; cleanly rejected with `UNSUPPORTED_FEATURE`) |

Video codecs: BS `v2`, `v3`, `v3dc`.

### Reverse Converter (PSX → Multimedia)
Self-contained native C decoders (`psxavenc_psxdec.c`, `psxavenc_convert.c`) decode all 11 PSX formats (SPU-ADPCM, XA-ADPCM, IEEE 80-bit ADP headers, and MDEC BS v2/v3 IDCT → YUV420P) and mux/encode via static LGPL **FFmpeg `8.0.1`**.

| Output Format | Default Codecs | Default LGPL FFmpeg 8.0.1 Build |
|---|---|---|
| MP4, MKV, MOV | `mpeg4` + `aac` | Built-in |
| AVI | `mpeg4` + `mp2` | Built-in |
| MPEG-TS | `mpeg2video` + `mp2` | Built-in |
| WAV, AIFF | `pcm_s16le`, `pcm_s16be` | Built-in |
| FLAC | `flac` | Built-in |
| AAC (ADTS), M4A | `aac` | Built-in |
| OGG | `vorbis` | Built-in |
| Opus | `opus` | Built-in |
| MP3 | `libmp3lame` | **Not bundled** (requires external `libmp3lame`) |
| H.264 | `libx264` | **Not bundled** (requires external `libx264`) |
| WebM (VP8/VP9) | `libvpx` | **Not bundled** (requires external `libvpx`) |

## Repository Layout & FFmpeg Build Optimization

- Vendored/generated FFmpeg source trees and prebuilt binaries are **not** committed to Git (`.gitignore` excludes `.build/`, `.ffmpeg-build/`, `.ffmpeg-src/`, `app/src/main/cpp/ffmpeg-android/`, `*.a`, `*.o`, `*.tar.xz`, and build caches).
- Pinned release metadata lives in `tools/ffmpeg.lock` (`FFmpeg 8.0.1`, official tarball SHA-256 `05ee0b03119b45c0bdb4df654b96802e909e0a752f72e4fe3794f487229e5a41`, PGP key `FCF986EA15E6E293A5644F10B4322F04D67658D8`).
- `scripts/build-ffmpeg-android.sh` downloads, verifies (SHA-256 + GPG when available), compiles minimal LGPL static libraries + headers into `.build/ffmpeg/<abi>/`, and cleans temporary work trees.
- `app/src/main/cpp/CMakeLists.txt` resolves `FFMPEG_ROOT` (environment variable or `-DFFMPEG_ROOT=...`, defaulting to `<repo>/.build/ffmpeg`).

## Building Locally

### 1. Verify upstream source manifest
```bash
./scripts/fetch_psxavenc.sh --verify
```

### 2. Cross-build static LGPL FFmpeg `8.0.1`
```bash
export ANDROID_NDK_HOME="$ANDROID_SDK_ROOT/ndk/30.0.16248370"
./scripts/build-ffmpeg-android.sh --all
./scripts/build-ffmpeg-android.sh --verify
```
Single ABI build or clean rebuild:
```bash
./scripts/build-ffmpeg-android.sh --abi arm64-v8a
./scripts/build-ffmpeg-android.sh --clean --all
```

### 3. Build APKs and run tests
```bash
./gradlew assembleDebug assembleRelease testDebugUnitTest compileDebugAndroidTestKotlin -PforceNativeBuild=true
./tools/check-elf-alignment.sh app/build/intermediates/stripped_native_libs/debug app/build/intermediates/stripped_native_libs/release
./gradlew connectedDebugAndroidTest -PforceNativeBuild=true
```

### 4. Automated PS1 Emulator Playback Suite
```bash
./tests/ps1-emulator/emulator-test.sh
```
This script installs/verifies emulator dependencies and MIT-licensed OpenBIOS (plus PCSX-Redux CLI on hosts with `glibc >= 2.38`), encodes PSX test assets (`TESTSBS.BS`, `TESTV.STR`, `TESTCD.STR`, `TESTXA.XA`, `TESTSPU.SPU`, `TESTVAG.VAG`, `TESTADP.ADP`) with `psxavenc_host_cli` (ASan+UBSan+LSan), cross-compiles the bare-metal MIPS R3000A test player (`PLAYER.EXE`), authors an IEC-60908 Mode 2 CUE/BIN disc (`test-disc.cue`), boots it headlessly in Mednafen `1.29.0` + MIT OpenBIOS, and validates all 9 GPU HUD telemetry blocks, changing MDEC video frames, and `440 Hz` SPU/XA/STRCD audio output via FFT.

### 5. PiMP – PlayStation intelligent Movie Player Disc Builder
The **PiMP** tab (Material 3 Jetpack Compose) implements a clean-room Android disc-authoring workflow modeled on the **PiMP v0.1.9B** reference layout (`movieusa.cti`, `movieeur.cti`, `moviejap.cti`, `names.txt`, `system.cnf`, `movie.cue`):

- **STR Movie Management (`0.str`–`9.str`):** Single/multiple SAF import, sector/format probing (`STRCD` 2352 B vs `STRV` 2048 B vs 0 B placeholder), resolution/BS/XA-audio detection, replace/clear slots without silent renaming.
- **`names.txt` Binary Editor:** Exact 2,048-byte parser/validator/serializer preserving CRLF line endings, 15 editable ASCII chars per slot, reserved byte `0x00` before `]` (and detecting the reference `0x20` quirk on slot 9), instructions, and space padding.
- **PlayStation Region Presets:** USA (`NTSC-U`, `ntsc.exe`, `movieusa.cti`, `infousa.dat`), Europe (`PAL`, `pal.exe`, `movieeur.cti`, `infoeur.dat`), Japan (`NTSC-J`, `ntsc.exe`, `moviejap.cti`, `infojap.dat`) with video-system timing separated from console region checks.
  - Note: both `ntsc.exe` and `pal.exe` in the supplied reference files are 163,840 B PS-X EXEs whose header region string reads `"Sony Computer Entertainment Inc. for Europe area"`.
- **Legal & Non-Redistribution Policy:** Proprietary Sony Psy-Q executables (`ntsc.exe`, `pal.exe`), regional license sectors (`infousa.dat`, `infoeur.dat`, `infojap.dat`), `buildcd.exe`, and `stripiso.exe` are **never bundled** in this repository, APK, or public CI artifacts. Users may optionally import a legally licensed or open-source homebrew `PS-X EXE` (MZ/PE Windows executables are rejected) and opaque 37,632-byte `info*.dat` via SAF. No fake `PSX.EXE` or forged Sony license data is generated.
- **Disc Image Authoring:** Pure Kotlin replacement for `buildcd.exe` + `stripiso.exe` outputting `PiMP_Movie_Disc/` with raw `MODE2/2352` `movie.bin` + `movie.cue` (IEC-60908 EDC CRC-32 + ECMA-130 RS-PC P/Q ECC) and SHA-256 `disc_manifest.txt`, plus optional plain 2048-byte ISO 9660 (`movie.iso`, rejecting raw `STRCD` instead of silently renaming `.bin` to `.iso`). Every generated image is reopened and validated before reporting success.
- **Host CI Smoke Test:**
  ```bash
  ./tests/pimp/pimp-disc-test.sh --region all
  ```

## Honest Build & Verification Status

| Component | Status | Notes |
|---|---|---|
| FFmpeg Source Removed from Git | **REMOVED** | Removed `.ffmpeg-build/` (5,328 files), `app/src/main/cpp/ffmpeg-android/` (688 files), and ignored `.build/`, `*.tar.xz`, `*.a`, `*.o` in `.gitignore` |
| Automatic FFmpeg Download Script | **PASSED** | `scripts/build-ffmpeg-android.sh` + `tools/ffmpeg.lock` verify SHA-256 & PGP signature and build all 4 ABIs into `.build/ffmpeg/` |
| Static LGPL FFmpeg `8.0.1` (4 ABIs) | **PASSED** | Built & verified via `./scripts/build-ffmpeg-android.sh --verify` for `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64` at API 23 |
| Native `libpsxavenc.so` (4 ABIs) | **PASSED** | Linked via CMake `FFMPEG_ROOT` against `.build/ffmpeg/`; verified 16 KB alignment & JNI symbols across all 4 ABIs |
| Application ID & Package Migration | **PASSED** | `com.csj486.psxencoderandroidv1` across Gradle, Manifest, Kotlin, JNI (`JNI_OnLoad`), ProGuard, and Tests |
| Material 3 Compose `AboutActivity` & Identity | **PASSED** | Verified via unit/Robolectric Compose & `PackageManager` tests; offline license & privacy assets bundled |
| Upstream `psxavenc-adp` retrieval & SHA-256 manifest | **PASSED** | `scripts/fetch_psxavenc.sh --verify` passed all 16 checksums at commit `d014a2f322238f31ae46304f37f6dc69241372a6` |
| Shell syntax (`bash -n`) | **PASSED** | Verified `scripts/*.sh`, `tools/*.sh`, and `tests/ps1-emulator/*.sh` |
| Android JVM & Robolectric unit tests (`:app:testDebugUnitTest`) | **PASSED** | Verified pure logic, identity, PackageManager version lookup, social intents, offline assets, MainActivity/Settings launch, and Compose About subpages |
| Instrumentation test compilation (`:app:compileDebugAndroidTestKotlin`) | **PASSED** | Compiles cleanly; execution requires Android emulator/device (see below) |
| Host ASan + UBSan + LSan verification (ported C core) | **PASSED** | Encoders + verifier + `STRSPU` reject + converter roundtrips passed with 0 errors/leaks |
| 16 KB ELF alignment (`tools/check-elf-alignment.sh`) | **PASSED** | All `.so` binaries in both Debug and Release verified `>= 0x4000` (`16384`) |
| Debug & Release APKs (`app-debug.apk`, `app-release.apk`) | **PASSED** | Built, signed, and verified via `aapt2 dump badging` (`com.csj486.psxencoderandroidv1`, `sdkVersion:'23'`, `targetSdkVersion:'28'`) |
| PS1 emulator playback (`Mednafen` + `OpenBIOS`) | **PASSED** | `ALL_TESTS_PASSED` logged; 9/9 GPU HUD blocks, MDEC video frames, and `440 Hz` SPU/XA/STRCD audio verified |
| `androidTest` instrumentation execution | **NOT TESTED** | No Android emulator/KVM or physical device attached in container |
| GitHub Actions CI run (`.github/workflows/android.yml`) | **NOT TESTED** | Container has no `.git` repository or GitHub Actions runner; workflow updated with per-ABI `actions/cache@v4` |
| Physical PS1 hardware playback | **NOT TESTED** | No physical PlayStation console available; guide & report template provided in `docs/hardware-verification/` |

