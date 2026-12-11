/*
 * a3bench.c - the A3 measurement runner.
 *
 *   a3bench sweep --plan FILE --out CSV [--reps R] [--min-ms MS] [--seed S]
 *   a3bench estimate --plan FILE [--reps R] [--min-ms MS]
 *   a3bench point "EXP OP FILTER PARAM N NEG THREADS" --out CSV [...]
 *
 * Plan lines: EXP OP FILTER PARAM N NEG THREADS
 *   FILTER PARAM: bloom <target FPR> | xor <8|16> | cuckoo <8|12|16>
 *   OP:
 *     space    bits per entry, and the FPR on 10^7 independent negatives
 *              (one row; NEG and THREADS unused, write 0 and 1)
 *     build    time to build the filter from N keys (1 thread)
 *     lookup   throughput over a stream of 2^21 queries, a share NEG of them
 *              negatives (0 to 1), the rest members in random order;
 *              THREADS split the stream
 *     latency  per-query time of 2^16 sampled queries from the same kind of
 *              stream (1 thread), timed with rdtscp, minus the median cost
 *              of an empty timed region; p50 / p95 / p99
 *     insdel   cuckoo only: N is the number of slots; the filter is filled
 *              from empty to 95% load and emptied again, timing each 5%
 *              band: one row per band, op insert or delete, pos = band,
 *              with evictions and failed inserts or deletes
 *
 * Method, as in A2: points sharing a filter (FILTER, PARAM, N) form a group
 * and use one filter, built from seeded keys; before any timing the group
 * checks that every member is found (no false negatives; a failure stops
 * the run, exit 3). Groups run in a shuffled order, repetitions are
 * interleaved in a fresh shuffled order (column pos), calls are calibrated
 * to at least --min-ms (default 100) and fixed per point, 7 repetitions by
 * default, and a point whose repetitions spread more than 10% gets one more
 * set (A2 concern 8). Threads are pinned in A2's default order. Background
 * load of the CPUs outside the run is recorded per repetition (A2 R7).
 * Exit: 0 ok, 2 usage or plan error, 3 false negative found, 4 run failure.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <x86intrin.h>

#include "filters.h"
#include "keys.h"
#include "plat.h"
#include "pool.h"

#define HEADER                                                                                   \
    "exp,op,filter,param,n,neg_share,threads,cpus,load_lo,load_hi,rep,pos,calls,ops,ns,"        \
    "ns_per_op,mops,bytes,bits_per_entry,false_pos,negatives,fpr,p50_ns,p95_ns,p99_ns,"         \
    "timer_p50_ns,timer_p99_ns,kicks,failures,retries,migrated,max_other_busy,busy_cpu,"        \
    "busy_flag,avail_mib,seed"

#define QLEN (1u << 21)
#define LAT_SAMPLES (1u << 16)
#define SPACE_NEG 10000000u
#define BUSY_LIMIT 0.10
#define SPREAD_LIMIT 0.10
#define MAXREP 64

typedef enum { OP_SPACE, OP_BUILD, OP_LOOKUP, OP_LATENCY, OP_INSDEL, OP_INSERT, OP_DELETE } opk;
typedef enum { F_BLOOM, F_XOR, F_CUCKOO } fkind;
/* insert and delete name the rows of an insdel point; plans use insdel */
static const char *OPN[] = {"space", "build", "lookup", "latency", "insdel", "insert", "delete"};
static const char *FN[] = {"bloom", "xor", "cuckoo"};

typedef struct {
    char exp[48];
    opk op;
    fkind f;
    double param;
    char param_s[24];
    size_t n;
    double neg;
    int threads;
    int64_t calls;
    double nspo[MAXREP];
    int nrep;
} point;

typedef struct {
    fkind kind;
    bloom b;
    xorf x;
    cuckoo c;
    int failures;
} filter;

static double g_tsc_hz;

