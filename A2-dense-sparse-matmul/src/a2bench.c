/*
 * a2bench.c - the A2 measurement runner.
 *
 *   a2bench info
 *       topology and the default CPU order
 *   a2bench sweep --plan FILE --out CSV [--reps R] [--min-ms MS] [--seed S]
 *       every point of the plan, R timed repetitions each
 *   a2bench estimate --plan FILE [--reps R] [--min-ms MS]
 *       the estimated run time of a plan, from assumed per-kernel rates
 *       (a planning aid only; nothing is measured)
 *   a2bench point "EXP KERNEL THREADS M K N DENSITY STRUCTURE [TILE]" --out CSV [...]
 *       one point, same rules (used by the tests)
 *
 * Plan lines (blank lines and # comments ignored), whitespace-separated:
 *   EXP KERNEL THREADS M K N DENSITY STRUCTURE [TILE]
 * KERNEL is a name from job.c. TILE is mb:nb:kb for gemm_tiled and
 * gemm_simd (default: their built-in tiles). For bw_read and bw_triad, M is
 * the size of each array in MiB and K, N, DENSITY, STRUCTURE are ignored
 * (write -). peak_fma ignores all four. DENSITY is a fraction (0.01 = 1%).
 *
 * Method (as in A1):
 *  - Points that share an input (M, K, N, DENSITY, STRUCTURE) form a group;
 *    the input is generated once per group from a seed derived from the
 *    sweep seed and the input's shape, so every kernel and thread count
 *    multiplies the same matrices. Groups run in a shuffled order.
 *  - Before timing, each point runs once on a NaN-poisoned C and is checked
 *    against the FP64 reference (sampled for large C). A failure stops the
 *    sweep with exit status 3 and no row for that point.
 *  - Calibration (doubling batches of calls until one lasts a quarter of
 *    --min-ms) sets the calls per repetition so that one
 *    repetition lasts about 1.5 x --min-ms; the count is then fixed for
 *    all repetitions of the point (min_time_ok marks any that fell short).
 *  - Within a group, repetitions are interleaved: repetition r runs every
 *    point once, in a freshly shuffled order (column pos). Defaults: 7
 *    repetitions, --min-ms 100 (A2 concern 8).
 *  - Spread rule: a point whose repetitions spread more than 10%
 *    ((max - min) / median of ns per call) gets one more set of R
 *    repetitions (rep R..2R-1), interleaved among such points.
 *  - Threads are pinned (read back) in the default order; every thread
 *    checks its CPU before and after its share of each call.
 *  - Per-CPU busy time of the CPUs the point does not use is recorded for
 *    each repetition (rule 9 of A1, processed the same way).
 * Exit status: 0 ok, 2 usage or plan error, 3 validation failure, 4 run
 * failure (allocation, pinning).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "job.h"
#include "matrix.h"
#include "plat.h"
#include "pool.h"

#define HEADER                                                                                   \
    "exp,kernel,threads,cpus,m,k,n,density,structure,nnz,layout,tile,rep,pos,calls,ticks,"      \
    "tick_hz,ns,ns_per_call,flops_exec,flops_useful,bytes_probe,gflops,min_time_ok,migrated,"   \
    "max_other_busy,busy_cpu,busy_flag,max_err_ratio,avail_mib,seed"

#define BUSY_LIMIT 0.10
#define SPREAD_LIMIT 0.10
#define PEAK_ITERS (1 << 20)
#define CHECK_FULL_LIMIT (1 << 18) /* entries of C checked one by one up to this */
#define CHECK_SAMPLES 4096

typedef struct {
    char exp[64];
    kernel_id kid;
    int threads;
    int m, k, n;
    double density;
    structure st;
    int has_tile;
    tile3 tile;
    /* filled when the point runs */
    int64_t calls;
    double err;
    double nspc[64]; /* ns per call of each repetition (for the spread rule) */
    int nrep;
} point;

typedef struct {
    point *p;
    int np, cap;
} plan;

static void die(int code, const char *msg)
{
    fprintf(stderr, "a2bench: %s\n", msg);
    exit(code);
}

/* bookkeeping allocations of the runner: a failure stops it like any other
 * allocation failure (exit 4) instead of dereferencing NULL */
