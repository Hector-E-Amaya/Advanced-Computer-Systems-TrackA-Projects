/*
 * a4bench.c - the A4 measurement runner.
 *
 *   a4bench sweep --plan FILE --out CSV [--reps R] [--min-ms MS] [--seed S]
 *   a4bench estimate --plan FILE [--reps R] [--min-ms MS]
 *   a4bench point "EXP MODE WORKLOAD STRATEGY STRIPES N THREADS PLACE" --out CSV [...]
 *
 * Plan lines: EXP MODE WORKLOAD STRATEGY STRIPES N THREADS PLACE
 *   MODE tput     throughput of WORKLOAD on a table of N keys
 *        lat      per-operation latency (every operation timed with rdtscp,
 *                 minus the median empty-timer cost); p50 / p95 / p99 over
 *                 the operations of all threads
 *        counter  false-sharing microbenchmark: each thread increments its
 *                 own counter; WORKLOAD is the spacing in bytes (8, 64 or
 *                 128); STRATEGY is plain (volatile load + store) or
 *                 atomic (lock add); STRIPES and N are "-"
 *   WORKLOAD lookup   100% find
 *            insert   threads insert disjoint parts of N keys into an empty
 *                     table (repeated in rounds; the clear is not timed)
 *            update   50% insert, 50% erase
 *            mixed    70% find, 15% insert, 15% erase
 *     Key universe 2N, prefilled with keys 0..N-1, so a random key is
 *     present half the time and the size stays near N (checked).
 *   STRATEGY coarse (STRIPES 1), coarse_rw (STRIPES 1), striped,
 *            striped_unpad, striped_gsize (STRIPES a power of two > 1)
 *   THREADS 1..8; PLACE spread (A2 order: one CPU per core, then the
 *            siblings) or smt (both CPUs of one core, then the next core)
 *
 * Method (as A1-A3): each repetition builds and prefills a fresh table
 * (not timed), starts a pinned pool, and all threads wait at a spin
 * barrier; each records rdtsc at its start and end, and the wall time is
 * the latest end minus the earliest start. Operations per thread are
 * calibrated per point so a repetition lasts about 150 ms (at least
 * --min-ms, default 100), fixed for all repetitions; 7 repetitions per
 * point, all points shuffled per round, one more set for a point whose
 * repetitions spread more than 10%. After every repetition, outside the
 * timer: ht_check (structure, counts) and size == before + inserts -
 * erases; every value found must belong to its key. Any failure stops the
 * run (exit 3). Background load of the CPUs outside the run is recorded
 * per repetition and flagged above 10%.
 * Exit: 0 ok, 2 usage or plan error, 3 correctness failure, 4 run failure.
 */
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <x86intrin.h>

#include "ht.h"
#include "plat.h"
#include "pool.h"

#define HEADER                                                                                   \
    "exp,mode,workload,strategy,stripes,stride,n,threads,place,cpus,rep,pos,rounds,ops,ns,"     \
    "ns_per_op,mops,thread_imbalance,hit_rate,ins_ok,era_ok,size_after,refills,p50_ns,p95_ns,"  \
    "p99_ns,timer_p50_ns,timer_p99_ns,migrated,max_other_busy,busy_cpu,busy_flag,avail_mib,seed"

#define BUSY_LIMIT 0.10
#define SPREAD_LIMIT 0.10
#define MAXREP 64
#define MAXT 8
#define LAT_OPS (1u << 14)
#define LAT_WARM (1u << 14)
#define VTAG 0xA4A4A4A4A4A4A4A4ull

typedef enum { M_TPUT, M_LAT, M_COUNTER } mode_t_;
typedef enum { W_LOOKUP, W_INSERT, W_UPDATE, W_MIXED } wl_t;
typedef enum { S_COARSE, S_COARSE_RW, S_STRIPED, S_UNPAD, S_GSIZE } st_t;
static const char *MN[] = {"tput", "lat", "counter"};
static const char *WN[] = {"lookup", "insert", "update", "mixed"};
static const char *SN[] = {"coarse", "coarse_rw", "striped", "striped_unpad", "striped_gsize"};
/* operation mix in percent: find, insert (erase is the rest) */
static const int MIX_FIND[] = {100, 0, 0, 70}, MIX_INS[] = {0, 100, 50, 15};

typedef struct {
    char exp[48];
    mode_t_ m;
    wl_t w;
    st_t s;
    int stride; /* counter mode */
    int atomic; /* counter mode: lock-prefixed add instead of load + store */
    unsigned stripes;
    size_t n;
    int threads, smt;
    int64_t ops; /* per thread per round (tput), increments (counter) */
    int64_t rounds;
    double nspo[MAXREP];
    int nrep;
} point;

static double g_tsc_hz;

