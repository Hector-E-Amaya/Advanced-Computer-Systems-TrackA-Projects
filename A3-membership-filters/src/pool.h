/*
 * pool.h - a pinned thread pool (A2's, without the row splits).
 *
 * A pool of n threads runs fn(ctx, tid, n) for tid = 0..n-1 once per
 * pool_run. The calling thread is tid 0 and is pinned to cpus[0]; workers
 * 1..n-1 are pinned to cpus[1..n-1] (pinning is read back, as in A1).
 * Every thread checks its CPU before and after its share; pool_migrated()
 * counts the threads found elsewhere in the last run.
 */
#ifndef A3_POOL_H
#define A3_POOL_H

#include "plat.h"

typedef struct pool pool;
typedef void (*pool_fn)(void *ctx, int tid, int nthreads);

/* The default CPU order: one CPU per physical core, with CPU 0's core
 * last (CPU 0 takes most interrupts), then the SMT siblings in the same
 * core order. Fills cpus[0..t->n_cpus-1]; returns the count. */
int pool_default_order(const plat_topology *t, int *cpus);

/* 0 on success; on failure *out is NULL and plat_last_error() says why. */
int pool_create(pool **out, const int *cpus, int n);
void pool_run(pool *p, pool_fn fn, void *ctx);
int pool_migrated(const pool *p);
void pool_destroy(pool *p);

#endif
