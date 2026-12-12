# Project A2: Dense vs. Sparse Matrix Multiplication, Report

ECSE 4320/6320 Advanced Computer Systems, Track A (190 points). Intel Core
i3-1125G4 (Tiger Lake, 4 cores / 8 threads, AVX2 + FMA) laptop, Windows 11,
single-channel DDR4-3200.

At what density and structure does a CSR sparse x dense multiply (SpMM)
beat a dense GEMM on this laptop, why there, and when does converting a
dense matrix to CSR pay for itself? Pre-registered predictions and
analysis rules: [HYPOTHESES.md](HYPOTHESES.md), committed before any
measurement (commit 916fdab) and not edited afterwards; each verdict is
tested against the falsifier written there and scored in section 5.
Every number below comes from a file in `data/processed/` (also rendered
in [RESULTS_TABLES.md](RESULTS_TABLES.md)), made by `scripts/process.py`
from `data/raw/`; the file is named next to each table. "Model" marks
every number that is computed rather than measured (rule R9). AI-use
note, including the student's concerns about the tests and results:
[AI-USE.md](AI-USE.md).

**Headline.**
- **Break-even density d\* is about 20% at N = 512** (19.9% at 1 thread,
  21.0% at 4), 40-43% at N = 64 and 13.5% at 4096 x 4096. It follows
  d\* = P_s / P_d, the ratio of the two kernels' useful GFLOP/s: sparse
  does useful work about five times slower than dense does useless work.
  At 0.1% density SpMM is at least 54x faster.
- **SIMD is worth 19.8x on dense GEMM**, not 8x: register blocking puts
  the AVX2 micro-kernel at 79% of the measured 117.3 GFLOP/s peak. On
  SpMM SIMD is worth 4.3-5.0x.
- **Roofline:** dense is compute-bound at 71-84% of peak. SpMM reaches
  only 10-19% of peak and does not speed up as its compulsory intensity
  rises; it runs at 0.61-0.87x of a model in which every nonzero reads one
  row of B from L3.
- **SMT has opposite effects:** dense GEMM loses 14% from 4 to 8
  threads (busy FMA ports), the SIMD SpMM gains 13-25% (hidden latency).
- **Conversion to CSR** pays back within 0.61-0.68 multiplies at <= 1%
  density (1 thread) and never above d\*.
- **AI-resilience checkpoint:** the AVX2 gather kernel on column-major B,
  an "optimized" design, is 2.31x slower than plain scalar SpMM on
  row-major B (section 8.1).
- **Hypotheses:** 3 confirmed, 8 falsified; only H3 changes with
  unflagged repetitions, and it is marked load-sensitive (section 9).

## 1. System configuration and methodology

All kernels are my own (no BLAS). Each runs on a pinned thread pool at 1,
2, 4 (one thread per core) and 8 threads (with SMT), which gives the
PDF's four cells (scalar, SIMD, threads, SIMD + threads) for both
families. The scalar kernels are compiled with `-fno-tree-vectorize
-fno-tree-slp-vectorize` (A2 concern 1). Correctness tests are in
section 2.