static void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p)
        die(4, "out of memory");
    return p;
}

static int parse_point(char *line, point *pt, char *err, size_t errlen)
{
    char *tok[10];
    int nt = 0;
    for (char *s = strtok(line, " \t\r\n"); s && nt < 10; s = strtok(NULL, " \t\r\n"))
        tok[nt++] = s;
    if (nt != 8 && nt != 9) {
        snprintf(err, errlen, "want 8 or 9 fields, got %d", nt);
        return 1;
    }
    memset(pt, 0, sizeof *pt);
    if (strlen(tok[0]) >= sizeof pt->exp || strchr(tok[0], ',')) {
        snprintf(err, errlen, "bad experiment name '%s'", tok[0]);
        return 1;
    }
    strcpy(pt->exp, tok[0]);
    if (kernel_parse(tok[1], &pt->kid)) {
        snprintf(err, errlen, "unknown kernel '%s'", tok[1]);
        return 1;
    }
    kernel_kind kind = kernel_kind_of(pt->kid);
    char *end;
    pt->threads = (int)strtol(tok[2], &end, 10);
    if (*end || pt->threads < 1 || pt->threads > JOB_MAX_THREADS) {
        snprintf(err, errlen, "bad thread count '%s'", tok[2]);
        return 1;
    }
    if (kind == KIND_CONVERT && pt->threads != 1) {
        snprintf(err, errlen, "convert is single-threaded");
        return 1;
    }
    int need_mkn = kind == KIND_DENSE || kind == KIND_SPARSE || kind == KIND_CONVERT;
    int *dims[3] = {&pt->m, &pt->k, &pt->n};
    for (int d = 0; d < 3; d++) {
        if (!need_mkn && (pt->kid == K_PEAK || d > 0) && !strcmp(tok[3 + d], "-"))
            continue;
        long v = strtol(tok[3 + d], &end, 10);
        if (*end || v < 1 || v > 65536) {
            snprintf(err, errlen, "bad dimension '%s'", tok[3 + d]);
            return 1;
        }
        *dims[d] = (int)v;
    }
    if (need_mkn) {
        pt->density = strtod(tok[6], &end);
        if (*end || !(pt->density >= 0.0 && pt->density <= 1.0)) {
            snprintf(err, errlen, "bad density '%s'", tok[6]);
            return 1;
        }
        if (structure_parse(tok[7], &pt->st)) {
            snprintf(err, errlen, "bad structure '%s'", tok[7]);
            return 1;
        }
    } else if (pt->kid != K_PEAK && pt->m == 0) {
        snprintf(err, errlen, "%s needs M = MiB per array", tok[1]);
        return 1;
    }
    if (nt == 9) {
        if (pt->kid != K_GEMM_TILED && pt->kid != K_GEMM_SIMD) {
            snprintf(err, errlen, "a tile is only for gemm_tiled and gemm_simd");
            return 1;
        }
        if (sscanf(tok[8], "%d:%d:%d", &pt->tile.mb, &pt->tile.nb, &pt->tile.kb) != 3 ||
            pt->tile.mb < 1 || pt->tile.nb < 1 || pt->tile.kb < 1) {
            snprintf(err, errlen, "bad tile '%s' (want mb:nb:kb)", tok[8]);
            return 1;
        }
        pt->has_tile = 1;
    }
    if (!pt->has_tile)
        pt->tile = pt->kid == K_GEMM_SIMD ? gemm_simd_default_tile() : gemm_tiled_default_tile();
    return 0;
}

static void plan_add(plan *pl, const point *pt)
{
    if (pl->np == pl->cap) {
        pl->cap = pl->cap ? 2 * pl->cap : 64;
        pl->p = realloc(pl->p, (size_t)pl->cap * sizeof *pl->p);
        if (!pl->p)
            die(4, "out of memory");
    }
    pl->p[pl->np++] = *pt;
}

