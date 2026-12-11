/*
 * a1bench.c - the A1 benchmark runner (Windows; see reports/HYPOTHESES.md).
 *
 *   a1bench topo
 *       Print the topology the runner will use (read, never assumed).
 *   a1bench maxalloc [--max-mib M]
 *       H8: allocate and verify one 2 MiB-page buffer of 64, 128, 256, ...
 *       MiB up to M (default 512), stopping at the first failure.
 *   a1bench run --exp NAME --kernel K --configs LIST --places LIST
 *               [--n N | --bytes W] [--vcpu C] [--reps R] [--seed S]
 *               [--min-ms T] --out FILE.csv
 *       Measure one comparison group: every config x every placement,
 *       1 warm-up round + R timed rounds, items shuffled in every round
 *       with the recorded seed (rules 2 and 3). Rows are appended to FILE
 *       only after the whole group succeeded, so a failed group leaves no
 *       partial data.
 *   a1bench sweep --plan PLAN --out FILE.csv [--reps R] [--seed S] [--min-ms T]
 *       Run every group of PLAN (one line of group options per group, '#'
 *       comments) in one process, in an order shuffled with S; group i
 *       (in file order) uses seed S + i. One large-page pool, sized for the
 *       largest group, is allocated and verified at start-up and reused by
 *       every group (see "large-page pool" below). Each group's rows are
 *       appended when that group completes.
 *
 * Kernels: chase (pointer chase, chase.h), fma_tp, fma_lat, stream.
 * Configs: chase  4k:page | 4k:packed | 2m:page | 2m:packed
 *          stream 4k | 2m
 *          fma_*  none
 * Places:  alone | sibling (SMT sibling of vcpu) | other (another core,
 *          never the core that holds CPU 0).
 * The co-runner runs the same kernel and config on its own buffer.
 *
 * Exit status: 0 success, 1 runtime failure (nothing written), 2 bad
 * arguments. Mutant MUTANT_NO_CORUNNER is used only by tests/run_tests.sh.
 */
#define WIN32_LEAN_AND_MEAN
#include "chase.h"
#include "kernels.h"
#include "plat.h"

#include <windows.h>
#include <stdatomic.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_CHASE, K_FMA_TP, K_FMA_LAT, K_STREAM };
enum { PL_ALONE, PL_SIBLING, PL_OTHER };
static const char *KNAME[] = {"chase", "fma_tp", "fma_lat", "stream"};
static const char *PNAME[] = {"alone", "sibling", "other"};
static const char *UNAME[] = {"step", "iter", "iter", "line"};

#define MAX_CFG 4
#define MAX_PLACE 3
#define MAX_ITEMS (MAX_CFG * MAX_PLACE)
#define SLICES 16
#define BUSY_LIMIT 0.10

static volatile double g_sink_d;
static void *volatile g_sink_p;

/* ---------------------------------------------------------------- args */

static int bad(const char *msg, const char *v)
{
    fprintf(stderr, "a1bench: %s%s%s\n", msg, v ? ": " : "", v ? v : "");
    return 2;
}

static int parse_u64(const char *s, uint64_t *out)
{
    char *end;
    errno = 0;
    if (!s || !*s || *s == '-')
        return 1;
    unsigned long long v = strtoull(s, &end, 10);
    uint64_t mul = 1;
    if (*end == 'K' || *end == 'k') mul = 1024ull, end++;
    else if (*end == 'M' || *end == 'm') mul = 1024ull * 1024, end++;
    else if (*end == 'G' || *end == 'g') mul = 1024ull * 1024 * 1024, end++;
    if (errno || *end || v > UINT64_MAX / mul)
        return 1;
    *out = (uint64_t)v * mul;
    return 0;
}

/* --------------------------------------------------------------- group */

typedef struct {
    page_kind page; /* 0 for fma kernels */
    int layout;     /* chase_kind for chase, 0 otherwise */
    char name[16];
    void *buf[2];   /* [0] victim, [1] co-runner */
    size_t buf_size[2];
    node *start[2];
    int pooled[2];  /* buffer is a slice of the large-page pool */
    uint64_t work;  /* calibrated work per rep: steps, iters or passes */
} config;

typedef struct {
    int kernel;
    uint64_t n;          /* chase nodes */
    uint64_t data_bytes; /* bytes touched per lap / pass (0 for fma) */
    int n_cfg, n_place;
    config cfg[MAX_CFG];
    int place[MAX_PLACE];
    int vcpu, cpu_for[MAX_PLACE];
    int n_cpus, need_co;
    char exp[64];
    uint64_t seed; /* chase order and item shuffle; recorded in every row */
} group;

