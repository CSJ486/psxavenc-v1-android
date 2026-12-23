# Privacy Policy — PSX/PS1 Video Encoder & Converter

**Effective Date:** December 23, 2026  
**Application Name:** PSX/PS1 Video Encoder & Converter  
**Application ID:** `com.csj486.psxencoderandroidv1`  
**Creator / Developer:** RiziqMaulana (also known as CSJArchive / CSJA / CSJ486)

---

## 1. Overview
PSX/PS1 Video Encoder & Converter is an offline-first Android utility for encoding standard audio/video media into PlayStation 1 (PSX/PS1) formats and converting PSX media files into standard multimedia containers. We respect user privacy and design the application so that all media processing takes place locally on your device without telemetry, user accounts, or analytics.

## 2. Personal Information We Do Not Collect
This application does **not** collect, store on remote servers, sell, or share any of the following:
- Names, email addresses, account credentials, or profile details
- Advertising identifiers, analytics events, crash telemetry, or behavioral tracking
- Device identifiers, precise or coarse location, contacts, call logs, SMS, or camera/microphone recordings

## 3. Media & Local Files Processed On-Device
When you select video, audio, or PSX files for encoding, verification, or conversion:
- Files are read exclusively via Android's **Storage Access Framework (SAF)** (`ACTION_OPEN_DOCUMENT` / `ACTION_OPEN_DOCUMENT_TREE`) for URIs you explicitly pick.
- Selected media is copied temporarily into the application's private cache directory (`cacheDir/psx_encode_tmp` and `cacheDir/psx_encoded` / `cacheDir/psx_converted`) for native file-descriptor (`fd`) processing by `libpsxavenc.so` and FFmpeg 8.0.1.
- Temporary input staging files are deleted after each task finishes or during orphan temp cleanup (`SafFileHelper.cleanupOrphanTempFiles`).
- Encoded or converted outputs are saved only to the cache directory or the SAF output folder you explicitly choose. Neither your source files nor your outputs are ever transmitted off your device.

## 4. Network Access & Offline Operation
- **Zero Network Permission:** `AndroidManifest.xml` does **not** declare `android.permission.INTERNET` or `android.permission.ACCESS_NETWORK_STATE`.
- **Offline Native Core:** Static FFmpeg 8.0.1 inside the app is built with `--disable-network` and restricted exclusively to local `file,pipe` protocols.
- The application itself performs **no** background synchronization, remote API requests, or telemetry uploads.

## 5. External Links & Third-Party Websites (About Screen)
The **About / Information** screen contains optional developer & repository links (YouTube, Discord, DeviantArt, Internet Archive, X, and GitHub) plus upstream source references:
- Tapping a social link simply launches an Android system `Intent.ACTION_VIEW` (`CATEGORY_BROWSABLE`) so your chosen web browser or installed app can open that URL.
- **No** hidden in-app WebView, **no** link click analytics, **no** automatic redirects, and **no** tracking parameters are added by the app.
- Once you leave the app via an external link, the destination platform's own privacy policy governs your interaction with that website.

## 6. Permissions & System Integration
Based directly on `AndroidManifest.xml`, the application requests only:
- `android.permission.FOREGROUND_SERVICE` & `android.permission.FOREGROUND_SERVICE_DATA_SYNC`: Keeps long-running local media encoding/conversion jobs running reliably in a `dataSync` foreground service.
- `android.permission.POST_NOTIFICATIONS` (optional runtime permission on Android 13+): Displays local progress notifications during foreground encoding jobs.
- **No broad media/storage permissions** (`READ_EXTERNAL_STORAGE`, `WRITE_EXTERNAL_STORAGE`, `READ_MEDIA_VIDEO`, `READ_MEDIA_AUDIO`) are requested.

## 7. Analytics, Ads & Tracking SDKs
- There are **zero** advertising SDKs, **zero** analytics libraries, **zero** remote crash reporters, and **zero** social tracking pixels bundled in the APK.

## 8. Data Sharing & Third-Party Disclosures
Because we do not collect personal data or transmit user files off-device, we never sell, rent, disclose, or share user data with third parties.

## 9. Children's Privacy
The application does not knowingly collect any personal information from anyone, including children under the age of 13 or 16.

## 10. Data Retention & User Control
- All locally generated cache files live inside your device's private app storage.
- You can clear batch queues in the UI, delete SAF outputs from your chosen folder, or clear all app cache/storage at any time through **Android Settings → Apps → PSX/PS1 Video Encoder & Converter**.

## 11. Security Practices
- Strictly offline processing removes network interception exposure during encoding/conversion.
- Native JNI descriptor operations stay isolated to user-selected SAF documents and private app cache files.

## 12. Changes to This Privacy Policy
Updates to this document will be versioned alongside the application source repository and reflected in the bundled About → Privacy Policy viewer in updated releases.

## 13. Privacy Contact
If you have questions about privacy or this offline application, please contact the repository owner:
- **Developer:** RiziqMaulana (CSJArchive / CSJA / CSJ486)
- **GitHub Profile:** https://github.com/CSJ486/
- **Privacy Email:** `[Privacy Contact Pending — Add Repository Owner Contact Email Before Publication]`