static void plan_read(plan *pl, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "a2bench: cannot open plan %s\n", path);
        exit(2);
    }
    char line[512], err[160];
    int ln = 0;
    while (fgets(line, sizeof line, f)) {
        ln++;
        char *s = line;
        while (*s == ' ' || *s == '\t')
            s++;
        if (*s == '#' || *s == '\n' || *s == '\r' || !*s)
            continue;
        point pt;
        if (parse_point(s, &pt, err, sizeof err)) {
            fprintf(stderr, "a2bench: %s:%d: %s\n", path, ln, err);
            exit(2);
        }
        plan_add(pl, &pt);
    }
    fclose(f);
    if (!pl->np)
        die(2, "the plan has no points");
}

/* ---------------- inputs ---------------- */

static uint64_t mix(uint64_t h, uint64_t v)
{
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xBF58476D1CE4E5B9ull;
}

static int same_input(const point *a, const point *b)
{
    kernel_kind ka = kernel_kind_of(a->kid), kb = kernel_kind_of(b->kid);
    if ((ka == KIND_PROBE) != (kb == KIND_PROBE))
        return 0;
    if (ka == KIND_PROBE) /* probes group by kernel and size */
        return a->kid == b->kid && a->m == b->m;
    return a->m == b->m && a->k == b->k && a->n == b->n && a->density == b->density &&
           a->st == b->st;
}

typedef struct {
    csr a;
    float *ad, *b, *bcm, *c;
    float *x, *y, *z;
    size_t len;
    uint64_t seed_a, seed_b;
} inputs;

static size_t group_bytes(const point *const *g, int n)
{
    const point *p = g[0];
    if (kernel_kind_of(p->kid) == KIND_PROBE)
        return p->kid == K_BW_TRIAD ? 3 * ((size_t)p->m << 20) : ((size_t)p->m << 20);
    double nnz = p->density * p->m * (double)p->k;
    size_t bytes = (size_t)(nnz * 8.0) + ((size_t)p->m + 1) * 8 + /* CSR */
                   (size_t)p->k * p->n * 4 + (size_t)p->m * p->n * 4; /* B, C */
    for (int i = 0; i < n; i++) {
        kernel_kind k = kernel_kind_of(g[i]->kid);
        if (k == KIND_DENSE || k == KIND_CONVERT) {
            bytes += (size_t)p->m * p->k * 4;
            break;
        }
    }
    for (int i = 0; i < n; i++)
        if (kernel_b_colmajor(g[i]->kid)) {
            bytes += (size_t)p->k * p->n * 4;
            break;
        }
    return bytes;
}

static int make_inputs(inputs *in, const point *const *g, int n, uint64_t seed)
{
    memset(in, 0, sizeof *in);
    const point *p = g[0];
    if (kernel_kind_of(p->kid) == KIND_PROBE) {
        if (p->kid == K_PEAK)
            return 0;
        in->len = ((size_t)p->m << 20) / sizeof(float);
        in->x = dense_random(1, (int)in->len, seed);
        if (!in->x)
            return 1;
        if (p->kid == K_BW_TRIAD) {
            in->y = dense_random(1, (int)in->len, seed + 1);
            in->z = dense_random(1, (int)in->len, seed + 2);
            if (!in->y || !in->z)
                return 1;
        }
        return 0;
    }
    in->seed_a = mix(mix(mix(mix(mix(seed, (uint64_t)p->m), (uint64_t)p->k),
                             (uint64_t)llround(p->density * 1e9)),
                         (uint64_t)p->st),
                     0xA);
    in->seed_b = mix(mix(mix(seed, (uint64_t)p->k), (uint64_t)p->n), 0xB);
    if (csr_random(&in->a, p->m, p->k, p->density, p->st, in->seed_a))
        return 1;
    in->b = dense_random(p->k, p->n, in->seed_b);
    in->c = mat_alloc((size_t)p->m * p->n * sizeof(float));
    if (!in->b || !in->c)
        return 1;
    for (int i = 0; i < n; i++) {
        kernel_kind k = kernel_kind_of(g[i]->kid);
        if ((k == KIND_DENSE || k == KIND_CONVERT) && !in->ad && !(in->ad = csr_to_dense(&in->a)))
            return 1;
        if (kernel_b_colmajor(g[i]->kid) && !in->bcm &&
            !(in->bcm = dense_transpose_copy(in->b, p->k, p->n)))
            return 1;
    }
    return 0;
}