/* Run w units of work on buffer b of config c; *pos is the chase cursor. */
static void do_work(const group *g, const config *c, int b, node **pos, uint64_t w)
{
    switch (g->kernel) {
    case K_CHASE: *pos = chase_run(*pos, w); g_sink_p = *pos; break;
    case K_FMA_TP: g_sink_d = fma_tp(w); break;
    case K_FMA_LAT: g_sink_d = fma_lat(w); break;
    default: g_sink_d = stream_read(c->buf[b], (size_t)(g->data_bytes / 8), w); break;
    }
}

/* accesses per unit of work, for ns_per_access */
static uint64_t accesses_per_work(const group *g)
{
    return g->kernel == K_STREAM ? g->data_bytes / 64 : 1;
}

/* ----------------------------------------------------------- co-runner */

typedef struct {
    const group *g;
    const config *c;
    int cpu;
    uint64_t chunk;
    atomic_int ready, go, running, stop;
    atomic_ullong chunks;
    int pin_failed, migrated;
    char err[256];
} corunner;

static DWORD WINAPI corunner_main(void *arg)
{
    corunner *r = arg;
    if (plat_pin_current_thread(r->cpu)) {
        snprintf(r->err, sizeof r->err, "co-runner pin: %s", plat_last_error());
        r->pin_failed = 1;
        atomic_store(&r->ready, 1);
        return 0;
    }
    atomic_store(&r->ready, 1);
    while (!atomic_load(&r->go))
        YieldProcessor();
    node *pos = r->c->start[1];
    atomic_store(&r->running, 1);
    while (!atomic_load(&r->stop)) {
#ifndef MUTANT_NO_CORUNNER
        do_work(r->g, r->c, 1, &pos, r->chunk);
        atomic_fetch_add(&r->chunks, 1);
#else
        (void)pos;
        YieldProcessor(); /* the mutant does no work */
#endif
        if (plat_current_cpu() != r->cpu)
            r->migrated = 1;
    }
    return 0;
}

/* ---------------------------------------------------------- measuring */

typedef struct {
    int cfg, place, rep, warmup, pos;
    uint64_t ticks, accesses, co_accesses;
    int migrated, co_migrated, overlap_ok, min_time_ok, ccpu, busy_cpu, busy_flag;
    double max_other_busy;
    uint64_t avail_mib;
} row;

/* One timed run of config c on the pinned main thread (vcpu), with a
 * co-runner on ccpu unless ccpu < 0. Returns 0 or 1 (failure). */
static int measure(const group *g, const config *c, uint64_t work, int ccpu, row *out, char *err,
                   size_t errsz)
{
    corunner r;
    memset(&r, 0, sizeof r);
    HANDLE th = NULL;
    if (ccpu >= 0) {
        r.g = g;
        r.c = c;
        r.cpu = ccpu;
        r.chunk = work / 64 ? work / 64 : 1;
        th = CreateThread(NULL, 0, corunner_main, &r, 0, NULL);
        if (!th) {
            snprintf(err, errsz, "CreateThread failed (%lu)", (unsigned long)GetLastError());
            return 1;
        }
        while (!atomic_load(&r.ready))
            Sleep(0);
        if (r.pin_failed) {
            WaitForSingleObject(th, INFINITE);
            CloseHandle(th);
            snprintf(err, errsz, "%s", r.err);
            return 1;
        }
    }
    uint64_t idle0[PLAT_MAX_CPUS], tot0[PLAT_MAX_CPUS], idle1[PLAT_MAX_CPUS], tot1[PLAT_MAX_CPUS];
    int times_ok = plat_cpu_times(g->n_cpus, idle0, tot0) == 0;
    if (th) {
        atomic_store(&r.go, 1);
        while (!atomic_load(&r.running))
            YieldProcessor();
    }
    node *pos = c->start[0];
    uint64_t slice = work / SLICES, done = 0;
    int migrated = plat_current_cpu() != g->vcpu;
    unsigned long long c0 = atomic_load(&r.chunks);
    uint64_t t0 = plat_ticks();
    for (int s = 0; s < SLICES; s++) {
        uint64_t w = s + 1 == SLICES ? work - done : slice;
        if (w) do_work(g, c, 0, &pos, w);
        done += w;
        if (plat_current_cpu() != g->vcpu)
            migrated = 1;
    }
    uint64_t t1 = plat_ticks();
    unsigned long long c1 = atomic_load(&r.chunks);
    times_ok = times_ok && plat_cpu_times(g->n_cpus, idle1, tot1) == 0;
    if (th) {
        atomic_store(&r.stop, 1);
        WaitForSingleObject(th, INFINITE);
        CloseHandle(th);
    }
    if (!times_ok) {
        snprintf(err, errsz, "per-CPU times: %s", plat_last_error());
        return 1;
    }
    out->ticks = t1 - t0;
    out->accesses = work * accesses_per_work(g);
    out->migrated = migrated;
    out->ccpu = ccpu;
    out->co_migrated = th ? r.migrated : 0;
    out->co_accesses = th ? (uint64_t)(c1 - c0) * r.chunk * accesses_per_work(g) : 0;
    /* overlap: the co-runner finished at least 2 chunks inside the victim's
     * timed window (a co-runner that is not running finishes none). */
    out->overlap_ok = th ? (c1 - c0 >= 2) : 1;
    out->min_time_ok = 0; /* set by caller, which knows min_ms */
    out->max_other_busy = 0.0;
    out->busy_cpu = -1;
    for (int i = 0; i < g->n_cpus; i++) {
        if (i == g->vcpu || i == ccpu)
            continue;
        uint64_t dt = tot1[i] - tot0[i], di = idle1[i] - idle0[i];
        double busy = dt ? 1.0 - (double)di / (double)dt : 0.0;
        if (busy > out->max_other_busy) {
            out->max_other_busy = busy;
            out->busy_cpu = i;
        }
    }
    out->busy_flag = out->max_other_busy > BUSY_LIMIT;
    return 0;
}

