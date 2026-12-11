#!/usr/bin/env bash
# build.sh [OUT_DIR] [EXTRA_CFLAG...]
# Builds a2bench and test_a2 into OUT_DIR (default A2-dense-sparse-matmul/build,
# which git ignores). Windows (Git Bash / MSYS2 gcc) uses plat_win.c, Linux
# plat_posix.c. EXTRA_CFLAGs go to every file, e.g. -DMUTANT_ROWPTR_OFF.
#
# scalar.c is compiled with the auto-vectorizers off, so the scalar kernels
# stay scalar (tests/run_tests.sh checks the generated code). Everything is
# compiled for AVX2 + FMA explicitly (not -march=native), so the laptop and
# any test machine build the same instructions.
set -euo pipefail
A2="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$A2/build}"
shift || true
CC="${CC:-gcc}"
CFLAGS=(-std=c11 -O2 -Wall -Wextra -Werror -mavx2 -mfma "$@")
NOVEC=(-fno-tree-vectorize -fno-tree-slp-vectorize)
S="$A2/src"
mkdir -p "$OUT/obj"
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) exe=.exe; PLAT="$S/plat_win.c"; LIBS=(-lm) ;;
  *) exe=; PLAT="$S/plat_posix.c"; LIBS=(-lm -lpthread) ;;
esac
o="$OUT/obj"
"$CC" "${CFLAGS[@]}" "${NOVEC[@]}" -c "$S/scalar.c" -o "$o/scalar.o"
for f in simd matrix pool job; do
  "$CC" "${CFLAGS[@]}" -c "$S/$f.c" -o "$o/$f.o"
done
"$CC" "${CFLAGS[@]}" -c "$PLAT" -o "$o/plat.o"
OBJS=("$o/scalar.o" "$o/simd.o" "$o/matrix.o" "$o/pool.o" "$o/job.o" "$o/plat.o")
"$CC" "${CFLAGS[@]}" "$A2/tests/test_a2.c" "${OBJS[@]}" -o "$OUT/test_a2$exe" "${LIBS[@]}"
if [ -f "$S/a2bench.c" ]; then
  "$CC" "${CFLAGS[@]}" "$S/a2bench.c" "${OBJS[@]}" -o "$OUT/a2bench$exe" "${LIBS[@]}"
fi
echo "build: OK ($OUT)"
