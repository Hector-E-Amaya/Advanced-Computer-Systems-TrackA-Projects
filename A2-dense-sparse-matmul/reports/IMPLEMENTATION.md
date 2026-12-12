# Project A2: Implementation and correctness

This file holds the implementation detail behind the report
([REPORT.md](REPORT.md)): the kernels, how the thread pool and the scalar
builds are set up, and every correctness check. The report itself starts
from the experiments; its section 2 summarizes the validation.

## Kernels and threading

| Kernel | Variants measured |
| --- | --- |
| Dense GEMM C = A B | `gemm_naive` (scalar i-k-j), `gemm_tiled` (scalar, cache-tiled), `gemm_simd` (AVX2 + FMA 6x16 register-blocked micro-kernel with packing and cache tiling) |
| CSR SpMM C = A_csr B | `spmm_scalar`; `spmm_simd8/16/32` (AVX2 over B's columns, 1/2/4 accumulators per row block); column-major B: `spmm_scalar_cm`, `spmm_gather_cm` (AVX2 gather) |
| Conversion | dense to CSR (two passes: count, then fill), timed with its allocation |
| Roofs | `peak_fma` (12 independent FMA chains), `bw_read`, `bw_triad` |

Every kernel runs on a pinned pool at 1, 2, 4 (one thread per core) and 8
threads (with SMT); the scalar kernels are compiled with
`-fno-tree-vectorize -fno-tree-slp-vectorize` (A2 concern 1). This gives
the PDF's four cells (scalar, SIMD, threads, SIMD + threads) for both
families.

## Correctness checks (PDF common requirement 4)


- Every point is checked against an FP64 reference before it is timed:
  err/bound <= 1, with bound = gamma(t) x sum |a b| plus the reference's
  own error. The result buffer is filled with NaN first. A failure stops
  the run with exit 3. The largest err/bound in the run is 0.99
  (`checks.csv`); none failed.
- `tests/test_a2.c` (33 checks): generator statistics, conversion round
  trips, the check itself (it must reject a perturbed result), every
  kernel at every thread count, including sizes that are not multiples
  of the tiles, 0% and 100% density and empty rows, bit-identical results
  across thread counts, pool pinning and row splits.
- `tests/run_tests.sh` (20 checks): build with -Werror;
  the scalar kernels' generated code has no packed float instructions,
  and an -O3 build without the flags does (negative control); the
  micro-kernel and peak_fma keep at least 12 independent accumulators;
  runner errors, CSV invariants and the spread rule; a wrong kernel stops
  a2bench before any row is written; the plan and processing tests.
- 4 mutants, each caught (5-19 failing checks each): a wrong CSR row
  end, a dropped tile remainder, a gap between thread ranges, an
  unpinned pool.
- `tests/test_process.py` regenerates every processed file from the raw
  data and compares the bytes.