/* Smallest work with an alone run of at least 1.25 x min_ms. */
static int calibrate(const group *g, config *c, double min_ms, uint64_t hz, char *err, size_t errsz)
{
    uint64_t w = g->kernel == K_CHASE ? (g->n > 1000000 ? g->n : 1000000)
               : g->kernel == K_STREAM ? 1 : 1000000;
    double target = 1.25 * min_ms;
    for (int tries = 0; tries < 64; tries++) {
        row r;
        if (measure(g, c, w, -1, &r, err, errsz))
            return 1;
        double ms = (double)r.ticks * 1000.0 / (double)hz;
        if (ms >= target) {
            c->work = w;
            return 0;
        }
        uint64_t next = ms > 1.0 ? (uint64_t)((double)w * target / ms * 1.1) + 1 : w * 8;
        if (next <= w) next = w + 1;
        if (next > UINT64_MAX / 2) break;
        w = next;
    }
    snprintf(err, errsz, "calibration did not converge");
    return 1;
}

/* ------------------------------------------------- large-page pool
 * Windows fragments physical memory within minutes on this 8 GB laptop
 * (error 1450), so a sweep allocates ONE pool of 2 MiB pages at start-up,
 * verifies it, and hands out 2 MiB-aligned slices to every group in turn
 * (reset after each group). 4 KiB buffers are allocated per group. */

#define LP ((size_t)2 << 20)
static struct { char *base; size_t size, used; } g_pool;

static size_t round_lp(size_t b) { return (b + LP - 1) / LP * LP; }

static size_t config_bytes(const group *g, const config *c)
{
    if (g->kernel == K_FMA_TP || g->kernel == K_FMA_LAT)
        return 0;
    chase_layout L = {(chase_kind)c->layout, c->page == PAGE_2M ? LP : 4096};
    return g->kernel == K_CHASE ? chase_bytes(L, (size_t)g->n) : (size_t)g->data_bytes;
}

/* 2 MiB-page bytes one group holds at once */
static size_t group_pool_need(const group *g)
{
    size_t need = 0;
    for (int i = 0; i < g->n_cfg; i++)
        if (g->cfg[i].page == PAGE_2M)
            need += (size_t)(1 + g->need_co) * round_lp(config_bytes(g, &g->cfg[i]));
    return need;
}

static int setup_config(const group *g, config *c, char *err, size_t errsz)
{
    size_t bytes = config_bytes(g, c);
    if (!bytes)
        return 0;
    chase_layout L = {(chase_kind)c->layout, c->page == PAGE_2M ? LP : 4096};
    for (int b = 0; b < 1 + g->need_co; b++) {
        if (c->page == PAGE_2M) {
            size_t r = round_lp(bytes);
            if (!g_pool.base || g_pool.used + r > g_pool.size) {
                snprintf(err, errsz, "large-page pool too small for %s (internal error)", c->name);
                return 1;
            }
            c->buf[b] = g_pool.base + g_pool.used;
            c->buf_size[b] = r;
            c->pooled[b] = 1;
            g_pool.used += r;
            /* clear old contents (stale chase pointers would be denormal or
             * NaN doubles for stream) and re-check every page (rule 5) */
            memset(c->buf[b], 0, r);
            if (plat_verify_pages(c->buf[b], r, 1)) {
                snprintf(err, errsz, "pool slice for %s: %s", c->name, plat_last_error());
                return 1;
            }
        } else if (plat_alloc(bytes, PAGE_4K, &c->buf[b], &c->buf_size[b])) {
            snprintf(err, errsz, "%s buffer, %s, %zu bytes: %s", b ? "co-runner" : "victim",
                     c->name, bytes, plat_last_error());
            return 1;
        }
        if (g->kernel == K_CHASE) {
            uint64_t s = b ? g->seed + 0x9e3779b97f4a7c15ull : g->seed;
            c->start[b] = chase_build(c->buf[b], L, (size_t)g->n, s);
            int v = c->start[b] ? chase_verify(c->start[b], (size_t)g->n) : -9;
            if (v) {
                snprintf(err, errsz, "chase_verify failed (%d) on %s", v, c->name);
                return 1;
            }
        }
    }
    return 0;
}

