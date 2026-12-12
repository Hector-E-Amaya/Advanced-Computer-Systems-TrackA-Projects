/*
 * test_a4.c - correctness tests for the A4 hash table (src/ht.c), every
 * strategy:
 *   T1  bad configurations are refused
 *   T2  stripe layout: padded stripes are 64-byte multiples, 64-aligned;
 *       unpadded ones are packed
 *   T3  lock coverage: every key takes the lock of its bucket's stripe
 *       (catches MUTANT_STRIPE_BY_KEY without needing a race)
 *   T4  sequential random operations against a reference set, every return
 *       value and value checked, ht_size and ht_check every 1000 ops;
 *       chains of length 1 (n buckets) and long chains (7 buckets)
 *   T5  clear, reserve and move keep every node accounted for
 *   T6  overlapping stress: threads share a small key range; every
 *       successful insert and erase is counted per key; at the end each
 *       key's presence must equal prefill + inserts - erases (and be 0 or
 *       1); every value found must belong to its key; ht_check; size
 *   T7  disjoint stress: thread t owns the keys with key index mod T = t;
 *       the final table must equal a sequential replay of every thread's
 *       operations, key by key, value by value
 *   T8  ht_size from one thread while the others insert and erase: no
 *       deadlock (it takes every lock), and the result stays in range
 *
 *   test_a4 [--quick] [--stop-on-fail] [--ops N] [--no-t8]
 *     --quick: smaller stress (for ThreadSanitizer)
 *     --ops N: as --quick, with N stress operations per thread
 *       (100..400000; Helgrind uses 2000, since it runs the threads
 *       one at a time)
 *     --no-t8: skip T8 (for Helgrind: its per-lock bookkeeping makes one
 *       ht_size call, which holds 1024 locks, take seconds; ThreadSanitizer
 *       and the native runs keep T8)
 *     --stop-on-fail: exit at the first failing test (mutant runs: a mutant
 *       counts as caught only by a failing check, and this keeps the run
 *       short on the slower Windows laptop)
 * Each result line ends with the test's wall time in seconds.
 * Exit 0 if everything passes, 1 otherwise.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/ht.h"
#include "../src/plat.h"

static int g_fail, g_pass;

#define CHECK(cond, ...)                                                                           \
    do {                                                                                          \
        if (!(cond)) {                                                                            \
            printf("  FAIL %s:%d: ", __FILE__, __LINE__);                                         \
            printf(__VA_ARGS__);                                                                  \
            printf("\n");                                                                         \
            return 1;                                                                             \
        }                                                                                         \
    } while (0)

typedef struct {
    const char *name;
    unsigned stripes;
    int padded, rw, shared_count;
} strat;

static const strat STRATS[] = {
    {"coarse", 1, 1, 0, 0},         {"coarse_rw", 1, 1, 1, 0},       {"striped", 1024, 1, 0, 0},
    {"striped_unpad", 1024, 0, 0, 0}, {"striped_gsize", 1024, 1, 0, 1}, {"striped16", 16, 1, 0, 0},
};
#define NSTRAT ((int)(sizeof STRATS / sizeof STRATS[0]))

static ht *make(const strat *s, size_t nb, uint64_t seed)
{
    ht_cfg c = {nb, s->stripes, s->padded, s->rw, s->shared_count, seed};
    return ht_create(&c);
}

static uint64_t key_of(uint64_t i) { return ht_mix(i + 0x1234567ull); }
static uint64_t val_of(uint64_t key) { return key * 0x9E3779B97F4A7C15ull ^ 0xA4A4A4A4ull; }

static uint64_t rng(uint64_t *s)
{
    *s += 0x9E3779B97F4A7C15ull;
    return ht_mix(*s);
}

/* ---------------- T1 - T5: single thread ---------------- */

