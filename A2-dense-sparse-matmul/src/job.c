/* job.c - see job.h */
#include "job.h"

#include <string.h>

static const char *NAMES[K_COUNT] = {
    "gemm_naive", "gemm_tiled", "gemm_simd", "spmm_scalar", "spmm_scalar_cm", "spmm_simd8",
    "spmm_simd16", "spmm_simd32", "spmm_gather_cm", "convert", "peak_fma", "bw_read", "bw_triad"};

const char *kernel_name(kernel_id k) { return NAMES[k]; }

int kernel_parse(const char *s, kernel_id *out)
{
    for (int i = 0; i < K_COUNT; i++)
        if (!strcmp(s, NAMES[i])) {
            *out = (kernel_id)i;
            return 0;
        }
    return 1;
}

kernel_kind kernel_kind_of(kernel_id k)
{
    if (k <= K_GEMM_SIMD)
        return KIND_DENSE;
    if (k <= K_SPMM_GATHER_CM)
        return KIND_SPARSE;
    if (k == K_CONVERT)
        return KIND_CONVERT;
    return KIND_PROBE;
}

int kernel_b_colmajor(kernel_id k) { return k == K_SPMM_SCALAR_CM || k == K_SPMM_GATHER_CM; }

/* [s0, s1) of n items for thread tid, in 32-float (128-byte) chunks */
static void slice(size_t len, int n, int tid, size_t *s0, size_t *s1)
{
    size_t chunks = (len + 31) / 32;
    size_t per = (chunks + (size_t)n - 1) / (size_t)n * 32;
    size_t a = per * (size_t)tid, b = a + per;
    *s0 = a < len ? a : len;
    *s1 = b < len ? b : len;
}

void job_fn(void *ctx, int tid, int nthreads)
{
    job *j = ctx;
    int r0, r1;
    size_t s0, s1;
    switch (j->kid) {
    case K_GEMM_NAIVE:
        split_rows(j->m, nthreads, tid, 1, &r0, &r1);
        gemm_naive(j->ad, j->b, j->c, j->m, j->n, j->k, r0, r1);
        break;
    case K_GEMM_TILED:
        split_rows(j->m, nthreads, tid, 1, &r0, &r1);
        gemm_tiled(j->ad, j->b, j->c, j->m, j->n, j->k, r0, r1, j->tile);
        break;
    case K_GEMM_SIMD:
        split_rows(j->m, nthreads, tid, GEMM_MR, &r0, &r1);
        gemm_simd(j->ad, j->b, j->c, j->m, j->n, j->k, r0, r1, j->tile, j->ws[tid]);
        break;
    case K_SPMM_SCALAR:
        split_csr(j->a, nthreads, tid, &r0, &r1);
        spmm_scalar(j->a, j->b, j->c, j->n, r0, r1);
        break;
    case K_SPMM_SCALAR_CM:
        split_csr(j->a, nthreads, tid, &r0, &r1);
        spmm_scalar_cm(j->a, j->bcm, j->c, j->n, r0, r1);
        break;
    case K_SPMM_SIMD8:
    case K_SPMM_SIMD16:
    case K_SPMM_SIMD32:
        split_csr(j->a, nthreads, tid, &r0, &r1);
        spmm_simd(j->a, j->b, j->c, j->n, r0, r1,
                  j->kid == K_SPMM_SIMD8 ? 8 : j->kid == K_SPMM_SIMD16 ? 16 : 32);
        break;
    case K_SPMM_GATHER_CM:
        split_csr(j->a, nthreads, tid, &r0, &r1);
        spmm_gather_cm(j->a, j->bcm, j->c, j->n, r0, r1);
        break;
    case K_CONVERT:
        /* single-threaded by definition; other threads (if any) idle */
        if (tid == 0) {
            csr out;
            if (dense_to_csr(j->ad, j->m, j->k, &out))
                j->conv_nnz = -1;
            else {
                j->conv_nnz = out.nnz;
                csr_free(&out);
            }
        }
        break;
    case K_PEAK:
        j->sink[tid] = peak_fma(j->iters);
        break;
    case K_BW_READ:
        slice(j->len, nthreads, tid, &s0, &s1);
        j->sink[tid] = bw_read(j->x + s0, s1 - s0);
        break;
    case K_BW_TRIAD:
        slice(j->len, nthreads, tid, &s0, &s1);
        bw_triad(j->x + s0, j->y + s0, j->z + s0, 0.5f, s1 - s0);
        break;
    default:
        break;
    }
}

int job_alloc_ws(job *j, int nthreads)
{
    for (int t = 0; t < nthreads; t++) {
        j->ws[t] = NULL;
        if (j->kid == K_GEMM_SIMD && !(j->ws[t] = mat_alloc(gemm_simd_ws_bytes(j->tile)))) {
            job_free_ws(j, t);
            return 1;
        }
    }
    return 0;
}

void job_free_ws(job *j, int nthreads)
{
    for (int t = 0; t < nthreads; t++) {
        if (j->ws[t])
            mat_free(j->ws[t]);
        j->ws[t] = NULL;
    }
}