| Kernel | Variants measured |
| --- | --- |
| Dense GEMM C = A B | `gemm_naive` (scalar i-k-j), `gemm_tiled` (scalar, cache-tiled), `gemm_simd` (AVX2 + FMA 6x16 register-blocked micro-kernel with packing and cache tiling) |
| CSR SpMM C = A_csr B | `spmm_scalar`; `spmm_simd8/16/32` (AVX2 over B's columns, 1/2/4 accumulators per row block); column-major B: `spmm_scalar_cm`, `spmm_gather_cm` (AVX2 gather) |
| Conversion | dense to CSR (two passes: count, then fill), timed with its allocation |
| Roofs | `peak_fma` (12 independent FMA chains), `bw_read`, `bw_triad` |

The source is `data/raw/env.txt` (commit 916fdab) unless stated otherwise.

| Item | Value |
| --- | --- |
| CPU | Intel Core i3-1125G4 (Tiger Lake): 4 cores, 8 threads, siblings {0,1} {2,3} {4,5} {6,7}; AVX2 + FMA, two 256-bit FMA ports per core |
| Caches | L1d 48 KiB per core, L2 1.25 MiB per core, L3 8 MiB shared |
| Memory | 8 GB, one DDR4-3200 channel (25.6 GB/s peak) |
| OS | Windows 11 Home build 26300, VBS and HVCI on |
| Compiler | gcc 16.2.0 (MSYS2), `-std=c11 -O2 -Wall -Wextra -Werror -mavx2 -mfma`; scalar kernels add the two no-vectorize flags, checked in the generated code with a negative control |
| Frequency | Windows Balanced plan, turbo boost mode hidden (`env.txt`), so the clock is neither fixed nor measured (R8). Efficiency is taken against peak_fma at the same thread count, which absorbs the turbo drop. SMT is on. |
| Precision | FP32 kernels; every result checked against an FP64 reference |
| Threads | Own pool, pinned in the order 2, 4, 6, 0, 3, 5, 7, 1 (one CPU per core, CPU 0's core last, then the siblings; R10). Each worker reads back its CPU; a migration would invalidate the row (none happened). |
| Timing | QueryPerformanceCounter (10 MHz). Calls per repetition are calibrated so that a repetition lasts about 150 ms (at least 100 ms); 7 repetitions per point, interleaved in a shuffled order; a point whose repetitions spread more than 10% gets one more set of 7 (A2 concern 8). The median of all repetitions is the statistic (R1). |
| Inputs | Generated from seed 2002 and the input's shape, so every kernel, thread count and stage multiplies the same matrices |
| Background load | Per repetition, the busiest CPU outside the run; a repetition is flagged above 10% (R7). Every verdict is recomputed from unflagged repetitions only. |
| Runs | One sitting, `data/raw/b2_20261211T130356Z/`: tune (22 points), main (207), refine (50); then the gate G2-1 rerun (44) and refine2 (10), recorded in `rerun_meta.txt`. Started through a remote session on the otherwise idle laptop, on AC power, after a load check (3 samples under 30%). |

Run-level checks (`checks.csv`):

| Stage | Rows | Points | Migrated | Under min. time | Max err/bound | Flagged rows | All-flagged points | Median spread |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| tune | 154 | 22 | 0 | 0 | 0.19 | 30 | 0 | 2.1% |
| main | 2051 | 207 | 0 | 0 | 0.99 | 886 | 44 | 8.1% |
| refine | 469 | 50 | 0 | 0 | 0.012 | 108 | 0 | 5.8% |
| rerun | 406 | 44 | 0 | 0 | 0.99 | 202 | 2 | 6.2% |
| refine2 | 112 | 10 | 0 | 11 | 0.008 | 30 | 0 | 17.4% |

The 11 short rows are one point (4 threads, N = 64, dense, d = 42.9%):
85-99 ms against the 100 ms minimum, because its calibration ran in a slow
interval (gate finding G2-2, `reports/AI-USE.md`). At 10 MHz the timer
error is still under 0.01%, so they are kept.

## 2. Correctness and single-thread baselines (scalar and SIMD)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** At 1 thread, gemm_simd is at least 8x gemm_tiled (8 lanes plus register blocking that the scalar loop cannot do) (H2), and the SIMD SpMM at least 3x spmm_scalar (H3).

Source: `checks.csv`, `e2_speedup.csv`.

**Validation.** Every measured point, dense and sparse, was checked
against an FP64 reference before it was timed: the result buffer is
filled with NaN first, the error must stay within the rounding bound
(err/bound <= 1), and a failure stops the run. The largest err/bound over
all five stages is 0.99 (table in section 1); no point failed. The bound
is gamma(t) x sum |a b| plus the reference's own error. The tests behind
it:

- `src/test_a2.c` (33 checks): generator statistics, conversion round
  trips, the check itself (it must reject a perturbed result), every
  kernel at every thread count, including sizes that are not multiples
  of the tiles, 0% and 100% density and empty rows, bit-identical results
  across thread counts, pool pinning and row splits.
- `scripts/test.sh` (20 checks): build with -Werror; the scalar kernels'
  generated code has no packed float instructions, and an -O3 build
  without the flags does (negative control); the micro-kernel and
  peak_fma keep at least 12 independent accumulators; runner errors, CSV
  invariants and the spread rule; a wrong kernel stops a2bench before any
  row is written; the plan and processing tests.
- 4 mutants, each caught (5-19 failing checks each): a wrong CSR row end,
  a dropped tile remainder, a gap between thread ranges, an unpinned
  pool.
- `scripts/test_process.py` regenerates every processed file from the raw
  data and compares the bytes.

**Single-thread baselines.** Useful GFLOP/s (2 x nonzeros x N for SpMM),
1 thread. Dense: 1024 x 1024 x 1024. Sparse: A 2048 x 2048 uniform, B
2048 x 512.

| Kernel, 1 thread | Input | GFLOP/s | vs. scalar |
| --- | --- | --- | --- |
| gemm_tiled (scalar) | dense 1024^3 | 4.68 | 1 |
| gemm_simd (AVX2 + FMA) | dense 1024^3 | 92.5 | 19.8x |
| spmm_scalar | 1% density | 4.02 | 1 |
| spmm_simd16 | 1% density | 20.3 | 5.05x |
| spmm_scalar | 10% density | 3.95 | 1 |
| spmm_simd16 | 10% density | 16.95 | 4.29x |

- **Both scalar kernels run at about 4-4.7 useful GFLOP/s; SIMD
  separates them.** Dense gains 19.8x from SIMD, sparse 4.3-5.0x.
  Section 3 explains both factors, and section 4.1 shows how this gap
  sets the break-even density.
- **The SIMD SpMM's useful throughput drops as density rises** (20.3 to
  16.95 GFLOP/s from 1% to 10%); the scalar one barely moves (4.02 to
  3.95). Section 6 places these kernels against the memory roofs.

## 3. SIMD and threading speedup: SIMD only, threads only, combined (E2; H2, H3)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Dense: both kernels speed up 3.0-4.0x from 1 to 4 threads, gemm_simd changes by at most 10% from 4 to 8 threads because the FMA ports are already full, and SIMD and threads together give at least 25x (H2). Sparse: both kernels speed up 2.5-4.0x from 1 to 4 threads, and the SIMD SpMM gains less than 15% from SMT (H3).

Source: `e2_speedup.csv`, `roofs.csv`, plot `plots/e2_speedup.png`.

![e2_speedup](../plots/e2_speedup.png)

| Dense, 1024^3 | 1t | 2t | 4t | 8t |
| --- | --- | --- | --- | --- |
| gemm_tiled, GFLOP/s | 4.68 | 9.16 | 16.6 | 15.9 |
| gemm_simd, GFLOP/s | 92.5 | 184 | 280 | 241 |
| peak_fma, GFLOP/s | 117 | 225 | 396 | 372 |

- **SIMD is worth 19.8x on dense, not 8x.** Eight lanes explain 8x. The
  rest is register blocking: the 6x16 micro-kernel keeps 12 accumulators
  in registers and does 12 FMAs per 2 loads of B and 6 broadcasts of A,
  so it runs at 79% of the measured peak (92.5 of 117.3 GFLOP/s). The
  scalar tiled loop does one FMA per load and store of C.
- **Threads give 3.0-3.5x from 1 to 4 cores, below the 4x of the peak
  probe (3.38x).** gemm_simd tracks peak_fma: 79% of peak at 1 thread,
  71% at 4. Part of the gap is the shared L3 and DRAM traffic of packing.
- **SMT lowers dense SIMD throughput by 14% (8 vs 4 threads).** The FMA
  ports are already about 71% busy with one thread per core; a second
  thread adds no ports but splits L1/L2 between two packed working sets.
  peak_fma itself drops 6% (372 vs 396), so the probe confirms that SMT
  adds no FMA throughput here. H2 predicted "within 10%"; the loss is
  larger, so H2 is falsified at this step only.
- **Sparse: SIMD is worth 4.3-5.0x; threads 3.1-3.5x; SMT adds 13-25% to
  the SIMD SpMM** (and 1-7% to the scalar one).
  SpMM is latency-bound on scattered rows of B, and a second thread per
  core hides some of that latency, the opposite of dense. At 10% density
  SMT added 25%, beyond the 15% H3 allowed. With unflagged repetitions
  only, the 10% SMT step is under 15% and H3 holds, so this result
  depends on background load and is marked load-sensitive. R7 cannot
  test 8-thread points themselves (no CPU is outside the run).

## 4. Break-even: density and structure

### 4.1 Density break-even (E3; H4, H5)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** d\* lies between 5% and 25% at 2048 x 2048, N = 512, at 1 and 4 threads; it is higher at N = 64 and lower at 4096; SpMM is at least 10x faster at 0.1% (H4). Dense GEMM time does not depend on density (within 10%, H5).

Source: `e3_breakeven.csv`, plot `plots/e3_breakeven.png`. d* is
interpolated in log-log between the bracketing measured densities (R6);
each series crosses once. Densities between the grid points come from the
pre-registered refinement (R5).

![e3_breakeven](../plots/e3_breakeven.png)

| Series (M = K, N, threads) | d* | Bracket | sparse/dense time at 0.1% | at 100% |
| --- | --- | --- | --- | --- |
| 2048, 512, 1t | 19.9% | 17.8-20.0% | 0.0080 | 6.60 |
| 2048, 512, 4t | 21.0% | 20.0-23.3% | 0.0078 | 4.90 |
| 2048, 64, 1t | 43.2% | 42.9-50.0% | 0.0032 | 2.30 |
| 2048, 64, 4t | 40.1% | 36.8-42.9% | 0.0035 | 2.15 |
| 4096, 512, 4t | 13.5% | 12.6-14.1% | 0.018 | 11.4 |

- **Why around 20% at N = 512.** The model in HYPOTHESES.md gives
  d* = P_s / P_d, the ratio of the two kernels' useful GFLOP/s. At 1
  thread SpMM delivers 17-22 GFLOP/s at 2-20% density and gemm_simd
  84-96 (`e6_roofline.csv`), so d* is about 0.2, as measured. Dense
  does useless work at rate P_d; sparse does useful work at a rate about
  five times lower.
- **Why d* is twice as high at N = 64.** Dense efficiency drops at small
  N: the micro-kernel's packing and the C tiles are amortized over only
  64 columns (gemm_simd at N = 64 takes 8.1 ms for 0.54 GFLOP, 66 GFLOP/s,
  against 84-96 at N = 512), while SpMM's per-nonzero work is unchanged.
- **Why d* is lower at 4096.** B is 8 MiB at N = 512, the size of L3, so
  SpMM's random row reads start to miss L3 (its time ratio at 0.1% is
  0.018 against 0.008 at 2048), while blocked dense keeps its rate.
