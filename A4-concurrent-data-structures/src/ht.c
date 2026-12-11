/*
 * ht.c - see ht.h.
 *
 * Layout. buckets[nbuckets] holds chain heads. A key's 64-bit hash h is
 * ht_mix(key ^ seed); its bucket is (h * nbuckets) >> 64 (multiply-shift
 * range reduction, so any bucket count works); the bucket's stripe is
 * bucket mod S (S a power of two). Stripe s is a lock plus an element
 * count, at stripes + s * stride, where stride is 64 bytes (padded) or
 * the struct's own size (unpadded). With shared_count, the element count
 * is one atomic word on its own 64-byte line.
 *
 * Invariants (checked by ht_check when quiescent, and by the tests):
 *   I1  a node with key k is only ever in chain bucket_of(k);
 *   I2  no key appears twice in the table;
 *   I3  stripe s's count equals the number of nodes in the buckets of
 *       stripe s (shared_count: the count equals all nodes);
 *   I4  chains are finite (no cycles): each is shorter than the number of
 *       nodes ever allocated;
 *   I5  a node is in exactly one place: one chain or one ctx free list.
 * Every read or write of a chain, and of a per-stripe count, happens with
 * that stripe's lock held (exclusive for writes; shared or exclusive for
 * find). Because bucket b's stripe is a function of b alone, all keys that
 * share a chain share a lock (mutant MUTANT_STRIPE_BY_KEY breaks this).
 *
 * Lock order and deadlock. insert, find and erase hold exactly one stripe
 * lock and call nothing that takes another lock while holding it (a
 * free-list refill takes the chunk lock, but only before the stripe lock
 * is taken). ht_size takes all stripe locks in ascending index order and
 * releases them in reverse; since every other path holds at most one
 * stripe lock, and every multi-lock path uses the same order, no cycle of
 * waits can form. The chunk lock is a leaf: nothing is taken while it is
 * held.
 *
 * Memory safety. Nodes are carved from 64 KiB chunks that are freed only
 * by ht_destroy. An erased node is unlinked under its stripe's lock and
 * pushed onto the eraser's private free list; no pointer to a node is
 * used outside the critical section in which it was found (find copies
 * the value out), so a node that is reused by another insert is never
 * read through a stale pointer, and there is no use-after-free.
 *
 * Mutants (compile-time, for the tests): MUTANT_STRIPE_BY_KEY,
 * MUTANT_FIND_UNLOCKED, MUTANT_CHECK_THEN_ACT, MUTANT_COUNT_PLAIN,
 * MUTANT_ERASE_NO_COUNT.
 * The two race-free mutants (CHECK_THEN_ACT, COUNT_PLAIN) widen their race
 * window with MUTANT_WINDOW(), a short busy wait, so that another thread
 * reliably gets in between: without it the window is a few instructions,
 * and on the laptop the tests did not always hit it (AI-USE T4-4). The
 * normal build defines no mutant and compiles none of this.
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "ht.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
typedef SRWLOCK lk_t;
static inline void lk_init(lk_t *l) { InitializeSRWLock(l); }
static inline void lk_fini(lk_t *l) { (void)l; }
static inline void lk_x(lk_t *l) { AcquireSRWLockExclusive(l); }
static inline void lk_xu(lk_t *l) { ReleaseSRWLockExclusive(l); }
static inline void lk_s(lk_t *l) { AcquireSRWLockShared(l); }
static inline void lk_su(lk_t *l) { ReleaseSRWLockShared(l); }
#else
#include <pthread.h>
typedef pthread_rwlock_t lk_t;
static inline void lk_init(lk_t *l) { pthread_rwlock_init(l, NULL); }
static inline void lk_fini(lk_t *l) { pthread_rwlock_destroy(l); }
static inline void lk_x(lk_t *l) { pthread_rwlock_wrlock(l); }
static inline void lk_xu(lk_t *l) { pthread_rwlock_unlock(l); }
static inline void lk_s(lk_t *l) { pthread_rwlock_rdlock(l); }
static inline void lk_su(lk_t *l) { pthread_rwlock_unlock(l); }
#endif

#if defined(MUTANT_CHECK_THEN_ACT) || defined(MUTANT_COUNT_PLAIN)
#define MUTANT_WINDOW()                                                                                   \
    do {                                                                                                  \
        for (volatile int w_ = 0; w_ < 2000; w_++)                                                        \
            ;                                                                                             \
    } while (0)
#endif

#define LINE 64
#define CHUNK_BYTES (64u * 1024u)

typedef struct node {
    uint64_t key, val;
    struct node *next;
} node;

typedef struct stripe {
    lk_t lock;
    size_t count;
} stripe;

typedef struct chunk {
    struct chunk *next;
    node nodes[];
} chunk;

#define NODES_PER_CHUNK ((CHUNK_BYTES - sizeof(chunk)) / sizeof(node))

struct ht {
    ht_cfg cfg;
    node **buckets;
    unsigned char *stripes; /* aligned to LINE */
    void *stripes_base;
    size_t stride;
    unsigned smask;
    atomic_size_t *gcount; /* alone on its own 64-byte line */
    void *gcount_base;
    lk_t chunk_lock;
    chunk *chunks;
    atomic_size_t nodes_alloc;
};