static void die(int code, const char *m)
{
    fprintf(stderr, "a4bench: %s\n", m);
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

/* ---------------- plan ---------------- */

static int find_name(const char *s, const char **names, int n)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(s, names[i]))
            return i;
    return -1;
}

static int parse_point(char *line, point *p, char *err, size_t el)
{
    char *t[10];
    int nt = 0;
    for (char *s = strtok(line, " \t\r\n"); s && nt < 10; s = strtok(NULL, " \t\r\n"))
        t[nt++] = s;
    if (nt != 8) {
        snprintf(err, el, "want 8 fields, got %d", nt);
        return 1;
    }
    memset(p, 0, sizeof *p);
    if (strlen(t[0]) >= sizeof p->exp || strchr(t[0], ',')) {
        snprintf(err, el, "bad experiment name");
        return 1;
    }
    strcpy(p->exp, t[0]);
    int m = find_name(t[1], MN, 3);
    if (m < 0) {
        snprintf(err, el, "unknown mode '%s'", t[1]);
        return 1;
    }
    p->m = (mode_t_)m;
    char *end;
    p->threads = (int)strtol(t[6], &end, 10);
    if (*end || p->threads < 1 || p->threads > MAXT) {
        snprintf(err, el, "bad thread count '%s' (1..%d)", t[6], MAXT);
        return 1;
    }
    if (!strcmp(t[7], "spread"))
        p->smt = 0;
    else if (!strcmp(t[7], "smt"))
        p->smt = 1;
    else {
        snprintf(err, el, "bad placement '%s'", t[7]);
        return 1;
    }
    if (p->m == M_COUNTER) {
        p->stride = (int)strtol(t[2], &end, 10);
        if (*end || (p->stride != 8 && p->stride != 64 && p->stride != 128)) {
            snprintf(err, el, "counter spacing must be 8, 64 or 128, got '%s'", t[2]);
            return 1;
        }
        if (!strcmp(t[3], "plain"))
            p->atomic = 0;
        else if (!strcmp(t[3], "atomic"))
            p->atomic = 1;
        else {
            snprintf(err, el, "counter STRATEGY must be plain or atomic, got '%s'", t[3]);
            return 1;
        }
        if (strcmp(t[4], "-") || strcmp(t[5], "-")) {
            snprintf(err, el, "counter points take '-' for STRIPES and N");
            return 1;
        }
        return 0;
    }
    int w = find_name(t[2], WN, 4), s = find_name(t[3], SN, 5);
    if (w < 0 || s < 0) {
        snprintf(err, el, "unknown workload or strategy '%s %s'", t[2], t[3]);
        return 1;
    }
    p->w = (wl_t)w;
    p->s = (st_t)s;
    long st = strtol(t[4], &end, 10);
    if (*end || st < 1 || st > (1 << 20) || (st & (st - 1))) {
        snprintf(err, el, "stripes must be a power of two, got '%s'", t[4]);
        return 1;
    }
    p->stripes = (unsigned)st;
    if ((p->s <= S_COARSE_RW) != (p->stripes == 1)) {
        snprintf(err, el, "%s needs %s stripes", SN[p->s], p->s <= S_COARSE_RW ? "1" : "more than 1");
        return 1;
    }
    double n = strtod(t[5], &end);
    if (*end || n < 16 || n > 1e8 || n != floor(n)) {
        snprintf(err, el, "bad N '%s'", t[5]);
        return 1;
    }
    p->n = (size_t)n;
    if (p->m == M_LAT && p->w == W_INSERT) {
        snprintf(err, el, "lat mode needs a stationary workload (lookup, update, mixed)");
        return 1;
    }
    return 0;
}

typedef struct {
    point *p;
    int np, cap;
} plan;

static void plan_add(plan *pl, const point *p)
{
    if (pl->np == pl->cap) {
        pl->cap = pl->cap ? pl->cap * 2 : 64;
        pl->p = realloc(pl->p, (size_t)pl->cap * sizeof *pl->p);
        if (!pl->p)
            die(4, "out of memory");
    }
    pl->p[pl->np++] = *p;
}

static void plan_read(plan *pl, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "a4bench: cannot open plan %s\n", path);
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
        point p;
        if (parse_point(s, &p, err, sizeof err)) {
            fprintf(stderr, "a4bench: %s:%d: %s\n", path, ln, err);
            exit(2);
        }
        plan_add(pl, &p);
    }
    fclose(f);
    if (!pl->np)
        die(2, "the plan has no points");
}

/* ---------------- context ---------------- */

typedef struct {
    plat_topology topo;
    int order[PLAT_MAX_CPUS];
    int ncpu, reps;
    double min_ns;
    uint64_t seed;
    FILE *out;
} ctx;

