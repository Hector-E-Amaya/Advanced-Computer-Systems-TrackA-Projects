#!/usr/bin/env bash
# test_capture_env.sh - failure-path tests for capture_env.sh and check_env.sh.
#
# Usage: scripts/test_capture_env.sh        (from the project folder, in Git Bash)
#
# Each test prints PASS or FAIL; the script exits 1 if any test fails.
# All scratch output goes to a temporary folder that is removed at the end.
# The real project folders are never written.

set -u -o pipefail
here="$(cd "$(dirname "$0")" && pwd)"
cap="$here/capture_env.sh"
chk="$here/check_env.sh"

scratch="$(mktemp -d "${TMPDIR:-/tmp}/test_capture_env.XXXXXX")"
trap 'rm -rf "$scratch"' EXIT
trap 'echo "INTERRUPTED"; exit 130' INT TERM

fails=0
ok()  { echo "PASS: $1"; }
bad() { echo "FAIL: $1"; fails=$((fails + 1)); }

# 1. Missing project folder is refused.
"$cap" "$scratch/no_such_folder" >/dev/null 2>&1; rc=$?
if [ "$rc" -eq 2 ]; then ok "missing project folder -> exit 2"; else bad "missing project folder (exit $rc)"; fi

# 2. An existing output file is never overwritten.
mkdir -p "$scratch/p2"; echo "keep me" > "$scratch/p2/env.txt"
"$cap" "$scratch/p2" >/dev/null 2>&1; rc=$?
if [ "$rc" -eq 2 ] && [ "$(cat "$scratch/p2/env.txt")" = "keep me" ]; then
    ok "existing env.txt refused and left unchanged"
else
    bad "existing env.txt (exit $rc)"
fi

# 3. A required section that fails gives exit 1, a .FAILED file, no env.txt.
mkdir -p "$scratch/p3"
CAPTURE_ENV_FORCE_FAIL=probe "$cap" "$scratch/p3" >/dev/null 2>"$scratch/p3.err"; rc=$?
if [ "$rc" -eq 1 ] && [ -f "$scratch/p3/env.txt.FAILED" ] && [ ! -e "$scratch/p3/env.txt" ] \
   && grep -q 'FAIL: section probe' "$scratch/p3.err"; then
    ok "forced required failure -> exit 1, env.txt.FAILED, FAIL printed"
else
    bad "forced required failure (exit $rc)"
fi

# 4. An optional section that fails is a warning, not a failure.
mkdir -p "$scratch/p4"
CAPTURE_ENV_FORCE_FAIL=vtune "$cap" "$scratch/p4" >/dev/null 2>"$scratch/p4.err"; rc=$?
if [ "$rc" -eq 0 ] && [ -f "$scratch/p4/env.txt" ] && grep -q 'WARN: optional section vtune' "$scratch/p4.err" \
   && grep -q 'status: FAIL (exit 99, optional)' "$scratch/p4/env.txt"; then
    ok "forced optional failure -> exit 0 with WARN recorded in the file"
else
    bad "forced optional failure (exit $rc)"
fi

# 5. A clean run passes check_env.sh. (p4's file is a full capture.)
good="$scratch/p4/env.txt"
if [ -f "$good" ] && "$chk" "$good" >/dev/null; then ok "real capture passes check_env.sh"
else bad "real capture does not pass check_env.sh"; fi

# 6. check_env.sh catches bad files (mutants of the good capture).
if [ -f "$good" ]; then
    sed 's/$/\r/' "$good" > "$scratch/m_crlf.txt"
    { cat "$good"; printf 'x\000y\n'; } > "$scratch/m_nul.txt"
    { cat "$good"; printf 'caf\303\251\n'; } > "$scratch/m_utf8.txt"
    awk '/^=== windows$/{skip=1} /^=== python$/{skip=0} !skip' "$good" > "$scratch/m_nowin.txt"
    sed 's/^large_page_test: .*$//' "$good" > "$scratch/m_nolp.txt"
    sed 's/^required_failures: 0$/required_failures: 1/' "$good" > "$scratch/m_reqfail.txt"
    head -c -1 "$good" > "$scratch/m_nonl.txt"
    for m in crlf nul utf8 nowin nolp reqfail nonl; do
        if "$chk" "$scratch/m_$m.txt" >/dev/null 2>&1; then
            bad "check_env.sh missed mutant '$m'"
        else
            ok "check_env.sh catches mutant '$m'"
        fi
    done