- **Dense time ignores density (H5), except one load-hit point.** Four
  of the five series vary by 3-14% across the 10 grid densities; the 1.14
  is one point at 10% with 7 of 14 repetitions flagged. The fifth series
  (N = 64, 4 threads) reaches 1.42 at 0.1%: that point had all 14
  repetitions flagged in the main run and again in the gate rerun, and
  its spread is 40%. The rule fixed before the rerun keeps it, so H5 is
  falsified as written. The data show that dense time does not depend on
  density; they also show that one rerun does not remove every load
  episode on this laptop.

### 4.2 Sparsity structure (E4; H6)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Banded SpMM is at least 1.2x faster than uniform at every density of 1% or more, since neighbouring rows of C reuse rows of B in cache; power-law is at least 0.85x uniform, since the nonzero-based split keeps threads balanced (H6).

Source: `e4_structure.csv`, plot `plots/e4_structure.png`. 2048 x 2048,
N = 512, 4 threads.

![e4_structure](../plots/e4_structure.png)

- **Banded is 1.25-2.15x faster than uniform at 0.1%-20%.** Neighbouring
  rows of A touch nearly the same rows of B, so B rows are reused from L1
  and L2. At 50% and 100% the band covers the whole row, so banded and
  uniform are the same pattern (0.99x). The prediction "at every density
  of 1% or more" ignored that, which falsifies H6's first part.
