#!/usr/bin/env bash
# build.sh [OUT_DIR] [EXTRA_CFLAG...]
# Builds the A1 programs into OUT_DIR (default A1-os-cpu-features/build,
# which git ignores). On Windows (Git Bash / MSYS2): a1bench.exe,
# test_win.exe, test_chase.exe, lp_holder.exe. Elsewhere: test_chase only (the portable
# part). EXTRA_CFLAGs are passed to the compiler, e.g. -DMUTANT_FALLBACK.
set -euo pipefail
A1="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$A1/build}"
shift || true
CC="${CC:-gcc}"
CFLAGS=(-std=c11 -O2 -Wall -Wextra -Werror -mavx2 -mfma "$@")
mkdir -p "$OUT"
S="$A1/src"
T="$A1/tests"
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) win=1; exe=.exe ;;
  *) win=0; exe= ;;
esac
"$CC" "${CFLAGS[@]}" "$T/test_chase.c" "$S/chase.c" "$S/kernels.c" -o "$OUT/test_chase$exe"
if [ "$win" = 1 ]; then
  LIBS=(-lpsapi -ladvapi32)
  "$CC" "${CFLAGS[@]}" "$S/a1bench.c" "$S/chase.c" "$S/kernels.c" "$S/plat_win.c" \
    -o "$OUT/a1bench.exe" "${LIBS[@]}"
  "$CC" "${CFLAGS[@]}" "$T/test_win.c" "$S/plat_win.c" -o "$OUT/test_win.exe" "${LIBS[@]}"
  "$CC" "${CFLAGS[@]}" "$S/lp_holder.c" -o "$OUT/lp_holder.exe" -ladvapi32
fi
echo "build: OK ($OUT)"