static int cpus_of(const ctx *cx, const point *p, int *cpus)
{
    if (!p->smt) {
        for (int t = 0; t < p->threads; t++)
            cpus[t] = cx->order[t];
        return 0;
    }
    for (int t = 0; t < p->threads; t++) {
        int c = cx->order[t / 2];
        if (t % 2) {
            c = cx->topo.sibling_of[c];
            if (c < 0)
                return 1;
        }
        cpus[t] = c;
    }
    return 0;
}

typedef struct {
    double max_busy;
    int busy_cpu, have;
    uint64_t i0[PLAT_MAX_CPUS], t0[PLAT_MAX_CPUS];
} busy;

static void busy_begin(const ctx *cx, busy *b) { b->have = !plat_cpu_times(cx->topo.n_cpus, b->i0, b->t0); }

static void busy_end(const ctx *cx, busy *b, const int *cpus, int n)
{
    uint64_t i1[PLAT_MAX_CPUS], t1[PLAT_MAX_CPUS];
    b->max_busy = -1.0;
    b->busy_cpu = -1;
    if (!b->have || plat_cpu_times(cx->topo.n_cpus, i1, t1))
        return;
    unsigned char used[PLAT_MAX_CPUS] = {0};
    for (int t = 0; t < n; t++)
        used[cpus[t]] = 1;
    for (int c = 0; c < cx->topo.n_cpus; c++) {
        if (used[c] || t1[c] <= b->t0[c])
            continue;
        double x = 1.0 - (double)(i1[c] - b->i0[c]) / (double)(t1[c] - b->t0[c]);
        if (x > b->max_busy) {
            b->max_busy = x;
            b->busy_cpu = c;
        }
    }
}

/* ---------------- per-thread work ---------------- */

typedef struct {
    _Alignas(64) uint64_t t_start, t_end;
    uint64_t ins_ok, era_ok, find_ok, finds, bad_val, oom;
    uint64_t *lat; /* lat mode: LAT_OPS samples */
    char pad_[64];
} tstate;

typedef struct {
    const point *p;
    ht *t;
    ht_ctx *c[MAXT];
    size_t n, universe;
    int64_t ops;
    uint64_t keyoff, seed;
    int round;
    atomic_int arrive;
    tstate ts[MAXT];
    volatile uint64_t *counters; /* counter mode */
} job;

static uint64_t key_at(uint64_t off, uint64_t i) { return ht_mix(i + off); }

static void barrier(job *j, int n)
{
    atomic_fetch_add(&j->arrive, 1);
    while (atomic_load_explicit(&j->arrive, memory_order_acquire) < n)
        _mm_pause();
}

static inline uint64_t rng(uint64_t *s)
{
    *s += 0x9E3779B97F4A7C15ull;
    return ht_mix(*s);
}

/* one operation of a stationary workload */
static inline void one_op(job *j, tstate *ts, ht_ctx *c, uint64_t x)
{
    /* high 48 bits pick the key (uniform in the universe), low 16 bits the
     * operation (0..99, each step 1/655.36 wide, so the mix is exact to
     * 0.2%) */
    uint64_t ki = (uint64_t)(((unsigned __int128)(x >> 16) * j->universe) >> 48);
    uint64_t key = key_at(j->keyoff, ki);
    unsigned pc = (unsigned)(((x & 0xFFFF) * 100u) >> 16);
    const point *p = j->p;
    if ((int)pc < MIX_FIND[p->w]) {
        uint64_t v;
        ts->finds++;
        if (ht_find(j->t, key, &v)) {
            ts->find_ok++;
            if (v != (key ^ VTAG))
                ts->bad_val++;
        }
    } else if ((int)pc < MIX_FIND[p->w] + MIX_INS[p->w]) {
        int r = ht_insert(j->t, c, key, key ^ VTAG);
        if (r < 0)
            ts->oom++;
        ts->ins_ok += r == 1;
    } else
        ts->era_ok += (uint64_t)ht_erase(j->t, c, key);
}

