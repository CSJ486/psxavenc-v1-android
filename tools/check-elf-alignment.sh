#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 1 ]; then
    echo "Usage: $0 <path-to-.so-or-directory> [...]" >&2
    exit 2
fi

if ! command -v readelf >/dev/null 2>&1; then
    echo "ERROR: readelf not found in PATH." >&2
    exit 1
fi

MIN_ALIGN=16384
FAILED=0

check_so() {
    local so_file="$1"
    local found_load=0
    while IFS= read -r line; do
        if [[ "${line}" =~ ^[[:space:]]*LOAD ]]; then
            found_load=1
            local align_token
            align_token="$(awk '{print $NF}' <<< "${line}")"
            local align_val=$((align_token))
            if [ "${align_val}" -lt "${MIN_ALIGN}" ]; then
                echo "FAIL: ${so_file} has PT_LOAD alignment ${align_token} (< 0x4000 / 16384)" >&2
                FAILED=1
            fi
        fi
    done < <(readelf -lW "${so_file}")

    if [ "${found_load}" -eq 0 ]; then
        echo "FAIL: ${so_file} has no PT_LOAD segments" >&2
        FAILED=1
    else
        echo "OK: ${so_file} PT_LOAD alignment >= 16384"
    fi
}

for target in "$@"; do
    if [ -d "${target}" ]; then
        while IFS= read -r -d '' so; do
            check_so "${so}"
        done < <(find "${target}" -type f -name '*.so' -print0)
    elif [ -f "${target}" ]; then
        check_so "${target}"
    else
        echo "WARN: skipping missing path ${target}" >&2
    fi
done

exit "${FAILED}"