static void free_group(group *g)
{
    for (int i = 0; i < g->n_cfg; i++)
        for (int b = 0; b < 2; b++) {
            if (!g->cfg[i].pooled[b])
                plat_free(g->cfg[i].buf[b]);
            g->cfg[i].buf[b] = NULL;
            g->cfg[i].pooled[b] = 0;
        }
    g_pool.used = 0;
}

static int parse_configs(group *g, const char *list)
{
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s", list);
    for (char *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ",")) {
        if (g->n_cfg == MAX_CFG)
            return bad("too many configs", list);
        config *c = &g->cfg[g->n_cfg++];
        memset(c, 0, sizeof *c);
        snprintf(c->name, sizeof c->name, "%s", tok);
        if (g->kernel == K_FMA_TP || g->kernel == K_FMA_LAT) {
            if (strcmp(tok, "none")) return bad("fma kernels take --configs none", tok);
            continue;
        }
        char *colon = strchr(tok, ':');
        if (colon) *colon = 0;
        if (!strcmp(tok, "4k")) c->page = PAGE_4K;
        else if (!strcmp(tok, "2m")) c->page = PAGE_2M;
        else return bad("page must be 4k or 2m", tok);
        if (g->kernel == K_STREAM) {
            if (colon) return bad("stream configs are 4k or 2m", c->name);
            continue;
        }
        if (!colon) return bad("chase configs are PAGE:page or PAGE:packed", c->name);
        if (!strcmp(colon + 1, "page")) c->layout = CHASE_ONE_PER_PAGE;
        else if (!strcmp(colon + 1, "packed")) c->layout = CHASE_PACKED;
        else return bad("layout must be page or packed", c->name);
    }
    for (int i = 0; i < g->n_cfg; i++)
        for (int j = 0; j < i; j++)
            if (!strcmp(g->cfg[i].name, g->cfg[j].name))
                return bad("duplicate config", g->cfg[i].name);
    return g->n_cfg ? 0 : bad("--configs is empty", NULL);
}

static int parse_places(group *g, const char *list)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s", list);
    for (char *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ",")) {
        int p = -1;
        for (int i = 0; i < 3; i++)
            if (!strcmp(tok, PNAME[i])) p = i;
        if (p < 0) return bad("place must be alone, sibling or other", tok);
        for (int i = 0; i < g->n_place; i++)
            if (g->place[i] == p) return bad("duplicate place", tok);
        if (g->n_place == MAX_PLACE) return bad("too many places", list);
        g->place[g->n_place++] = p;
    }
    return g->n_place ? 0 : bad("--places is empty", NULL);
}

static const char *HEADER =
    "exp,kernel,config,n,data_bytes,place,vcpu,ccpu,rep,warmup,pos,accesses,unit,ticks,"
    "tick_hz,ns,ns_per_access,min_time_ok,migrated,co_migrated,overlap_ok,co_accesses,"
    "co_rate_per_s,max_other_busy,busy_cpu,busy_flag,avail_mib,seed\n";

typedef struct {
    uint64_t reps, seed, min_ms;
    const char *out;
} run_opts;

/* Parse one group's options (argv[0..argc-1]). Options that belong to the
 * whole run (--out --reps --seed --min-ms) are accepted only when o is not
 * NULL (the run command line), never inside a plan file line. */
