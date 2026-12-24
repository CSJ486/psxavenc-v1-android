#!/usr/bin/env bash
set -euo pipefail

REPORT_DIR="app/build/reports/androidTests"
LOG_FILE="${REPORT_DIR}/instrument.log"
APP_PKG="com.csj486.psxencoderandroidv1"
TEST_PKG="${APP_PKG}.test"
APP_APK="app/build/outputs/apk/debug/app-debug.apk"
TEST_APK="app/build/outputs/apk/androidTest/debug/app-debug-androidTest.apk"

mkdir -p "${REPORT_DIR}"

echo "Waiting for emulator boot & PackageManager readiness..."
adb wait-for-device
EMULATOR_READY=0
for i in $(seq 1 90); do
  BOOT="$(adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r' || true)"
  PM_OK="$(adb shell pm path android 2>/dev/null | tr -d '\r' || true)"
  if [ "${BOOT}" = "1" ] && [ -n "${PM_OK}" ]; then
    echo "Emulator ready after ${i} checks."
    EMULATOR_READY=1
    break
  fi
  sleep 2
done
if [ "${EMULATOR_READY}" -ne 1 ]; then
  echo "ERROR: Emulator did not finish booting / PackageManager not ready." >&2
  exit 1
fi

adb shell df -h /data /data/local/tmp || true
adb logcat -c || true

# Bypass ddmlib SplitApkInstaller streaming pipe (times out at 240s on large 4-ABI + SAMPLE.AVI APKs)
install_apk_reliable() {
  local local_apk="$1"
  local remote_name="$2"
  local remote_path="/data/local/tmp/${remote_name}"
  local attempt
  local install_out
  local install_rc

  if [ ! -f "${local_apk}" ]; then
    echo "ERROR: APK not found: ${local_apk}" >&2
    return 1
  fi

  for attempt in 1 2 3; do
    echo "Installing ${local_apk} (attempt ${attempt}/3 via adb push + pm install)..."
    adb shell rm -f "${remote_path}" >/dev/null 2>&1 || true
    if adb push "${local_apk}" "${remote_path}"; then
      set +e
      install_out="$(adb shell pm install -r -t -g "${remote_path}" 2>&1)"
      install_rc=$?
      set -e
      echo "${install_out}"
      adb shell rm -f "${remote_path}" >/dev/null 2>&1 || true
      if [ "${install_rc}" -eq 0 ] && printf '%s\n' "${install_out}" | tr -d '\r' | grep -q '^Success$'; then
        return 0
      fi
    fi
    echo "Install attempt ${attempt} failed; retrying after 5s..."
    adb shell rm -f "${remote_path}" >/dev/null 2>&1 || true
    sleep 5
  done

  echo "ERROR: Failed to install ${local_apk} after 3 attempts." >&2
  return 1
}

adb uninstall "${APP_PKG}" >/dev/null 2>&1 || true
adb uninstall "${TEST_PKG}" >/dev/null 2>&1 || true
install_apk_reliable "${APP_APK}" "app-debug.apk"
install_apk_reliable "${TEST_APK}" "app-debug-androidTest.apk"

echo "Running instrumentation tests..."
set +e
adb shell am instrument -w -r \
  "${TEST_PKG}/androidx.test.runner.AndroidJUnitRunner" \
  | tr -d '\r' | tee "${LOG_FILE}"
INST_RC=${PIPESTATUS[0]}
set -e

if [ "${INST_RC}" -ne 0 ] || \
   grep -qE '^FAILURES!!!|Process crashed\.|^INSTRUMENTATION_STATUS_CODE: -(1|2)$|^INSTRUMENTATION_RESULT: shortMsg=' "${LOG_FILE}" || \
   ! grep -qE '^OK \([1-9][0-9]* tests?\)' "${LOG_FILE}"; then
  echo "ERROR: Instrumentation tests failed (rc=${INST_RC}). Capturing logcat tail..." >&2
  adb logcat -d -t 500 > "${REPORT_DIR}/logcat_failure.txt" || true
  exit 1
fi

echo "Instrumentation tests passed!"
