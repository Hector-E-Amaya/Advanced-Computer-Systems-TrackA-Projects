/*
 * simd.c - the AVX2 + FMA kernels (built with -mavx2 -mfma) and the two
 * roofline probes. See kernels.h for the contracts.
 *
 * MUTANT_DROP_REMAINDER skips every edge case (the partial 6 x 16 tiles of
 * gemm_simd, the last N % 8 columns of spmm_simd, the last nnz % 8 nonzeros
 * of spmm_gather_cm), which the tests must catch.
 */
#include "kernels.h"

#include <immintrin.h>
#include <string.h>

/* ---------------- dense GEMM ---------------- */

tile3 gemm_simd_default_tile(void)
{
    /* MC x KC panel of A (96 x 256 floats = 96 KiB) for L2; a KC x 16
     * micro-panel of B (16 KiB) for L1; a KC x NC block of B (1 MiB) for L3 */
    tile3 t = {96, 1024, 256};
    return t;
}

static int round_up(int x, int m) { return (x + m - 1) / m * m; }

size_t gemm_simd_ws_bytes(tile3 t)
{
    size_t nc = (size_t)round_up(t.nb, GEMM_NR), mc = (size_t)round_up(t.mb, GEMM_MR);
    return ((size_t)t.kb * nc + mc * (size_t)t.kb) * sizeof(float) + 64;
}

/* C[0:6, 0:16] (ld ldc) += Ap (kc x 6, packed) x Bp (kc x 16, packed).
 * 12 accumulators: enough independent FMAs to cover 4-cycle latency on two
 * FMA ports (8 needed). Not inlined, so its code can be checked. */
__attribute__((noinline)) void gemm_simd_kernel_6x16(int kc, const float *ap, const float *bp,
                                                     float *c, int ldc)
{
    __m256 c00 = _mm256_setzero_ps(), c01 = _mm256_setzero_ps();
    __m256 c10 = _mm256_setzero_ps(), c11 = _mm256_setzero_ps();
    __m256 c20 = _mm256_setzero_ps(), c21 = _mm256_setzero_ps();
    __m256 c30 = _mm256_setzero_ps(), c31 = _mm256_setzero_ps();
    __m256 c40 = _mm256_setzero_ps(), c41 = _mm256_setzero_ps();
    __m256 c50 = _mm256_setzero_ps(), c51 = _mm256_setzero_ps();
    for (int p = 0; p < kc; p++) {
        __m256 b0 = _mm256_load_ps(bp), b1 = _mm256_load_ps(bp + 8);
        __m256 x;
        x = _mm256_broadcast_ss(ap + 0);
        c00 = _mm256_fmadd_ps(x, b0, c00);
        c01 = _mm256_fmadd_ps(x, b1, c01);
        x = _mm256_broadcast_ss(ap + 1);
        c10 = _mm256_fmadd_ps(x, b0, c10);
        c11 = _mm256_fmadd_ps(x, b1, c11);
        x = _mm256_broadcast_ss(ap + 2);
        c20 = _mm256_fmadd_ps(x, b0, c20);
        c21 = _mm256_fmadd_ps(x, b1, c21);
        x = _mm256_broadcast_ss(ap + 3);
        c30 = _mm256_fmadd_ps(x, b0, c30);
        c31 = _mm256_fmadd_ps(x, b1, c31);
        x = _mm256_broadcast_ss(ap + 4);
        c40 = _mm256_fmadd_ps(x, b0, c40);
        c41 = _mm256_fmadd_ps(x, b1, c41);
        x = _mm256_broadcast_ss(ap + 5);
        c50 = _mm256_fmadd_ps(x, b0, c50);
        c51 = _mm256_fmadd_ps(x, b1, c51);
        ap += GEMM_MR;
        bp += GEMM_NR;
    }
#define ACC(r, lo, hi)                                                                   \
    do {                                                                                 \
        float *cr = c + (size_t)(r) * ldc;                                               \
        _mm256_storeu_ps(cr, _mm256_add_ps(_mm256_loadu_ps(cr), lo));                    \
        _mm256_storeu_ps(cr + 8, _mm256_add_ps(_mm256_loadu_ps(cr + 8), hi));            \
    } while (0)
    ACC(0, c00, c01);
    ACC(1, c10, c11);
    ACC(2, c20, c21);
    ACC(3, c30, c31);
    ACC(4, c40, c41);
    ACC(5, c50, c51);
#undef ACC
}

/* B[0:kc, 0:nc] (ld n) -> 16-column panels, each kc x 16 contiguous, the
 * columns past nc zero-filled. */
