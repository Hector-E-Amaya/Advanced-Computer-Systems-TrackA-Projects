#!/usr/bin/env bash
# build.sh [OUT_DIR] [EXTRA_CFLAG...] - builds a3bench and test_a3 into OUT_DIR
# (default A3-membership-filters/build, ignored by git). Windows (Git Bash /
# MSYS2 gcc) uses plat_win.c, Linux plat_posix.c. EXTRA_CFLAGs go to every
# file, e.g. -DMUTANT_CUCKOO_ALT. AVX2 + FMA explicitly, as in A2.
set -euo pipefail
A3="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$A3/build}"
shift || true
CC="${CC:-gcc}"
CFLAGS=(-std=c11 -O2 -Wall -Wextra -Werror -mavx2 -mfma "$@")
S="$A3/src"
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) exe=.exe; PLAT="$S/plat_win.c"; LIBS=(-lm) ;;
  *) exe=; PLAT="$S/plat_posix.c"; LIBS=(-lm -lpthread) ;;
esac
mkdir -p "$OUT"
"$CC" "${CFLAGS[@]}" "$A3/tests/test_a3.c" "$S/filters.c" -o "$OUT/test_a3$exe" "${LIBS[@]}"
"$CC" "${CFLAGS[@]}" "$S/a3bench.c" "$S/filters.c" "$S/pool.c" "$PLAT" -o "$OUT/a3bench$exe" "${LIBS[@]}"
echo "build: OK ($OUT)"