static void die(int code, const char *m)
{
    fprintf(stderr, "a3bench: %s\n", m);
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

/* ---------------- filters ---------------- */

/* Bloom's bits per key and k come from a search over the FPR model that
 * takes about 0.2 s; it depends only on the target FPR, so it is done
 * once, outside any timed region (AI bug B3-6: it used to sit inside the
 * timed build). */
typedef struct {
    double bpk;
    int k;
} bparams;

static bparams bloom_params_of(fkind kind, double param)
{
    bparams bp = {0.0, 0};
    if (kind == F_BLOOM)
        bloom_params(param, &bp.bpk, &bp.k);
    return bp;
}

static int filter_build(filter *f, fkind kind, double param, bparams bp, const uint64_t *keys, size_t n,
                        uint64_t seed)
{
    memset(f, 0, sizeof *f);
    f->kind = kind;
    if (kind == F_BLOOM) {
        double bpk = bp.bpk;
        int k = bp.k;
        if (bloom_init(&f->b, n, bpk, k, seed))
            return 1;
        for (size_t i = 0; i < n; i++)
            bloom_add(&f->b, keys[i]);
        return 0;
    }
    if (kind == F_XOR)
        return xor_build(&f->x, keys, n, (int)param, seed) ? 1 : 0;
    /* cuckoo: room for n at 95% load (power-of-two buckets: see plans) */
    if (cuckoo_init(&f->c, (size_t)ceil((double)n / 0.95), (int)param, seed))
        return 1;
    for (size_t i = 0; i < n; i++)
        f->failures += cuckoo_add(&f->c, keys[i]) != 0;
    return 0;
}

static void filter_free(filter *f)
{
    if (f->kind == F_BLOOM)
        bloom_free(&f->b);
    else if (f->kind == F_XOR)
        xor_free(&f->x);
    else
        cuckoo_free(&f->c);
}

static size_t filter_bytes(const filter *f)
{
    return f->kind == F_BLOOM ? bloom_bytes(&f->b) : f->kind == F_XOR ? xor_bytes(&f->x) : cuckoo_bytes(&f->c);
}

/* members found among q[0..n): one loop per filter kind, no switch inside */
static uint64_t count_hits(const filter *f, const uint64_t *q, size_t n)
{
    uint64_t hits = 0;
    if (f->kind == F_BLOOM)
        for (size_t i = 0; i < n; i++)
            hits += (uint64_t)bloom_contains(&f->b, q[i]);
    else if (f->kind == F_XOR)
        for (size_t i = 0; i < n; i++)
            hits += (uint64_t)xor_contains(&f->x, q[i]);
    else
        for (size_t i = 0; i < n; i++)
            hits += (uint64_t)cuckoo_contains(&f->c, q[i]);
    return hits;
}

static int one(const filter *f, uint64_t k)
{
    return f->kind == F_BLOOM ? bloom_contains(&f->b, k)
           : f->kind == F_XOR ? xor_contains(&f->x, k)
                              : cuckoo_contains(&f->c, k);
}

/* ---------------- plan ---------------- */

static int parse_point(char *line, point *p, char *err, size_t el)
{
    char *t[9];
    int nt = 0;
    for (char *s = strtok(line, " \t\r\n"); s && nt < 9; s = strtok(NULL, " \t\r\n"))
        t[nt++] = s;
    if (nt != 7) {
        snprintf(err, el, "want 7 fields, got %d", nt);
        return 1;
    }
    memset(p, 0, sizeof *p);
    if (strlen(t[0]) >= sizeof p->exp || strchr(t[0], ',')) {
        snprintf(err, el, "bad experiment name");
        return 1;
    }
    strcpy(p->exp, t[0]);
    int o = -1, fk = -1;
    for (int i = 0; i < 5; i++)
        if (!strcmp(t[1], OPN[i]))
            o = i;
    for (int i = 0; i < 3; i++)
        if (!strcmp(t[2], FN[i]))
            fk = i;
    if (o < 0 || fk < 0) {
        snprintf(err, el, "unknown op or filter '%s %s'", t[1], t[2]);
        return 1;
    }
    p->op = (opk)o;
    p->f = (fkind)fk;
    char *end;
    p->param = strtod(t[3], &end);
    snprintf(p->param_s, sizeof p->param_s, "%s", t[3]);
    int pok = *end == 0 && (p->f == F_BLOOM ? p->param > 0 && p->param < 0.5
                            : p->f == F_XOR ? p->param == 8 || p->param == 16
                                            : p->param == 8 || p->param == 12 || p->param == 16);
    if (!pok) {
        snprintf(err, el, "bad parameter '%s' for %s", t[3], t[2]);
        return 1;
    }
    double n = strtod(t[4], &end);
    if (*end || n < 1 || n > 2e8 || n != floor(n)) {
        snprintf(err, el, "bad N '%s'", t[4]);
        return 1;
    }
    p->n = (size_t)n;
    p->neg = strtod(t[5], &end);
    if (*end || !(p->neg >= 0 && p->neg <= 1)) {
        snprintf(err, el, "bad negative share '%s'", t[5]);
        return 1;
    }
    p->threads = (int)strtol(t[6], &end, 10);
    if (*end || p->threads < 1 || p->threads > PLAT_MAX_CPUS) {
        snprintf(err, el, "bad thread count '%s'", t[6]);
        return 1;
    }
    if (p->op != OP_LOOKUP && p->threads != 1) {
        snprintf(err, el, "%s is single-threaded", OPN[p->op]);
        return 1;
    }
    if (p->op == OP_INSDEL && p->f != F_CUCKOO) {
        snprintf(err, el, "insdel is for cuckoo only");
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
        fprintf(stderr, "a3bench: cannot open plan %s\n", path);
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
            fprintf(stderr, "a3bench: %s:%d: %s\n", path, ln, err);
            exit(2);
        }
        plan_add(pl, &p);
    }
    fclose(f);
    if (!pl->np)
        die(2, "the plan has no points");
}