static int parse_group(int argc, char **argv, group *g, run_opts *o, const plat_topology *t)
{
    const char *exp = NULL, *kname = NULL, *cfgs = NULL, *places = NULL;
    uint64_t n = 0, bytes = 0, vcpu = 2;
    memset(g, 0, sizeof *g);
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) return bad("missing value for", a);
        i++;
        if (!strcmp(a, "--exp")) exp = v;
        else if (!strcmp(a, "--kernel")) kname = v;
        else if (!strcmp(a, "--configs")) cfgs = v;
        else if (!strcmp(a, "--places")) places = v;
        else if (!strcmp(a, "--n")) { if (parse_u64(v, &n) || !n) return bad("bad --n", v); }
        else if (!strcmp(a, "--bytes")) { if (parse_u64(v, &bytes) || !bytes) return bad("bad --bytes", v); }
        else if (!strcmp(a, "--vcpu")) { if (parse_u64(v, &vcpu) || vcpu >= PLAT_MAX_CPUS) return bad("bad --vcpu", v); }
        else if (o && !strcmp(a, "--out")) o->out = v;
        else if (o && !strcmp(a, "--reps")) { if (parse_u64(v, &o->reps) || !o->reps || o->reps > 1000) return bad("bad --reps", v); }
        else if (o && !strcmp(a, "--seed")) { if (parse_u64(v, &o->seed)) return bad("bad --seed", v); }
        else if (o && !strcmp(a, "--min-ms")) { if (parse_u64(v, &o->min_ms) || !o->min_ms) return bad("bad --min-ms", v); }
        else return bad("unknown option", a);
    }
    if (!exp || !kname || !places)
        return bad("a group needs --exp, --kernel and --places", NULL);
    if (strlen(exp) >= sizeof g->exp) return bad("--exp too long", exp);
    for (const char *p = exp; *p; p++)
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r')
            return bad("--exp may not contain , \" or a newline", exp);
    snprintf(g->exp, sizeof g->exp, "%s", exp);
    g->kernel = -1;
    for (int k = 0; k < 4; k++)
        if (!strcmp(kname, KNAME[k])) g->kernel = k;
    if (g->kernel < 0) return bad("unknown kernel", kname);
    if (!cfgs) cfgs = (g->kernel == K_FMA_TP || g->kernel == K_FMA_LAT) ? "none" : NULL;
    if (!cfgs) return bad("--configs is required for this kernel", NULL);
    int rc = parse_configs(g, cfgs);
    if (rc) return rc;
    if ((rc = parse_places(g, places))) return rc;

    if (g->kernel == K_CHASE) {
        if (!!n == !!bytes) return bad("chase needs exactly one of --n and --bytes", NULL);
        if (bytes) {
            if (bytes % 64) return bad("--bytes must be a multiple of 64", NULL);
            for (int i = 0; i < g->n_cfg; i++)
                if (g->cfg[i].layout != CHASE_PACKED)
                    return bad("--bytes (all lines of W bytes) needs packed layouts", g->cfg[i].name);
            n = bytes / 64;
        }
        if (n > UINT32_MAX) return bad("--n too large", NULL);
        g->n = n;
        g->data_bytes = n * 64;
    } else if (g->kernel == K_STREAM) {
        if (n || !bytes) return bad("stream needs --bytes and no --n", NULL);
        if (bytes % 256) return bad("stream --bytes must be a multiple of 256", NULL);
        g->data_bytes = bytes;
    } else if (n || bytes) {
        return bad("fma kernels take no --n or --bytes", NULL);
    }

    g->n_cpus = t->n_cpus;
    g->vcpu = (int)vcpu;
    if (g->vcpu >= t->n_cpus || t->core_of[g->vcpu] < 0)
        return bad("--vcpu is not a logical CPU of this machine", NULL);
    if (t->core_of[g->vcpu] == t->core_of[0])
        return bad("--vcpu is on the core that holds CPU 0 (left to Windows, rule 4)", NULL);
    for (int i = 0; i < g->n_place; i++) {
        int p = g->place[i], c = -1;
        if (p == PL_SIBLING) c = t->sibling_of[g->vcpu];
        if (p == PL_OTHER) c = plat_other_core_cpu(t, g->vcpu);
        if (p != PL_ALONE && c < 0) return bad("no CPU for placement", PNAME[p]);
        g->cpu_for[i] = c;
        g->need_co |= p != PL_ALONE;
    }
    return 0;
}

/* 0 = ok to append (*write_header set), 1 = refuse */
static int check_out(const char *outp, int *write_header)
{
    FILE *probe = fopen(outp, "rb");
    *write_header = 1;
    if (!probe)
        return 0;
    char line[512] = "";
    if (fgets(line, sizeof line, probe) && strcmp(line, HEADER)) {
        fclose(probe);
        fprintf(stderr, "a1bench: %s has a different header; refusing to append\n", outp);
        return 1;
    }
    *write_header = line[0] == 0;
    fclose(probe);
    return 0;
}

/* Measure one group and append its rows to o->out only if the whole group
 * succeeded. Returns 0 or 1. */
