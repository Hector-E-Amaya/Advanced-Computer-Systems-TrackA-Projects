#!/usr/bin/env bash
# check_env.sh - verify an env capture file before it is committed.
#
# Usage: tools/check_env.sh <env-file>
# Prints PASS or FAIL for each check and exits 1 if any check fails.
#
# Checks: plain ASCII with LF endings (no CR, no NUL, no other bytes),
# every required section present and OK, and the facts later analysis
# relies on actually present in the file.

set -u -o pipefail
[ $# -eq 1 ] || { echo "usage: $0 <env-file>" >&2; exit 2; }
f="$1"
[ -f "$f" ] || { echo "FAIL: $f not found"; exit 1; }

fails=0
check() { # check <description> <command...>
    local d="$1"; shift
    if "$@" >/dev/null 2>&1; then echo "PASS: $d"; else echo "FAIL: $d"; fails=$((fails + 1)); fi
}

only_ascii_lf() { [ "$(LC_ALL=C tr -d '\11\12\40-\176' < "$f" | wc -c)" -eq 0 ]; }
check "only printable ASCII, tab and LF (no CR, no NUL)" only_ascii_lf
check "ends with a newline" bash -c '[ "$(tail -c 1 "$1" | od -An -c | tr -d " ")" = "\n" ]' _ "$f"

for s in capture toolchain build_probe probe windows; do
    check "required section '$s' present and OK" \
        awk -v s="$s" '$0=="=== "s {f=1; next} /^=== /{f=0} f && /^status: OK$/ {ok=1} END {exit !ok}' "$f"
done
check "summary reports zero required failures" grep -qx 'required_failures: 0' "$f"

for key in '^brand: ' '^physical_cores: [1-9]' '^cores_with_smt: ' '^cache: level=L1' \
           '^large_page_minimum_bytes: ' '^large_page_test: ' '^process_elevated: ' \
           '^qpc_frequency_hz: [1-9]' '^EditionID +: ' '^FreePhysicalMemoryKB +: [0-9]' '^VirtualizationBasedSecurityStatus +: ' '^tlb(_valid_subleaves|_amd_l1): ' '^probe_failures: 0$'; do
    check "field present: $key" grep -Eq "$key" "$f"
done

if [ "$fails" -eq 0 ]; then echo "PASS: $f (all checks passed)"; exit 0; fi
echo "FAIL: $f has $fails failed check(s)"
exit 1