- **Power-law is slower (0.55-0.98x at 9 of 10 densities, 1.10x at
  10%), and the design cannot attribute all of it to structure.** At 100%
  density every structure is the same full matrix (4,194,304 nonzeros,
  `points.csv`), yet the power-law point took 97.5 ms against 69.9 ms for
  uniform and 70.3 ms for banded. So E4's power-law points,
  measured in their own group, carry a run-condition effect of up to
  1.39x that the busy logger does not see (2 of 14 repetitions flagged;
  the unflagged median is the same). Rule R2 already demands 10% across
  groups; this shows even 10% is not enough on this laptop. The
  power-law slowdown at 0.5% (0.55x) is larger than this, but the 0.72x
  at 100% means the smaller power-law differences are not evidence.

## 5. Working-set transitions (E5; H7)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** gemm_simd stays within 25% of its best GFLOP/s from n = 256 to 4096 (blocking, no DRAM knee); gemm_naive falls at least 2x from n = 256 to 1024; the SIMD SpMM falls at least 1.5x from n = 512 (B in L2) to 4096 (B in DRAM) (H7).

Source: `e5_workingset.csv`, plot `plots/e5_workingset.png`.

![e5_workingset](../plots/e5_workingset.png)

- **Blocked dense has no cache knee.** gemm_simd at 1 thread stays at
  95-99 GFLOP/s from n = 256 (0.75 MiB for three matrices) to n = 4096
  (192 MiB); at 4 threads at 281-300. Below n = 256 it is slower (61
  GFLOP/s at n = 64) because packing and edge tiles dominate, not memory.