/* ---------------- context, timing, CSV ---------------- */

typedef struct {
    plat_topology topo;
    int order[PLAT_MAX_CPUS];
    int ncpu, reps;
    double min_ns;
    uint64_t seed;
    FILE *out;
} ctx;

typedef struct {
    const filter *f;
    const uint64_t *q;
    size_t len;
    uint64_t sink[PLAT_MAX_CPUS];
} lookjob;

static void look_fn(void *c, int tid, int n)
{
    lookjob *j = c;
    size_t per = (j->len + (size_t)n - 1) / (size_t)n, a = per * (size_t)tid, b = a + per;
    if (a > j->len)
        a = j->len;
    if (b > j->len)
        b = j->len;
    j->sink[tid] += count_hits(j->f, j->q + a, b - a);
}

typedef struct {
    double ns, max_busy;
    int busy_cpu, migrated;
    uint64_t i0[PLAT_MAX_CPUS], t0[PLAT_MAX_CPUS];
    int have;
} rep_meas;

static void busy_begin(const ctx *cx, rep_meas *m)
{
    m->have = !plat_cpu_times(cx->topo.n_cpus, m->i0, m->t0);
}

static void busy_end(const ctx *cx, rep_meas *m, int threads)
{
    uint64_t i1[PLAT_MAX_CPUS], t1[PLAT_MAX_CPUS];
    m->max_busy = -1.0;
    m->busy_cpu = -1;
    if (!m->have || plat_cpu_times(cx->topo.n_cpus, i1, t1))
        return;
    unsigned char used[PLAT_MAX_CPUS] = {0};
    for (int t = 0; t < threads; t++)
        used[cx->order[t]] = 1;
    for (int c = 0; c < cx->topo.n_cpus; c++) {
        if (used[c] || t1[c] <= m->t0[c])
            continue;
        double b = 1.0 - (double)(i1[c] - m->i0[c]) / (double)(t1[c] - m->t0[c]);
        if (b > m->max_busy) {
            m->max_busy = b;
            m->busy_cpu = c;
        }
    }
}

typedef struct {
    double load_lo, load_hi;
    int64_t calls;
    double ops, ns;
    size_t bytes;
    double bpe;
    double fp, negs;
    double p50, p95, p99, tp50, tp99;
    double kicks, failures, retries;
} rowv;