struct ht_ctx {
    ht *t;
    node *free;
    size_t nfree;
};

static stripe *stripe_at(const ht *t, unsigned s) { return (stripe *)(t->stripes + (size_t)s * t->stride); }

size_t ht_bucket_of(const ht *t, uint64_t key)
{
    uint64_t h = ht_mix(key ^ t->cfg.seed);
    return (size_t)(((unsigned __int128)h * t->cfg.nbuckets) >> 64);
}

unsigned ht_stripe_of_bucket(const ht *t, size_t b) { return (unsigned)(b & t->smask); }

size_t ht_stripe_stride(const ht *t) { return t->stride; }

size_t ht_nodes_allocated(ht *t) { return atomic_load(&t->nodes_alloc); }

/* bucket and stripe of a key */
static void locate(const ht *t, uint64_t key, size_t *b, unsigned *s)
{
    uint64_t h = ht_mix(key ^ t->cfg.seed);
    *b = (size_t)(((unsigned __int128)h * t->cfg.nbuckets) >> 64);
#ifdef MUTANT_STRIPE_BY_KEY
    /* wrong: the lock follows the key's hash, not its bucket */
    *s = (unsigned)(h & t->smask);
#else
    *s = (unsigned)(*b & t->smask);
#endif
}

unsigned ht_stripe_of_key(const ht *t, uint64_t key)
{
    size_t b;
    unsigned s;
    locate(t, key, &b, &s);
    return s;
}

ht *ht_create(const ht_cfg *cfg)
{
    if (!cfg || cfg->nbuckets < 1 || cfg->stripes < 1 || (cfg->stripes & (cfg->stripes - 1)))
        return NULL;
    ht *t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    t->cfg = *cfg;
    t->smask = cfg->stripes - 1;
    t->buckets = calloc(cfg->nbuckets, sizeof *t->buckets);
    t->stride = cfg->padded ? (sizeof(stripe) + LINE - 1) / LINE * LINE : sizeof(stripe);
    t->stripes_base = malloc((size_t)cfg->stripes * t->stride + LINE);
    t->gcount_base = malloc(2 * LINE);
    if (!t->buckets || !t->stripes_base || !t->gcount_base) {
        free(t->buckets);
        free(t->stripes_base);
        free(t->gcount_base);
        free(t);
        return NULL;
    }
    t->stripes = (unsigned char *)(((uintptr_t)t->stripes_base + LINE - 1) & ~(uintptr_t)(LINE - 1));
    memset(t->stripes, 0, (size_t)cfg->stripes * t->stride);
    for (unsigned s = 0; s < cfg->stripes; s++)
        lk_init(&stripe_at(t, s)->lock);
    t->gcount = (atomic_size_t *)(((uintptr_t)t->gcount_base + LINE - 1) & ~(uintptr_t)(LINE - 1));
    atomic_init(t->gcount, 0);
    atomic_init(&t->nodes_alloc, 0);
    lk_init(&t->chunk_lock);
    return t;
}