- **The naive kernel does not fall from 256 to 1024 (4.39 to 4.73
  GFLOP/s), falsifying H7.** i-k-j order streams one row of B and one row
  of C contiguously per element of A, which the hardware prefetchers
  follow, and the scalar loop is limited by one dependent FMA chain per
  element of C, not by memory. The prediction assumed a memory knee that
  this loop order does not have.
- **SpMM at 1% falls 3.3x from n = 512 to 4096 (24.7 to 7.4 GFLOP/s at
  1 thread).** Its B matrix grows from 1 MiB (L2) to 64 MiB (DRAM), and
  each nonzero reads a random row of B. At 4 threads the fall is 13x
  (93.9 to 7.1), so the threads share the same DRAM limit.

## 6. Roofline interpretation (E6; H1, H8)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** peak_fma is 95-125 GFLOP/s at 1 thread and scales at least 3.2x to 4 threads but not with SMT; DRAM read bandwidth is 15-23 GB/s at 1 thread (H1). Dense GEMM sits above the ridge at 60% of peak or more; SpMM at N = 512 and <= 10% density reaches at most 25% of peak and 0.5-1.5x a no-reuse model (H8).

Source: `roofs.csv`, `e6_roofline.csv`, plot `plots/roofline.png`. The
roofs are measured: peak_fma, and bw_read over 128 MiB (DRAM), 4 MiB (L3)
and 1 MiB (L2). Intensities are models (R9): compulsory traffic (each
matrix moved once, C written and read once), and for SpMM also the
no-reuse model (every nonzero reads a full row of B, 0.5 FLOP/byte).

![roofline](../plots/roofline.png)

| Roof (measured) | 1 thread | 4 threads |
| --- | --- | --- |
| peak_fma | 117.3 GFLOP/s | 396 GFLOP/s |
| bw_read 128 MiB (DRAM) | 19.9 GB/s | 23.9 GB/s |
| bw_read 4 MiB (L3) | 51.2 GB/s | not measured |
| bw_read 1 MiB (L2) | 114.8 GB/s | not measured |
| bw_triad 192 MiB | 15.4 GB/s | 15.2 GB/s |

- **Dense is compute-bound and reaches 71-84% of the measured peak**
  (model intensity 128-512 FLOP/byte, far right of the ridge at 5.9
  FLOP/byte for 1 thread).
- **SpMM at N = 512 and <= 10% reaches 10-19% of peak at 1 thread.** Its
  compulsory intensity rises with density (0.34 FLOP/byte at 0.1% to 27
  at 10%), but its rate does not: 12-22 GFLOP/s throughout. So the
  compulsory model is not what limits it. Against the no-reuse model at
  the L3 roof (0.5 x 51.2 = 25.6 GFLOP/s), it reaches 0.61-0.87x from
  0.2% to 10%: SpMM behaves like a kernel that reads one row of B from L3
  per nonzero. At 0.1% it reaches 0.47x, below H8's 0.5 bound: with about
  2 nonzeros per row, the fixed cost per row (row pointers, writing 512
  floats of C) dominates, and the model ignores it. H8 is falsified by
  that one point.
- **Points above the DRAM roof.** At low density several SpMM points
  (and more at 4 threads) lie above the compulsory DRAM roof; they are
  drawn hollow. Their inputs fit in cache, so the DRAM roof does not bind
  there. At 1 thread every such point lies under the measured L2 roof;
  the ones above the L3 roof are those whose B fits in L2 (n <= 256 in E5,
  or N = 64, where B is 512 KiB). This is a limit of the traffic model, as H8 said it would be
  reported, not a kernel beating its roof. At 4 threads no cache roof was
  measured, so those points are only explained, not bounded.

## 7. Layout, tiling and conversion cost

### 7.1 Layout and tile width (E7; H9, H10) and tuning

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** With column-major B, both the scalar and the AVX2 gather kernels are slower than scalar SpMM on row-major B, and the gather kernel is no faster than the scalar column-major one (H9). At N = 512, tile width 32 is at least 10% faster than width 8; at N = 64 the widths are within 10% (H10).

Source: `e7_tuning.csv`, `winners.txt`. 2048 x 2048 at 1%, 1 thread.

