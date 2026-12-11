/*
 * scalar.c - the scalar baselines. Built with -fno-tree-vectorize
 * -fno-tree-slp-vectorize (scripts/build.sh) so that "scalar" means scalar;
 * tests/run_tests.sh checks the generated code has no packed float
 * arithmetic. Scalar FMA (vfmadd...ss) is allowed: it is one lane.
 */
#include "kernels.h"

#include <string.h>

static void zero_rows(float *c, int n, int r0, int r1)
{
    if (r1 > r0)
        memset(c + (size_t)r0 * n, 0, (size_t)(r1 - r0) * (size_t)n * sizeof(float));
}

void gemm_naive(const float *a, const float *b, float *c, int m, int n, int k, int r0, int r1)
{
    (void)m;
    zero_rows(c, n, r0, r1);
    for (int i = r0; i < r1; i++) {
        float *ci = c + (size_t)i * n;
        for (int p = 0; p < k; p++) {
            float aip = a[(size_t)i * k + p];
            const float *bp = b + (size_t)p * n;
            for (int j = 0; j < n; j++)
                ci[j] += aip * bp[j];
        }
    }
}

tile3 gemm_tiled_default_tile(void)
{
    /* a kb x nb block of B (64 x 256 floats = 64 KiB) for L2, a row of C's
     * tile (1 KiB) and the B rows it streams for L1 */
    tile3 t = {32, 256, 64};
    return t;
}

void gemm_tiled(const float *a, const float *b, float *c, int m, int n, int k, int r0, int r1,
                tile3 t)
{
    (void)m;
    zero_rows(c, n, r0, r1);
    for (int i0 = r0; i0 < r1; i0 += t.mb) {
        int i1 = i0 + t.mb < r1 ? i0 + t.mb : r1;
        for (int p0 = 0; p0 < k; p0 += t.kb) {
            int p1 = p0 + t.kb < k ? p0 + t.kb : k;
            for (int j0 = 0; j0 < n; j0 += t.nb) {
                int j1 = j0 + t.nb < n ? j0 + t.nb : n;
                for (int i = i0; i < i1; i++) {
                    float *ci = c + (size_t)i * n;
                    for (int p = p0; p < p1; p++) {
                        float aip = a[(size_t)i * k + p];
                        const float *bp = b + (size_t)p * n;
                        for (int j = j0; j < j1; j++)
                            ci[j] += aip * bp[j];
                    }
                }
            }
        }
    }
}

void spmm_scalar(const csr *a, const float *b, float *c, int n, int r0, int r1)
{
    zero_rows(c, n, r0, r1);
    for (int i = r0; i < r1; i++) {
        float *ci = c + (size_t)i * n;
        for (int64_t q = a->rowptr[i]; q < ROW_END(a, i); q++) {
            float v = a->val[q];
            const float *bp = b + (size_t)a->col[q] * n;
            for (int j = 0; j < n; j++)
                ci[j] += v * bp[j];
        }
    }
}

void spmm_scalar_cm(const csr *a, const float *bcm, float *c, int n, int r0, int r1)
{
    int k = a->k;
    for (int i = r0; i < r1; i++) {
        float *ci = c + (size_t)i * n;
        int64_t q0 = a->rowptr[i], q1 = ROW_END(a, i);
        for (int j = 0; j < n; j++) {
            const float *bj = bcm + (size_t)j * k;
            float s = 0.0f;
            for (int64_t q = q0; q < q1; q++)
                s += a->val[q] * bj[a->col[q]];
            ci[j] = s;
        }
    }
}
