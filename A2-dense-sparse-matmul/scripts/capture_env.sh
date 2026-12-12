#!/usr/bin/env bash
# capture_env.sh - record the machine, OS and toolchain for one project.
#
# Usage:  scripts/capture_env.sh <output-folder> [output-name]
#         e.g. scripts/capture_env.sh data/raw   (from the project folder)
#              scripts/capture_env.sh data/raw env_rerun.txt
#
# Writes <output-folder>/<output-name> (default env.txt) as plain ASCII
# with LF line endings. Run from the project folder in Git Bash.
#
# Rules this script keeps:
#   - It never overwrites an existing file. An independent re-run uses a
#     new name (env_rerun.txt), so the committed env.txt stays as evidence.
#   - Every section records OK or FAIL. Any FAIL in a required section ends
#     the run with exit 1 and prints FAIL; the output is still written so
#     the failure can be read, but it is named <output-name>.FAILED.
#   - Ctrl+C prints INTERRUPTED, removes the temp file, and exits 130.
#   - It only reads. The one exception is the large-page smoke test inside
#     env_probe, which allocates and frees a single large page.
#
# Test hook: CAPTURE_ENV_FORCE_FAIL=<section> makes that section fail, so
# scripts/test_capture_env.sh can prove failures are reported.

set -u -o pipefail