static int run_group(group *g, const run_opts *o, uint64_t hz)
{
    char err[512] = "";
    if (plat_pin_current_thread(g->vcpu)) {
        fprintf(stderr, "a1bench: %s: pin victim to CPU %d: %s\n", g->exp, g->vcpu, plat_last_error());
        return 1;
    }
    for (int i = 0; i < g->n_cfg; i++) {
        if (setup_config(g, &g->cfg[i], err, sizeof err) ||
            calibrate(g, &g->cfg[i], (double)o->min_ms, hz, err, sizeof err)) {
            fprintf(stderr, "a1bench: %s %s: %s\n", g->exp, g->cfg[i].name, err);
            free_group(g);
            return 1;
        }
        fprintf(stderr, "a1bench: %s %s work=%llu per rep\n", g->exp, g->cfg[i].name,
                (unsigned long long)g->cfg[i].work);
    }
    int n_items = g->n_cfg * g->n_place;
    size_t n_rows = (size_t)n_items * (size_t)(o->reps + 1);
    row *rows = calloc(n_rows, sizeof *rows);
    if (!rows) {
        free_group(g);
        fprintf(stderr, "a1bench: out of memory for rows\n");
        return 1;
    }
    uint64_t rng = g->seed ^ 0xd1b54a32d192ed03ull;
    size_t k = 0;
    for (uint64_t rep = 0; rep <= o->reps; rep++) {
        int order[MAX_ITEMS];
        for (int i = 0; i < n_items; i++) order[i] = i;
        for (int i = n_items; i > 1; i--) {
            int j = (int)(chase_rng(&rng) % (uint64_t)i), tmp = order[i - 1];
            order[i - 1] = order[j];
            order[j] = tmp;
        }
        for (int pos = 0; pos < n_items; pos++) {
            int ci = order[pos] / g->n_place, pi = order[pos] % g->n_place;
            row *r = &rows[k++];
            r->avail_mib = plat_avail_phys() >> 20;
            if (measure(g, &g->cfg[ci], g->cfg[ci].work, g->cpu_for[pi], r, err, sizeof err)) {
                fprintf(stderr, "a1bench: %s measure: %s\n", g->exp, err);
                free(rows);
                free_group(g);
                return 1;
            }
            r->cfg = ci;
            r->place = pi;
            r->rep = (int)rep;
            r->warmup = rep == 0;
            r->pos = pos;
            r->min_time_ok = (double)r->ticks * 1000.0 / (double)hz >= (double)o->min_ms;
        }
    }
    free_group(g);

    int write_header;
    if (check_out(o->out, &write_header)) {
        free(rows);
        return 1;
    }
    FILE *f = fopen(o->out, "ab");
    if (!f) {
        fprintf(stderr, "a1bench: cannot open %s for append\n", o->out);
        free(rows);
        return 1;
    }
    if (write_header) fputs(HEADER, f);
    for (size_t i = 0; i < k; i++) {
        row *r = &rows[i];
        uint64_t ns = r->ticks * 1000000000ull / hz;
        double co_rate = r->ccpu >= 0 ? (double)r->co_accesses * (double)hz / (double)r->ticks : 0.0;
        fprintf(f,
                "%s,%s,%s,%llu,%llu,%s,%d,%d,%d,%d,%d,%llu,%s,%llu,%llu,%llu,%.6f,%d,%d,%d,%d,"
                "%llu,%.1f,%.4f,%d,%d,%llu,%llu\n",
                g->exp, KNAME[g->kernel], g->cfg[r->cfg].name, (unsigned long long)g->n,
                (unsigned long long)g->data_bytes, PNAME[g->place[r->place]], g->vcpu, r->ccpu,
                r->rep, r->warmup, r->pos, (unsigned long long)r->accesses, UNAME[g->kernel],
                (unsigned long long)r->ticks, (unsigned long long)hz, (unsigned long long)ns,
                (double)ns / (double)r->accesses, r->min_time_ok, r->migrated, r->co_migrated,
                r->overlap_ok, (unsigned long long)r->co_accesses, co_rate, r->max_other_busy,
                r->busy_cpu, r->busy_flag, (unsigned long long)r->avail_mib,
                (unsigned long long)g->seed);
    }
    int werr = ferror(f);
    if (fclose(f) || werr) {
        fprintf(stderr, "a1bench: write error on %s\n", o->out);
        free(rows);
        return 1;
    }
    free(rows);
    return 0;
}

/* Allocate the pool for the largest group, run every group in a shuffled
 * order. Groups that finished keep their rows if a later one fails. */