static void work_fn(void *arg, int tid, int n)
{
    job *j = arg;
    /* counters live on this thread's stack during the run and are copied
     * out at the end, so the benchmark itself shares no written line
     * between threads */
    tstate L;
    memset(&L, 0, sizeof L);
    L.lat = j->ts[tid].lat;
    tstate *ts = &L;
    const point *p = j->p;
    ht_ctx *c = j->c[tid];
    uint64_t r = j->seed ^ ((uint64_t)tid << 40) ^ ((uint64_t)j->round << 20);
    barrier(j, n);
    if (p->m == M_COUNTER) {
        volatile uint64_t *ctr = (volatile uint64_t *)((volatile char *)j->counters + (size_t)tid * (size_t)p->stride);
        int64_t it = j->ops;
        _mm_lfence();
        ts->t_start = __rdtsc();
        _mm_lfence();
        if (p->atomic)
            for (int64_t i = 0; i < it; i++)
                __atomic_fetch_add((uint64_t *)ctr, 1, __ATOMIC_RELAXED);
        else
            for (int64_t i = 0; i < it; i++)
                *ctr = *ctr + 1;
        _mm_lfence();
        ts->t_end = __rdtsc();
        j->ts[tid] = L;
        return;
    }
    if (p->w == W_INSERT) {
        /* disjoint parts: key indices tid, tid + n, tid + 2n, ... below N */
        _mm_lfence();
        ts->t_start = __rdtsc();
        _mm_lfence();
        for (uint64_t i = (uint64_t)tid; i < j->n; i += (uint64_t)n) {
            uint64_t key = key_at(j->keyoff, i);
            int rr = ht_insert(j->t, c, key, key ^ VTAG);
            if (rr < 0)
                ts->oom++;
            ts->ins_ok += rr == 1;
        }
        _mm_lfence();
        ts->t_end = __rdtsc();
        j->ts[tid] = L;
        return;
    }
    if (p->m == M_LAT) {
        unsigned aux;
        for (unsigned i = 0; i < LAT_WARM; i++)
            one_op(j, ts, c, rng(&r));
        ts->t_start = __rdtsc();
        for (unsigned i = 0; i < LAT_OPS; i++) {
            uint64_t x = rng(&r);
            _mm_lfence();
            uint64_t a = __rdtscp(&aux);
            _mm_lfence();
            one_op(j, ts, c, x);
            uint64_t b = __rdtscp(&aux);
            _mm_lfence();
            ts->lat[i] = b - a;
        }
        ts->t_end = __rdtsc();
        j->ts[tid] = L;
        return;
    }
    int64_t it = j->ops;
    _mm_lfence();
    ts->t_start = __rdtsc();
    _mm_lfence();
    for (int64_t i = 0; i < it; i++)
        one_op(j, ts, c, rng(&r));
    _mm_lfence();
    ts->t_end = __rdtsc();
    j->ts[tid] = L;
}

/* ---------------- one timed run ---------------- */

typedef struct {
    double ns, ops, imbalance, hit_rate, p50, p95, p99, tp50, tp99;
    uint64_t ins_ok, era_ok, size_after, refills;
    int64_t rounds;
    int migrated;
} result;

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static double pct(const uint64_t *v, size_t n, double p)
{
    size_t i = (size_t)ceil(p * (double)n) - 1;
    return (double)v[i < n ? i : n - 1];
}

static double timer_cost(uint64_t *e, double *p99)
{
    unsigned aux;
    for (unsigned i = 0; i < LAT_OPS; i++) {
        _mm_lfence();
        uint64_t a = __rdtscp(&aux);
        _mm_lfence();
        uint64_t b = __rdtscp(&aux);
        _mm_lfence();
        e[i] = b - a;
    }
    qsort(e, LAT_OPS, sizeof *e, cmp_u64);
    *p99 = pct(e, LAT_OPS, 0.99);
    return (double)e[LAT_OPS / 2];
}

static ht *make_table(const point *p, uint64_t seed)
{
    ht_cfg c = {p->n, p->stripes, p->s != S_UNPAD, p->s == S_COARSE_RW, p->s == S_GSIZE, seed};
    return ht_create(&c);
}

/* Builds a fresh table (prefilled unless insert), runs `rounds` timed
 * runs of `ops` per thread, checks, and frees. 0 ok, 3 check failed,
 * 4 run failure. */