static void pack_b(const float *b, int n, int kc, int nc, float *bp)
{
    for (int j0 = 0; j0 < nc; j0 += GEMM_NR) {
        int w = nc - j0 < GEMM_NR ? nc - j0 : GEMM_NR;
        for (int p = 0; p < kc; p++) {
            const float *src = b + (size_t)p * n + j0;
            if (w == GEMM_NR) {
                memcpy(bp, src, GEMM_NR * sizeof(float));
            } else {
                for (int j = 0; j < GEMM_NR; j++)
                    bp[j] = j < w ? src[j] : 0.0f;
            }
            bp += GEMM_NR;
        }
    }
}

/* A[0:mc, 0:kc] (ld k) -> 6-row panels, each kc x 6 (column of 6 per p),
 * the rows past mc zero-filled. */
static void pack_a(const float *a, int k, int mc, int kc, float *ap)
{
    for (int i0 = 0; i0 < mc; i0 += GEMM_MR) {
        int h = mc - i0 < GEMM_MR ? mc - i0 : GEMM_MR;
        for (int p = 0; p < kc; p++) {
            for (int i = 0; i < GEMM_MR; i++)
                ap[i] = i < h ? a[(size_t)(i0 + i) * k + p] : 0.0f;
            ap += GEMM_MR;
        }
    }
}

void gemm_simd(const float *a, const float *b, float *c, int m, int n, int k, int r0, int r1,
               tile3 t, void *ws)
{
    (void)m;
    int MC = round_up(t.mb, GEMM_MR), NC = round_up(t.nb, GEMM_NR), KC = t.kb;
    float *bp = (float *)(((uintptr_t)ws + 63) & ~(uintptr_t)63);
    float *ap = bp + (size_t)KC * NC;
    if (r1 > r0)
        memset(c + (size_t)r0 * n, 0, (size_t)(r1 - r0) * (size_t)n * sizeof(float));
    for (int jc = 0; jc < n; jc += NC) {
        int nc = n - jc < NC ? n - jc : NC;
        for (int pc = 0; pc < k; pc += KC) {
            int kc = k - pc < KC ? k - pc : KC;
            pack_b(b + (size_t)pc * n + jc, n, kc, nc, bp);
            for (int ic = r0; ic < r1; ic += MC) {
                int mc = r1 - ic < MC ? r1 - ic : MC;
                pack_a(a + (size_t)ic * k + pc, k, mc, kc, ap);
                for (int jr = 0; jr < nc; jr += GEMM_NR) {
                    int nr = nc - jr < GEMM_NR ? nc - jr : GEMM_NR;
                    for (int ir = 0; ir < mc; ir += GEMM_MR) {
                        int mr = mc - ir < GEMM_MR ? mc - ir : GEMM_MR;
                        float *cij = c + (size_t)(ic + ir) * n + jc + jr;
                        const float *api = ap + (size_t)ir * kc, *bpj = bp + (size_t)jr * kc;
                        if (mr == GEMM_MR && nr == GEMM_NR) {
                            gemm_simd_kernel_6x16(kc, api, bpj, cij, n);
                        } else {
#ifndef MUTANT_DROP_REMAINDER
                            /* edge tile: compute the full 6 x 16 into a
                             * buffer (the packed zeros make the extra
                             * entries 0), then add the part that exists */
                            float tmp[GEMM_MR * GEMM_NR] __attribute__((aligned(32))) = {0};
                            gemm_simd_kernel_6x16(kc, api, bpj, tmp, GEMM_NR);
                            for (int i = 0; i < mr; i++)
                                for (int j = 0; j < nr; j++)
                                    cij[(size_t)i * n + j] += tmp[i * GEMM_NR + j];
#endif
                        }
                    }
                }
            }
        }
    }
}

/* ---------------- CSR SpMM ---------------- */

/* C[i, j : j + 8 * NV] for one row, NV accumulators */
#define SPMM_BLOCK(NV)                                                                   \
    for (; j + 8 * (NV) <= n; j += 8 * (NV)) {                                           \
        __m256 acc[NV];                                                                  \
        for (int v = 0; v < (NV); v++)                                                   \
            acc[v] = _mm256_setzero_ps();                                                \
        for (int64_t q = q0; q < q1; q++) {                                              \
            __m256 x = _mm256_broadcast_ss(a->val + q);                                  \
            const float *bq = b + (size_t)a->col[q] * n + j;                             \
            for (int v = 0; v < (NV); v++)                                               \
                acc[v] = _mm256_fmadd_ps(x, _mm256_loadu_ps(bq + 8 * v), acc[v]);       \
        }                                                                                \
        for (int v = 0; v < (NV); v++)                                                   \
            _mm256_storeu_ps(ci + j + 8 * v, acc[v]);                                    \
    }