static int run_groups(group *gs, int n, const run_opts *o)
{
    int write_header;
    if (check_out(o->out, &write_header))
        return 1;
    size_t need = 0;
    for (int i = 0; i < n; i++) {
        size_t q = group_pool_need(&gs[i]);
        if (q > need) need = q;
    }
    if (need) {
        void *p;
        size_t got;
        uint64_t avail = plat_avail_phys() >> 20;
        if (plat_alloc(need, PAGE_2M, &p, &got)) {
            fprintf(stderr, "a1bench: large-page pool of %zu MiB (free %llu MiB): %s\n", need >> 20,
                    (unsigned long long)avail, plat_last_error());
            return 1;
        }
        g_pool.base = p;
        g_pool.size = got;
        g_pool.used = 0;
        fprintf(stderr, "a1bench: pool %zu MiB of verified 2 MiB pages (free before: %llu MiB; from %s)\n",
                got >> 20, (unsigned long long)avail, plat_large_source());
    }
    uint64_t hz = plat_tick_hz();
    int *order = malloc((size_t)n * sizeof *order);
    if (!order) return 1;
    for (int i = 0; i < n; i++) order[i] = i;
    uint64_t rng = o->seed ^ 0x2545f4914f6cdd1dull;
    for (int i = n; i > 1; i--) {
        int j = (int)(chase_rng(&rng) % (uint64_t)i), tmp = order[i - 1];
        order[i - 1] = order[j];
        order[j] = tmp;
    }
    int rc = 0;
    for (int i = 0; i < n && !rc; i++) {
        fprintf(stderr, "a1bench: group %d/%d: %s\n", i + 1, n, gs[order[i]].exp);
        rc = run_group(&gs[order[i]], o, hz);
    }
    free(order);
    if (g_pool.base) plat_free(g_pool.base);
    g_pool.base = NULL;
    return rc;
}

static int cmd_run(int argc, char **argv)
{
    plat_topology t;
    if (plat_topology_read(&t)) {
        fprintf(stderr, "a1bench: topology: %s\n", plat_last_error());
        return 1;
    }
    static group g;
    run_opts o = {11, 1, 200, NULL};
    int rc = parse_group(argc - 2, argv + 2, &g, &o, &t);
    if (rc) return rc;
    if (!o.out) return bad("run needs --out", NULL);
    g.seed = o.seed;
    return run_groups(&g, 1, &o);
}

#define MAX_GROUPS 512
#define MAX_TOK 32

/* sweep --plan FILE --out FILE [--reps R] [--seed S] [--min-ms T]
 * One group per plan line (group options only); '#' starts a comment.
 * Group i (0-based line order among groups) uses seed S + i. */
static int cmd_sweep(int argc, char **argv)
{
    const char *plan = NULL;
    run_opts o = {11, 1, 200, NULL};
    for (int i = 2; i < argc; i += 2) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) return bad("missing value for", a);
        if (!strcmp(a, "--plan")) plan = v;
        else if (!strcmp(a, "--out")) o.out = v;
        else if (!strcmp(a, "--reps")) { if (parse_u64(v, &o.reps) || !o.reps || o.reps > 1000) return bad("bad --reps", v); }
        else if (!strcmp(a, "--seed")) { if (parse_u64(v, &o.seed)) return bad("bad --seed", v); }
        else if (!strcmp(a, "--min-ms")) { if (parse_u64(v, &o.min_ms) || !o.min_ms) return bad("bad --min-ms", v); }
        else return bad("unknown option", a);
    }
    if (!plan || !o.out) return bad("sweep needs --plan and --out", NULL);
    plat_topology t;
    if (plat_topology_read(&t)) {
        fprintf(stderr, "a1bench: topology: %s\n", plat_last_error());
        return 1;
    }
    FILE *f = fopen(plan, "r");
    if (!f) return bad("cannot read plan", plan);
    group *gs = calloc(MAX_GROUPS, sizeof *gs);
    if (!gs) { fclose(f); return 1; }
    char line[1024];
    int n = 0, lineno = 0, rc = 0;
    while (!rc && fgets(line, sizeof line, f)) {
        lineno++;
        if (!strchr(line, '\n') && !feof(f)) { rc = bad("plan line too long", NULL); break; }
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *tok[MAX_TOK];
        int nt = 0;
        for (char *p = strtok(line, " \t\r\n"); p; p = strtok(NULL, " \t\r\n")) {
            if (nt == MAX_TOK) { rc = bad("too many words on a plan line", NULL); break; }
            tok[nt++] = p;
        }
        if (rc || !nt) continue;
        if (n == MAX_GROUPS) { rc = bad("too many groups in plan", NULL); break; }
        /* parse_group uses strtok internally: copy the tokens first */
        char copy[MAX_TOK][256];
        char *argv2[MAX_TOK];
        for (int i = 0; i < nt; i++) {
            snprintf(copy[i], sizeof copy[i], "%s", tok[i]);
            argv2[i] = copy[i];
        }
        rc = parse_group(nt, argv2, &gs[n], NULL, &t);
        if (rc) fprintf(stderr, "a1bench: in %s line %d\n", plan, lineno);
        gs[n].seed = o.seed + (uint64_t)n;
        n++;
    }
    fclose(f);
    for (int i = 0; !rc && i < n; i++)
        for (int j = 0; j < i; j++)
            if (!strcmp(gs[i].exp, gs[j].exp)) { rc = bad("duplicate --exp in plan", gs[i].exp); break; }
    if (!rc && !n) rc = bad("plan has no groups", plan);
    if (!rc) rc = run_groups(gs, n, &o);
    free(gs);
    return rc;
}