static void free_inputs(inputs *in)
{
    csr_free(&in->a);
    float *bufs[] = {in->ad, in->b, in->bcm, in->c, in->x, in->y, in->z};
    for (size_t i = 0; i < sizeof bufs / sizeof bufs[0]; i++)
        if (bufs[i])
            mat_free(bufs[i]);
    memset(in, 0, sizeof *in);
}

/* ---------------- running ---------------- */

typedef struct {
    plat_topology topo;
    int order[PLAT_MAX_CPUS];
    int ncpu;
    int reps;
    double min_ns;
    uint64_t seed;
    FILE *out;
} ctx;

static void setup_job(job *j, const point *p, inputs *in)
{
    memset(j, 0, sizeof *j);
    j->kid = p->kid;
    j->m = p->m;
    j->k = p->k;
    j->n = p->n;
    j->a = &in->a;
    j->ad = in->ad;
    j->b = in->b;
    j->bcm = in->bcm;
    j->c = in->c;
    j->tile = p->tile;
    j->iters = PEAK_ITERS;
    j->x = in->x;
    j->y = in->y;
    j->z = in->z;
    j->len = in->len;
}

/* time `calls` calls; 0 on success */
static int timed(const ctx *cx, const point *p, job *j, int64_t calls, uint64_t *ticks, int *migrated)
{
    pool *pl;
    if (pool_create(&pl, cx->order, p->threads)) {
        fprintf(stderr, "a2bench: pool of %d threads: %s\n", p->threads, plat_last_error());
        return 1;
    }
    *migrated = 0;
    uint64_t t0 = plat_ticks();
    for (int64_t c = 0; c < calls; c++) {
        pool_run(pl, job_fn, j);
        *migrated += pool_migrated(pl);
    }
    *ticks = plat_ticks() - t0;
    pool_destroy(pl);
    return 0;
}

/* validation + calibration; 0 ok, 3 wrong result, 4 failure */
static int prepare(const ctx *cx, point *p, inputs *in)
{
    job j;
    setup_job(&j, p, in);
    if (job_alloc_ws(&j, p->threads))
        return 4;
    kernel_kind kind = kernel_kind_of(p->kid);
    uint64_t ticks;
    int mig;
    int rc = 0;
    if (kind == KIND_DENSE || kind == KIND_SPARSE)
        for (size_t i = 0; i < (size_t)p->m * p->n; i++)
            in->c[i] = NAN;
    if (timed(cx, p, &j, 1, &ticks, &mig)) {
        rc = 4;
        goto out;
    }
    p->err = 0.0;
    if (kind == KIND_DENSE)
        p->err = check_product_dense(in->ad, p->m, p->k, in->b, p->n, in->c, p->n, CHECK_FULL_LIMIT,
                                     CHECK_SAMPLES, cx->seed);
    else if (kind == KIND_SPARSE)
        p->err = check_product(&in->a, in->b, p->n, in->c, p->n, CHECK_FULL_LIMIT, CHECK_SAMPLES,
                               cx->seed);
    else if (kind == KIND_CONVERT) {
        csr back;
        p->err = (j.conv_nnz == in->a.nnz && !dense_to_csr(in->ad, p->m, p->k, &back) &&
                  csr_equal(&back, &in->a))
                     ? 0.0
                     : 1e30;
        csr_free(&back);
    } else {
        for (int t = 0; t < p->threads; t++)
            if (!isfinite(j.sink[t]))
                p->err = -1.0;
    }
    if (p->err < 0.0 || p->err > 1.0) {
        fprintf(stderr, "a2bench: VALIDATION FAILED: %s %s threads=%d m=%d k=%d n=%d density=%g %s: "
                        "max err/bound %g\n",
                p->exp, kernel_name(p->kid), p->threads, p->m, p->k, p->n, p->density,
                structure_name(p->st), p->err);
        rc = 3;
        goto out;
    }
    /* calibration (now warm): double the calls until a batch lasts at
     * least a quarter of the minimum, then aim 50% above the minimum, so
     * pool start-up and the first slow call do not set the count */
    int64_t calls = 1;
    double ns_b;
    for (;;) {
        if (timed(cx, p, &j, calls, &ticks, &mig)) {
            rc = 4;
            goto out;
        }
        ns_b = (double)ticks * 1e9 / (double)plat_tick_hz();
        if (ns_b >= 0.25 * cx->min_ns || calls >= ((int64_t)1 << 40))
            break;
        calls *= 2;
    }
    if (ns_b < 1.0)
        ns_b = 1.0;
    p->calls = (int64_t)ceil(1.5 * cx->min_ns * (double)calls / ns_b);
    if (p->calls < 1)
        p->calls = 1;
out:
    job_free_ws(&j, p->threads);
    return rc;
}