- **Tuning (R4) picked** gemm_simd tile 48:1024:256 (4% faster than the
  initial 96:1024:256), gemm_tiled 8:1024:256, and SpMM width 16 at both
  N = 64 and N = 512. These were fixed for the rest of the run.
- **Column-major B loses, and the vectorized gather loses most at small
  N** (H9 confirmed). With B column-major, one nonzero's contribution
  scatters across N columns that are K floats apart. spmm_scalar_cm is
  1.32x and the AVX2 gather 2.31x slower than row-major scalar at N = 64;
  both about 4x slower at N = 512.
- **Width 16 is fastest at both N; width 32 is the slowest at N = 512**
  (1.03 times width 8's time; width 8 takes 0.97 of width 32's time) and 1.69x slower than width 16 at N = 64,
  falsifying H10. Width 32 makes fewer passes over each row of A, so
  fewer passes are not what limits it. The mechanism was not isolated (no
  counters in this project); one candidate is that each nonzero then
  reads 128 bytes (two or three cache lines) of a random row of B at
  once.

### 7.2 Conversion cost and amortization (E8; H11)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Conversion time is dominated by scanning the dense matrix (flat within 25% from 0.1% to 10%), pays for itself within 1 multiply at <= 1% density, and never above d* (H11).

Source: `e8_conversion.csv`, plot `plots/e8_conversion.png`.

![e8_conversion](../plots/e8_conversion.png)

- **Conversion time is not flat in density.** At 2048 x 2048 it takes
  5.3 ms at 0.1%, 10.5 ms at 10%, 24.3 ms at 50% and 12.4 ms at 100%.
  The peak at 50% and the drop at 100% fit the fill loop's branch on
  "is this entry zero": random at 50%, always taken at 100%. This was
  not confirmed with counters. H11's "flat within 25%" is falsified.
- **It still pays for itself quickly where sparse wins.** At 1 thread
  (multiply also 1 thread), conversion costs 0.61-0.68 multiplies' worth
  of savings at <= 1%, and 1.0 at 5%; above d* (50%, 100%) it never pays
  back. With a 4-thread multiply, the saving per multiply is smaller, so
  the same single-threaded conversion needs 1.5-2.1 multiplies at <= 1%,
  and 11 at 20%. At 4096, N = 512 (4 threads) it needs 0.35-0.47 up to
  2%.

## 8. AI-resilience checkpoint and pitfalls



### 8.1 AI-resilience checkpoint (PDF A2 requirement)

The PDF asks for a case where an apparently optimized implementation
loses because of layout, bandwidth, structure or conversion. The data
show two (A2 concern 7: only cases that actually lost are presented).

1. **The vectorized gather kernel (layout).** `spmm_gather_cm` uses AVX2
   gathers and looks like the SIMD version of the column-major kernel. It
   is 2.31x slower than plain scalar SpMM with B row-major at N = 64, and
   1.75x slower than the scalar column-major kernel it was meant to
   improve (`e7_tuning.csv`). A gather of 8 scattered floats costs about
   as much as 8 scalar loads, and column-major B puts each nonzero's
   inputs K floats apart. The fix is the layout, not the instruction:
   B row-major with contiguous 8-float loads (spmm_simd16) is 8.9x faster
   than scalar row-major at N = 64.
2. **SMT on dense GEMM (bandwidth of the core).** Going from 4 to 8
   threads makes the best dense kernel 14% slower (280 to 241 GFLOP/s).
   The "use every hardware thread" default loses because the FMA ports
   are already busy and the two siblings split L1 and L2.

The candidates that did not lose as planned: the widest SpMM tile lost,
but at N = 512 rather than as predicted (H10, 7.1); the conversion did
not lose below d* at 1 thread (7.2).

The AI also made measurement mistakes that the process caught; they are
listed in 8.2 and logged in [AI-USE.md](AI-USE.md): B1-1 (calibration
from one call made repetitions too short), T-1 (a flaky test), and the
gate findings G2-1 (load episodes, rerun under a pre-stated rule) and
G2-2.

### 8.2 Catalog: every case where a technique did not help or a naive setup would mislead

Section 8.1 is the featured case. The tables list every such case found
during the project (PDF common requirement 6). IDs such as G2-1, P-1 or
"concern 7" refer to [AI-USE.md](AI-USE.md).

**A. The expected technique did not help**

