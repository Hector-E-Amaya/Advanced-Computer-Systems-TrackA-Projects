/*
 * test_a2.c - the A2 Batch 1 tests: generator, conversion, the reference
 * check itself, every kernel at every thread count against the FP64
 * reference, bit-identical results across thread counts, the pool (pinning,
 * order, no lost runs) and the row splits. Runs on Windows (the measured
 * platform) and Linux.
 *
 * Prints one line per check (PASS/FAIL) and "test_a2: P/T passed"; exits 1
 * on any failure. Each mutant in tests/run_tests.sh must make it fail.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/job.h"
#include "../src/kernels.h"
#include "../src/matrix.h"
#include "../src/plat.h"
#include "../src/pool.h"

static int g_pass, g_total;

static void report(int ok, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void report(int ok, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("%s ", ok ? "PASS" : "FAIL");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    g_total++;
    g_pass += ok;
}

/* ---------------- generator ---------------- */

static void test_rng(void)
{
    rng r;
    rng_seed(&r, 1);
    uint64_t want[3] = {0x47e4ce4b896cdd1dull, 0xabcfa6a8e079651dull, 0xb9d10d8feb731f57ull};
    int ok = 1;
    for (int i = 0; i < 3; i++)
        ok &= rng_next(&r) == want[i];
    report(ok, "xorshift64* matches the reference stream (computed independently in Python)");

    rng_seed(&r, 7);
    ok = 1;
    int saw_neg1 = 0;
    for (int i = 0; i < 1000000; i++) {
        float f = rng_float(&r);
        double s = (double)f * 8388608.0;
        ok &= f >= -1.0f && f < 1.0f && s == floor(s);
        saw_neg1 |= f == -1.0f;
    }
    report(ok, "rng_float: 1e6 values in [-1, 1), each a multiple of 2^-23 (saw -1: %d)", saw_neg1);

    rng_seed(&r, 9);
    int hist[7] = {0};
    for (int i = 0; i < 70000; i++)
        hist[rng_below(&r, 7)]++;
    ok = 1;
    for (int i = 0; i < 7; i++)
        ok &= hist[i] > 9500 && hist[i] < 10500;
    report(ok, "rng_below(7): 70000 draws, every bucket within 5%% of 10000");
}

/* every structural property csr_random promises */
static int csr_valid(const csr *a, double density, structure st, char *why, size_t whylen)
{
    int64_t want = llround(density * (double)a->m * (double)a->k);
    if (want > (int64_t)a->m * a->k)
        want = (int64_t)a->m * a->k;
    if (a->nnz != want) {
        snprintf(why, whylen, "nnz %lld, want %lld", (long long)a->nnz, (long long)want);
        return 0;
    }
    if (a->rowptr[0] != 0 || a->rowptr[a->m] != a->nnz) {
        snprintf(why, whylen, "rowptr ends");
        return 0;
    }
    int64_t minl = INT64_MAX, maxl = 0;
    for (int i = 0; i < a->m; i++) {
        int64_t l = a->rowptr[i + 1] - a->rowptr[i];
        if (l < 0 || l > a->k) {
            snprintf(why, whylen, "row %d length %lld", i, (long long)l);
            return 0;
        }
        minl = l < minl ? l : minl;
        maxl = l > maxl ? l : maxl;
        for (int64_t q = a->rowptr[i]; q < a->rowptr[i + 1]; q++) {
            if (a->col[q] < 0 || a->col[q] >= a->k || a->val[q] == 0.0f ||
                (q > a->rowptr[i] && a->col[q] <= a->col[q - 1])) {
                snprintf(why, whylen, "row %d entry %lld", i, (long long)q);
                return 0;
            }
            if (st == STRUCT_BANDED && q > a->rowptr[i] && a->col[q] != a->col[q - 1] + 1) {
                snprintf(why, whylen, "banded row %d not contiguous", i);
                return 0;
            }
        }
    }
    if (st != STRUCT_POWERLAW && a->m > 0 && maxl - minl > 1) {
        snprintf(why, whylen, "row lengths %lld..%lld", (long long)minl, (long long)maxl);
        return 0;
    }
    return 1;
}

static const int SHAPES[][3] = {/* m, k, n */
                                {1, 1, 1},    {5, 7, 3},     {6, 16, 16},  {13, 17, 33},
                                {64, 64, 64}, {97, 103, 129}, {200, 300, 40}, {37, 500, 250}};
#define NSHAPES ((int)(sizeof SHAPES / sizeof SHAPES[0]))
static const double DENS[] = {0.0, 0.01, 0.2, 1.0};
#define NDENS 4