fi

# 6b. Regression S1-7: --final must reject a capture whose values are wrong
# even though every field is present.
if [ -f "$good" ]; then
    final_good="$scratch/f_good.txt"
    sed -e 's/^repo_dirty_files: .*/repo_dirty_files: 0/' \
        -e 's/^lock_memory_privilege_enabled: .*/lock_memory_privilege_enabled: 1/' \
        -e 's/^large_page_test: .*/large_page_test: PASS (valid=1 large_page=1)/' "$good" > "$final_good"
    if grep -q '^lock_memory_privilege_enabled: 1' "$final_good" && "$chk" --final "$final_good" >/dev/null 2>&1; then
        ok "--final accepts a capture with good values"
    else
        bad "--final rejects a capture with good values (or the probe printed no privilege line)"
    fi
    sed 's/^large_page_test: .*/large_page_test: ALLOC_FAILED (GetLastError=1450)/' "$final_good" > "$scratch/f_alloc.txt"
    sed 's/^large_page_test: .*/large_page_test: SKIPPED (privilege not enabled)/' "$final_good" > "$scratch/f_skip.txt"
    sed 's/^lock_memory_privilege_enabled: .*/lock_memory_privilege_enabled: 0/' "$final_good" > "$scratch/f_priv.txt"
    sed 's/^repo_dirty_files: .*/repo_dirty_files: 3/' "$final_good" > "$scratch/f_dirty.txt"
    for m in alloc skip priv dirty; do
        if "$chk" --final "$scratch/f_$m.txt" >/dev/null 2>&1; then
            bad "--final missed bad value '$m'"
        else
            ok "--final catches bad value '$m'"
        fi
    done
fi

# 7. An interrupt during a run prints INTERRUPTED and leaves no output file.
# SIGTERM is used because background jobs in a script ignore SIGINT; Ctrl+C
# goes through the same trap in capture_env.sh.
mkdir -p "$scratch/p7"
"$cap" "$scratch/p7" >/dev/null 2>"$scratch/p7.err" &
pid=$!
sleep 1
kill -TERM "$pid" 2>/dev/null
wait "$pid" 2>/dev/null; rc=$?
if [ -e "$scratch/p7/env.txt" ] && [ "$rc" -eq 0 ]; then
    echo "SKIP: run finished before the interrupt arrived; INTERRUPTED path not exercised"
elif [ "$rc" -eq 130 ] && grep -q INTERRUPTED "$scratch/p7.err" && [ ! -e "$scratch/p7/env.txt" ]; then
    ok "interrupt -> exit 130, INTERRUPTED printed, no env.txt left"
else
    bad "interrupt (exit $rc)"
fi

# 8. Regression (Step 1 review): outside a git repo, the capture section
# must fail instead of writing an empty repo_commit under "status: OK".
mkdir -p "$scratch/nogit/p8"
( cd "$scratch/nogit" && GIT_CEILING_DIRECTORIES="$scratch" "$cap" p8 >/dev/null 2>"$scratch/p8.err" ); rc=$?
if [ "$rc" -eq 1 ] && grep -q 'FAIL: section capture' "$scratch/p8.err" && [ ! -e "$scratch/nogit/p8/env.txt" ]; then
    ok "no git repo -> capture section FAIL, no env.txt"
else
    bad "no git repo (exit $rc)"
fi

echo
if [ "$fails" -eq 0 ]; then echo "PASS: all capture_env tests"; exit 0; fi
echo "FAIL: $fails test(s) failed"
exit 1