static void cpu_list(const ctx *cx, int threads, char *buf, size_t len)
{
    buf[0] = 0;
    for (int t = 0; t < threads; t++)
        snprintf(buf + strlen(buf), len - strlen(buf), "%s%d", t ? "+" : "", cx->order[t]);
}

static int rep_once(const ctx *cx, point *p, inputs *in, int rep, int pos)
{
    job j;
    setup_job(&j, p, in);
    if (job_alloc_ws(&j, p->threads))
        return 4;
    int n = cx->topo.n_cpus;
    uint64_t i0[PLAT_MAX_CPUS], t0[PLAT_MAX_CPUS], i1[PLAT_MAX_CPUS], t1[PLAT_MAX_CPUS];
    int have_busy = !plat_cpu_times(n, i0, t0);
    uint64_t ticks;
    int mig;
    if (timed(cx, p, &j, p->calls, &ticks, &mig)) {
        job_free_ws(&j, p->threads);
        return 4;
    }
    have_busy = have_busy && !plat_cpu_times(n, i1, t1);
    job_free_ws(&j, p->threads);

    unsigned char used[PLAT_MAX_CPUS] = {0};
    for (int t = 0; t < p->threads; t++)
        used[cx->order[t]] = 1;
    double max_busy = -1.0;
    int busy_cpu = -1;
    if (have_busy)
        for (int c = 0; c < n; c++) {
            if (used[c] || t1[c] <= t0[c])
                continue;
            double b = 1.0 - (double)(i1[c] - i0[c]) / (double)(t1[c] - t0[c]);
            if (b > max_busy) {
                max_busy = b;
                busy_cpu = c;
            }
        }

    kernel_kind kind = kernel_kind_of(p->kid);
    double ns = (double)ticks * 1e9 / (double)plat_tick_hz();
    double nspc = ns / (double)p->calls;
    if (p->nrep < 64)
        p->nspc[p->nrep++] = nspc;
    double useful = 2.0 * (double)in->a.nnz * p->n, exec = 0.0, bytes = 0.0;
    if (kind == KIND_DENSE)
        exec = 2.0 * p->m * (double)p->n * p->k;
    else if (kind == KIND_SPARSE)
        exec = useful;
    else if (kind == KIND_CONVERT)
        useful = 0.0;
    else {
        useful = 0.0;
        if (p->kid == K_PEAK)
            exec = (double)PEAK_ITERS * 12 * 16 * p->threads;
        else
            bytes = (double)in->len * 4.0 * (p->kid == K_BW_TRIAD ? 3.0 : 1.0);
    }
    char cpus[256], tile[48] = "-";
    cpu_list(cx, p->threads, cpus, sizeof cpus);
    if (p->kid == K_GEMM_TILED || p->kid == K_GEMM_SIMD)
        snprintf(tile, sizeof tile, "%d:%d:%d", p->tile.mb, p->tile.nb, p->tile.kb);
    const char *layout = kind == KIND_PROBE ? "-" : kernel_b_colmajor(p->kid) ? "cm" : "rm";
    int probe = kind == KIND_PROBE;
    fprintf(cx->out,
            "%s,%s,%d,%s,%d,%d,%d,%.6g,%s,%lld,%s,%s,%d,%d,%lld,%llu,%llu,%.0f,%.3f,%.6g,%.6g,%.6g,"
            "%.4f,%d,%d,%.4f,%d,%d,%.4g,%llu,%llu\n",
            p->exp, kernel_name(p->kid), p->threads, cpus, p->m, probe ? 0 : p->k,
            probe ? 0 : p->n, probe ? 0.0 : p->density, probe ? "-" : structure_name(p->st),
            (long long)(probe ? 0 : in->a.nnz), layout, tile, rep, pos, (long long)p->calls,
            (unsigned long long)ticks, (unsigned long long)plat_tick_hz(), ns, nspc, exec, useful,
            bytes, exec / nspc, ns >= cx->min_ns, mig, max_busy, busy_cpu, max_busy > BUSY_LIMIT,
            p->err, (unsigned long long)(plat_avail_phys() >> 20), (unsigned long long)cx->seed);
    fflush(cx->out);
    return 0;
}

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* (max - min) / median of the repetitions so far */
static double spread(const point *p)
{
    double v[64];
    int n = p->nrep;
    if (n < 2)
        return 0.0;
    memcpy(v, p->nspc, (size_t)n * sizeof *v);
    qsort(v, (size_t)n, sizeof *v, cmp_d);
    double med = n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
    return med > 0 ? (v[n - 1] - v[0]) / med : 0.0;
}