static void test_generator(void)
{
    int ok = 1, n = 0;
    char why[128] = "";
    for (int s = 0; s < NSHAPES && ok; s++)
        for (int d = 0; d < NDENS && ok; d++)
            for (int st = 0; st < 3 && ok; st++) {
                csr a, b2, b3;
                if (csr_random(&a, SHAPES[s][0], SHAPES[s][1], DENS[d], (structure)st, 11 + s)) {
                    ok = 0;
                    snprintf(why, sizeof why, "alloc");
                    break;
                }
                if (!csr_valid(&a, DENS[d], (structure)st, why, sizeof why))
                    ok = 0;
                /* same seed -> identical; conversion round trip -> identical */
                csr_random(&b2, SHAPES[s][0], SHAPES[s][1], DENS[d], (structure)st, 11 + s);
                if (!csr_equal(&a, &b2)) {
                    ok = 0;
                    snprintf(why, sizeof why, "not reproducible");
                }
                float *dn = csr_to_dense(&a);
                if (dense_to_csr(dn, a.m, a.k, &b3) || !csr_equal(&a, &b3)) {
                    ok = 0;
                    snprintf(why, sizeof why, "round trip differs");
                }
                if (!ok)
                    snprintf(why + strlen(why), sizeof why - strlen(why), " (m=%d k=%d d=%g %s)",
                             a.m, a.k, DENS[d], structure_name((structure)st));
                mat_free(dn);
                csr_free(&a);
                csr_free(&b2);
                csr_free(&b3);
                n++;
            }
    report(ok, "csr_random: exact nnz, sorted unique in-range columns, no stored zeros, "
               "structure, reproducible, dense round trip (%d matrices) %s", n, why);

    /* the structures differ the way they should */
    csr u, p, b;
    csr_random(&u, 1000, 1000, 0.01, STRUCT_UNIFORM, 5);
    csr_random(&p, 1000, 1000, 0.01, STRUCT_POWERLAW, 5);
    csr_random(&b, 1000, 1000, 0.01, STRUCT_BANDED, 5);
    int64_t pmax = 0, pzero = 0;
    for (int i = 0; i < p.m; i++) {
        int64_t l = p.rowptr[i + 1] - p.rowptr[i];
        pmax = l > pmax ? l : pmax;
        pzero += l == 0;
    }
    int bfar = 0;
    for (int i = 0; i < b.m; i++)
        for (int64_t q = b.rowptr[i]; q < b.rowptr[i + 1]; q++)
            bfar |= abs(b.col[q] - i) > 10;
    report(pmax >= 500 && pzero == 0 && !bfar && u.nnz == 10000 && p.nnz == 10000,
           "1000 x 1000 at 1%%: power-law longest row %lld (>= 500), rows with no nonzero %lld; "
           "banded within 10 of the diagonal: %s",
           (long long)pmax, (long long)pzero, bfar ? "no" : "yes");
    csr_free(&u);
    csr_free(&p);
    csr_free(&b);

    csr d0, d1;
    csr_random(&d0, 50, 60, 0.3, STRUCT_UNIFORM, 1);
    csr_random(&d1, 50, 60, 0.3, STRUCT_UNIFORM, 2);
    report(!csr_equal(&d0, &d1), "a different seed gives a different matrix");
    csr_free(&d0);
    csr_free(&d1);
}

/* ---------------- the reference check itself ---------------- */

