#!/usr/bin/env bash
# build.sh [OUT_DIR] [EXTRA_CFLAG...] - builds a4bench and test_a4 into
# OUT_DIR (default A4-concurrent-data-structures/build, ignored by git).
# Windows (Git Bash / MSYS2 gcc) uses plat_win.c and SRWLOCK, Linux
# plat_posix.c and pthread_rwlock. EXTRA_CFLAGs go to every file, e.g.
# -DMUTANT_FIND_UNLOCKED or -fsanitize=thread.
set -euo pipefail
A4="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$A4/build}"
shift || true
CC="${CC:-gcc}"
CFLAGS=(-std=c11 -O2 -g -Wall -Wextra -Werror "$@")
S="$A4/src"
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) exe=.exe; PLAT="$S/plat_win.c"; LIBS=(-lm) ;;
  *) exe=; PLAT="$S/plat_posix.c"; LIBS=(-lm -lpthread) ;;
esac
mkdir -p "$OUT"
"$CC" "${CFLAGS[@]}" "$A4/tests/test_a4.c" "$S/ht.c" "$PLAT" -o "$OUT/test_a4$exe" "${LIBS[@]}"
if [ -f "$S/a4bench.c" ]; then
  "$CC" "${CFLAGS[@]}" "$S/a4bench.c" "$S/ht.c" "$S/pool.c" "$PLAT" -o "$OUT/a4bench$exe" "${LIBS[@]}"
fi
echo "build: OK ($OUT)"