usage() { echo "usage: $0 <project-folder> [output-name]" >&2; exit 2; }
if [ $# -lt 1 ] || [ $# -gt 2 ]; then usage; fi

project="${1%/}"
outname="${2:-env.txt}"
here="$(cd "$(dirname "$0")" && pwd)"
build="$here/build"

if [ ! -d "$project" ]; then
    echo "FAIL: project folder '$project' does not exist" >&2
    exit 2
fi
out="$project/$outname"
if [ -e "$out" ] || [ -e "$out.FAILED" ]; then
    echo "FAIL: $out (or $out.FAILED) already exists; choose a new output name" >&2
    exit 2
fi

tmp="$(mktemp "${TMPDIR:-/tmp}/capture_env.XXXXXX")"
trap 'rm -f "$tmp"; echo "INTERRUPTED" >&2; exit 130' INT TERM

required_failures=0
optional_failures=0

# Keep only tab, LF and printable ASCII. Strip CR and NUL (PowerShell and
# wsl.exe emit both); replace anything else with '?'.
clean() { LC_ALL=C tr -d '\r\000' | LC_ALL=C tr -c '\11\12\40-\176' '?'; }

# section <name> <required|optional> <command...>
section() {
    local name="$1" kind="$2"; shift 2
    local body rc
    if [ "${CAPTURE_ENV_FORCE_FAIL:-}" = "$name" ]; then
        body="forced failure (CAPTURE_ENV_FORCE_FAIL)"; rc=99
    else
        body="$("$@" 2>&1 | clean)"; rc=$?
    fi
    {
        echo "=== $name"
        printf '%s\n' "$body"
        if [ "$rc" -eq 0 ]; then
            echo "status: OK"
        else
            echo "status: FAIL (exit $rc, $kind)"
        fi
        echo
    } >> "$tmp"
    if [ "$rc" -ne 0 ]; then
        if [ "$kind" = required ]; then
            required_failures=$((required_failures + 1))
            echo "FAIL: section $name (exit $rc)" >&2
        else
            optional_failures=$((optional_failures + 1))
            echo "WARN: optional section $name (exit $rc)" >&2
        fi
    fi
}

# ---- section commands -------------------------------------------------

probe_cflags=(-std=c11 -O2 -Wall -Wextra -Werror)
build_probe() {
    mkdir -p "$build" &&
    gcc "${probe_cflags[@]}" -o "$build/env_probe.exe" "$here/env_probe.c" -lpsapi -ladvapi32 &&
    echo "built env_probe.exe with: gcc ${probe_cflags[*]} ... -lpsapi -ladvapi32"
}
run_probe() { "$build/env_probe.exe"; }

run_windows() {
    powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass \
        -File "$(cygpath -w "$here/env_windows.ps1")"
}

# Each value is computed first and checked, so a failing command fails the
# section instead of printing an empty value under "status: OK".
capture_info() {
    local commit dirty
    commit="$(git rev-parse HEAD)" || return 1
    dirty="$(git status --porcelain | wc -l | tr -d ' ')" || return 1
    echo "captured_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "project: $project"
    echo "repo_commit: $commit"
    echo "repo_dirty_files: $dirty"
}

toolchain() {
    local gv gt gitv
    gv="$(gcc --version | sed -n 1p)" || return 1
    gt="$(gcc -dumpmachine)" || return 1
    gitv="$(git --version)" || return 1
    echo "gcc: $gv"
    echo "gcc_target: $gt"
    echo "shell: $(uname -srm)"
    echo "bash: $BASH_VERSION"
    echo "git: $gitv"
}

python_info() {
    local py
    py="$(command -v python || command -v python3 || command -v py)" || {
        echo "python: not found"; return 1; }
    "$py" --version
    "$py" -c 'import sys, platform; print("python_impl:", platform.python_implementation(), sys.version.split()[0])'
    for mod in numpy pandas matplotlib scipy; do
        "$py" -c "import $mod; print('$mod:', $mod.__version__)" 2>/dev/null \
            || echo "$mod: not installed"
    done
}

vtune_info() {
    local v
    v="$(command -v vtune 2>/dev/null)"
    if [ -z "$v" ]; then
        for c in "/c/Program Files (x86)/Intel/oneAPI/vtune/latest/bin64/vtune.exe" \
                 "/c/Program Files/Intel/oneAPI/vtune/latest/bin64/vtune.exe"; do
            [ -x "$c" ] && v="$c" && break
        done
    fi
    if [ -z "$v" ]; then echo "vtune: not found"; return 1; fi
    "$v" --version 2>&1 | sed -n 1,3p
}

wsl_info() {
    # WSL only matters for A4 (ThreadSanitizer). Absent is a valid answer,
    # so this section reports it and still succeeds.
    if ! command -v wsl.exe >/dev/null 2>&1; then
        echo "wsl: not installed (no wsl.exe)"; return 0
    fi
    local st rc
    # wsl.exe writes UTF-16, so drop NUL and CR before matching text.
    st="$(wsl.exe --status 2>&1 | LC_ALL=C tr -d '\000\r')"; rc=$?
    if [ "$rc" -ne 0 ] || printf '%s' "$st" | grep -qi 'not installed'; then
        echo "wsl: not installed (wsl --status exit $rc)"; return 0
    fi
    printf '%s\n' "$st"
    wsl.exe --list --verbose 2>&1
    return 0
}

# ---- run ---------------------------------------------------------------

{
    echo "# Environment capture for $project"
    echo "# Written by scripts/capture_env.sh. Do not edit by hand."
    echo
} > "$tmp"

section capture   required capture_info
section toolchain required toolchain
section build_probe required build_probe
section probe     required run_probe
section windows   required run_windows
section python    optional python_info
section vtune     optional vtune_info
section wsl       optional wsl_info

{
    echo "=== summary"
    echo "required_failures: $required_failures"
    echo "optional_failures: $optional_failures"
} >> "$tmp"

trap - INT TERM

if [ "$required_failures" -gt 0 ]; then
    mv "$tmp" "$out.FAILED"
    echo "FAIL: $required_failures required section(s) failed; see $out.FAILED" >&2
    exit 1
fi

mv "$tmp" "$out"
if ! bash "$here/check_env.sh" "$out"; then
    mv "$out" "$out.FAILED"
    echo "FAIL: $out did not pass check_env.sh; renamed to $out.FAILED" >&2
    exit 1
fi
echo "PASS: wrote $out ($optional_failures optional warning(s))"