static void shuffle(int *v, int n, rng *r)
{
    for (int i = n - 1; i > 0; i--) {
        int t = (int)rng_below(r, (uint64_t)i + 1);
        int x = v[i];
        v[i] = v[t];
        v[t] = x;
    }
}

static int run_plan(ctx *cx, plan *pl)
{
    for (int i = 0; i < pl->np; i++)
        if (pl->p[i].threads > cx->ncpu) {
            fprintf(stderr, "a2bench: point %d wants %d threads, this machine has %d CPUs\n", i + 1,
                    pl->p[i].threads, cx->ncpu);
            return 2;
        }
    /* groups */
    int *gid = xmalloc((size_t)pl->np * sizeof *gid), ng = 0;
    int *leader = xmalloc((size_t)pl->np * sizeof *leader);
    for (int i = 0; i < pl->np; i++) {
        gid[i] = -1;
        for (int g = 0; g < ng; g++)
            if (same_input(&pl->p[leader[g]], &pl->p[i])) {
                gid[i] = g;
                break;
            }
        if (gid[i] < 0) {
            leader[ng] = i;
            gid[i] = ng++;
        }
    }
    int *gorder = xmalloc((size_t)ng * sizeof *gorder);
    for (int g = 0; g < ng; g++)
        gorder[g] = g;
    rng r;
    rng_seed(&r, cx->seed ^ 0x5EED5EEDull);
    shuffle(gorder, ng, &r);
    const point **members = xmalloc((size_t)pl->np * sizeof *members);
    int *idx = xmalloc((size_t)pl->np * sizeof *idx);
    int rc = 0;
    for (int gi = 0; gi < ng && !rc; gi++) {
        int g = gorder[gi], nm = 0;
        for (int i = 0; i < pl->np; i++)
            if (gid[i] == g) {
                members[nm] = &pl->p[i];
                idx[nm++] = i;
            }
        size_t need = group_bytes(members, nm);
        uint64_t avail = plat_avail_phys();
        if (need + ((size_t)256 << 20) > avail) {
            fprintf(stderr, "a2bench: group %d needs %zu MiB, only %llu MiB free\n", g, need >> 20,
                    (unsigned long long)(avail >> 20));
            rc = 4;
            break;
        }
        inputs in;
        if (make_inputs(&in, members, nm, cx->seed)) {
            fprintf(stderr, "a2bench: cannot allocate the inputs of group %d\n", g);
            free_inputs(&in);
            rc = 4;
            break;
        }
        fprintf(stderr, "group %d/%d: %s m=%d k=%d n=%d density=%g %s, %d point(s)\n", gi + 1, ng,
                kernel_name(members[0]->kid), members[0]->m, members[0]->k, members[0]->n,
                members[0]->density, structure_name(members[0]->st), nm);
        for (int i = 0; i < nm && !rc; i++)
            rc = prepare(cx, &pl->p[idx[i]], &in);
        int *ord = xmalloc((size_t)nm * sizeof *ord);
        for (int rep = 0; rep < cx->reps && !rc; rep++) {
            for (int i = 0; i < nm; i++)
                ord[i] = i;
            shuffle(ord, nm, &r);
            for (int pos = 0; pos < nm && !rc; pos++)
                rc = rep_once(cx, &pl->p[idx[ord[pos]]], &in, rep, pos);
        }
        /* spread rule: a point whose repetitions spread more than
         * SPREAD_LIMIT ((max - min) / median) gets one more set of
         * repetitions, interleaved among the points that need it; the
         * analysis uses the median of all of a point's repetitions */
        int nn = 0;
        for (int i = 0; i < nm && !rc; i++)
            if (spread(&pl->p[idx[i]]) > SPREAD_LIMIT)
                ord[nn++] = i;
        if (nn && !rc)
            fprintf(stderr, "  %d point(s) spread > %.0f%%: one more set of %d repetitions\n", nn,
                    100 * SPREAD_LIMIT, cx->reps);
        for (int rep = cx->reps; rep < 2 * cx->reps && nn && !rc; rep++) {
            shuffle(ord, nn, &r);
            for (int pos = 0; pos < nn && !rc; pos++)
                rc = rep_once(cx, &pl->p[idx[ord[pos]]], &in, rep, pos);
        }
        free(ord);
        free_inputs(&in);
    }
    free(gid);
    free(leader);
    free(gorder);
    free(members);
    free(idx);
    return rc;
}