static int t1_config(void)
{
    ht_cfg bad[] = {{0, 1, 1, 0, 0, 1}, {16, 0, 1, 0, 0, 1}, {16, 3, 1, 0, 0, 1}, {16, 6, 1, 0, 0, 1}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(ht_create(&bad[i]) == NULL, "config %zu accepted", i);
    ht_cfg ok = {1, 1, 1, 0, 0, 1};
    ht *t = ht_create(&ok);
    CHECK(t != NULL, "1 bucket, 1 stripe refused");
    ht_destroy(t);
    return 0;
}

static int t2_layout(void)
{
    for (int i = 0; i < NSTRAT; i++) {
        ht *t = make(&STRATS[i], 1000, 1);
        CHECK(t, "create %s", STRATS[i].name);
        size_t st = ht_stripe_stride(t);
        if (STRATS[i].padded)
            CHECK(st % 64 == 0, "%s: padded stride %zu", STRATS[i].name, st);
        else
            CHECK(st > 0 && st <= 64, "%s: unpadded stride %zu", STRATS[i].name, st);
        ht_destroy(t);
    }
#ifdef _WIN32
    {
        ht *t = make(&STRATS[3], 1000, 1);
        CHECK(ht_stripe_stride(t) == 16, "Windows unpadded stride %zu, want 16 (4 stripes per line)",
              ht_stripe_stride(t));
        ht_destroy(t);
    }
#endif
    return 0;
}

static int t3_lock_coverage(void)
{
    for (int i = 0; i < NSTRAT; i++) {
        size_t nbs[] = {7, 1000, 100003};
        for (int j = 0; j < 3; j++) {
            ht *t = make(&STRATS[i], nbs[j], 99);
            for (uint64_t k = 0; k < 200000; k++) {
                uint64_t key = key_of(k);
                size_t b = ht_bucket_of(t, key);
                CHECK(b < nbs[j], "bucket %zu out of range", b);
                CHECK(ht_stripe_of_key(t, key) == ht_stripe_of_bucket(t, b),
                      "%s nb=%zu: key %llu locks stripe %u, its bucket %zu is guarded by stripe %u",
                      STRATS[i].name, nbs[j], (unsigned long long)k, ht_stripe_of_key(t, key), b,
                      ht_stripe_of_bucket(t, b));
            }
            ht_destroy(t);
        }
    }
    return 0;
}

static int t4_sequential(void)
{
    enum { U = 4096, OPS = 200000 };
    static unsigned char ref[U];
    for (int i = 0; i < NSTRAT; i++)
        for (int nbk = 0; nbk < 2; nbk++) {
            size_t nb = nbk ? 7 : U / 2;
            ht *t = make(&STRATS[i], nb, 5 + (uint64_t)i);
            ht_ctx *c = ht_ctx_create(t);
            CHECK(t && c, "create");
            memset(ref, 0, sizeof ref);
            size_t size = 0;
            uint64_t r = 42 + (uint64_t)i;
            char err[200];
            for (int op = 0; op < OPS; op++) {
                uint64_t x = rng(&r);
                uint64_t ki = (x >> 8) % U, key = key_of(ki);
                int kind = (int)(x & 3);
                if (kind == 0 || kind == 1) {
                    int got = ht_insert(t, c, key, val_of(key));
                    CHECK(got == !ref[ki], "%s: insert %llu returned %d, reference %d", STRATS[i].name,
                          (unsigned long long)ki, got, !ref[ki]);
                    if (got == 1) {
                        ref[ki] = 1;
                        size++;
                    }
                } else if (kind == 2) {
                    int got = ht_erase(t, c, key);
                    CHECK(got == ref[ki], "%s: erase %llu returned %d, reference %d", STRATS[i].name,
                          (unsigned long long)ki, got, ref[ki]);
                    if (got) {
                        ref[ki] = 0;
                        size--;
                    }
                } else {
                    uint64_t v = 0;
                    int got = ht_find(t, key, &v);
                    CHECK(got == ref[ki], "%s: find %llu returned %d, reference %d", STRATS[i].name,
                          (unsigned long long)ki, got, ref[ki]);
                    CHECK(!got || v == val_of(key), "%s: find %llu wrong value", STRATS[i].name,
                          (unsigned long long)ki);
                }
                if (op % 1000 == 999) {
                    CHECK(ht_size(t) == size, "%s nb=%zu: size %zu, reference %zu (op %d)", STRATS[i].name,
                          nb, ht_size(t), size, op);
                    CHECK(!ht_check(t, err, sizeof err), "%s nb=%zu: %s", STRATS[i].name, nb, err);
                }
            }
            /* every key, both ways, at the end */
            for (uint64_t ki = 0; ki < U; ki++)
                CHECK(ht_find(t, key_of(ki), NULL) == ref[ki], "final find %llu", (unsigned long long)ki);
            ht_ctx_destroy(c);
            ht_destroy(t);
        }
    return 0;
}

static int t5_clear_move(void)
{
    ht *t = make(&STRATS[2], 1000, 3);
    ht_ctx *a = ht_ctx_create(t), *b = ht_ctx_create(t);
    for (uint64_t k = 0; k < 5000; k++)
        CHECK(ht_insert(t, a, key_of(k), k) == 1, "insert %llu", (unsigned long long)k);
    size_t alloc = ht_nodes_allocated(t);
    CHECK(alloc >= 5000, "allocated %zu", alloc);
    CHECK(ht_ctx_free_nodes(a) + 5000 == alloc, "nodes: %zu free + 5000 used != %zu", ht_ctx_free_nodes(a),
          alloc);
    ht_clear(t, b);
    char err[200];
    CHECK(ht_size(t) == 0 && !ht_check(t, err, sizeof err), "after clear");
    CHECK(ht_ctx_free_nodes(a) + ht_ctx_free_nodes(b) == alloc, "nodes lost by clear");
    CHECK(ht_ctx_move(b, a, 3000) == 3000, "move");
    CHECK(ht_ctx_free_nodes(b) == 2000, "move left %zu", ht_ctx_free_nodes(b));
    CHECK(ht_ctx_reserve(b, 10000) == 0 && ht_ctx_free_nodes(b) >= 10000, "reserve");
    CHECK(ht_ctx_free_nodes(a) + ht_ctx_free_nodes(b) == ht_nodes_allocated(t), "nodes lost by reserve");
    CHECK(ht_find(t, key_of(1), NULL) == 0, "find after clear");
    ht_ctx_destroy(a);
    ht_ctx_destroy(b);
    ht_destroy(t);
    return 0;
}

/* ---------------- T6 - T8: threads ---------------- */

#define MAXT 8

typedef struct {
    ht *t;
    ht_ctx *c[MAXT];
    int nthreads, mode; /* mode 0: overlapping, 1: disjoint, 2: size reader */
    uint64_t U, ops;
    int *net;             /* [MAXT][U]: successful inserts minus erases */
    atomic_int start, bad_value, oom, bad_size;
    atomic_int writers_done;
    atomic_ullong progress; /* mode 2: writer operations completed */
} stress;

typedef struct {
    stress *s;
    int tid;
} warg;

static void spin_start(stress *s)
{
    atomic_fetch_add(&s->start, 1);
    while (atomic_load(&s->start) < s->nthreads)
        plat_yield();
}

static void worker(void *p)
{
    warg *a = p;
    stress *s = a->s;
    int tid = a->tid;
    ht_ctx *c = s->c[tid];
    int *net = s->net + (size_t)tid * s->U;
    uint64_t r = 1000 + (uint64_t)tid;
    spin_start(s);
    for (uint64_t op = 0; op < s->ops; op++) {
        uint64_t x = rng(&r), ki;
        if (s->mode == 1) /* disjoint: own residue class */
            ki = ((x >> 8) % (s->U / (uint64_t)s->nthreads)) * (uint64_t)s->nthreads + (uint64_t)tid;
        else
            ki = (x >> 8) % s->U;
        uint64_t key = key_of(ki);
        switch (x & 3) {
        case 0:
        case 1: {
            /* the value records the inserting thread, so T7 can check it */
            int got = ht_insert(s->t, c, key, val_of(key) ^ (uint64_t)tid);
            if (got < 0)
                atomic_fetch_add(&s->oom, 1);
            net[ki] += got == 1;
            break;
        }
        case 2:
            net[ki] -= ht_erase(s->t, c, key);
            break;
        default: {
            uint64_t v;
            if (ht_find(s->t, key, &v) && (v ^ val_of(key)) >= (uint64_t)MAXT)
                atomic_fetch_add(&s->bad_value, 1);
        }
        }
        if (s->mode == 2)
            atomic_fetch_add_explicit(&s->progress, 1, memory_order_relaxed);
    }
    if (s->mode == 2)
        atomic_fetch_add(&s->writers_done, 1);
}

static int run_stress(const strat *st, int nthreads, int mode, uint64_t U, uint64_t ops, size_t nb)
{
    stress s;
    memset(&s, 0, sizeof s);
    s.t = make(st, nb, 77);
    s.nthreads = nthreads;
    s.mode = mode;
    s.U = U;
    s.ops = ops;
    s.net = calloc((size_t)nthreads * U, sizeof *s.net);
    CHECK(s.t && s.net, "alloc");
    unsigned char *pre = calloc(U, 1);
    ht_ctx *pc = ht_ctx_create(s.t);
    for (uint64_t k = 0; k < U; k += 2) { /* prefill the even keys */
        CHECK(ht_insert(s.t, pc, key_of(k), val_of(key_of(k))) == 1, "prefill");
        pre[k] = 1;
    }
    for (int t = 0; t < nthreads; t++)
        s.c[t] = ht_ctx_create(s.t);
    plat_thread *th[MAXT];
    warg wa[MAXT];
    for (int t = 1; t < nthreads; t++) {
        wa[t].s = &s;
        wa[t].tid = t;
        CHECK(!plat_thread_start(&th[t], worker, &wa[t]), "thread start");
    }
    wa[0].s = &s;
    wa[0].tid = 0;
    if (mode == 2) {
        /* thread 0 reads the size (taking every lock) until the writers,
         * threads 1..n-1, have all finished. After each read it waits until
         * some writer has completed an operation: re-taking all the locks
         * at once can otherwise starve the writers (seen on Windows, whose
         * SRW locks are not fair: T8 hung once until the timeout, AI-USE
         * T4-5). Reads and writes still interleave throughout. */
        stress *sp = &s;
        spin_start(sp);
        while (atomic_load(&sp->writers_done) < nthreads - 1) {
            unsigned long long seen = atomic_load_explicit(&sp->progress, memory_order_relaxed);
            if (ht_size(sp->t) > U)
                atomic_fetch_add(&sp->bad_size, 1);
            while (atomic_load_explicit(&sp->progress, memory_order_relaxed) == seen &&
                   atomic_load(&sp->writers_done) < nthreads - 1)
                plat_yield();
        }
    } else
        worker(&wa[0]);
    for (int t = 1; t < nthreads; t++)
        plat_thread_join(th[t]);
    char err[200];
    const char *mn = mode == 0 ? "overlap" : mode == 1 ? "disjoint" : "size";
    CHECK(!atomic_load(&s.oom), "%s %s: out of memory", st->name, mn);
    CHECK(!ht_check(s.t, err, sizeof err), "%s %s %dT: %s", st->name, mn, nthreads, err);
    CHECK(!atomic_load(&s.bad_value), "%s %s %dT: %d finds returned another key's value", st->name, mn,
          nthreads, atomic_load(&s.bad_value));
    CHECK(!atomic_load(&s.bad_size), "%s size %dT: size out of range", st->name, nthreads);
    size_t present = 0;
    for (uint64_t k = 0; k < U; k++) {
        long want = pre[k];
        for (int t = 0; t < nthreads; t++)
            want += s.net[(size_t)t * U + k];
        uint64_t v = 0;
        int got = ht_find(s.t, key_of(k), &v);
        CHECK(want == 0 || want == 1, "%s %s %dT: key %llu: prefill + inserts - erases = %ld", st->name, mn,
              nthreads, (unsigned long long)k, want);
        CHECK(got == want, "%s %s %dT: key %llu present %d, counts say %ld", st->name, mn, nthreads,
              (unsigned long long)k, got, want);
        present += (size_t)got;
    }
    CHECK(ht_size(s.t) == present, "%s %s %dT: size %zu, present %zu", st->name, mn, nthreads, ht_size(s.t),
          present);
    if (mode == 1) {
        /* exact sequential replay of each thread's own key class */
        unsigned char *ref = calloc(U, 1);
        uint64_t *rv = calloc(U, sizeof *rv);
        for (uint64_t k = 0; k < U; k++) {
            ref[k] = pre[k];
            rv[k] = val_of(key_of(k));
        }
        for (int tid = 0; tid < nthreads; tid++) {
            uint64_t r = 1000 + (uint64_t)tid;
            for (uint64_t op = 0; op < ops; op++) {
                uint64_t x = rng(&r);
                uint64_t ki = ((x >> 8) % (U / (uint64_t)nthreads)) * (uint64_t)nthreads + (uint64_t)tid;
                switch (x & 3) {
                case 0:
                case 1:
                    if (!ref[ki]) {
                        ref[ki] = 1;
                        rv[ki] = val_of(key_of(ki)) ^ (uint64_t)tid;
                    }
                    break;
                case 2:
                    ref[ki] = 0;
                    break;
                default:
                    break;
                }
            }
        }
        for (uint64_t k = 0; k < U; k++) {
            uint64_t v = 0;
            int got = ht_find(s.t, key_of(k), &v);
            CHECK(got == ref[k], "%s disjoint %dT: key %llu present %d, replay %d", st->name, nthreads,
                  (unsigned long long)k, got, ref[k]);
            CHECK(!got || v == rv[k], "%s disjoint %dT: key %llu value differs from replay", st->name, nthreads,
                  (unsigned long long)k);
        }
        free(ref);
        free(rv);
    }
    for (int t = 0; t < nthreads; t++)
        ht_ctx_destroy(s.c[t]);
    ht_ctx_destroy(pc);
    ht_destroy(s.t);
    free(s.net);
    free(pre);
    return 0;
}

int main(int argc, char **argv)
{
    int quick = 0, stop = 0, no_t8 = 0;
    uint64_t ops_set = 0;
    for (int i = 1; i < argc; i++) {
        char *end;
        if (!strcmp(argv[i], "--quick"))
            quick = 1;
        else if (!strcmp(argv[i], "--stop-on-fail"))
            stop = 1;
        else if (!strcmp(argv[i], "--no-t8"))
            no_t8 = 1;
        else if (!strcmp(argv[i], "--ops") && i + 1 < argc && (ops_set = strtoull(argv[i + 1], &end, 10)) >= 100 &&
                 *end == 0 && ops_set <= 400000) {
            quick = 1;
            i++;
        } else {
            fprintf(stderr, "usage: test_a4 [--quick] [--stop-on-fail] [--ops N] [--no-t8]\n");
            return 2;
        }
    }
    uint64_t ops = ops_set ? ops_set : quick ? 20000 : 400000;
    double hz = (double)plat_tick_hz();
#define RUN(name, call)                                                                            \
    do {                                                                                          \
        uint64_t t0_ = plat_ticks();                                                              \
        int rc_ = (call);                                                                         \
        printf("%s %s (%.1f s)\n", rc_ ? "FAIL" : "ok  ", name, (double)(plat_ticks() - t0_) / hz); \
        if (rc_)                                                                                  \
            g_fail++;                                                                             \
        else                                                                                      \
            g_pass++;                                                                             \
        fflush(stdout);                                                                           \
        if (rc_ && stop) {                                                                        \
            printf("test_a4: stopped at the first failure (%d passed, %d failed)\n", g_pass, g_fail); \
            return 1;                                                                             \
        }                                                                                         \
    } while (0)
    if (!quick) {
        RUN("T1 bad configurations refused", t1_config());
        RUN("T2 stripe layout", t2_layout());
        RUN("T3 every key takes its bucket's stripe lock", t3_lock_coverage());
        RUN("T4 sequential ops vs reference set", t4_sequential());
        RUN("T5 clear, reserve, move", t5_clear_move());
    }
    int threads[] = {2, 4, 8};
    for (int i = 0; i < NSTRAT; i++)
        for (int j = 0; j < 3; j++) {
            char name[160];
            int n = threads[j];
            /* overlapping: 256 keys in 32 buckets, so threads collide on
             * keys, buckets and (striped) stripes all the time */
            snprintf(name, sizeof name, "T6 overlap stress %s %dT", STRATS[i].name, n);
            RUN(name, run_stress(&STRATS[i], n, 0, 256, ops, 32));
            snprintf(name, sizeof name, "T7 disjoint stress vs replay %s %dT", STRATS[i].name, n);
            RUN(name, run_stress(&STRATS[i], n, 1, 4096, ops, 512));
            if (no_t8)
                continue;
            snprintf(name, sizeof name, "T8 size during writes %s %dT", STRATS[i].name, n);
            RUN(name, run_stress(&STRATS[i], n, 2, 4096, ops / 4, 512));
        }
    printf("test_a4: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