void ht_destroy(ht *t)
{
    if (!t)
        return;
    for (unsigned s = 0; s < t->cfg.stripes; s++)
        lk_fini(&stripe_at(t, s)->lock);
    lk_fini(&t->chunk_lock);
    for (chunk *c = t->chunks; c;) {
        chunk *n = c->next;
        free(c);
        c = n;
    }
    free(t->buckets);
    free(t->stripes_base);
    free(t->gcount_base);
    free(t);
}

ht_ctx *ht_ctx_create(ht *t)
{
    ht_ctx *c = calloc(1, sizeof *c);
    if (c)
        c->t = t;
    return c;
}

void ht_ctx_destroy(ht_ctx *c) { free(c); }

size_t ht_ctx_free_nodes(const ht_ctx *c) { return c->nfree; }

/* one more chunk onto c's free list; the chunk lock is a leaf */
static int refill(ht_ctx *c)
{
    chunk *ch = malloc(CHUNK_BYTES);
    if (!ch)
        return -1;
    ht *t = c->t;
    lk_x(&t->chunk_lock);
    ch->next = t->chunks;
    t->chunks = ch;
    lk_xu(&t->chunk_lock);
    for (size_t i = 0; i < NODES_PER_CHUNK; i++) {
        ch->nodes[i].next = c->free;
        c->free = &ch->nodes[i];
    }
    c->nfree += NODES_PER_CHUNK;
    atomic_fetch_add(&t->nodes_alloc, NODES_PER_CHUNK);
    return 0;
}

int ht_ctx_reserve(ht_ctx *c, size_t m)
{
    while (c->nfree < m)
        if (refill(c))
            return -1;
    return 0;
}

size_t ht_ctx_move(ht_ctx *from, ht_ctx *to, size_t m)
{
    size_t k = 0;
    while (k < m && from->free) {
        node *n = from->free;
        from->free = n->next;
        n->next = to->free;
        to->free = n;
        k++;
    }
    from->nfree -= k;
    to->nfree += k;
    return k;
}

static void count_add(ht *t, stripe *st, long d)
{
    if (!t->cfg.shared_count) {
        st->count += (size_t)d; /* under the stripe lock */
        return;
    }
#ifdef MUTANT_COUNT_PLAIN
    /* wrong: a read and a write, not one atomic add (each access is
     * atomic, so this is not a data race - updates are simply lost) */
    size_t old = atomic_load_explicit(t->gcount, memory_order_relaxed);
    MUTANT_WINDOW();
    atomic_store_explicit(t->gcount, old + (size_t)d, memory_order_relaxed);
#else
    atomic_fetch_add_explicit(t->gcount, (size_t)d, memory_order_relaxed);
#endif
}

int ht_insert(ht *t, ht_ctx *c, uint64_t key, uint64_t val)
{
    if (!c->free && refill(c)) /* before the lock: the lock order stays trivial */
        return -1;
    size_t b;
    unsigned s;
    locate(t, key, &b, &s);
    stripe *st = stripe_at(t, s);
    lk_x(&st->lock);
    for (node *n = t->buckets[b]; n; n = n->next)
        if (n->key == key) {
            lk_xu(&st->lock);
            return 0;
        }
#ifdef MUTANT_CHECK_THEN_ACT
    /* wrong: the absence check is not atomic with the link */
    lk_xu(&st->lock);
    MUTANT_WINDOW();
    lk_x(&st->lock);
#endif
    node *n = c->free;
    c->free = n->next;
    c->nfree--;
    n->key = key;
    n->val = val;
    n->next = t->buckets[b];
    t->buckets[b] = n;
    count_add(t, st, 1);
    lk_xu(&st->lock);
    return 1;
}

int ht_find(ht *t, uint64_t key, uint64_t *val)
{
    size_t b;
    unsigned s;
    locate(t, key, &b, &s);
    stripe *st = stripe_at(t, s);
    int found = 0;
#ifdef MUTANT_FIND_UNLOCKED
    (void)st; /* wrong: "readers do not need a lock" */
#else
    if (t->cfg.rw)
        lk_s(&st->lock);
    else
        lk_x(&st->lock);
#endif
    for (node *n = t->buckets[b]; n; n = n->next)
        if (n->key == key) {
            if (val)
                *val = n->val;
            found = 1;
            break;
        }
#ifndef MUTANT_FIND_UNLOCKED
    if (t->cfg.rw)
        lk_su(&st->lock);
    else
        lk_xu(&st->lock);
#endif
    return found;
}