/* assumed GFLOP/s per thread on the laptop (deliberately low, so the
 * estimate errs long); conversion and bandwidth in GB/s */
static double rate_guess(kernel_id k)
{
    switch (k) {
    case K_GEMM_NAIVE: return 1.5;
    case K_GEMM_TILED: return 2.5;
    case K_GEMM_SIMD: return 50.0;
    case K_SPMM_SCALAR: return 1.5;
    case K_SPMM_SCALAR_CM: return 1.0;
    case K_SPMM_SIMD8: case K_SPMM_SIMD16: case K_SPMM_SIMD32: return 5.0;
    case K_SPMM_GATHER_CM: return 1.5;
    case K_CONVERT: return 1.0;
    case K_PEAK: return 60.0;
    default: return 10.0;
    }
}

static double estimate_point(const point *p, int reps, double min_s)
{
    kernel_kind kind = kernel_kind_of(p->kid);
    int eff = p->threads > 4 ? 4 : p->threads;
    double work, t;
    if (kind == KIND_DENSE)
        work = 2.0 * p->m * (double)p->n * p->k;
    else if (kind == KIND_SPARSE)
        work = 2.0 * p->density * p->m * (double)p->k * p->n;
    else if (kind == KIND_CONVERT)
        work = 4.0 * p->m * (double)p->k;
    else if (p->kid == K_PEAK)
        work = (double)PEAK_ITERS * 192 * p->threads;
    else
        work = (double)p->m * 1048576.0 * (p->kid == K_BW_TRIAD ? 3 : 1);
    t = work / (rate_guess(p->kid) * 1e9 * (kind == KIND_PROBE && p->kid != K_PEAK ? 1 : eff));
    double rep = t > 1.5 * min_s ? t : 1.5 * min_s;
    /* validation + check, calibration, repetitions */
    return 2 * t + 0.6 * min_s + t + reps * rep;
}

static int estimate(const plan *pl, int reps, double min_ns)
{
    /* totals per experiment name, in order of first appearance */
    char names[64][64];
    double secs[64] = {0};
    int counts[64] = {0}, nn = 0;
    double total = 0.0;
    for (int i = 0; i < pl->np; i++) {
        int e = 0;
        while (e < nn && strcmp(names[e], pl->p[i].exp))
            e++;
        if (e == nn) {
            if (nn == 64)
                e = 63;
            else
                snprintf(names[nn++], sizeof names[0], "%s", pl->p[i].exp);
        }
        double t = estimate_point(&pl->p[i], reps, min_ns / 1e9);
        secs[e] += t;
        counts[e]++;
        total += t;
    }
    printf("%-16s %8s %10s\n", "experiment", "points", "seconds");
    for (int e = 0; e < nn; e++)
        printf("%-16s %8d %10.0f\n", names[e], counts[e], secs[e]);
    printf("total %d points: about %.1f min (%.1f min if every point needed the spread rerun)\n",
           pl->np, total / 60.0, 2 * total / 60.0);
    return 0;
}