static void test_check(void)
{
    /* A = [1 2 0; 0 0 3] (CSR), B = [1 2; 3 4; 5 6] -> C = [7 10; 15 18] */
    int64_t rp[3] = {0, 2, 3};
    int32_t cl[3] = {0, 1, 2};
    float vl[3] = {1, 2, 3};
    csr a = {2, 3, 3, rp, cl, vl};
    float b[6] = {1, 2, 3, 4, 5, 6};
    float c[4] = {7, 10, 15, 18};
    float ad[6] = {1, 2, 0, 0, 0, 3};
    double good = check_product(&a, b, 2, c, 2, 100, 0, 1);
    double goodd = check_product_dense(ad, 2, 3, b, 2, c, 2, 100, 0, 1);
    c[3] = 18.0001f;
    double bad = check_product(&a, b, 2, c, 2, 100, 0, 1);
    double badd = check_product_dense(ad, 2, 3, b, 2, c, 2, 100, 0, 1);
    c[3] = NAN;
    double nan = check_product(&a, b, 2, c, 2, 100, 0, 1);
    report(good == 0.0 && goodd == 0.0 && bad > 1.0 && badd > 1.0 && nan < 0.0,
           "check_product on a hand-computed 2x3x2: exact -> 0, off by 1e-4 -> %.3g (> 1), NaN -> "
           "negative",
           bad);

    /* sampled mode: an error in row 0 and an error at a random interior
     * entry are both found; a correct product passes */
    csr s;
    csr_random(&s, 300, 200, 0.05, STRUCT_UNIFORM, 3);
    float *bb = dense_random(200, 50, 4);
    float *cc = mat_alloc(300 * 50 * sizeof(float));
    spmm_scalar(&s, bb, cc, 50, 0, 300);
    double ok_s = check_product(&s, bb, 50, cc, 50, 10, 2000, 5);
    cc[7] += 1.0f;
    double row0 = check_product(&s, bb, 50, cc, 50, 10, 2000, 5);
    cc[7] -= 1.0f;
    for (int i = 1; i < 299; i++)
        for (int j = 0; j < 50; j++)
            cc[i * 50 + j] += 1.0f; /* every interior entry wrong: samples must see it */
    double mid = check_product(&s, bb, 50, cc, 50, 10, 2000, 5);
    report(ok_s >= 0 && ok_s <= 1.0 && row0 > 1.0 && mid > 1.0,
           "check_product sampled mode: correct %.3g, row-0 error %.3g, interior errors %.3g", ok_s,
           row0, mid);
    csr_free(&s);
    mat_free(bb);
    mat_free(cc);
}

/* ---------------- kernels against the reference ---------------- */

static void poison(float *c, size_t n)
{
    for (size_t i = 0; i < n; i++)
        c[i] = NAN;
}

static const kernel_id MULT[] = {K_GEMM_NAIVE,  K_GEMM_TILED,     K_GEMM_SIMD,  K_SPMM_SCALAR,
                                 K_SPMM_SCALAR_CM, K_SPMM_SIMD8, K_SPMM_SIMD16, K_SPMM_SIMD32,
                                 K_SPMM_GATHER_CM};
#define NMULT ((int)(sizeof MULT / sizeof MULT[0]))

/* one call of kernel kid with `threads` threads; returns max err/bound
 * (negative for NaN), or 1e30 if the pool could not start */
static double run_one(kernel_id kid, const int *cpus, int threads, const csr *a, const float *ad,
                      const float *b, const float *bcm, float *c, int n, tile3 tile, int *migrated)
{
    job j;
    memset(&j, 0, sizeof j);
    j.kid = kid;
    j.m = a->m;
    j.k = a->k;
    j.n = n;
    j.a = a;
    j.ad = ad;
    j.b = b;
    j.bcm = bcm;
    j.c = c;
    j.tile = tile;
    pool *p;
    if (job_alloc_ws(&j, threads))
        return 1e30;
    if (pool_create(&p, cpus, threads)) {
        job_free_ws(&j, threads);
        return 1e30;
    }
    poison(c, (size_t)a->m * n);
    pool_run(p, job_fn, &j);
    *migrated += pool_migrated(p);
    pool_destroy(p);
    job_free_ws(&j, threads);
    return kernel_kind_of(kid) == KIND_DENSE
               ? check_product_dense(ad, a->m, a->k, b, n, c, n, INT64_MAX, 0, 0)
               : check_product(a, b, n, c, n, INT64_MAX, 0, 0);
}