| # | Expected | Measured | Why | Evidence |
| --- | --- | --- | --- | --- |
| A1 | AVX2 gathers speed up SpMM on column-major B | 2.31x slower than scalar row-major at N = 64; 1.75x slower than the scalar column-major kernel | a gather of 8 scattered floats costs about 8 loads; each nonzero's inputs are K floats apart | 7.1, 8.1, `e7_tuning.csv` |
| A2 | Every hardware thread helps dense GEMM | 4 to 8 threads: 280 to 241 GFLOP/s (14% slower) | the FMA ports are already busy; siblings split L1 and L2 | 3, `e2_speedup.csv` |
| A3 | The widest SpMM tile (32) is fastest at N = 512 | 1.03 times width 8's time at N = 512; 1.69x slower than width 16 at N = 64 | not isolated (no counters); a candidate is the 128-byte read of a random row of B per nonzero | 7.1 |
| A4 | A banded structure reuses B at every density | 0.99x of uniform at 50% and 100% | the band covers the whole row there, so the patterns are the same | 4.2, `e4_structure.csv` |
| A5 | More threads speed up SpMM on large inputs | 1% density, n = 4096: 7.4 GFLOP/s at 1 thread, 7.1 at 4 | each nonzero reads a random row of a 64 MiB B; the threads share one DRAM channel | 5, `e5_workingset.csv` |
| A6 | CSR is the faster format for any sparse matrix | 6.60x slower than dense at 100% (2048, N = 512, 1 thread); conversion never pays back at 50% and 100% | above d\* dense does its work faster than sparse skips it | 4.1, 7.2 |

**B. A naive or AI-generated setup or claim would have misled**