static void cpu_list(const ctx *cx, int threads, char *buf, size_t len)
{
    buf[0] = 0;
    for (int t = 0; t < threads; t++)
        snprintf(buf + strlen(buf), len - strlen(buf), "%s%d", t ? "+" : "", cx->order[t]);
}

static void emit(const ctx *cx, const point *p, const rowv *v, const rep_meas *m, int rep, int pos)
{
    char cpus[256];
    cpu_list(cx, p->threads, cpus, sizeof cpus);
    double nspo = v->ops > 0 ? v->ns / v->ops : 0.0;
    fprintf(cx->out,
            "%s,%s,%s,%s,%zu,%.4g,%d,%s,%.4g,%.4g,%d,%d,%lld,%.0f,%.0f,%.4f,%.4f,%zu,%.4f,%.0f,%.0f,%.6g,"
            "%.1f,%.1f,%.1f,%.1f,%.1f,%.0f,%.0f,%.0f,%d,%.4f,%d,%d,%llu,%llu\n",
            p->exp, OPN[p->op], FN[p->f], p->param_s, p->n, p->neg, p->threads, cpus, v->load_lo,
            v->load_hi, rep, pos, (long long)v->calls, v->ops, v->ns, nspo,
            nspo > 0 ? 1e3 / nspo : 0.0, v->bytes, v->bpe, v->fp, v->negs,
            v->negs > 0 ? v->fp / v->negs : 0.0, v->p50, v->p95, v->p99, v->tp50, v->tp99, v->kicks,
            v->failures, v->retries, m->migrated, m->max_busy, m->busy_cpu, m->max_busy > BUSY_LIMIT,
            (unsigned long long)(plat_avail_phys() >> 20), (unsigned long long)cx->seed);
    fflush(cx->out);
}

/* query stream: share neg of negatives, members drawn uniformly at random */
static uint64_t *make_stream(const uint64_t *keys, size_t n, double neg, uint64_t seed, size_t len)
{
    uint64_t *q = malloc(len * sizeof *q);
    if (!q)
        return NULL;
    uint64_t r = seed | 1;
    for (size_t i = 0; i < len; i++) {
        r ^= r << 13;
        r ^= r >> 7;
        r ^= r << 17;
        double u = (double)(r >> 11) * 0x1.0p-53;
        uint64_t r2 = hash64(r, seed);
        q[i] = u < neg ? key_at(seed ^ 0x4E47, i, 1) : keys[r2 % n];
    }
    return q;
}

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

static void latency(const filter *f, const uint64_t *q, rowv *v)
{
    static uint64_t s[LAT_SAMPLES], e[LAT_SAMPLES];
    unsigned aux;
    volatile int sink = 0;
    for (size_t i = 0; i < LAT_SAMPLES; i++) { /* empty timed region */
        _mm_lfence();
        uint64_t a = __rdtscp(&aux);
        _mm_lfence();
        uint64_t b = __rdtscp(&aux);
        _mm_lfence();
        e[i] = b - a;
    }
    for (size_t i = 0; i < LAT_SAMPLES; i++) {
        _mm_lfence();
        uint64_t a = __rdtscp(&aux);
        _mm_lfence();
        int r = one(f, q[i]);
        uint64_t b = __rdtscp(&aux);
        _mm_lfence();
        sink += r;
        s[i] = b - a;
    }
    (void)sink;
    qsort(e, LAT_SAMPLES, sizeof *e, cmp_u64);
    uint64_t over = e[LAT_SAMPLES / 2];
    for (size_t i = 0; i < LAT_SAMPLES; i++)
        s[i] = s[i] > over ? s[i] - over : 0;
    qsort(s, LAT_SAMPLES, sizeof *s, cmp_u64);
    double c = 1e9 / g_tsc_hz;
    v->p50 = pct(s, LAT_SAMPLES, 0.50) * c;
    v->p95 = pct(s, LAT_SAMPLES, 0.95) * c;
    v->p99 = pct(s, LAT_SAMPLES, 0.99) * c;
    v->tp50 = (double)over * c;
    v->tp99 = pct(e, LAT_SAMPLES, 0.99) * c;
    v->ops = LAT_SAMPLES;
}