static void usage(void)
{
    fprintf(stderr, "usage: a2bench info\n"
                    "       a2bench estimate --plan FILE [--reps R] [--min-ms MS]\n"
                    "       a2bench sweep --plan FILE --out CSV [--reps R] [--min-ms MS] [--seed S]\n"
                    "       a2bench point \"EXP KERNEL THREADS M K N DENSITY STRUCTURE [TILE]\" "
                    "--out CSV [--reps R] [--min-ms MS] [--seed S]\n");
    exit(2);
}

int main(int argc, char **argv)
{
    if (argc < 2)
        usage();
    ctx cx;
    memset(&cx, 0, sizeof cx);
    if (plat_topology_read(&cx.topo)) {
        fprintf(stderr, "a2bench: topology: %s\n", plat_last_error());
        return 4;
    }
    cx.ncpu = pool_default_order(&cx.topo, cx.order);
    if (!strcmp(argv[1], "info")) {
        char list[256];
        cpu_list(&cx, cx.ncpu, list, sizeof list);
        printf("cpus=%d cores=%d order=%s\n", cx.topo.n_cpus, cx.topo.n_cores, list);
        for (int c = 0; c < cx.topo.n_cpus; c++)
            printf("cpu %d core %d sibling %d\n", c, cx.topo.core_of[c], cx.topo.sibling_of[c]);
        return 0;
    }
    int est = !strcmp(argv[1], "estimate");
    int sweep = !strcmp(argv[1], "sweep") || est, one = !strcmp(argv[1], "point");
    if (!sweep && !one)
        usage();
    const char *planf = NULL, *outf = NULL, *points = NULL;
    cx.reps = 7;
    cx.min_ns = 100e6;
    cx.seed = 1;
    int i = 2;
    if (one) {
        if (argc < 3)
            usage();
        points = argv[2];
        i = 3;
    }
    for (; i < argc; i++) {
        char *end;
        if (i + 1 >= argc)
            usage();
        if (!strcmp(argv[i], "--plan") && sweep)
            planf = argv[++i];
        else if (!strcmp(argv[i], "--out"))
            outf = argv[++i];
        else if (!strcmp(argv[i], "--reps")) {
            cx.reps = (int)strtol(argv[++i], &end, 10);
            if (*end || cx.reps < 1 || cx.reps > 32)
                usage();
        } else if (!strcmp(argv[i], "--min-ms")) {
            cx.min_ns = strtod(argv[++i], &end) * 1e6;
            if (*end || !(cx.min_ns > 0))
                usage();
        } else if (!strcmp(argv[i], "--seed")) {
            cx.seed = strtoull(argv[++i], &end, 10);
            if (*end)
                usage();
        } else
            usage();
    }
    if ((!outf && !est) || (sweep && !planf))
        usage();
    plan pl = {0};
    if (sweep) {
        plan_read(&pl, planf);
        if (est)
            return estimate(&pl, cx.reps, cx.min_ns);
    } else {
        char buf[512], err[160];
        point pt;
        snprintf(buf, sizeof buf, "%s", points);
        if (parse_point(buf, &pt, err, sizeof err)) {
            fprintf(stderr, "a2bench: %s\n", err);
            return 2;
        }
        plan_add(&pl, &pt);
    }
    FILE *f = fopen(outf, "a+");
    if (!f) {
        fprintf(stderr, "a2bench: cannot open %s\n", outf);
        return 4;
    }
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
        fprintf(f, "%s\n", HEADER);
    else {
        /* appending: the existing header must be this one */
        char first[1024] = "";
        rewind(f);
        if (!fgets(first, sizeof first, f) || strncmp(first, HEADER, strlen(HEADER)) ||
            (first[strlen(HEADER)] != '\n' && first[strlen(HEADER)] != '\r')) {
            fprintf(stderr, "a2bench: %s has a different header; not appending\n", outf);
            return 2;
        }
        fseek(f, 0, SEEK_END);
    }
    cx.out = f;
    int rc = run_plan(&cx, &pl);
    fclose(f);
    free(pl.p);
    if (rc == 0)
        fprintf(stderr, "a2bench: done\n");
    return rc;
}