int ht_erase(ht *t, ht_ctx *c, uint64_t key)
{
    size_t b;
    unsigned s;
    locate(t, key, &b, &s);
    stripe *st = stripe_at(t, s);
    lk_x(&st->lock);
    for (node **pp = &t->buckets[b]; *pp; pp = &(*pp)->next) {
        node *n = *pp;
        if (n->key != key)
            continue;
        *pp = n->next;
#ifndef MUTANT_ERASE_NO_COUNT
        count_add(t, st, -1);
#endif
        n->next = c->free;
        c->free = n;
        c->nfree++;
        lk_xu(&st->lock);
        return 1;
    }
    lk_xu(&st->lock);
    return 0;
}

size_t ht_size(ht *t)
{
    if (t->cfg.shared_count)
        return atomic_load(t->gcount);
    size_t sum = 0;
    for (unsigned s = 0; s < t->cfg.stripes; s++) /* ascending: the one lock order */
        lk_x(&stripe_at(t, s)->lock);
    for (unsigned s = 0; s < t->cfg.stripes; s++)
        sum += stripe_at(t, s)->count;
    for (unsigned s = t->cfg.stripes; s-- > 0;)
        lk_xu(&stripe_at(t, s)->lock);
    return sum;
}

int ht_check(ht *t, char *err, size_t errlen)
{
    size_t limit = atomic_load(&t->nodes_alloc), total = 0;
    size_t *per = calloc(t->cfg.stripes, sizeof *per);
    if (!per) {
        snprintf(err, errlen, "out of memory");
        return 1;
    }
    int bad = 0;
    for (size_t b = 0; b < t->cfg.nbuckets && !bad; b++) {
        size_t len = 0;
        for (node *n = t->buckets[b]; n && !bad; n = n->next) {
            if (++len > limit) {
                snprintf(err, errlen, "I4: bucket %zu chain longer than %zu nodes (cycle)", b, limit);
                bad = 1;
                break;
            }
            if (ht_bucket_of(t, n->key) != b) {
                snprintf(err, errlen, "I1: key %016llx in bucket %zu, belongs in %zu",
                         (unsigned long long)n->key, b, ht_bucket_of(t, n->key));
                bad = 1;
                break;
            }
            /* a duplicate can only be in the same chain (I1), so compare
             * with the nodes after it */
            for (node *m = n->next; m; m = m->next)
                if (m->key == n->key) {
                    snprintf(err, errlen, "I2: key %016llx twice in bucket %zu", (unsigned long long)n->key, b);
                    bad = 1;
                    break;
                }
        }
        per[b & t->smask] += len;
        total += len;
    }
    if (!bad) {
        if (t->cfg.shared_count) {
            size_t g = atomic_load(t->gcount);
            if (g != total) {
                snprintf(err, errlen, "I3: shared count %zu, nodes %zu", g, total);
                bad = 1;
            }
        } else
            for (unsigned s = 0; s < t->cfg.stripes && !bad; s++)
                if (stripe_at(t, s)->count != per[s]) {
                    snprintf(err, errlen, "I3: stripe %u count %zu, nodes %zu", s, stripe_at(t, s)->count,
                             per[s]);
                    bad = 1;
                }
    }
    free(per);
    return bad;
}

void ht_clear(ht *t, ht_ctx *c)
{
    for (size_t b = 0; b < t->cfg.nbuckets; b++) {
        node *n = t->buckets[b];
        while (n) {
            node *nx = n->next;
            n->next = c->free;
            c->free = n;
            c->nfree++;
            n = nx;
        }
        t->buckets[b] = NULL;
    }
    for (unsigned s = 0; s < t->cfg.stripes; s++)
        stripe_at(t, s)->count = 0;
    atomic_store(t->gcount, 0);
}
