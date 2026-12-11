/* pool.c - see pool.h. MUTANT_THREAD_GAP leaves one row between two
 * threads' ranges unassigned, which the tests must catch. */
#include "pool.h"

#include <stdatomic.h>
#include <stdlib.h>

struct worker {
    struct pool *p;
    int tid, cpu;
    plat_thread *th;
};

struct pool {
    int n;
    int cpu0;
    struct worker *w;
    pool_fn fn;
    void *ctx;
    atomic_uint gen;
    atomic_int done, ready, pin_failed, migrated, stop;
};

int pool_default_order(const plat_topology *t, int *cpus)
{
    int n = 0, core0 = t->core_of[0];
    /* pass 0: first CPU of each core except CPU 0's; pass 1: CPU 0's core;
     * pass 2: every remaining CPU in the same core order */
    unsigned char used[PLAT_MAX_CPUS] = {0};
    for (int pass = 0; pass < 2; pass++)
        for (int c = 0; c < t->n_cores; c++) {
            if ((pass == 0) == (c == core0))
                continue;
            for (int cpu = 0; cpu < t->n_cpus; cpu++)
                if (t->core_of[cpu] == c) {
                    cpus[n++] = cpu;
                    used[cpu] = 1;
                    break;
                }
        }
    int firsts = n;
    for (int f = 0; f < firsts; f++) {
        int c = t->core_of[cpus[f]];
        for (int cpu = 0; cpu < t->n_cpus; cpu++)
            if (!used[cpu] && t->core_of[cpu] == c) {
                cpus[n++] = cpu;
                used[cpu] = 1;
            }
    }
    return n;
}

static void check_cpu(struct pool *p, int cpu)
{
    if (plat_current_cpu() != cpu)
        atomic_fetch_add(&p->migrated, 1);
}

static void worker_main(void *arg)
{
    struct worker *w = arg;
    struct pool *p = w->p;
    if (plat_pin_current_thread(w->cpu))
        atomic_store(&p->pin_failed, 1);
    atomic_fetch_add(&p->ready, 1);
    unsigned seen = 0;
    for (;;) {
        unsigned g;
        int spins = 0;
        while ((g = atomic_load_explicit(&p->gen, memory_order_acquire)) == seen) {
            if (++spins > 2000)
                plat_yield();
            else
                __builtin_ia32_pause();
        }
        seen = g;
        if (atomic_load(&p->stop))
            break;
        check_cpu(p, w->cpu);
        p->fn(p->ctx, w->tid, p->n);
        check_cpu(p, w->cpu);
        atomic_fetch_add_explicit(&p->done, 1, memory_order_release);
    }
}

int pool_create(pool **out, const int *cpus, int n)
{
    *out = NULL;
    struct pool *p = calloc(1, sizeof *p);
    if (!p)
        return 1;
    p->n = n;
    p->cpu0 = cpus[0];
    if (plat_pin_current_thread(cpus[0])) {
        free(p);
        return 1;
    }
    p->w = calloc((size_t)(n > 1 ? n : 1), sizeof *p->w);
    if (!p->w) {
        free(p);
        return 1;
    }
    int started = 1;
    for (int t = 1; t < n; t++) {
        p->w[t].p = p;
        p->w[t].tid = t;
        p->w[t].cpu = cpus[t];
        if (plat_thread_start(&p->w[t].th, worker_main, &p->w[t]))
            break;
        started++;
    }
    while (atomic_load(&p->ready) < started - 1)
        plat_yield();
    if (started < n || atomic_load(&p->pin_failed)) {
        p->n = started; /* only the started workers are joined */
        pool_destroy(p);
        return 1;
    }
    *out = p;
    return 0;
}

void pool_run(pool *p, pool_fn fn, void *ctx)
{
    p->fn = fn;
    p->ctx = ctx;
    atomic_store(&p->done, 0);
    atomic_store(&p->migrated, 0);
    atomic_fetch_add_explicit(&p->gen, 1, memory_order_release);
    check_cpu(p, p->cpu0);
    fn(ctx, 0, p->n);
    check_cpu(p, p->cpu0);
    while (atomic_load_explicit(&p->done, memory_order_acquire) < p->n - 1)
        __builtin_ia32_pause();
}

int pool_migrated(const pool *p) { return atomic_load(&((struct pool *)p)->migrated); }

void pool_destroy(pool *p)
{
    if (!p)
        return;
    atomic_store(&p->stop, 1);
    atomic_fetch_add_explicit(&p->gen, 1, memory_order_release);
    for (int t = 1; t < p->n; t++)
        plat_thread_join(p->w[t].th);
    free(p->w);
    free(p);
}

static void gap(int n, int tid, int *r0, int *r1)
{
#ifdef MUTANT_THREAD_GAP
    if (tid < n - 1 && *r1 > *r0)
        (*r1)--;
#else
    (void)n;
    (void)tid;
    (void)r0;
    (void)r1;
#endif
}

void split_rows(int m, int n, int tid, int align, int *r0, int *r1)
{
    int64_t per = ((int64_t)m + (int64_t)n * align - 1) / ((int64_t)n * align) * align;
    int64_t a = per * tid, b = per * (tid + 1);
    *r0 = (int)(a < m ? a : m);
    *r1 = tid == n - 1 ? m : (int)(b < m ? b : m);
    gap(n, tid, r0, r1);
}

/* first row i in [0, m] with rowptr[i] + i >= target */
static int lower_row(const csr *a, int64_t target)
{
    int lo = 0, hi = a->m;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (a->rowptr[mid] + mid >= target)
            hi = mid;
        else
            lo = mid + 1;
    }
    return lo;
}

void split_csr(const csr *a, int n, int tid, int *r0, int *r1)
{
    int64_t total = a->nnz + a->m;
    *r0 = lower_row(a, total * tid / n);
    *r1 = tid == n - 1 ? a->m : lower_row(a, total * (tid + 1) / n);
    gap(n, tid, r0, r1);
}
