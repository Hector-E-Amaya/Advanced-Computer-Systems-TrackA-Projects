/* matrix.c - see matrix.h. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "matrix.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <malloc.h>
#endif

void rng_seed(rng *r, uint64_t seed) { r->s = seed ? seed : 0x9E3779B97F4A7C15ull; }

uint64_t rng_next(rng *r)
{
    uint64_t x = r->s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    r->s = x;
    return x * 0x2545F4914F6CDD1Dull;
}

float rng_float(rng *r)
{
    /* 24 random bits -> (n - 2^23) / 2^23 in [-1, 1), exact in float */
    int32_t n = (int32_t)(rng_next(r) >> 40);
    return (float)(n - (1 << 23)) / (float)(1 << 23);
}

uint64_t rng_below(rng *r, uint64_t n)
{
    /* rejection sampling: no modulo bias */
    uint64_t lim = UINT64_MAX - UINT64_MAX % n;
    uint64_t x;
    do
        x = rng_next(r);
    while (x >= lim);
    return x % n;
}

void *mat_alloc(size_t bytes)
{
    if (bytes == 0)
        bytes = 64;
    bytes = (bytes + 63) & ~(size_t)63;
#ifdef _WIN32
    void *p = _aligned_malloc(bytes, 64);
#else
    void *p = NULL;
    if (posix_memalign(&p, 64, bytes))
        p = NULL;
#endif
    if (p)
        memset(p, 0, bytes);
    return p;
}

void mat_free(void *p)
{
#ifdef _WIN32
    _aligned_free(p);
#else
    free(p);
#endif
}

static const char *SNAME[] = {"uniform", "banded", "powerlaw"};

const char *structure_name(structure s) { return SNAME[s]; }

int structure_parse(const char *s, structure *out)
{
    for (int i = 0; i < 3; i++)
        if (!strcmp(s, SNAME[i])) {
            *out = (structure)i;
            return 0;
        }
    return 1;
}

float *dense_random(int rows, int cols, uint64_t seed)
{
    float *d = mat_alloc((size_t)rows * (size_t)cols * sizeof(float));
    if (!d)
        return NULL;
    rng r;
    rng_seed(&r, seed);
    for (size_t i = 0; i < (size_t)rows * (size_t)cols; i++)
        d[i] = rng_float(&r);
    return d;
}

static int cmp_i32(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a, y = *(const int32_t *)b;
    return (x > y) - (x < y);
}

/* cnt distinct columns of [0, k) into out (sorted). Floyd's algorithm for
 * sparse rows, a partial Fisher-Yates over a scratch permutation otherwise. */
static void pick_columns(rng *r, int k, int cnt, int32_t *out, int32_t *scratch, unsigned char *mark)
{
    if (cnt * 4 < k) {
        int got = 0;
        for (int j = k - cnt; j < k; j++) {
            int t = (int)rng_below(r, (uint64_t)j + 1);
            if (mark[t])
                t = j;
            mark[t] = 1;
            out[got++] = t;
        }
        for (int i = 0; i < cnt; i++)
            mark[out[i]] = 0;
    } else {
        for (int j = 0; j < k; j++)
            scratch[j] = j;
        for (int i = 0; i < cnt; i++) {
            int t = i + (int)rng_below(r, (uint64_t)(k - i));
            int32_t tmp = scratch[i];
            scratch[i] = scratch[t];
            scratch[t] = tmp;
            out[i] = scratch[i];
        }
    }
    qsort(out, (size_t)cnt, sizeof *out, cmp_i32);
}

