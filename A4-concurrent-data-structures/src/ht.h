/*
 * ht.h - a separate-chaining hash table of 64-bit keys and 64-bit values,
 * safe for concurrent use under one of five locking strategies.
 *
 * Strategies (ht_cfg):
 *   coarse          stripes = 1: one lock guards the whole table
 *   coarse_rw       stripes = 1, rw = 1: find takes the lock shared
 *   striped         stripes = S > 1 (power of two), each stripe its own
 *                   64-byte line holding its lock and its element count
 *   striped_unpad   as striped, padded = 0: stripes packed (4 per line on
 *                   Windows) - the false-sharing variant
 *   striped_gsize   as striped, shared_count = 1: one atomic element count
 *                   for the whole table, on its own line - the hot-spot
 *                   variant
 * The coarse table is the same code as the striped one with S = 1, so the
 * strategies differ only in how the lock is split.
 *
 * The bucket count is fixed at creation; there is no resize. See ht.c for
 * the invariants, the lock order and the memory-safety argument.
 *
 * Threads: every thread that inserts or erases has its own ht_ctx (node
 * free list). find needs no ctx. ht_size takes every lock and may run
 * concurrently with the other operations; ht_check, ht_clear and
 * ht_ctx_move need the table quiescent (no other thread inside it).
 */
#ifndef A4_HT_H
#define A4_HT_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    size_t nbuckets;   /* >= 1 */
    unsigned stripes;  /* power of two, 1..nbuckets rounded up */
    int padded;        /* 1: each stripe on its own 64-byte line */
    int rw;            /* 1: find takes its stripe's lock in shared mode */
    int shared_count;  /* 1: one atomic count instead of per-stripe counts */
    uint64_t seed;     /* hash seed */
} ht_cfg;

typedef struct ht ht;
typedef struct ht_ctx ht_ctx;

/* NULL on bad configuration or out of memory. */
ht *ht_create(const ht_cfg *cfg);
/* Frees the table and every node chunk. No ctx may be used afterwards
 * (ctx objects must still be released with ht_ctx_destroy). */
void ht_destroy(ht *t);

ht_ctx *ht_ctx_create(ht *t);
void ht_ctx_destroy(ht_ctx *c);
/* Make sure c's free list holds at least m nodes (allocates outside any
 * stripe lock). 0 on success. */
int ht_ctx_reserve(ht_ctx *c, size_t m);
size_t ht_ctx_free_nodes(const ht_ctx *c);
/* Quiescent only: move up to m free nodes from one ctx to another;
 * returns the number moved. */
size_t ht_ctx_move(ht_ctx *from, ht_ctx *to, size_t m);

/* 1 inserted, 0 already present (the stored value is left unchanged),
 * -1 out of memory. */
int ht_insert(ht *t, ht_ctx *c, uint64_t key, uint64_t val);
/* 1 found (value copied to *val if val is not NULL), 0 absent. */
int ht_find(ht *t, uint64_t key, uint64_t *val);
/* 1 erased (the node goes to c's free list), 0 absent. */
int ht_erase(ht *t, ht_ctx *c, uint64_t key);
/* Number of elements. Takes every stripe lock in ascending order (or
 * reads the shared count). */
size_t ht_size(ht *t);

/* Quiescent only. Checks: every node is in the bucket its key hashes to;
 * no key appears twice; every stripe's count equals its nodes (or the
 * shared count equals all nodes); no chain is longer than the number of
 * nodes ever allocated (no cycles). 0 if all hold; otherwise 1 and a
 * description in err. */
int ht_check(ht *t, char *err, size_t errlen);
/* Quiescent only: removes every element; the nodes go to c. */
void ht_clear(ht *t, ht_ctx *c);

/* Introspection for tests and the runner. */
size_t ht_bucket_of(const ht *t, uint64_t key);
/* the stripe whose lock an operation on key takes */
unsigned ht_stripe_of_key(const ht *t, uint64_t key);
unsigned ht_stripe_of_bucket(const ht *t, size_t b);
size_t ht_stripe_stride(const ht *t);
size_t ht_nodes_allocated(ht *t);

/* The splitmix64 finalizer: a bijection on 64-bit words. */
static inline uint64_t ht_mix(uint64_t x)
{
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return x;
}

#endif