static void test_kernels(const int *cpus, int ncpus)
{
    int tcounts[4] = {1, 2, 3, ncpus};
    int nt = ncpus > 3 ? 4 : ncpus;
    tile3 small = {5, 7, 3};       /* gemm_tiled: every edge */
    tile3 small_simd = {12, 32, 8}; /* gemm_simd: several MC/NC/KC blocks */
    for (int kk = 0; kk < NMULT; kk++) {
        kernel_id kid = MULT[kk];
        double worst = 0.0;
        int runs = 0, bad = 0, migrated = 0, differ = 0;
        char where[160] = "";
        for (int s = 0; s < NSHAPES; s++)
            for (int d = 0; d < NDENS; d++)
                for (int st = 0; st < 3; st++) {
                    int m = SHAPES[s][0], k = SHAPES[s][1], n = SHAPES[s][2];
                    if (kernel_kind_of(kid) == KIND_DENSE && st > 0)
                        continue; /* structure only matters to the sparse kernels */
                    csr a;
                    csr_random(&a, m, k, DENS[d], (structure)st, 100 + s * 7 + d);
                    float *ad = csr_to_dense(&a);
                    float *b = dense_random(k, n, 200 + s);
                    float *bcm = dense_transpose_copy(b, k, n);
                    float *c = mat_alloc((size_t)m * n * sizeof(float));
                    float *c1 = mat_alloc((size_t)m * n * sizeof(float));
                    for (int tl = 0; tl < 2; tl++) {
                        tile3 tile = kid == K_GEMM_SIMD ? (tl ? small_simd : gemm_simd_default_tile())
                                                        : (tl ? small : gemm_tiled_default_tile());
                        if (tl && kid != K_GEMM_SIMD && kid != K_GEMM_TILED)
                            continue;
                        for (int t = 0; t < nt; t++) {
                            double q = run_one(kid, cpus, tcounts[t], &a, ad, b, bcm, c, n, tile,
                                               &migrated);
                            runs++;
                            if (q < 0 || q > 1.0) {
                                if (!bad)
                                    snprintf(where, sizeof where,
                                             " first bad: m=%d k=%d n=%d d=%g %s threads=%d ratio=%g",
                                             m, k, n, DENS[d], structure_name((structure)st),
                                             tcounts[t], q);
                                bad++;
                            }
                            if (q > worst)
                                worst = q;
                            /* the same bits at every thread count */
                            if (t == 0)
                                memcpy(c1, c, (size_t)m * n * sizeof(float));
                            else if (memcmp(c1, c, (size_t)m * n * sizeof(float)))
                                differ++;
                        }
                    }
                    csr_free(&a);
                    mat_free(ad);
                    mat_free(b);
                    mat_free(bcm);
                    mat_free(c);
                    mat_free(c1);
                }
        report(bad == 0 && migrated == 0,
               "%-15s %d runs within the FP64 bound (worst err/bound %.3f), migrations %d%s",
               kernel_name(kid), runs, worst, migrated, where);
        report(differ == 0, "%-15s bit-identical C at 1, 2, 3 and %d threads (%d differ)",
               kernel_name(kid), ncpus, differ);
    }
}

/* ---------------- pool and splits ---------------- */

typedef struct {
    const int *cpus;
    int seen_cpu[JOB_MAX_THREADS];
    long count[JOB_MAX_THREADS];
} pool_probe;

static void probe_fn(void *ctx, int tid, int n)
{
    (void)n;
    pool_probe *pp = ctx;
    pp->seen_cpu[tid] = plat_current_cpu();
    pp->count[tid]++;
}

static void test_pool(const plat_topology *t, const int *cpus, int ncpus)
{
    /* order: the first n_cores entries are on distinct cores, CPU 0's core
     * is the last of them, every CPU appears once */
    int ok = ncpus == t->n_cpus, seen[PLAT_MAX_CPUS] = {0}, coreseen[PLAT_MAX_CPUS] = {0};
    for (int i = 0; i < ncpus; i++) {
        ok &= !seen[cpus[i]]++;
        if (i < t->n_cores)
            ok &= !coreseen[t->core_of[cpus[i]]]++;
    }
    ok &= t->core_of[cpus[t->n_cores - 1]] == t->core_of[0];
    char list[256] = "";
    for (int i = 0; i < ncpus; i++)
        snprintf(list + strlen(list), sizeof list - strlen(list), "%s%d", i ? "," : "", cpus[i]);
    report(ok, "default CPU order %s: one CPU per core first, CPU 0's core last, then siblings",
           list);

    pool *p;
    pool_probe pp;
    memset(&pp, 0, sizeof pp);
    int rc = pool_create(&p, cpus, ncpus);
    if (rc) {
        report(0, "pool_create(%d threads): %s", ncpus, plat_last_error());
        return;
    }
    int mig = 0, pinned = 1;
    for (int r = 0; r < 2000; r++) {
        pool_run(p, probe_fn, &pp);
        mig += pool_migrated(p);
        for (int i = 0; i < ncpus; i++)
            pinned &= pp.seen_cpu[i] == cpus[i];
    }
    int counts = 1;
    for (int i = 0; i < ncpus; i++)
        counts &= pp.count[i] == 2000;
    pool_destroy(p);
    report(pinned && mig == 0 && counts,
           "pool of %d: 2000 runs, every thread ran once per run on its own CPU, %d migrations",
           ncpus, mig);
}