| # | Naive setup / claim | What it would have reported | Caught by, and fix | Evidence |
| --- | --- | --- | --- | --- |
| B1 | Scalar baselines built without disabling auto-vectorization | a "scalar" kernel that is partly SIMD (gcc 13 at -O3 emits 14 packed instructions in `scalar.c`), shrinking the SIMD speedup | **concern 1**: no-vectorize flags, a generated-code check, and a negative control that must find packed instructions | 2 |
| B2 | Arithmetic intensity "computed from bytes moved" | a model presented as a measurement | **concern 2**: roofs measured, intensities labelled as models (R9) | 6 |
| B3 | Calls per repetition calibrated from one call (AI-written) | repetitions of 26 ms against a 50 ms minimum | B1-1: calibration doubles a batch until it lasts a quarter of the minimum | AI-USE |
| B4 | An append check that compares rows from two different runs (AI-written) | random test failures (3 of 8 trials) on correct code | T-1: the appended rows must form one complete block | AI-USE |
| B5 | Taking every measured point at face value | dense time "depending" on density (max/min 1.63) and skewed 4-thread d\*, from background load episodes | G2-1: every all-flagged point rerun once under a rule fixed before the rerun | 1, 4.1, `g2_rerun.csv` |
| B6 | A roofline with only the DRAM roof (AI-drawn) | low-density SpMM points "beating" their roof | P-1: L3 and L2 roofs drawn, points above the DRAM roof hollow | 6 |
| B7 | Comparing structures measured in different groups | a 1.39x difference between identical full matrices | the run-condition effect is reported and limits what E4 claims | 4.2, 10 |
| B8 | An AI-resilience case named before any data (the AI's overview) | a predetermined conclusion | **concern 7**: only cases that actually lost are presented | 8.1 |
| B9 | `$(grep -c FAIL ...)` before reading `$?` in the mutant check | "caught" meaning "output has a FAIL line" | A-4: status saved first | AI-USE |
| B10 | Report numbers written from memory of the data | width 32's ratio backwards, an SMT gain stated for both SpMM kernels, a tuning gain of 8% instead of 4% | closing audit A-1, A-2 and the number-by-number check | AI-USE |

Reproducibility: [README.md](../README.md) lists every command, from the build to the processed CSVs; `scripts/test_process.py` regenerates `data/processed/` and RESULTS_TABLES from the raw data and compares the bytes.

## 9. Hypotheses scorecard

Source: `data/processed/verdicts.csv`. "Unflagged" is the verdict from
unflagged repetitions only (R7).

| # | Prediction (short) | Measured | Verdict | Unflagged |
| --- | --- | --- | --- | --- |
| H1 | peak 95-125 GFLOP/s at 1t, >= 3.2x at 4t, <= 1.10x from 4 to 8t; DRAM read 15-23 / 20-25.6 GB/s; L2 >= 2x DRAM | 117.3, 3.38x, 0.94x; 19.9 / 23.9 GB/s; L2 114.8 GB/s (5.8x) | confirmed | confirmed |
| H2 | dense: SIMD >= 8x; 1->4t 3.0-4.0x; 4->8t within 10%; combined >= 25x | 19.8x; 3.03x (simd), 3.54x (tiled); 0.86x; 59.8x | falsified (SMT step) | falsified |
| H3 | sparse: SIMD >= 3x; 1->4t 2.5-4.0x; 4->8t < 15% | 1%: 5.05x, 3.06x/3.41x, 1.13x; 10%: 4.29x, 3.46x/3.45x, 1.25x | falsified (SMT step at 10%) | confirmed: load-sensitive |
| H4 | d* in 5-25% at N = 512; d*(N=64) > d*(N=512); d*(4096) < d*(2048); >= 10x at 0.1% | 19.9% (1t), 21.0% (4t); 43.2% and 40.1% at N = 64; 13.5% at 4096; min 54x | confirmed | confirmed |
| H5 | dense time flat across density (<= 10%) | worst series 1.42 (one point, see 4.1); others 1.03-1.14 | falsified | falsified |
| H6 | banded >= 1.2x uniform at >= 1%; power-law >= 0.85x | banded 0.99x at 50% and 100%; power-law 0.55-0.84x at 5 densities | falsified | falsified |
| H7 | gemm_simd within 25% for n = 256..4096; naive falls >= 2x from 256 to 1024; SpMM falls >= 1.5x from 512 to 4096 | 0.955; naive 0.93 (no fall); SpMM 3.33x | falsified (naive) | falsified |
| H8 | dense >= 60% of peak; SpMM (N = 512, <= 10%) <= 25% of peak and 0.5-1.5x the no-reuse model | dense 71-84%; SpMM 10-19% of peak; 0.47-0.87x the model | falsified (0.47 at 0.1%) | falsified |
| H9 | column-major B: both kernels slower than row-major scalar; gather no faster than scalar_cm | N = 64: 1.32x and 2.31x slower; N = 512: 3.96x and 3.99x; gather 0.57x and 0.99x of scalar_cm's speed | confirmed | confirmed |
| H10 | width 32 >= 10% faster than 8 at N = 512; widths within 10% at N = 64 | 8/32 time 0.97; range 1.69x at N = 64 | falsified | falsified |
| H11 | conversion flat within 25% (0.1%-10%); pays back within 1 multiply at <= 1%; never above d* | 0.1%/10% time 0.51; 0.61-0.68 multiplies (1t); never at 50% and 100% | falsified (not flat) | falsified |

Of 11 hypotheses, 3 are confirmed and 8 falsified. Only H3 changes with
unflagged repetitions only; it is marked load-sensitive.

## 10. Limitations

- One machine, one sitting. Section 4.2 shows a 1.39x run-condition
  effect between identical matrices in different groups that the busy
  logger did not flag; comparisons across groups (E4 against E3) are
  weaker than comparisons inside a group.
- No frequency or counter data (no elevated VTune run for A2, by design;
  R8). Efficiencies are against peak_fma at the same thread count. The
  explanations of the conversion peak (7.2) and the width-32 loss (7.1)
  are consistent with the data but not confirmed with counters.
- The roofline's intensities are models. Cache roofs were measured at
  1 thread only.
- The busy flag cannot be tested at 8 threads, and one rerun did not
  clear two of the 44 load-hit points (`g2_rerun.csv`).
- No BLAS comparison: the PDF allows it for context only, and D1 kept the
  scope to own kernels.
- The layout of C is not varied: the PDF asks for it "where helpful", and
  every kernel writes C one row at a time, so only A's and B's layouts
  are compared (section 7.1).

## 11. Recommendations (from these measurements)

- Below about 10% density (2048-4096, N = 512), use CSR SpMM: it is at
  least 2x faster than dense from 5% down, and over 50x at 0.1%. Above
  about 20% (N = 512) or 40% (N = 64), use blocked dense GEMM; it does
  not care about density.
- Keep B row-major for SpMM and vectorize over B's columns; do not use
  gathers on column-major B.
- For dense GEMM use one thread per physical core; for the SIMD SpMM,
  SMT helps (13-25%).
- Convert to CSR when the matrix is used at least once at under 1%
  density with a single-threaded multiply, or 2-3 times with a 4-thread
  multiply.
