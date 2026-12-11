/* kernels.c - see kernels.h. Build with -mavx2 -mfma. */
#include "kernels.h"

#include <immintrin.h>

/* acc = acc * A + B with A slightly below 1 converges to B / (1 - A) = 1,
 * so values stay normal (no denormal slowdowns) for any iteration count. */
#define FMA_A 0.999999
#define FMA_B 0.000001

static double hsum(__m256d v)
{
    double t[4];
    _mm256_storeu_pd(t, v);
    return (t[0] + t[1]) + (t[2] + t[3]);
}

/* Each accumulator starts at a different value, in +/- pairs (c0 + c1 = 0,
 * ...) so fma_tp(0) still sums to exactly 0.
 * With equal starts the 10 chains compute the same values, and gcc -O2
 * merges them into one chain (found in Batch 2, B1-11): fma_tp then ran
 * 1 FMA per iteration, like fma_lat. MUTANT_FMA_SAME_INIT restores the
 * equal starts; tests/run_tests.sh checks the generated code. */
double fma_tp(uint64_t iters)
{
    const __m256d a = _mm256_set1_pd(FMA_A), b = _mm256_set1_pd(FMA_B);
#ifdef MUTANT_FMA_SAME_INIT
    __m256d c0 = _mm256_set1_pd(0.0), c1 = c0, c2 = c0, c3 = c0, c4 = c0,
            c5 = c0, c6 = c0, c7 = c0, c8 = c0, c9 = c0;
#else
    __m256d c0 = _mm256_set1_pd(-0.45), c1 = _mm256_set1_pd(0.45),
            c2 = _mm256_set1_pd(-0.35), c3 = _mm256_set1_pd(0.35),
            c4 = _mm256_set1_pd(-0.25), c5 = _mm256_set1_pd(0.25),
            c6 = _mm256_set1_pd(-0.15), c7 = _mm256_set1_pd(0.15),
            c8 = _mm256_set1_pd(-0.05), c9 = _mm256_set1_pd(0.05);
#endif
    for (uint64_t i = 0; i < iters; i++) {
        c0 = _mm256_fmadd_pd(c0, a, b); c1 = _mm256_fmadd_pd(c1, a, b);
        c2 = _mm256_fmadd_pd(c2, a, b); c3 = _mm256_fmadd_pd(c3, a, b);
        c4 = _mm256_fmadd_pd(c4, a, b); c5 = _mm256_fmadd_pd(c5, a, b);
        c6 = _mm256_fmadd_pd(c6, a, b); c7 = _mm256_fmadd_pd(c7, a, b);
        c8 = _mm256_fmadd_pd(c8, a, b); c9 = _mm256_fmadd_pd(c9, a, b);
    }
    __m256d s = _mm256_add_pd(_mm256_add_pd(_mm256_add_pd(c0, c1), _mm256_add_pd(c2, c3)),
                              _mm256_add_pd(_mm256_add_pd(c4, c5), _mm256_add_pd(c6, c7)));
    s = _mm256_add_pd(s, _mm256_add_pd(c8, c9));
    return hsum(s);
}

double fma_lat(uint64_t iters)
{
    const __m256d a = _mm256_set1_pd(FMA_A), b = _mm256_set1_pd(FMA_B);
    __m256d c = _mm256_set1_pd(0.0);
    for (uint64_t i = 0; i < iters; i++)
        c = _mm256_fmadd_pd(c, a, b);
    return hsum(c);
}

double stream_read(const double *buf, size_t n, uint64_t passes)
{
    __m256d s0 = _mm256_setzero_pd(), s1 = s0, s2 = s0, s3 = s0,
            s4 = s0, s5 = s0, s6 = s0, s7 = s0;
    double tail = 0.0;
    size_t vec_end = n - n % 32;
    for (uint64_t p = 0; p < passes; p++) {
        for (size_t i = 0; i < vec_end; i += 32) {
            s0 = _mm256_add_pd(s0, _mm256_loadu_pd(buf + i));
            s1 = _mm256_add_pd(s1, _mm256_loadu_pd(buf + i + 4));
            s2 = _mm256_add_pd(s2, _mm256_loadu_pd(buf + i + 8));
            s3 = _mm256_add_pd(s3, _mm256_loadu_pd(buf + i + 12));
            s4 = _mm256_add_pd(s4, _mm256_loadu_pd(buf + i + 16));
            s5 = _mm256_add_pd(s5, _mm256_loadu_pd(buf + i + 20));
            s6 = _mm256_add_pd(s6, _mm256_loadu_pd(buf + i + 24));
            s7 = _mm256_add_pd(s7, _mm256_loadu_pd(buf + i + 28));
        }
        for (size_t i = vec_end; i < n; i++)
            tail += buf[i];
    }
    __m256d s = _mm256_add_pd(_mm256_add_pd(_mm256_add_pd(s0, s1), _mm256_add_pd(s2, s3)),
                              _mm256_add_pd(_mm256_add_pd(s4, s5), _mm256_add_pd(s6, s7)));
    return hsum(s) + tail;
}