static void test_splits(void)
{
    rng r;
    rng_seed(&r, 77);
    int ok = 1, cases = 0;
    char why[128] = "";
    for (int it = 0; it < 300 && ok; it++) {
        int m = 1 + (int)rng_below(&r, 400), n = 1 + (int)rng_below(&r, 9);
        int align = rng_below(&r, 2) ? 6 : 1;
        double dens = it % 5 == 0 ? 0.0 : 0.002 + 0.2 * (double)rng_below(&r, 1000) / 1000.0;
        csr a;
        csr_random(&a, m, 50, dens, it % 2 ? STRUCT_POWERLAW : STRUCT_UNIFORM, (uint64_t)it);
        for (int kind = 0; kind < 2 && ok; kind++) {
            int next = 0;
            for (int t = 0; t < n; t++) {
                int r0, r1;
                if (kind == 0)
                    split_rows(m, n, t, align, &r0, &r1);
                else
                    split_csr(&a, n, t, &r0, &r1);
                if (r0 != next || r1 < r0 || r1 > m) {
                    ok = 0;
                    snprintf(why, sizeof why, "%s m=%d n=%d tid=%d [%d,%d) after %d",
                             kind ? "split_csr" : "split_rows", m, n, t, r0, r1, next);
                    break;
                }
                if (kind == 0 && t < n - 1 && r1 < m && (r1 - r0) % align) {
                    ok = 0;
                    snprintf(why, sizeof why, "split_rows chunk %d not a multiple of %d", r1 - r0,
                             align);
                    break;
                }
                next = r1;
            }
            if (ok && next != m) {
                ok = 0;
                snprintf(why, sizeof why, "%s m=%d n=%d ends at %d", kind ? "split_csr" : "split_rows",
                         m, n, next);
            }
            cases++;
        }
        csr_free(&a);
    }
    report(ok, "row splits cover [0, m) once, in order (%d random cases) %s", cases, why);

    /* balance: power-law rows split by nonzeros, no thread above 1/n + one row */
    csr a;
    csr_random(&a, 4096, 4096, 0.01, STRUCT_POWERLAW, 8);
    int64_t worst = 0, longest = 0;
    for (int i = 0; i < a.m; i++)
        if (a.rowptr[i + 1] - a.rowptr[i] > longest)
            longest = a.rowptr[i + 1] - a.rowptr[i];
    for (int t = 0; t < 4; t++) {
        int r0, r1;
        split_csr(&a, 4, t, &r0, &r1);
        int64_t w = a.rowptr[r1] - a.rowptr[r0] + (r1 - r0);
        worst = w > worst ? w : worst;
    }
    int64_t fair = (a.nnz + a.m) / 4;
    report(worst <= fair + longest + 2,
           "split_csr on power-law rows: heaviest of 4 threads %lld vs fair share %lld (+ longest "
           "row %lld)",
           (long long)worst, (long long)fair, (long long)longest);
    csr_free(&a);
}

/* ---------------- probes ---------------- */

static void test_probes(void)
{
    double p1 = peak_fma(1000), p2 = peak_fma(1000);
    report(isfinite(p1) && p1 == p2 && p1 != peak_fma(0),
           "peak_fma: finite, reproducible, depends on the iteration count");
    size_t n = 1000003;
    float *x = dense_random(1, (int)n, 1), *y = dense_random(1, (int)n, 2), *z = dense_random(1, (int)n, 3);
    double s = 0.0, mag = 0.0;
    for (size_t i = 0; i < n; i++) {
        s += x[i];
        mag += fabs(x[i]);
    }
    double got = bw_read(x, n);
    report(fabs(got - s) <= 1e-4 * mag, "bw_read sums 1000003 floats (%.6g vs %.6g)", got, s);
    bw_triad(x, y, z, 0.5f, n);
    int ok = 1;
    for (size_t i = 0; i < n; i++)
        ok &= x[i] == fmaf(0.5f, z[i], y[i]);
    report(ok, "bw_triad: a = b + 0.5 c, exact (one FMA rounding) for 1000003 elements");
    mat_free(x);
    mat_free(y);
    mat_free(z);
}

int main(void)
{
    plat_topology t;
    if (plat_topology_read(&t)) {
        printf("FAIL topology: %s\n", plat_last_error());
        return 1;
    }
    int cpus[PLAT_MAX_CPUS];
    int ncpus = pool_default_order(&t, cpus);
    printf("topology: %d CPUs, %d cores\n", t.n_cpus, t.n_cores);
    test_rng();
    test_generator();
    test_check();
    test_splits();
    test_probes();
    test_pool(&t, cpus, ncpus);
    test_kernels(cpus, ncpus);
    printf("test_a2: %d/%d passed\n", g_pass, g_total);
    return g_pass == g_total ? 0 : 1;
}
