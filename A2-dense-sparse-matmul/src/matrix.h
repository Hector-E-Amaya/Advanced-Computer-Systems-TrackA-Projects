/*
 * matrix.h - dense and CSR matrices, seeded generators, conversion, and the
 * FP64 reference check used by every kernel.
 *
 * Conventions: C = A x B. A is M x K, B is K x N, C is M x N. All float32.
 * Dense matrices are row-major with a leading dimension (ld >= columns) unless
 * a function says column-major. A CSR matrix holds rowptr[M+1], col[nnz]
 * (sorted, unique within a row) and val[nnz].
 */
#ifndef A2_MATRIX_H
#define A2_MATRIX_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int m, k;     /* rows, columns */
    int64_t nnz;
    int64_t *rowptr; /* m + 1 */
    int32_t *col;
    float *val;
} csr;

typedef enum { STRUCT_UNIFORM = 0, STRUCT_BANDED = 1, STRUCT_POWERLAW = 2 } structure;

/* xorshift64* generator; same seed, same stream, on every platform */
typedef struct { uint64_t s; } rng;
void rng_seed(rng *r, uint64_t seed);
uint64_t rng_next(rng *r);
float rng_float(rng *r);              /* uniform in [-1, 1), exactly representable */
uint64_t rng_below(rng *r, uint64_t n); /* uniform in [0, n) */

/* 64-byte aligned, zeroed allocation; free with mat_free. NULL on failure. */
void *mat_alloc(size_t bytes);
void mat_free(void *p);

const char *structure_name(structure s);
int structure_parse(const char *s, structure *out);

/* Random dense matrix rows x cols (row-major, ld = cols), values rng_float. */
float *dense_random(int rows, int cols, uint64_t seed);

/* Random CSR m x k with round(density * m * k) nonzeros (at least 0, at most
 * m * k), placed by the structure:
 *   uniform  : every row gets the same count (+-1), columns uniform at random
 *   banded   : each row's nonzeros are one contiguous run of columns centred on
 *              the diagonal (i * k / m), clamped to [0, k)
 *   powerlaw : row lengths follow a Zipf (s = 1) law over a random row order,
 *              columns uniform at random within the row
 * Returns 0, or 1 on allocation failure. */
int csr_random(csr *a, int m, int k, double density, structure st, uint64_t seed);
void csr_free(csr *a);

/* Dense row-major (ld = k) copy of a CSR matrix. */
float *csr_to_dense(const csr *a);
/* CSR from a dense row-major m x k matrix (ld = k): the conversion that E8
 * times. Exact zeros are dropped. Returns 0, or 1 on allocation failure. */
int dense_to_csr(const float *d, int m, int k, csr *out);
/* 1 if two CSR matrices are identical (structure and bit-identical values). */
int csr_equal(const csr *a, const csr *b);

/* Column-major copy of a row-major K x N matrix: out[j * K + k] = B[k * N + j]. */
float *dense_transpose_copy(const float *b, int k, int n);

/* FP64 check of C against A x B, with the rigorous bound for any summation
 * order: |c - exact| <= gamma(t) * sum |a||b|, gamma(t) = t u / (1 - t u),
 * u = 2^-24, t = number of products in the dot product (the row's nnz for
 * CSR, K for dense). Checks every entry when M x N <= full_limit, otherwise
 * `samples` random entries plus all of row 0 and row M-1.
 * Returns the largest |c - ref| / bound seen (<= 1 means pass), or a negative
 * value if a NaN or infinity was found. */
double check_product(const csr *a, const float *b, int n, const float *c, int ldc,
                     int64_t full_limit, int samples, uint64_t seed);

/* The same check for a dense row-major A (m x k, ld = k): t = k for every
 * entry (a dense kernel adds all k products; products with a zero are exact
 * and do not change the bound). Avoids building a CSR copy of a large dense
 * A just to check it. */
double check_product_dense(const float *a, int m, int k, const float *b, int n, const float *c,
                           int ldc, int64_t full_limit, int samples, uint64_t seed);

#endif