static double spread(const point *p)
{
    if (p->nrep < 2)
        return 0.0;
    double v[MAXREP];
    memcpy(v, p->nspo, (size_t)p->nrep * sizeof *v);
    for (int i = 1; i < p->nrep; i++)
        for (int j = i; j > 0 && v[j] < v[j - 1]; j--) {
            double t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
    int n = p->nrep;
    double med = n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
    return med > 0 ? (v[n - 1] - v[0]) / med : 0.0;
}

/* ---------------- one repetition of one point ---------------- */

typedef struct {
    uint64_t *keys;
    size_t n;
    filter f;
    int built;
    uint64_t *stream[3]; /* per distinct negative share, lazily */
    double stream_neg[3];
    int nstreams;
} group;

static const uint64_t *stream_for(group *g, double neg, uint64_t seed)
{
    for (int i = 0; i < g->nstreams; i++)
        if (g->stream_neg[i] == neg)
            return g->stream[i];
    if (g->nstreams == 3)
        die(4, "more than 3 negative shares in one group");
    uint64_t *q = make_stream(g->keys, g->n, neg, seed ^ (uint64_t)llround(neg * 1000), QLEN);
    if (!q)
        die(4, "cannot allocate a query stream");
    g->stream_neg[g->nstreams] = neg;
    g->stream[g->nstreams++] = q;
    return q;
}

static int timed_lookup(const ctx *cx, const point *p, const filter *f, const uint64_t *q, int64_t calls,
                        double *ns, int *mig)
{
    pool *pl;
    if (pool_create(&pl, cx->order, p->threads)) {
        fprintf(stderr, "a3bench: pool: %s\n", plat_last_error());
        return 4;
    }
    lookjob j;
    memset(&j, 0, sizeof j);
    j.f = f;
    j.q = q;
    j.len = QLEN;
    *mig = 0;
    uint64_t t0 = plat_ticks();
    for (int64_t c = 0; c < calls; c++) {
        pool_run(pl, look_fn, &j);
        *mig += pool_migrated(pl);
    }
    *ns = (double)(plat_ticks() - t0) * 1e9 / (double)plat_tick_hz();
    pool_destroy(pl);
    return 0;
}

static int run_rep(const ctx *cx, point *p, group *g, int rep, int pos)
{
    rowv v;
    memset(&v, 0, sizeof v);
    rep_meas m;
    memset(&m, 0, sizeof m);
    v.calls = 1;
    if (p->op == OP_LOOKUP) {
        const uint64_t *q = stream_for(g, p->neg, cx->seed);
        busy_begin(cx, &m);
        if (timed_lookup(cx, p, &g->f, q, p->calls, &v.ns, &m.migrated))
            return 4;
        busy_end(cx, &m, p->threads);
        v.calls = p->calls;
        v.ops = (double)QLEN * (double)p->calls;
    } else if (p->op == OP_LATENCY) {
        const uint64_t *q = stream_for(g, p->neg, cx->seed);
        if (plat_pin_current_thread(cx->order[0]))
            return 4;
        busy_begin(cx, &m);
        uint64_t t0 = plat_ticks();
        latency(&g->f, q, &v);
        v.ns = (double)(plat_ticks() - t0) * 1e9 / (double)plat_tick_hz();
        busy_end(cx, &m, 1);
        m.migrated = plat_current_cpu() != cx->order[0];
    } else if (p->op == OP_BUILD) {
        if (plat_pin_current_thread(cx->order[0]))
            return 4;
        filter f;
#ifndef MUTANT_BUILD_PARAMS_TIMED
        bparams bp = bloom_params_of(p->f, p->param);
#endif
        busy_begin(cx, &m);
        uint64_t t0 = plat_ticks();
#ifdef MUTANT_BUILD_PARAMS_TIMED
        bparams bp = bloom_params_of(p->f, p->param);
#endif
        int rc = filter_build(&f, p->f, p->param, bp, g->keys, g->n, cx->seed ^ (uint64_t)rep);
        v.ns = (double)(plat_ticks() - t0) * 1e9 / (double)plat_tick_hz();
        busy_end(cx, &m, 1);
        m.migrated = plat_current_cpu() != cx->order[0];
        if (rc)
            return 4;
        v.ops = (double)g->n;
        v.bytes = filter_bytes(&f);
        v.retries = f.kind == F_XOR ? f.x.retries : 0;
        v.failures = f.failures;
        v.kicks = f.kind == F_CUCKOO ? (double)f.c.kicks : 0;
        filter_free(&f);
    }
    if (p->nrep < MAXREP && v.ops > 0)
        p->nspo[p->nrep++] = v.ns / v.ops;
    emit(cx, p, &v, &m, rep, pos);
    return 0;
}

/* space: one row, FPR over SPACE_NEG negatives (not timed) */
static void run_space(const ctx *cx, const point *p, group *g)
{
    rowv v;
    memset(&v, 0, sizeof v);
    rep_meas m;
    memset(&m, 0, sizeof m);
    m.max_busy = -1;
    m.busy_cpu = -1;
    for (uint64_t i = 0; i < SPACE_NEG; i++)
        v.fp += one(&g->f, key_at(cx->seed ^ 0x5BACE, i, 1));
    v.negs = SPACE_NEG;
    v.bytes = filter_bytes(&g->f);
    v.bpe = (double)v.bytes * 8.0 / (double)g->n;
    v.retries = g->f.kind == F_XOR ? g->f.x.retries : 0;
    v.failures = g->f.failures;
    if (g->f.kind == F_CUCKOO) {
        v.kicks = (double)g->f.c.kicks;
        v.load_lo = v.load_hi = cuckoo_load(&g->f.c);
    }
    emit(cx, p, &v, &m, 0, 0);
}

/* insdel: rows per 5% band, filling then emptying; slots = N */
static int run_insdel(const ctx *cx, const point *p, int rep)
{
    cuckoo c;
    if (cuckoo_init(&c, p->n, (int)p->param, cx->seed ^ (uint64_t)(rep + 1)))
        return 4;
    size_t slots = (size_t)(c.nbuckets * CUCKOO_SLOTS), total = (size_t)(0.95 * (double)slots);
    uint64_t *k = malloc(total * sizeof *k);
    if (!k) {
        cuckoo_free(&c);
        return 4;
    }
    for (size_t i = 0; i < total; i++)
        k[i] = key_at(cx->seed ^ 0x1D5 ^ (uint64_t)rep, i, 0);
    if (plat_pin_current_thread(cx->order[0])) {
        free(k);
        cuckoo_free(&c);
        return 4;
    }
    for (int dir = 0; dir < 2; dir++)
        for (int band = 0; band < 19; band++) {
            int b = dir == 0 ? band : 18 - band;
            size_t lo = (size_t)((double)b * 0.05 * (double)slots), hi = (size_t)((double)(b + 1) * 0.05 * (double)slots);
            if (hi > total)
                hi = total;
            rowv v;
            memset(&v, 0, sizeof v);
            rep_meas m;
            memset(&m, 0, sizeof m);
            uint64_t kicks0 = c.kicks;
            busy_begin(cx, &m);
            uint64_t t0 = plat_ticks();
            int fail = 0;
            if (dir == 0)
                for (size_t i = lo; i < hi; i++)
                    fail += cuckoo_add(&c, k[i]) != 0;
            else
                for (size_t i = lo; i < hi; i++)
                    fail += cuckoo_remove(&c, k[i]) != 1;
            v.ns = (double)(plat_ticks() - t0) * 1e9 / (double)plat_tick_hz();
            busy_end(cx, &m, 1);
            m.migrated = plat_current_cpu() != cx->order[0];
            v.ops = (double)(hi - lo);
            v.kicks = (double)(c.kicks - kicks0);
            v.failures = fail;
            v.load_lo = (double)lo / (double)slots;
            v.load_hi = (double)hi / (double)slots;
            v.bytes = cuckoo_bytes(&c);
            point q = *p;
            q.op = dir == 0 ? OP_INSERT : OP_DELETE;
            emit(cx, &q, &v, &m, rep, band);
        }
    free(k);
    cuckoo_free(&c);
    return 0;
}

static void shuffle(int *v, int n, uint64_t *r)
{
    for (int i = n - 1; i > 0; i--) {
        *r = hash64(*r, 0x5EED);
        int t = (int)(*r % (uint64_t)(i + 1));
        int x = v[i];
        v[i] = v[t];
        v[t] = x;
    }
}

static int same_group(const point *a, const point *b)
{
    if (a->op == OP_INSDEL || b->op == OP_INSDEL)
        return a->op == b->op && a->f == b->f && a->param == b->param && a->n == b->n;
    return a->f == b->f && a->param == b->param && a->n == b->n;
}

static int run_plan(ctx *cx, plan *pl)
{
    for (int i = 0; i < pl->np; i++)
        if (pl->p[i].threads > cx->ncpu) {
            fprintf(stderr, "a3bench: point %d wants %d threads, this machine has %d\n", i + 1,
                    pl->p[i].threads, cx->ncpu);
            return 2;
        }
    int *gid = xmalloc((size_t)pl->np * sizeof *gid), *lead = xmalloc((size_t)pl->np * sizeof *lead), ng = 0;
    for (int i = 0; i < pl->np; i++) {
        gid[i] = -1;
        for (int g = 0; g < ng && gid[i] < 0; g++)
            if (same_group(&pl->p[lead[g]], &pl->p[i]))
                gid[i] = g;
        if (gid[i] < 0) {
            lead[ng] = i;
            gid[i] = ng++;
        }
    }
    int *gord = xmalloc((size_t)ng * sizeof *gord), *idx = xmalloc((size_t)pl->np * sizeof *idx);
    for (int g = 0; g < ng; g++)
        gord[g] = g;
    uint64_t r = cx->seed ^ 0x6A0F;
    shuffle(gord, ng, &r);
    int rc = 0;
    for (int gi = 0; gi < ng && !rc; gi++) {
        int g = gord[gi], nm = 0;
        for (int i = 0; i < pl->np; i++)
            if (gid[i] == g)
                idx[nm++] = i;
        point *L = &pl->p[idx[0]];
        fprintf(stderr, "group %d/%d: %s %s n=%zu, %d point(s)\n", gi + 1, ng, FN[L->f], L->param_s, L->n, nm);
        if (L->op == OP_INSDEL) {
            for (int rep = 0; rep < cx->reps && !rc; rep++)
                for (int i = 0; i < nm && !rc; i++)
                    rc = run_insdel(cx, &pl->p[idx[i]], rep);
            continue;
        }
        group G;
        memset(&G, 0, sizeof G);
        G.n = L->n;
        G.keys = malloc(G.n * sizeof *G.keys);
        if (!G.keys) {
            rc = 4;
            break;
        }
        uint64_t kseed = hash64(cx->seed, (uint64_t)G.n);
        for (size_t i = 0; i < G.n; i++)
            G.keys[i] = key_at(kseed, i, 0);
        if (plat_pin_current_thread(cx->order[0]) || filter_build(&G.f, L->f, L->param, bloom_params_of(L->f, L->param), G.keys, G.n, cx->seed)) {
            fprintf(stderr, "a3bench: cannot build %s %s n=%zu\n", FN[L->f], L->param_s, G.n);
            rc = 4;
        }
        /* no false negatives, ever: checked on every member before timing */
        size_t fn = 0;
        for (size_t i = 0; i < G.n && !rc; i++)
            fn += !one(&G.f, G.keys[i]);
        if (!rc && (fn || G.f.failures)) {
            fprintf(stderr, "a3bench: %s %s n=%zu: %zu FALSE NEGATIVES, %d failed inserts\n", FN[L->f],
                    L->param_s, G.n, fn, G.f.failures);
            rc = 3;
        }
        /* space rows, then calibration of the timed points */
        for (int i = 0; i < nm && !rc; i++) {
            point *p = &pl->p[idx[i]];
            p->nrep = 0;
            if (p->op == OP_SPACE)
                run_space(cx, p, &G);
            else if (p->op == OP_LOOKUP) {
                const uint64_t *q = stream_for(&G, p->neg, cx->seed);
                int64_t calls = 1;
                double ns;
                int mig;
                for (;;) {
                    if ((rc = timed_lookup(cx, p, &G.f, q, calls, &ns, &mig)))
                        break;
                    if (ns >= 0.25 * cx->min_ns || calls >= (1 << 20))
                        break;
                    calls *= 2;
                }
                p->calls = (int64_t)ceil(1.5 * cx->min_ns * (double)calls / (ns > 1 ? ns : 1));
            } else
                p->calls = 1;
        }
        int *ord = xmalloc((size_t)nm * sizeof *ord), nt = 0;
        for (int i = 0; i < nm; i++)
            if (pl->p[idx[i]].op != OP_SPACE)
                ord[nt++] = idx[i];
        int *o2 = xmalloc((size_t)(nt ? nt : 1) * sizeof *o2);
        for (int rep = 0; rep < cx->reps && !rc; rep++) {
            memcpy(o2, ord, (size_t)nt * sizeof *o2);
            shuffle(o2, nt, &r);
            for (int k = 0; k < nt && !rc; k++)
                rc = run_rep(cx, &pl->p[o2[k]], &G, rep, k);
        }
        int nn = 0;
        for (int k = 0; k < nt && !rc; k++)
            if (spread(&pl->p[ord[k]]) > SPREAD_LIMIT)
                o2[nn++] = ord[k];
        if (nn && !rc)
            fprintf(stderr, "  %d point(s) spread > 10%%: one more set of %d repetitions\n", nn, cx->reps);
        for (int rep = cx->reps; rep < 2 * cx->reps && nn && !rc; rep++) {
            shuffle(o2, nn, &r);
            for (int k = 0; k < nn && !rc; k++)
                rc = run_rep(cx, &pl->p[o2[k]], &G, rep, k);
        }
        free(ord);
        free(o2);
        for (int s = 0; s < G.nstreams; s++)
            free(G.stream[s]);
        if (L->op != OP_INSDEL)
            filter_free(&G.f);
        free(G.keys);
    }
    free(gid);
    free(lead);
    free(gord);
    free(idx);
    return rc;
}

/* ---------------- estimate ---------------- */

static double est_point(const point *p, int reps, double min_s)
{
    double per = p->f == F_BLOOM ? 40e-9 : p->f == F_XOR ? 60e-9 : 80e-9; /* assumed, per op, from DRAM */
    switch (p->op) {
    case OP_SPACE: return SPACE_NEG * per + p->n * 200e-9;
    case OP_BUILD: return reps * p->n * 300e-9;
    case OP_LOOKUP: return 0.6 * min_s + reps * 1.5 * min_s;
    case OP_LATENCY: return reps * LAT_SAMPLES * 300e-9;
    case OP_INSDEL: return reps * 2.0 * p->n * 300e-9;
    default: return 0;
    }
    return 0;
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
    printf("total %d points: about %.1f min (%.1f min if every point needed the spread rerun), plus "
           "filter builds\n",
           pl->np, total / 60.0, 2 * total / 60.0);
    return 0;
}

static void usage(void)
{
    fprintf(stderr, "usage: a3bench estimate --plan FILE [--reps R] [--min-ms MS]\n"
                    "       a3bench sweep --plan FILE --out CSV [--reps R] [--min-ms MS] [--seed S]\n"
                    "       a3bench point \"EXP OP FILTER PARAM N NEG THREADS\" --out CSV [...]\n");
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
            fprintf(stderr, "a3bench: %s\n", err);
            return 2;
        }
        plan_add(&pl, &p);
    }
    if (plat_topology_read(&cx.topo)) {
        fprintf(stderr, "a3bench: topology: %s\n", plat_last_error());
        return 4;
    }
    cx.ncpu = pool_default_order(&cx.topo, cx.order);
    calibrate_tsc();
    FILE *f = fopen(outf, "a+");
    if (!f) {
        fprintf(stderr, "a3bench: cannot open %s\n", outf);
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
            fprintf(stderr, "a3bench: %s has a different header; not appending\n", outf);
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
        fprintf(stderr, "a3bench: done\n");
    return rc;
}