int csr_random(csr *a, int m, int k, double density, structure st, uint64_t seed)
{
    memset(a, 0, sizeof *a);
    a->m = m;
    a->k = k;
    double want = density * (double)m * (double)k;
    int64_t total = (int64_t)llround(want);
    if (total < 0)
        total = 0;
    if (total > (int64_t)m * k)
        total = (int64_t)m * k;
    a->rowptr = malloc(((size_t)m + 1) * sizeof *a->rowptr);
    int *len = malloc((size_t)m * sizeof *len);
    if (!a->rowptr || !len) {
        free(len);
        csr_free(a);
        return 1;
    }
    rng r;
    rng_seed(&r, seed);
    /* row lengths */
    if (st == STRUCT_POWERLAW) {
        /* weight 1/(rank+1) over a random row order, capped at k; leftover
         * goes round-robin to rows with room */
        int *order = malloc((size_t)m * sizeof *order);
        if (!order) {
            free(len);
            csr_free(a);
            return 1;
        }
        for (int i = 0; i < m; i++)
            order[i] = i;
        for (int i = m - 1; i > 0; i--) {
            int t = (int)rng_below(&r, (uint64_t)i + 1);
            int tmp = order[i];
            order[i] = order[t];
            order[t] = tmp;
        }
        double h = 0.0;
        for (int i = 0; i < m; i++)
            h += 1.0 / (i + 1);
        int64_t used = 0;
        for (int i = 0; i < m; i++) {
            int64_t l = (int64_t)floor((double)total * (1.0 / (i + 1)) / h);
            if (l > k)
                l = k;
            len[order[i]] = (int)l;
            used += l;
        }
        for (int i = 0; used < total; i = (i + 1) % m)
            if (len[order[i]] < k) {
                len[order[i]]++;
                used++;
            }
        free(order);
    } else {
        for (int i = 0; i < m; i++)
            len[i] = (int)(total / m + (i < total % m ? 1 : 0));
    }
    a->rowptr[0] = 0;
    for (int i = 0; i < m; i++)
        a->rowptr[i + 1] = a->rowptr[i] + len[i];
    a->nnz = a->rowptr[m];
    a->col = malloc((size_t)(a->nnz ? a->nnz : 1) * sizeof *a->col);
    a->val = malloc((size_t)(a->nnz ? a->nnz : 1) * sizeof *a->val);
    int32_t *scratch = malloc((size_t)k * sizeof *scratch);
    unsigned char *mark = calloc((size_t)k, 1);
    if (!a->col || !a->val || !scratch || !mark) {
        free(len);
        free(scratch);
        free(mark);
        csr_free(a);
        return 1;
    }
    for (int i = 0; i < m; i++) {
        int32_t *c = a->col + a->rowptr[i];
        int l = len[i];
        if (st == STRUCT_BANDED) {
            int64_t centre = (int64_t)i * k / m;
            int64_t start = centre - l / 2;
            if (start < 0)
                start = 0;
            if (start + l > k)
                start = k - l;
            for (int j = 0; j < l; j++)
                c[j] = (int32_t)(start + j);
        } else {
            pick_columns(&r, k, l, c, scratch, mark);
        }
        for (int j = 0; j < l; j++) {
            float v;
            do
                v = rng_float(&r);
            while (v == 0.0f); /* a stored zero would vanish in conversion */
            a->val[a->rowptr[i] + j] = v;
        }
    }
    free(len);
    free(scratch);
    free(mark);
    return 0;
}

void csr_free(csr *a)
{
    free(a->rowptr);
    free(a->col);
    free(a->val);
    memset(a, 0, sizeof *a);
}

float *csr_to_dense(const csr *a)
{
    float *d = mat_alloc((size_t)a->m * (size_t)a->k * sizeof(float));
    if (!d)
        return NULL;
    for (int i = 0; i < a->m; i++)
        for (int64_t p = a->rowptr[i]; p < a->rowptr[i + 1]; p++)
            d[(size_t)i * a->k + a->col[p]] = a->val[p];
    return d;
}

int dense_to_csr(const float *d, int m, int k, csr *out)
{
    memset(out, 0, sizeof *out);
    out->m = m;
    out->k = k;
    out->rowptr = malloc(((size_t)m + 1) * sizeof *out->rowptr);
    if (!out->rowptr)
        return 1;
    /* pass 1: count; pass 2: fill (two passes over the dense matrix, the
     * usual cost of a conversion that does not know nnz in advance) */
    int64_t n = 0;
    out->rowptr[0] = 0;
    for (int i = 0; i < m; i++) {
        const float *row = d + (size_t)i * k;
        for (int j = 0; j < k; j++)
            n += row[j] != 0.0f;
        out->rowptr[i + 1] = n;
    }
    out->nnz = n;
    out->col = malloc((size_t)(n ? n : 1) * sizeof *out->col);
    out->val = malloc((size_t)(n ? n : 1) * sizeof *out->val);
    if (!out->col || !out->val) {
        csr_free(out);
        return 1;
    }
    int64_t p = 0;
    for (int i = 0; i < m; i++) {
        const float *row = d + (size_t)i * k;
        for (int j = 0; j < k; j++)
            if (row[j] != 0.0f) {
                out->col[p] = j;
                out->val[p] = row[j];
                p++;
            }
    }
    return 0;
}

int csr_equal(const csr *a, const csr *b)
{
    if (a->m != b->m || a->k != b->k || a->nnz != b->nnz)
        return 0;
    if (memcmp(a->rowptr, b->rowptr, ((size_t)a->m + 1) * sizeof *a->rowptr))
        return 0;
    if (a->nnz && (memcmp(a->col, b->col, (size_t)a->nnz * sizeof *a->col) ||
                   memcmp(a->val, b->val, (size_t)a->nnz * sizeof *a->val)))
        return 0;
    return 1;
}