static int run_once(const ctx *cx, const point *p, int64_t ops, int64_t rounds, uint64_t rseed, result *res,
                    busy *bz, const int *cpus)
{
    memset(res, 0, sizeof *res);
    void *jbase = calloc(1, sizeof(job) + 64);
    if (!jbase)
        return 4;
    job *j = (job *)(((uintptr_t)jbase + 63) & ~(uintptr_t)63); /* tstate lines are 64-aligned */
    j->p = p;
    j->ops = ops;
    j->seed = rseed;
    j->n = p->n;
    j->universe = 2 * p->n;
    j->keyoff = ht_mix(cx->seed ^ 0xA4);
    int T = p->threads, rc = 0;
    ht_ctx *pre = NULL;
    static uint64_t *latbuf;
    if (p->m == M_LAT && !latbuf && !(latbuf = malloc((size_t)MAXT * LAT_OPS * sizeof *latbuf))) {
        free(jbase);
        return 4;
    }
    if (p->m == M_COUNTER) {
        void *base = malloc((size_t)MAXT * 128 + 128);
        if (!base) {
            free(jbase);
            return 4;
        }
        memset(base, 0, (size_t)MAXT * 128 + 128);
        j->counters = (volatile uint64_t *)(((uintptr_t)base + 127) & ~(uintptr_t)127);
        if (plat_pin_current_thread(cpus[0])) {
            free(base);
            free(jbase);
            return 4;
        }
        pool *pl;
        if (pool_create(&pl, cpus, T)) {
            free(base);
            free(jbase);
            return 4;
        }
        busy_begin(cx, bz);
        pool_run(pl, work_fn, j);
        busy_end(cx, bz, cpus, T);
        res->migrated = pool_migrated(pl);
        pool_destroy(pl);
        uint64_t s0 = UINT64_MAX, e1 = 0, mn = UINT64_MAX, mx = 0;
        for (int t = 0; t < T; t++) {
            uint64_t d = j->ts[t].t_end - j->ts[t].t_start;
            s0 = j->ts[t].t_start < s0 ? j->ts[t].t_start : s0;
            e1 = j->ts[t].t_end > e1 ? j->ts[t].t_end : e1;
            mn = d < mn ? d : mn;
            mx = d > mx ? d : mx;
        }
        for (int t = 0; t < T; t++)
            if (j->counters[t * p->stride / 8] != (uint64_t)ops)
                rc = 3; /* every increment must land */
        res->ns = (double)(e1 - s0) * 1e9 / g_tsc_hz;
        res->ops = (double)ops; /* per thread: ns_per_op = time per increment */
        res->imbalance = (double)mx / (double)mn;
        res->rounds = 1;
        free(base);
        free(jbase);
        return rc;
    }
    j->t = make_table(p, cx->seed ^ 0x7AB1E);
    pre = j->t ? ht_ctx_create(j->t) : NULL;
    for (int t = 0; t < T && pre; t++)
        if (!(j->c[t] = ht_ctx_create(j->t)))
            rc = 4;
    if (!j->t || !pre || rc) {
        rc = 4;
        goto out;
    }
    if (plat_pin_current_thread(cpus[0])) {
        rc = 4;
        goto out;
    }
    if (p->w != W_INSERT) {
        for (uint64_t i = 0; i < p->n; i++) {
            uint64_t key = key_at(j->keyoff, i);
            if (ht_insert(j->t, pre, key, key ^ VTAG) != 1) {
                rc = 4;
                goto out;
            }
        }
        /* a margin of free nodes, so refills inside the timed run are rare
         * (they are counted) */
        size_t margin = 8192 + (size_t)(4.0 * sqrt((double)(ops > 0 ? ops : 1)));
        for (int t = 0; t < T; t++)
            if (ht_ctx_reserve(j->c[t], margin)) {
                rc = 4;
                goto out;
            }
    }
    size_t alloc0 = ht_nodes_allocated(j->t);
    pool *pl;
    if (pool_create(&pl, cpus, T)) {
        rc = 4;
        goto out;
    }
    double ns_sum = 0, ops_sum = 0;
    uint64_t dmin = UINT64_MAX, dmax = 0;
    int mig = 0;
    char err[200];
    busy_begin(cx, bz);
    for (int64_t rd = 0; rd < rounds && !rc; rd++) {
        size_t size0 = 0;
        if (p->w == W_INSERT) {
            ht_clear(j->t, pre); /* not timed */
            for (int t = 0; t < T; t++)
                ht_ctx_move(pre, j->c[t], p->n / (size_t)T + 1);
            for (int t = 0; t < T; t++)
                if (ht_ctx_reserve(j->c[t], p->n / (size_t)T + 1))
                    rc = 4;
            alloc0 = ht_nodes_allocated(j->t);
        } else
            size0 = ht_size(j->t);
        if (rc)
            break;
        for (int t = 0; t < T; t++) {
            uint64_t *l = j->ts[t].lat;
            memset(&j->ts[t], 0, sizeof j->ts[t]);
            j->ts[t].lat = p->m == M_LAT ? latbuf + (size_t)t * LAT_OPS : l;
        }
        atomic_store(&j->arrive, 0);
        j->round = (int)rd;
        pool_run(pl, work_fn, j);
        mig += pool_migrated(pl);
        uint64_t s0 = UINT64_MAX, e1 = 0, ins = 0, era = 0, fok = 0, fin = 0, bad = 0, oom = 0;
        for (int t = 0; t < T; t++) {
            tstate *s = &j->ts[t];
            uint64_t d = s->t_end - s->t_start;
            s0 = s->t_start < s0 ? s->t_start : s0;
            e1 = s->t_end > e1 ? s->t_end : e1;
            dmin = d < dmin ? d : dmin;
            dmax = d > dmax ? d : dmax;
            ins += s->ins_ok;
            era += s->era_ok;
            fok += s->find_ok;
            fin += s->finds;
            bad += s->bad_val;
            oom += s->oom;
        }
        ns_sum += (double)(e1 - s0) * 1e9 / g_tsc_hz;
        ops_sum += p->w == W_INSERT ? (double)p->n
                   : p->m == M_LAT  ? (double)T * LAT_OPS
                                    : (double)T * (double)ops;
        res->ins_ok += ins;
        res->era_ok += era;
        res->hit_rate = fin ? (double)fok / (double)fin : -1.0;
        /* the checks, outside the timer */
        size_t want = p->w == W_INSERT ? p->n : size0 + ins - era;
        size_t got = ht_size(j->t);
        if (oom) {
            fprintf(stderr, "a4bench: %s: out of memory during the run\n", p->exp);
            rc = 4;
        } else if (bad) {
            fprintf(stderr, "a4bench: %s %s %s n=%zu %dT: %llu finds returned a wrong value\n", p->exp, WN[p->w],
                    SN[p->s], p->n, T, (unsigned long long)bad);
            rc = 3;
        } else if (got != want) {
            fprintf(stderr, "a4bench: %s %s %s n=%zu %dT: size %zu, expected %zu\n", p->exp, WN[p->w], SN[p->s],
                    p->n, T, got, want);
            rc = 3;
        } else if (ht_check(j->t, err, sizeof err)) {
            fprintf(stderr, "a4bench: %s %s %s n=%zu %dT: %s\n", p->exp, WN[p->w], SN[p->s], p->n, T, err);
            rc = 3;
        }
        res->size_after = got;
        res->refills += (ht_nodes_allocated(j->t) - alloc0) > 0;
        alloc0 = ht_nodes_allocated(j->t);
    }
    busy_end(cx, bz, cpus, T);
    pool_destroy(pl);
    res->ns = ns_sum;
    res->ops = ops_sum;
    res->imbalance = dmin ? (double)dmax / (double)dmin : 0;
    res->rounds = rounds;
    res->migrated = mig;
    if (p->m == M_LAT && !rc) {
        uint64_t *e = malloc(LAT_OPS * sizeof *e);
        if (!e) {
            rc = 4;
            goto out;
        }
        double tp99, over = timer_cost(e, &tp99);
        size_t ns = (size_t)T * LAT_OPS;
        for (size_t i = 0; i < ns; i++)
            latbuf[i] = (double)latbuf[i] > over ? latbuf[i] - (uint64_t)over : 0;
        qsort(latbuf, ns, sizeof *latbuf, cmp_u64);
        double cvt = 1e9 / g_tsc_hz;
        res->p50 = pct(latbuf, ns, 0.50) * cvt;
        res->p95 = pct(latbuf, ns, 0.95) * cvt;
        res->p99 = pct(latbuf, ns, 0.99) * cvt;
        res->tp50 = over * cvt;
        res->tp99 = tp99 * cvt;
        free(e);
    }
out:
    for (int t = 0; t < T; t++)
        ht_ctx_destroy(j->c[t]);
    ht_ctx_destroy(pre);
    ht_destroy(j->t);
    free(jbase);
    return rc;
}