static int cmd_topo(void)
{
    plat_topology t;
    if (plat_topology_read(&t)) {
        fprintf(stderr, "a1bench: topology: %s\n", plat_last_error());
        return 1;
    }
    printf("n_cpus %d n_cores %d\n", t.n_cpus, t.n_cores);
    for (int c = 0; c < t.n_cpus; c++)
        printf("cpu %d core %d sibling %d\n", c, t.core_of[c], t.sibling_of[c]);
    printf("default vcpu 2 sibling %d other %d\n", t.sibling_of[2], plat_other_core_cpu(&t, 2));
    return 0;
}

/* maxalloc [--max-mib M] [--chunks]
 * single (default): one verified 2 MiB-page buffer of 2, 4, 8, ... MiB up
 *   to M, each freed before the next, stopping at the first failure.
 * --chunks: separate 2 MiB allocations, each verified and all held at once,
 *   until one fails or M MiB are held; shows how many large pages Windows
 *   can supply when they need not be handed out in one request.
 * Output: CSV on stdout. Exit 0 whatever the result (the result is data). */
static int cmd_maxalloc(int argc, char **argv)
{
    uint64_t max_mib = 512;
    int chunks = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--chunks")) { chunks = 1; continue; }
        if (strcmp(argv[i], "--max-mib") || i + 1 >= argc || parse_u64(argv[i + 1], &max_mib) ||
            max_mib < 2 || max_mib > 65536)
            return bad("maxalloc takes --max-mib M (2 <= M <= 65536) and --chunks", argv[i]);
        i++;
    }
    const char *src = plat_large_source();
    printf("mode,size_mib,result,avail_mib_before,source,detail\n");
    if (!chunks) {
        for (uint64_t mib = 2; mib <= max_mib; mib *= 2) {
            uint64_t avail = plat_avail_phys() >> 20;
            void *p;
            size_t got;
            if (plat_alloc((size_t)mib << 20, PAGE_2M, &p, &got)) {
                printf("single,%llu,FAIL,%llu,\"%s\",\"%s\"\n", (unsigned long long)mib,
                       (unsigned long long)avail, src, plat_last_error());
                break;
            }
            plat_free(p);
            printf("single,%llu,PASS,%llu,\"%s\",verified %zu bytes\n", (unsigned long long)mib,
                   (unsigned long long)avail, src, got);
            fflush(stdout);
        }
        return 0;
    }
    size_t cap = (size_t)(max_mib / 2);
    void **held = calloc(cap, sizeof *held);
    if (!held) return 1;
    size_t n = 0;
    uint64_t avail0 = plat_avail_phys() >> 20;
    const char *why = "reached --max-mib";
    char err[256] = "";
    while (n < cap) {
        size_t got;
        if (plat_alloc(LP, PAGE_2M, &held[n], &got)) {
            snprintf(err, sizeof err, "%s", plat_last_error());
            why = err;
            break;
        }
        n++;
    }
    printf("chunks,%llu,%s,%llu,\"%s\",\"%zu separate 2 MiB pages held; stopped: %s\"\n",
           (unsigned long long)(n * 2), n ? "PASS" : "FAIL", (unsigned long long)avail0, src, n, why);
    for (size_t i = 0; i < n; i++) plat_free(held[i]);
    free(held);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return bad("usage: a1bench topo | maxalloc [--max-mib M] | run ... | sweep ...", NULL);
    if (!strcmp(argv[1], "topo") && argc == 2) return cmd_topo();
    if (!strcmp(argv[1], "maxalloc")) return cmd_maxalloc(argc, argv);
    if (!strcmp(argv[1], "run")) return cmd_run(argc, argv);
    if (!strcmp(argv[1], "sweep")) return cmd_sweep(argc, argv);
    return bad("unknown command", argv[1]);
}