void spmm_simd(const csr *a, const float *b, float *c, int n, int r0, int r1, int w)
{
    for (int i = r0; i < r1; i++) {
        float *ci = c + (size_t)i * n;
        int64_t q0 = a->rowptr[i], q1 = ROW_END(a, i);
        int j = 0;
        if (w >= 32)
            SPMM_BLOCK(4)
        if (w >= 16)
            SPMM_BLOCK(2)
        SPMM_BLOCK(1)
#ifndef MUTANT_DROP_REMAINDER
        for (; j < n; j++) {
            float s = 0.0f;
            for (int64_t q = q0; q < q1; q++)
                s += a->val[q] * b[(size_t)a->col[q] * n + j];
            ci[j] = s;
        }
#endif
    }
}
#undef SPMM_BLOCK

static float hsum8(__m256 v)
{
    __m128 s = _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
    s = _mm_add_ps(s, _mm_movehl_ps(s, s));
    s = _mm_add_ss(s, _mm_shuffle_ps(s, s, 1));
    return _mm_cvtss_f32(s);
}

void spmm_gather_cm(const csr *a, const float *bcm, float *c, int n, int r0, int r1)
{
    int k = a->k;
    for (int i = r0; i < r1; i++) {
        float *ci = c + (size_t)i * n;
        int64_t q0 = a->rowptr[i], q1 = ROW_END(a, i);
        for (int j = 0; j < n; j++) {
            const float *bj = bcm + (size_t)j * k;
            __m256 acc = _mm256_setzero_ps();
            int64_t q = q0;
            for (; q + 8 <= q1; q += 8) {
                __m256i idx = _mm256_loadu_si256((const __m256i *)(a->col + q));
                __m256 g = _mm256_i32gather_ps(bj, idx, 4);
                acc = _mm256_fmadd_ps(_mm256_loadu_ps(a->val + q), g, acc);
            }
            float s = hsum8(acc);
#ifndef MUTANT_DROP_REMAINDER
            for (; q < q1; q++)
                s += a->val[q] * bj[a->col[q]];
#endif
            ci[j] = s;
        }
    }
}

/* ---------------- roofline probes ---------------- */

double peak_fma(int64_t iters)
{
    /* x <- x * m + d converges to d / (1 - m) and stays a normal number;
     * every chain starts from a different value (B1-11: equal starts let
     * gcc merge the chains) */
    const __m256 mul = _mm256_set1_ps(0.999f), add = _mm256_set1_ps(0.001f);
    __m256 x[12];
    for (int r = 0; r < 12; r++)
        x[r] = _mm256_set1_ps(0.05f * (float)(r + 1) * (r & 1 ? -1.0f : 1.0f));
    for (int64_t it = 0; it < iters; it++) {
        x[0] = _mm256_fmadd_ps(x[0], mul, add);
        x[1] = _mm256_fmadd_ps(x[1], mul, add);
        x[2] = _mm256_fmadd_ps(x[2], mul, add);
        x[3] = _mm256_fmadd_ps(x[3], mul, add);
        x[4] = _mm256_fmadd_ps(x[4], mul, add);
        x[5] = _mm256_fmadd_ps(x[5], mul, add);
        x[6] = _mm256_fmadd_ps(x[6], mul, add);
        x[7] = _mm256_fmadd_ps(x[7], mul, add);
        x[8] = _mm256_fmadd_ps(x[8], mul, add);
        x[9] = _mm256_fmadd_ps(x[9], mul, add);
        x[10] = _mm256_fmadd_ps(x[10], mul, add);
        x[11] = _mm256_fmadd_ps(x[11], mul, add);
    }
    double s = 0.0;
    for (int r = 0; r < 12; r++)
        s += hsum8(x[r]) * (double)(r + 1);
    return s;
}

double bw_read(const float *x, size_t n)
{
    __m256 s0 = _mm256_setzero_ps(), s1 = s0, s2 = s0, s3 = s0;
    size_t i = 0;
    for (; i + 32 <= n; i += 32) {
        s0 = _mm256_add_ps(s0, _mm256_loadu_ps(x + i));
        s1 = _mm256_add_ps(s1, _mm256_loadu_ps(x + i + 8));
        s2 = _mm256_add_ps(s2, _mm256_loadu_ps(x + i + 16));
        s3 = _mm256_add_ps(s3, _mm256_loadu_ps(x + i + 24));
    }
    double s = (double)hsum8(_mm256_add_ps(_mm256_add_ps(s0, s1), _mm256_add_ps(s2, s3)));
    for (; i < n; i++)
        s += x[i];
    return s;
}

void bw_triad(float *a, const float *b, const float *c, float s, size_t n)
{
    __m256 vs = _mm256_set1_ps(s);
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
        _mm256_storeu_ps(a + i, _mm256_fmadd_ps(vs, _mm256_loadu_ps(c + i), _mm256_loadu_ps(b + i)));
    for (; i < n; i++)
        a[i] = b[i] + s * c[i];
}