/* ---------------- calibration, repetitions, CSV ---------------- */

static void cpu_str(const int *cpus, int n, char *buf, size_t len)
{
    buf[0] = 0;
    for (int t = 0; t < n; t++)
        snprintf(buf + strlen(buf), len - strlen(buf), "%s%d", t ? "+" : "", cpus[t]);
}

static void emit(const ctx *cx, const point *p, const result *r, const busy *b, const int *cpus, int rep, int pos)
{
    char cs[128];
    cpu_str(cpus, p->threads, cs, sizeof cs);
    double nspo = r->ops > 0 ? r->ns / r->ops : 0;
    char st[16], sp[16], nn[24], wl[16];
    if (p->m == M_COUNTER) {
        strcpy(st, "-");
        strcpy(sp, "-");
        strcpy(nn, "-");
        snprintf(wl, sizeof wl, "%d", p->stride);
    } else {
        snprintf(st, sizeof st, "%u", p->stripes);
        snprintf(sp, sizeof sp, "%d", p->s == S_UNPAD ? 0 : 64);
        snprintf(nn, sizeof nn, "%zu", p->n);
        snprintf(wl, sizeof wl, "%s", WN[p->w]);
    }
    fprintf(cx->out,
            "%s,%s,%s,%s,%s,%s,%s,%d,%s,%s,%d,%d,%lld,%.0f,%.0f,%.4f,%.4f,%.4f,%.4f,%llu,%llu,%llu,%llu,"
            "%.1f,%.1f,%.1f,%.1f,%.1f,%d,%.4f,%d,%d,%llu,%llu\n",
            p->exp, MN[p->m], wl, p->m == M_COUNTER ? (p->atomic ? "atomic" : "plain") : SN[p->s], st, sp, nn, p->threads,
            p->smt ? "smt" : "spread", cs, rep, pos, (long long)r->rounds, r->ops, r->ns, nspo,
            nspo > 0 ? 1e3 / nspo : 0.0, r->imbalance, r->hit_rate, (unsigned long long)r->ins_ok,
            (unsigned long long)r->era_ok, (unsigned long long)r->size_after, (unsigned long long)r->refills, r->p50,
            r->p95, r->p99, r->tp50, r->tp99, r->migrated, b->max_busy, b->busy_cpu,
            b->max_busy > BUSY_LIMIT, (unsigned long long)(plat_avail_phys() >> 20), (unsigned long long)cx->seed);
    fflush(cx->out);
}

