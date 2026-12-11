/*
 * kernels.h - every multiply kernel A2 measures, all my own code.
 *
 * Each kernel computes the rows [r0, r1) of C and nothing else, so the
 * thread pool can split C by rows with no two threads writing the same
 * cache line of C except at a boundary (rows are whole cache lines when
 * N is a multiple of 16). Each kernel writes every entry of its rows: it
 * never reads C's old contents, so a stale or poisoned C cannot leak in.
 *
 * Shapes: C (M x N) = A (M x K) x B (K x N). Row-major unless the name ends
 * in _cm, where B is column-major (B[j * K + k]).
 *
 * scalar.c is compiled with the vectorizers off (see scripts/build.sh), and
 * tests/run_tests.sh checks its generated code has no packed arithmetic.
 */
#ifndef A2_KERNELS_H
#define A2_KERNELS_H

#include <stddef.h>
#include <stdint.h>

#include "matrix.h"

/* End of row i's nonzeros. MUTANT_ROWPTR_OFF drops each row's last nonzero
 * (an off-by-one in the row pointer), which the tests must catch. */
#ifdef MUTANT_ROWPTR_OFF
#define ROW_END(a, i) ((a)->rowptr[(i) + 1] - ((a)->rowptr[(i) + 1] > (a)->rowptr[(i)]))
#else
#define ROW_END(a, i) ((a)->rowptr[(i) + 1])
#endif

/* ---- dense GEMM, A dense row-major (lda = K), B row-major (ldb = N) ---- */
void gemm_naive(const float *a, const float *b, float *c, int m, int n, int k, int r0, int r1);

/* Cache-tiled scalar GEMM; tile sizes in rows of C, columns of C, and K. */
typedef struct { int mb, nb, kb; } tile3;
void gemm_tiled(const float *a, const float *b, float *c, int m, int n, int k, int r0, int r1,
                tile3 t);

/* SIMD GEMM: packed panels, a 6 x 16 register-blocked AVX2/FMA micro-kernel,
 * cache blocking MC x KC x NC (MC a multiple of 6, NC a multiple of 16).
 * ws is per-thread scratch of gemm_simd_ws_bytes(t) bytes, 64-byte aligned. */
#define GEMM_MR 6
#define GEMM_NR 16
size_t gemm_simd_ws_bytes(tile3 t);
void gemm_simd(const float *a, const float *b, float *c, int m, int n, int k, int r0, int r1,
               tile3 t, void *ws);
tile3 gemm_simd_default_tile(void);
tile3 gemm_tiled_default_tile(void);

/* ---- CSR SpMM: A CSR (m x k), B dense ---- */
/* B row-major: for each nonzero a_ip, C[i, :] += a_ip * B[p, :] */
void spmm_scalar(const csr *a, const float *b, float *c, int n, int r0, int r1);
/* B column-major: C[i, j] = sum_p a_ip * B[j * K + p] (a sparse dot product) */
void spmm_scalar_cm(const csr *a, const float *bcm, float *c, int n, int r0, int r1);
/* B row-major, AVX2: C[i, j0 : j0 + w] kept in w / 8 registers while the
 * row's nonzeros stream past; w = 8, 16 or 32 */
void spmm_simd(const csr *a, const float *b, float *c, int n, int r0, int r1, int w);
/* B column-major, AVX2 gathers: 8 nonzeros of the row at a time */
void spmm_gather_cm(const csr *a, const float *bcm, float *c, int n, int r0, int r1);

/* ---- roofline probes ---- */
/* Peak FP32 FMA throughput: `iters` iterations of 12 independent 8-wide FMA
 * chains (distinct starting values, see A1 bug B1-11). Returns a value that
 * depends on every chain, so nothing can be dropped. FLOPs = iters * 12 * 16. */
double peak_fma(int64_t iters);
/* Read bandwidth: sum of n floats (AVX2, 4 accumulators). */
double bw_read(const float *x, size_t n);
/* Triad: a[i] = b[i] + s * c[i] (2 reads, 1 write per element). */
void bw_triad(float *a, const float *b, const float *c, float s, size_t n);

#endif
