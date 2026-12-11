/*
 * job.h - one kernel call over the pool: the kernel table and the per-thread
 * dispatch shared by the benchmark and the tests, so both run exactly the
 * same code path.
 */
#ifndef A2_JOB_H
#define A2_JOB_H

#include "kernels.h"
#include "pool.h"

typedef enum {
    K_GEMM_NAIVE,
    K_GEMM_TILED,
    K_GEMM_SIMD,
    K_SPMM_SCALAR,
    K_SPMM_SCALAR_CM,
    K_SPMM_SIMD8,
    K_SPMM_SIMD16,
    K_SPMM_SIMD32,
    K_SPMM_GATHER_CM,
    K_CONVERT,
    K_PEAK,
    K_BW_READ,
    K_BW_TRIAD,
    K_COUNT
} kernel_id;

typedef enum { KIND_DENSE, KIND_SPARSE, KIND_CONVERT, KIND_PROBE } kernel_kind;

const char *kernel_name(kernel_id k);
int kernel_parse(const char *s, kernel_id *out);
kernel_kind kernel_kind_of(kernel_id k);
int kernel_b_colmajor(kernel_id k); /* 1 if the kernel reads B column-major */

#define JOB_MAX_THREADS PLAT_MAX_CPUS

typedef struct {
    kernel_id kid;
    int m, n, k;
    const float *ad;  /* dense A (dense kernels, conversion) */
    const csr *a;     /* CSR A (sparse kernels) */
    const float *b;   /* B row-major */
    const float *bcm; /* B column-major */
    float *c;
    tile3 tile;
    void *ws[JOB_MAX_THREADS]; /* gemm_simd scratch per thread */
    /* probes */
    int64_t iters;
    float *x, *y, *z;
    size_t len;
    double sink[JOB_MAX_THREADS];
    int64_t conv_nnz;
} job;

/* pool_fn: thread tid's share of the job */
void job_fn(void *ctx, int tid, int nthreads);

/* Allocate (or free) the per-thread gemm_simd scratch; 0 on success. */
int job_alloc_ws(job *j, int nthreads);
void job_free_ws(job *j, int nthreads);

#endif