static int calibrate(const ctx *cx, point *p, const int *cpus)
{
    result r;
    busy b;
    p->rounds = 1;
    p->ops = 1;
    if (p->m == M_LAT)
        return 0;
    if (p->w == W_INSERT && p->m == M_TPUT) {
        int rc = run_once(cx, p, 0, 2, cx->seed ^ 0xCA1, &r, &b, cpus);
        if (rc)
            return rc;
        double per = r.ns / 2;
        p->rounds = (int64_t)ceil(1.5 * cx->min_ns / (per > 1 ? per : 1));
        if (p->rounds < 1)
            p->rounds = 1;
        return 0;
    }
    int64_t ops = 1 << 12;
    for (;;) {
        int rc = run_once(cx, p, ops, 1, cx->seed ^ 0xCA1, &r, &b, cpus);
        if (rc)
            return rc;
        if (r.ns >= 0.25 * cx->min_ns || ops >= ((int64_t)1 << 34))
            break;
        ops *= 4;
    }
    p->ops = (int64_t)ceil(1.5 * cx->min_ns * (double)ops / (r.ns > 1 ? r.ns : 1));
    return 0;
}

static double spread(const point *p)
{
    if (p->nrep < 2)
        return 0.0;
    double v[MAXREP];
    memcpy(v, p->nspo, (size_t)p->nrep * sizeof *v);
    for (int i = 1; i < p->nrep; i++)
        for (int k = i; k > 0 && v[k] < v[k - 1]; k--) {
            double t = v[k];
            v[k] = v[k - 1];
            v[k - 1] = t;
        }
    int n = p->nrep;
    double med = n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
    return med > 0 ? (v[n - 1] - v[0]) / med : 0.0;
}

static uint64_t hash2(uint64_t a, uint64_t b) { return ht_mix(a ^ ht_mix(b)); }

static void shuffle(int *v, int n, uint64_t *r)
{
    for (int i = n - 1; i > 0; i--) {
        *r = hash2(*r, 0x5EED);
        int t = (int)(*r % (uint64_t)(i + 1));
        int x = v[i];
        v[i] = v[t];
        v[t] = x;
    }
}

static int run_rep(const ctx *cx, point *p, int rep, int pos)
{
    int cpus[MAXT];
    if (cpus_of(cx, p, cpus))
        return 4;
    result r;
    busy b;
    int rc = run_once(cx, p, p->ops, p->rounds, hash2(cx->seed, (uint64_t)rep * 977 + (uint64_t)pos), &r, &b, cpus);
    if (rc)
        return rc;
    if (p->nrep < MAXREP && r.ops > 0)
        p->nspo[p->nrep++] = r.ns / r.ops;
    emit(cx, p, &r, &b, cpus, rep, pos);
    return 0;
}

static int run_plan(ctx *cx, plan *pl)
{
    for (int i = 0; i < pl->np; i++) {
        int cpus[MAXT];
        if (pl->p[i].threads > cx->ncpu || cpus_of(cx, &pl->p[i], cpus)) {
            fprintf(stderr, "a4bench: point %d: %d threads (%s) do not fit this machine\n", i + 1,
                    pl->p[i].threads, pl->p[i].smt ? "smt" : "spread");
            return 2;
        }
    }
    int rc = 0;
    for (int i = 0; i < pl->np && !rc; i++) {
        int cpus[MAXT];
        cpus_of(cx, &pl->p[i], cpus);
        rc = calibrate(cx, &pl->p[i], cpus);
        pl->p[i].nrep = 0;
    }
    if (rc) {
        fprintf(stderr, "a4bench: calibration failed (%d)\n", rc);
        return rc;
    }
    fprintf(stderr, "calibrated %d points\n", pl->np);
    int *o = xmalloc((size_t)pl->np * sizeof *o);
    uint64_t r = cx->seed ^ 0x6A0F;
    for (int rep = 0; rep < cx->reps && !rc; rep++) {
        for (int i = 0; i < pl->np; i++)
            o[i] = i;
        shuffle(o, pl->np, &r);
        for (int k = 0; k < pl->np && !rc; k++)
            rc = run_rep(cx, &pl->p[o[k]], rep, k);
        fprintf(stderr, "round %d/%d done\n", rep + 1, cx->reps);
    }
    int nn = 0;
    for (int i = 0; i < pl->np && !rc; i++)
        if (pl->p[i].m == M_TPUT || pl->p[i].m == M_COUNTER)
            if (spread(&pl->p[i]) > SPREAD_LIMIT)
                o[nn++] = i;
    if (nn && !rc)
        fprintf(stderr, "%d point(s) spread > 10%%: one more set of %d repetitions\n", nn, cx->reps);
    for (int rep = cx->reps; rep < 2 * cx->reps && nn && !rc; rep++) {
        shuffle(o, nn, &r);
        for (int k = 0; k < nn && !rc; k++)
            rc = run_rep(cx, &pl->p[o[k]], rep, k);
    }
    free(o);
    return rc;
}

