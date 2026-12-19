# PSX Video Encoder (Android Port of psxavenc-hd)

Android application and native JNI wrapper around `ggieggie/psxavenc-hd` (upstream commit `510b11ba44725037ce0b8ab043819fab6b16a33c`) supporting single-file and batch media conversion via Storage Access Framework and an `EncodeService` foreground service, plus an independent structural output verifier (`psxavenc_verify`).

> Note: Package `com.example.psxvideoencoder` (with Gradle `namespace = "com.example"` and placeholder `applicationId = "com.aistudio.psxvideoencoder.m8q4tv"`) is a placeholder; rename before distribution. Release signing keys are excluded from version control and must be supplied by the repository owner.

## Prerequisites

- **JDK 17**
- **Android SDK** Platform `android-36`, Build Tools `36.0.0`
- **Android NDK** `30.0.16248370` (r30 LTS) and **CMake** `3.22.1`
- **Git**, **make**, **pkg-config**, standard GNU build tools, and **binutils** (`readelf`)

## 1. Cross-Building FFmpeg (Pinned LGPL `n7.1.6`)

FFmpeg is statically compiled per ABI without GPL or nonfree components (`--disable-gpl --disable-nonfree`):

```bash
export ANDROID_NDK_HOME="$ANDROID_SDK_ROOT/ndk/30.0.16248370"
./tools/build-ffmpeg-android.sh arm64-v8a
./tools/build-ffmpeg-android.sh armeabi-v7a
./tools/build-ffmpeg-android.sh x86
./tools/build-ffmpeg-android.sh x86_64
```

Outputs are installed into `app/src/main/cpp/ffmpeg-android/<abi>/{include,lib,BUILD_INFO.txt}`.

## 2. Building the Android APK & Native `.so` Libraries

Once all four FFmpeg ABIs exist under `app/src/main/cpp/ffmpeg-android/`, build the Debug APK and run JVM unit tests:

```bash
./gradlew assembleDebug testDebugUnitTest -PforceNativeBuild=true
```

Built shared libraries end up at:
`app/build/intermediates/stripped_native_libs/debug/stripDebugDebugSymbols/out/lib/<abi>/libpsxavenc.so`

Verify 16 KB ELF page alignment on all shipped shared libraries (`PT_LOAD` alignment `>= 0x4000`):

```bash
./tools/check-elf-alignment.sh app/build/intermediates/stripped_native_libs/debug
```

To run Android instrumentation tests on a connected emulator/device:

```bash
./gradlew connectedDebugAndroidTest -PforceNativeBuild=true
```

## 3. Host CLI & Structural Verifier Checks (V6 / V7)

*Note: Neither the Meson host build nor these host commands were run in the AI Studio build container because NDK, CMake, and FFmpeg development headers are not installed here.*

To compile and run the host tools against system FFmpeg 7.1 development packages on Linux with AddressSanitizer/UBSan/LeakSanitizer:

```bash
meson setup build-host app/src/main/cpp/psxavenc-hd -Db_sanitize=address,undefined
ninja -C build-host
```

Run an encode and verify the output with `psxavenc-verify` (expected exit code `0`, zero `ERROR` issues, matched `framesEncoded`):

```bash
./build-host/psxavenc -t str2cd -f 37800 -b 4 -c 2 -s 320x240 -r 15 -x 2 input.mp4 out.str
./build-host/psxavenc-verify out.str str2cd
```

If ASan/LSan/UBSan reports any leak or undefined behavior on exit, the command returns non-zero with a stack trace.

### Independent FFmpeg Read-Back Note (V7)

FFmpeg's `psxstr` demuxer reads raw 2352-byte sectors (`str2cd`). To inspect `str2` (2336-byte sectors) with FFmpeg's `psxstr` demuxer, wrap each 2336-byte sector with a 16-byte CD-ROM sync/MSF/mode-2 header first. Read-back proves sector/packet framing structure, not audio/video playback timing or original PlayStation console hardware compatibility.

## Documented Encoder Behavior & Silent-Sector Policy

- **Silent audio fallback (N16 / U7):** When an input clip's audio track ends before its video track in `str2`/`str2cd` mode, this port encodes an explicit silent XA-ADPCM audio sector (`0` samples) for remaining audio slots instead of writing stale video buffers from previous slots.
- **No raw-disc ECC (U17):** `calculate_edc_data` writes only the 4-byte Form 1 EDC; the P/Q ECC area remains zero.
- **Audio/video lengths (U8):** Fixed `-x` sector interleave cannot keep audio and video synchronized once frames exceed CD data rate. Enable `-P` (`timeProportionalAudio`, experimental N19 deviation) to schedule audio sectors proportionally to encoded video media time.

## What Has NOT Been Verified

- FFmpeg `tools/build-ffmpeg-android.sh` cross-compilation for `arm64-v8a`, `armeabi-v7a`, `x86`, and `x86_64` has **NOT** been executed here (`UNVERIFIED`).
- Native C compilation of `libpsxavenc.so` via CMake / Android NDK `30.0.16248370` has **NOT** been executed here (`UNVERIFIED`).
- `tools/check-elf-alignment.sh` has **NOT** been executed against built `.so` binaries (`UNVERIFIED`).
- `.github/workflows/android.yml` has **NOT** been executed on GitHub Actions (`UNVERIFIED`).
- Meson host build (`psxavenc` / `psxavenc-verify`), LeakSanitizer/UBSan host run, `androidTest` instrumentation suite, and playback on PlayStation hardware or emulators have **NOT** been performed (`NOT DONE`).
- Container Gradle/AGP versions (`AGP 9.1.1`, `Gradle 9.3.1` pinned by the workspace) differ from the prompt's external pin (`AGP 9.5.3`, `Gradle 9.6.0`).