float *dense_transpose_copy(const float *b, int k, int n)
{
    float *t = mat_alloc((size_t)k * (size_t)n * sizeof(float));
    if (!t)
        return NULL;
    for (int r = 0; r < k; r++)
        for (int j = 0; j < n; j++)
            t[(size_t)j * k + r] = b[(size_t)r * n + j];
    return t;
}

/* |got - ref| / bound for one entry, given the exact-ish FP64 sum, the sum of
 * |products| and the number of products t. */
static double ratio_of(double got, double ref, double mag, int64_t t)
{
    if (!isfinite(got))
        return -1.0;
    double u = ldexp(1.0, -24);
    double gamma = t ? (double)t * u / (1.0 - (double)t * u) : 0.0;
    /* the FP64 reference's own error (t * 2^-53 * mag) is added to the bound */
    double bound = gamma * mag + (double)t * ldexp(1.0, -53) * mag;
    double err = fabs(got - ref);
    if (bound == 0.0)
        return err == 0.0 ? 0.0 : INFINITY; /* all products zero: c must be exactly 0 */
    return err / bound;
}

static double entry_ratio(const csr *a, const float *b, int n, const float *c, int ldc, int i, int j)
{
    double ref = 0.0, mag = 0.0;
    int64_t t = a->rowptr[i + 1] - a->rowptr[i];
    for (int64_t p = a->rowptr[i]; p < a->rowptr[i + 1]; p++) {
        double prod = (double)a->val[p] * (double)b[(size_t)a->col[p] * n + j];
        ref += prod;
        mag += fabs(prod);
    }
    return ratio_of((double)c[(size_t)i * ldc + j], ref, mag, t);
}

static double entry_ratio_dense(const float *a, int k, const float *b, int n, const float *c,
                                int ldc, int i, int j)
{
    double ref = 0.0, mag = 0.0;
    for (int p = 0; p < k; p++) {
        double prod = (double)a[(size_t)i * k + p] * (double)b[(size_t)p * n + j];
        ref += prod;
        mag += fabs(prod);
    }
    return ratio_of((double)c[(size_t)i * ldc + j], ref, mag, k);
}

double check_product(const csr *a, const float *b, int n, const float *c, int ldc,
                     int64_t full_limit, int samples, uint64_t seed)
{
    double worst = 0.0;
#define TAKE(i, j)                                                       \
    do {                                                                 \
        double q = entry_ratio(a, b, n, c, ldc, (i), (j));               \
        if (q < 0)                                                       \
            return -1.0;                                                 \
        if (q > worst)                                                   \
            worst = q;                                                   \
    } while (0)
    if ((int64_t)a->m * n <= full_limit) {
        for (int i = 0; i < a->m; i++)
            for (int j = 0; j < n; j++)
                TAKE(i, j);
        return worst;
    }
    for (int j = 0; j < n; j++) {
        TAKE(0, j);
        TAKE(a->m - 1, j);
    }
    rng r;
    rng_seed(&r, seed ^ 0xC0FFEEull);
    for (int s = 0; s < samples; s++)
        TAKE((int)rng_below(&r, (uint64_t)a->m), (int)rng_below(&r, (uint64_t)n));
#undef TAKE
    return worst;
}

double check_product_dense(const float *a, int m, int k, const float *b, int n, const float *c,
                           int ldc, int64_t full_limit, int samples, uint64_t seed)
{
    double worst = 0.0;
#define TAKE(i, j)                                                       \
    do {                                                                 \
        double q = entry_ratio_dense(a, k, b, n, c, ldc, (i), (j));      \
        if (q < 0)                                                       \
            return -1.0;                                                 \
        if (q > worst)                                                   \
            worst = q;                                                   \
    } while (0)
    if ((int64_t)m * n <= full_limit) {
        for (int i = 0; i < m; i++)
            for (int j = 0; j < n; j++)
                TAKE(i, j);
        return worst;
    }
    for (int j = 0; j < n; j++) {
        TAKE(0, j);
        TAKE(m - 1, j);
    }
    rng r;
    rng_seed(&r, seed ^ 0xC0FFEEull);
    for (int s = 0; s < samples; s++)
        TAKE((int)rng_below(&r, (uint64_t)m), (int)rng_below(&r, (uint64_t)n));
#undef TAKE
    return worst;
}
