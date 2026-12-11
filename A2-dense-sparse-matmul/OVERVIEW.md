# A2 overview: dense vs. sparse matrix multiplication

Plan for approval before any code (handoff rule 1). Same machine and the
same process as A1: environment capture, hypotheses with falsifiers committed
before measuring, three gated batches (tools, measurement, analysis), every
number traced to a processed CSV.

## Question

On this laptop (i3-1125G4, 4 cores / 8 threads, AVX2 + FMA, AVX-512F, one
DDR4-3200 channel), at what density and structure does my own CSR
sparse x dense multiply (SpMM) beat my own dense GEMM? Why there, in terms of
arithmetic intensity, caches, bandwidth and the roofline? And when does the
dense-to-CSR conversion pay for itself?

## Fixed choices (proposed)

| Choice | Proposal | Why |
| --- | --- | --- |
| Precision | FP32 throughout; the reference is FP64 | 8 lanes per AVX2 register; the reference catches rounding problems |
| SIMD | AVX2 + FMA intrinsics (AVX-512 is mentioned, not used) | Tiger Lake client has one 512-bit FMA unit, so the peak is the same 32 FLOP/cycle/core, and 512-bit code lowers the clock |
| Threads | Own pinned thread pool, reusing A1's verified pinning layer; 1, 2, 4 threads (one per core) and 8 (with SMT) | Pinning that is checked, not assumed; the PDF asks for "up to physical cores", and 8 shows what SMT adds |
| Sparse format | CSR for A (sparse), B and C dense; B row-major or column-major | CSR SpMM is the required kernel; the B layout is a PDF knob |
| Reference BLAS | OpenBLAS from MSYS2, for validation and performance context only, if it installs without admin; otherwise skipped and said so | The PDF allows BLAS for validation and context only |
| GPU bonus | Not done: the laptop has Intel Iris Xe, no CUDA | Stated as a limitation |

## Kernels (all my own)

| Kernel | Variants |
| --- | --- |
| Dense GEMM C = A B | (1) scalar naive i-k-j; (2) scalar tiled; (3) SIMD register-blocked micro-kernel + cache tiling; (4) = (2) threaded; (5) = (3) threaded |
| CSR SpMM C = A_csr B | (1) scalar; (2) SIMD over B's columns (tile width 8, 16, 32 floats); (3) and (4) threaded versions, with rows split by equal nonzeros; B row-major vs. column-major |
| Conversion | dense to CSR, timed on its own |

This gives the four PDF cells (scalar, SIMD, MT, SIMD+MT) for both kernels.

## Experiments (each maps to a PDF "required experiment")

| # | Experiment | Knobs |
| --- | --- | --- |
| E1 | Correctness and baselines: every kernel against the FP64 reference on random, edge and structured inputs; scalar and SIMD 1-thread baselines | sizes including non-multiples of the tiles, density 0 and 100%, empty rows |
| E2 | SIMD vs. threading vs. both, separately | dense N = 2048; SpMM at 1% and 10%; threads 1/2/4/8 |
| E3 | Density break-even | M = K = 2048 (and 4096), N = 64 and 512 (columns of B); density 0.1% to 50% (about 12 points, log-spaced); best dense vs. best SpMM; cross-over marked, with an interval |
| E4 | Structure | the same densities with uniform random, banded and block-clustered (power-law rows) patterns |
| E5 | Working-set transitions | square N from 64 to 4096, so the working set crosses L1 (48 KiB), L2 (1.25 MiB), L3 (8 MiB) and DRAM |
| E6 | Roofline | measured peak FLOP/s (FMA kernel from A1) and bandwidth (stream from A1); arithmetic intensity for each kernel computed from bytes moved, achieved GFLOP/s placed on the roofline |
| E7 | Layout and tile width | SpMM with B row-major vs. column-major; tile width 8/16/32; dense tile sizes |
| E8 | Conversion cost and amortization | dense-to-CSR time vs. the multiply time it saves: the number of multiplies needed to pay it back |

AI-resilience checkpoint (PDF): planned candidates are SpMM with
column-major B (it looks vectorized but strides through memory), and a
"skip the zeros" dense kernel that branches and loses. Whichever shows it
most clearly goes in the report, with the correction.

## Controls (carried over from A1)

- Pinned threads, with migrations detected.
- 1 warm-up plus 11 timed repetitions; the median, with the spread shown.
- Points shuffled with a recorded seed.
- Each repetition is at least 200 ms.
- Background load and frequency recorded per run.
- Inputs generated from a recorded seed, so every run multiplies the same matrices.
- Rule 8 threshold for "a difference counts".

## Batches

1. **Tools.** Environment capture; kernels; FP64 reference; randomized and
   edge tests; mutants (a wrong CSR row pointer, a dropped tile remainder,
   a thread range overlap, an unpinned pool); a runner with CSV output.
2. **Measure.** One gated sweep of E2-E8, no admin needed. The sweep is
   sized to fit 8 GB (the largest point, three 4096 x 4096 FP32
   matrices, is 192 MiB).
3. **Analyse.** Processing script (byte-identical output), verdicts,
   roofline and break-even plots, report, README rubric map.

## Rubric map (190 points)

| Rubric item | Points | Where it will be |
| --- | --- | --- |
| Implementation correctness: dense and CSR kernels, tests, robust threading | 60 | `src/`, `tests/`, mutants; report section "Correctness" |
| Experimental design: density, size, layout, SIMD and threading sweeps, controlled | 35 | `plans/`, `HYPOTHESES.md`, E2-E5 and E7 |
| Break-even and roofline analysis | 45 | E3, E4, E6, E8 in the report, with `data/processed/` |
| Reproducibility and AI use | 20 | README, scripts, raw data, `reports/AI-USE.md`, failure case |
| Report quality | 30 | `reports/A2_REPORT.md`: plots, conclusions, limitations, recommendations |

## Risks

- **Turbo varies with thread count.** Mitigation: results are also given per cycle, using VTune's clock ratio for a few runs (one elevated step at the end, bundled with anything else that needs admin).
- **Background Windows load.** Mitigation: rule 9 as in A1, with the median-based decision.
- **8 GB of RAM.** Mitigation: the sweep is capped at about 200 MiB of matrices.
