# A2 requirements audit: does the work answer what the PDF asks?

Closing audit, 2026-12-11 (Hector: check that the work relates to what
is asked, as well as its correctness). Each PDF requirement and rubric
item is quoted with the evidence and a judgement: **answered**,
**partial** (with the gap stated) or **missing**. Correctness findings
are in `AI-USE.md`, "Closing audit".

## A2 scope and learning goals

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Required: dense GEMM baseline and CSR-SpMM or CSC-SpMM implementation." | `gemm_naive`, `gemm_tiled`, `gemm_simd`; CSR `spmm_scalar`, `spmm_simd8/16/32` (`src/`) | answered |
| "Reference BLAS may be used only for validation and performance context; the core CSR/CSC kernel must be your own." | All kernels are our own; validation uses our FP64 reference, with no BLAS | answered |
| "Measure scalar, SIMD, multithreaded, and SIMD+multithreaded behavior." | E2 for both families at 1/2/4/8 threads (report 3) | answered |
| "Identify break-even density and structure where sparse formats outperform dense." | d* for 5 series (report 4.1); banded and power-law structure (4.2) | answered. The structure result is weakened by a 1.39x run effect across groups, which the report states. |
| "Use arithmetic intensity, cache behavior, and roofline reasoning." | Report 6: measured roofs, model intensities, the cache roofs | answered |
| "Discuss the cost of dense-to-sparse format conversion and when it is amortized." | Report 7.2, `e8_conversion.csv` | answered |

## Experimental knobs

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Matrix sizes: square and rectangular cases." | Square sizes 64-4096 (E5), and 2048 x 2048 times 2048 x 64 or x 512 (E3) | answered |
| "Sparsity: sweep from about 0.1% to 50%, with dense and mid-density cases." | 0.1% to 50%, plus 100%, with the refinement near d* | answered |
| "Thread count: 1, 2, 4, 8, etc., up to physical cores." | 1, 2, 4 (one per core) and 8 (SMT) | answered |
| "Data layout: row-major/column-major B and C where helpful." | B row- and column-major (E7) | partial by choice: C stays row-major. Only B's layout changes the access pattern of the kernels studied. |
| "Blocking/tiling: dense GEMM tiling and SpMM inner-loop tile width." | E7 tuning of gemm_simd and gemm_tiled tiles; SpMM widths 8/16/32 | answered |

## Required experiments and plots

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Correctness and baselines: validate dense and sparse results; report scalar and SIMD single-thread baselines." | Every point checked against FP64 before timing (max err/bound 0.99); `test_a2.c`; E2 1-thread rows | answered |
| "SIMD and threading speedup: separate SIMD-only, multithreading-only, and combined effects." | Report 3 table and bullets; `plots/e2_speedup.png` | answered |
| "Density break-even: plot dense vs. sparse runtime or throughput across density and mark the cross-over." | `plots/e3_breakeven.png` with d* drawn as a dashed line (R6) | answered |
| "Working-set transitions: sweep size across cache levels and discuss memory-bound behavior." | E5, n = 64-4096 (0.05 to 192 MiB), report 5 | answered |
| "Roofline interpretation: compute arithmetic intensity and place achieved performance relative to measured bandwidth and estimated peak FLOPs." | `plots/roofline.png`, `roofs.csv` (peak measured with peak_fma, bandwidth with bw_read) | answered |
| "AI-resilience checkpoint: show a case where an apparently optimized implementation loses due to layout, memory bandwidth, sparsity structure, or conversion overhead." | Report 8.1: the AVX2 gather kernel (layout) and SMT on dense GEMM | answered |
| "Optional GPU/CUDA extension" | Not done (no GPU) | optional, not required |

## Common requirements

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| AI-use note | `reports/AI-USE.md` | answered |
| Hypotheses before results | `HYPOTHESES.md` (916fdab), 11 hypotheses with falsifiers | answered |
| "Controlled methodology: ... frequency/governor ..." | Report 2. A frequency row was added in the audit: Balanced plan, turbo not controllable, not measured (R8) | answered. Frequency is documented, not measured. |
| Correctness and sanity checks | IMPLEMENTATION.md: 33 + 20 checks, 4 mutants; summarized in report 2 | answered |
| Reproducible repository | Scripts, raw data, processed data, README; `test_process.py` byte check (processed CSVs and `RESULTS_TABLES.md`) | answered |
| Negative/failure case | Report 8.1, the catalog in 8.2, 5 (naive has no knee), 7.1 (width 32 loses) | answered |

## Rubric (190 points)

| Category | Judgement |
| --- | --- |
| Implementation correctness (60): "Dense and CSR/CSC kernels, correctness tests, and robust threading." | answered: results are bit-identical across thread counts (test), the pool is pinned with read-back |
| Experimental design (35): "Density, size, layout, SIMD, and threading sweeps with controlled methodology." | answered |
| Break-even and roofline analysis (45): "Quantitative cross-over, arithmetic intensity, bandwidth, and cache explanations." | answered: d* with intervals, the P_s/P_d model, roofs |
| Reproducibility and AI-use (20) | answered |
| Report quality (30): "Clear plots, concise conclusions, limitations, and practical recommendations." | answered: headline, six plots embedded in the report, generated `RESULTS_TABLES.md`, limitations and recommendations (report 10 and 11) |

Nothing in A2 is off-target. The one weak area is structure (E4), whose
smaller differences the report already calls "not evidence".

## Scripts and tests: what each one is for

Final review (Hector: every script and test must relate to the project
and the guidelines). Every source file, script and test is listed with
the PDF item it serves. None is unused: each is called by another script
or named in the README.

| File | What it does | PDF item it serves |
| --- | --- | --- |
| `src/scalar.c`, `src/simd.c` | dense GEMM (naive, tiled, AVX2 micro-kernel) and CSR SpMM (scalar, AVX2, column-major variants); `peak_fma`, `bw_read`, `bw_triad` roofs | "dense GEMM baseline and CSR-SpMM"; scalar / SIMD; roofline |
| `src/matrix.c` | seeded generators (uniform, banded, power-law), dense-to-CSR conversion, the FP64 check | sparsity and structure knobs; conversion; "validate dense and sparse results" |
| `src/pool.c`, `src/job.c`, `src/plat_*.c`, `src/a2bench.c` | pinned thread pool, row splits, timer and busy logger, the plan-driven runner | threads 1-8; common requirement 3 |
| `scripts/make_plans.py`, `scripts/run_batch2.sh`, `scripts/rerun_flagged.sh` | tune, main and refine stages (R4, R5), the measurement run, the G2-1 rerun | the required sweeps; break-even refinement |
| `scripts/process.py`, `scripts/plots.py` | processed CSVs, d\* (R6), verdicts; the six figures | break-even, roofline, working set, conversion plots |
| `tests/test_a2.c`, `tests/run_tests.sh` | 33 kernel checks, 20 suite checks (including the no-vectorize check with a negative control), 4 mutants | common requirement 4; rubric "correctness tests, and robust threading" |
| `tests/test_make_plans.py`, `tests/test_process.py` | the stage rules on known inputs; byte-for-byte reprocessing and RESULTS_TABLES | common requirement 5 |