/* ---------------- estimate ---------------- */

static double est_point(const point *p, int reps, double min_s)
{
    double prefill = (p->m == M_COUNTER || p->w == W_INSERT) ? 0.0 : (double)p->n * 150e-9 + (double)p->n * 40e-9;
    double rep = p->m == M_LAT ? 2.0 * LAT_OPS * 400e-9 * (p->threads > 2 ? 2 : 1) : 1.5 * min_s;
    double calib = p->m == M_LAT ? 0 : 0.6 * min_s + 3 * prefill;
    return calib + reps * (rep + prefill + 0.01);
}

static int estimate(const plan *pl, int reps, double min_ns)
{
    char names[64][48];
    double secs[64] = {0};
    int cnt[64] = {0}, nn = 0;
    double total = 0;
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
        double t = est_point(&pl->p[i], reps, min_ns / 1e9);
        secs[e] += t;
        cnt[e]++;
        total += t;
    }
    printf("%-16s %8s %10s\n", "experiment", "points", "seconds");
    for (int e = 0; e < nn; e++)
        printf("%-16s %8d %10.0f\n", names[e], cnt[e], secs[e]);
    printf("total %d points: about %.1f min (%.1f min if every point needed the spread rerun)\n", pl->np,
           total / 60.0, 1.8 * total / 60.0);
    return 0;
}

static void usage(void)
{
    fprintf(stderr, "usage: a4bench estimate --plan FILE [--reps R] [--min-ms MS]\n"
                    "       a4bench sweep --plan FILE --out CSV [--reps R] [--min-ms MS] [--seed S]\n"
                    "       a4bench point \"EXP MODE WORKLOAD STRATEGY STRIPES N THREADS PLACE\" --out CSV [...]\n");
    exit(2);
}

static void calibrate_tsc(void)
{
    unsigned aux;
    uint64_t q0 = plat_ticks(), c0 = __rdtscp(&aux);
    while ((double)(plat_ticks() - q0) / (double)plat_tick_hz() < 0.2)
        ;
    uint64_t q1 = plat_ticks(), c1 = __rdtscp(&aux);
    g_tsc_hz = (double)(c1 - c0) / ((double)(q1 - q0) / (double)plat_tick_hz());
}

int main(int argc, char **argv)
{
    if (argc < 2)
        usage();
    int est = !strcmp(argv[1], "estimate"), sweep = !strcmp(argv[1], "sweep") || est,
        one_pt = !strcmp(argv[1], "point");
    if (!sweep && !one_pt)
        usage();
    ctx cx;
    memset(&cx, 0, sizeof cx);
    cx.reps = 7;
    cx.min_ns = 100e6;
    cx.seed = 1;
    const char *planf = NULL, *outf = NULL, *pts = NULL;
    int i = 2;
    if (one_pt) {
        if (argc < 3)
            usage();
        pts = argv[2];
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
        point p;
        snprintf(buf, sizeof buf, "%s", pts);
        if (parse_point(buf, &p, err, sizeof err)) {
            fprintf(stderr, "a4bench: %s\n", err);
            return 2;
        }
        plan_add(&pl, &p);
    }
    if (plat_topology_read(&cx.topo)) {
        fprintf(stderr, "a4bench: topology: %s\n", plat_last_error());
        return 4;
    }
    cx.ncpu = pool_default_order(&cx.topo, cx.order);
    calibrate_tsc();
    FILE *f = fopen(outf, "a+");
    if (!f) {
        fprintf(stderr, "a4bench: cannot open %s\n", outf);
        return 4;
    }
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
        fprintf(f, "%s\n", HEADER);
    else {
        char first[1024] = "";
        rewind(f);
        if (!fgets(first, sizeof first, f) || strncmp(first, HEADER, strlen(HEADER)) ||
            (first[strlen(HEADER)] != '\n' && first[strlen(HEADER)] != '\r')) {
            fprintf(stderr, "a4bench: %s has a different header; not appending\n", outf);
            return 2;
        }
        fseek(f, 0, SEEK_END);
    }
    cx.out = f;
    fprintf(stderr, "tsc %.0f Hz\n", g_tsc_hz);
    int rc = run_plan(&cx, &pl);
    fclose(f);
    free(pl.p);
    if (!rc)
        fprintf(stderr, "a4bench: done\n");
    return rc;
}
