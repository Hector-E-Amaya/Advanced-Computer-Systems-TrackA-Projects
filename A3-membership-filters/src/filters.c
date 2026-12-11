/*
 * filters.c - see filters.h.
 *
 * Mutants (each must be caught by tests/test_a3.c):
 *   MUTANT_BLOOM_ONE_BIT  every key sets the same bit k times, so
 *                         the FPR is far above the model
 *   MUTANT_XOR_ASSIGN     XOR assignment skips one neighbour slot, so some
 *                         members are not found
 *   MUTANT_CUCKOO_ALT     the alternate bucket is i + h(fp), not i ^ h(fp),
 *                         so evicted fingerprints land where lookups never look
 *   MUTANT_FP_LOST_BIT    a stored cuckoo fingerprint loses its top bit
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "filters.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static void *alloc64(size_t bytes)
{
    bytes = (bytes + 63) & ~(size_t)63;
    if (!bytes)
        bytes = 64;
#ifdef _WIN32
    void *p = _aligned_malloc(bytes, 64);
#else
    void *p = NULL;
    if (posix_memalign(&p, 64, bytes))
        p = NULL;
#endif
    if (p)
        memset(p, 0, bytes);
    return p;
}

static void free64(void *p)
{
#ifdef _WIN32
    _aligned_free(p);
#else
    free(p);
#endif
}

/* ---------------- blocked Bloom ---------------- */

/* Exact FPR inside one 512-bit block after t bit-sets (positions iid
 * uniform, as the implementation draws them) for a query of k iid
 * positions: sum over J, the number of distinct query positions, of
 * P(J = j) * P(j given positions all set), the latter by inclusion-exclusion.
 * The textbook (1 - (1 - 1/m)^t)^k ignores the variance of the fill; at
 * 15.55 bits per key and k = 9 it gives 0.00098 against the exact 0.00100,
 * so it was not the cause of the 28% gap (B3-2 in AI-USE: that was the
 * AI's first, wrong diagnosis; the cause was B3-3). */
static double block_fpr(int t, int k)
{
    const double m = 512.0;
    double pj[17] = {1.0}; /* P(J = j) after i query draws */
    for (int i = 1; i <= k; i++) {
        for (int j = i; j >= 1; j--)
            pj[j] = pj[j] * j / m + pj[j - 1] * (m - j + 1) / m;
        pj[0] = 0.0;
    }
    double fpr = 0.0;
    for (int j = 1; j <= k; j++) {
        double all = 0.0, c = 1.0; /* c = C(j, l) */
        for (int l = 0; l <= j; l++) {
            all += (l & 1 ? -c : c) * pow(1.0 - l / m, (double)t);
            c = c * (j - l) / (l + 1);
        }
        fpr += pj[j] * all;
    }
    return fpr;
}

double bloom_model_fpr(double bpk, int k)
{
    /* keys per block ~ Poisson(512 / bits per key) */
    double lambda = 512.0 / bpk, fpr = 0.0;
    int hi = (int)(lambda + 12.0 * sqrt(lambda) + 60.0);
    double lp = -lambda; /* log Poisson(0) */
    for (int i = 0; i <= hi; i++) {
        if (i > 0)
            lp += log(lambda) - log((double)i);
        fpr += exp(lp) * block_fpr(i * k, k);
    }
    return fpr;
}

void bloom_params(double target, double *bpk, int *k)
{
    for (int step = 20; step <= 64 * 20; step++) {
        double b = step / 20.0;
        int k0 = (int)lround(b * 0.6931) - 3;
        for (int kk = k0 < 1 ? 1 : k0; kk <= k0 + 6 && kk <= 16; kk++)
            if (bloom_model_fpr(b, kk) <= target) {
                *bpk = b;
                *k = kk;
                return;
            }
    }
    *bpk = 64.0;
    *k = 16;
}

int bloom_init(bloom *f, size_t n, double bpk, int k, uint64_t seed)
{
    memset(f, 0, sizeof *f);
    double blocks = ceil((double)n * bpk / 512.0);
    if (blocks < 1)
        blocks = 1;
    if (blocks > 4294967295.0)
        return 1;
    f->nblocks = (uint32_t)blocks;
    f->k = k;
    f->seed = seed;
    f->bits = alloc64((size_t)f->nblocks * 64);
    return f->bits ? 0 : 1;
}

void bloom_free(bloom *f)
{
    if (f->bits)
        free64(f->bits);
    memset(f, 0, sizeof *f);
}

/* Bit positions: k independent 9-bit slices of a hash stream (7 per 64-bit
 * word, then a fresh word hash64(h2 + round)). B3-1: the first version used double
 * hashing (a + i * step) mod 512; two keys in a block with the same (a,
 * step) collide on all k bits (probability 1 / (512 * 256) per pair), which
 * raised the FPR to 2.3x the model at a 0.1% target. B3-3: the fix's
 * first version re-hashed the used-up word (by then 0 or 1), so positions
 * 8 and up were the same for every key; FPR still 28% high at k = 9. */
static inline uint64_t *bloom_block(const bloom *f, uint64_t key, uint64_t *h2)
{
    uint64_t h = hash64(key, f->seed);
    *h2 = hash64(h, f->seed ^ 0xB10C);
    return f->bits + (size_t)reduce32((uint32_t)(h >> 32), f->nblocks) * 8;
}

#define BLOOM_FOR_EACH_BIT(f, h2, p, body)                                     \
    do {                                                                       \
        uint64_t w_ = (h2), round_ = 0;                                        \
        int left_ = 7;                                                         \
        uint32_t first_ = (uint32_t)(w_ & 511u);                               \
        for (int i_ = 0; i_ < (f)->k; i_++) {                                  \
            if (!left_) {                                                      \
                w_ = hash64((h2) + ++round_, (f)->seed);                       \
                left_ = 7;                                                     \
            }                                                                  \
            uint32_t p = (uint32_t)(w_ & 511u);                                \
            w_ >>= 9;                                                          \
            left_--;                                                           \
            BLOOM_MUTANT(p, first_);                                           \
            body;                                                              \
        }                                                                      \
    } while (0)
#ifdef MUTANT_BLOOM_ONE_BIT
#define BLOOM_MUTANT(p, first) ((p) = (first))
#else
#define BLOOM_MUTANT(p, first) ((void)(first))
#endif

void bloom_add(bloom *f, uint64_t key)
{
    uint64_t h2;
    uint64_t *b = bloom_block(f, key, &h2);
    BLOOM_FOR_EACH_BIT(f, h2, p, b[p >> 6] |= 1ull << (p & 63));
}

int bloom_contains(const bloom *f, uint64_t key)
{
    uint64_t h2;
    uint64_t *b = bloom_block(f, key, &h2);
    BLOOM_FOR_EACH_BIT(f, h2, p, if (!(b[p >> 6] & (1ull << (p & 63)))) return 0);
    return 1;
}

size_t bloom_bytes(const bloom *f) { return (size_t)f->nblocks * 64; }

/* ---------------- XOR filter ---------------- */

static inline uint64_t rotl64(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }

static inline void xor_slots(uint64_t h, uint32_t bl, uint32_t s[3])
{
    s[0] = reduce32((uint32_t)h, bl);
    s[1] = reduce32((uint32_t)rotl64(h, 21), bl) + bl;
    s[2] = reduce32((uint32_t)rotl64(h, 42), bl) + 2 * bl;
}

static inline uint32_t xor_fp(uint64_t h, int bits)
{
    return (uint32_t)(h ^ (h >> 32)) & ((1u << bits) - 1u);
}

static inline uint32_t xget(const xorf *f, uint32_t i)
{
    return f->bits == 8 ? ((const uint8_t *)f->fp)[i] : ((const uint16_t *)f->fp)[i];
}

static inline void xset(xorf *f, uint32_t i, uint32_t v)
{
    if (f->bits == 8)
        ((uint8_t *)f->fp)[i] = (uint8_t)v;
    else
        ((uint16_t *)f->fp)[i] = (uint16_t)v;
}

int xor_build(xorf *f, const uint64_t *keys, size_t n, int bits, uint64_t seed)
{
    memset(f, 0, sizeof *f);
    if ((bits != 8 && bits != 16) || n > 3000000000ull)
        return 1;
    f->bits = bits;
    uint64_t cap = 32 + (uint64_t)ceil(1.23 * (double)n);
    f->block_len = (uint32_t)((cap + 2) / 3);
    cap = 3ull * f->block_len;
    f->fp = alloc64(cap * (size_t)(bits / 8));
    uint32_t *count = calloc(cap, sizeof *count);
    uint64_t *mask = calloc(cap, sizeof *mask);
    uint32_t *queue = malloc(cap * sizeof *queue);
    uint64_t *st_h = malloc((n ? n : 1) * sizeof *st_h);
    uint32_t *st_s = malloc((n ? n : 1) * sizeof *st_s);
    int rc = 1;
    if (!f->fp || !count || !mask || !queue || !st_h || !st_s)
        goto out;
    rc = 2;
    for (int attempt = 0; attempt < 100; attempt++) {
        f->seed = hash64(seed, (uint64_t)attempt);
        memset(count, 0, cap * sizeof *count);
        memset(mask, 0, cap * sizeof *mask);
        for (size_t i = 0; i < n; i++) {
            uint64_t h = hash64(keys[i], f->seed);
            uint32_t s[3];
            xor_slots(h, f->block_len, s);
            for (int j = 0; j < 3; j++) {
                count[s[j]]++;
                mask[s[j]] ^= h;
            }
        }
        size_t qn = 0, sn = 0;
        for (uint32_t i = 0; i < cap; i++)
            if (count[i] == 1)
                queue[qn++] = i;
        while (qn) {
            uint32_t slot = queue[--qn];
            if (count[slot] != 1)
                continue;
            uint64_t h = mask[slot];
            st_h[sn] = h;
            st_s[sn++] = slot;
            uint32_t s[3];
            xor_slots(h, f->block_len, s);
            for (int j = 0; j < 3; j++) {
                count[s[j]]--;
                mask[s[j]] ^= h;
                if (count[s[j]] == 1)
                    queue[qn++] = s[j];
            }
        }
        if (sn == n) {
            memset(f->fp, 0, cap * (size_t)(bits / 8));
            while (sn--) {
                uint64_t h = st_h[sn];
                uint32_t s[3];
                xor_slots(h, f->block_len, s);
                uint32_t v = xor_fp(h, bits);
                for (int j = 0; j < 3; j++)
                    if (s[j] != st_s[sn]) {
#ifdef MUTANT_XOR_ASSIGN
                        if (j == 2)
                            continue;
#endif
                        v ^= xget(f, s[j]);
                    }
                xset(f, st_s[sn], v);
            }
            rc = 0;
            break;
        }
        f->retries++;
    }
out:
    free(count);
    free(mask);
    free(queue);
    free(st_h);
    free(st_s);
    if (rc)
        xor_free(f);
    return rc;
}

void xor_free(xorf *f)
{
    if (f->fp)
        free64(f->fp);
    f->fp = NULL;
}

int xor_contains(const xorf *f, uint64_t key)
{
    uint64_t h = hash64(key, f->seed);
    uint32_t s[3];
    xor_slots(h, f->block_len, s);
    return xor_fp(h, f->bits) == (xget(f, s[0]) ^ xget(f, s[1]) ^ xget(f, s[2]));
}

size_t xor_bytes(const xorf *f) { return 3ull * f->block_len * (size_t)(f->bits / 8); }

/* ---------------- cuckoo filter ---------------- */

static inline uint64_t bucket_read(const cuckoo *f, uint64_t b)
{
    uint64_t v;
    memcpy(&v, f->table + b * (uint64_t)f->bits / 2, 8);
    return f->bits == 16 ? v : v & ((1ull << (f->bits * CUCKOO_SLOTS)) - 1);
}

static inline void bucket_write(cuckoo *f, uint64_t b, uint64_t v)
{
    uint8_t *p = f->table + b * (uint64_t)f->bits / 2;
    if (f->bits == 16) {
        memcpy(p, &v, 8);
    } else {
        uint64_t old;
        memcpy(&old, p, 8);
        uint64_t m = (1ull << (f->bits * CUCKOO_SLOTS)) - 1;
        old = (old & ~m) | (v & m);
        memcpy(p, &old, 8);
    }
}

static inline uint32_t slot_get(uint64_t v, int s, int bits)
{
    return (uint32_t)(v >> (s * bits)) & ((1u << bits) - 1u);
}

static inline uint64_t slot_set(uint64_t v, int s, int bits, uint32_t fp)
{
    uint64_t m = (uint64_t)((1u << bits) - 1u) << (s * bits);
#ifdef MUTANT_FP_LOST_BIT
    fp &= (1u << (bits - 1)) - 1u;
#endif
    return (v & ~m) | ((uint64_t)fp << (s * bits));
}

static inline uint32_t cfp(const cuckoo *f, uint64_t h)
{
    uint32_t fp = (uint32_t)(h >> 32) & ((1u << f->bits) - 1u);
    return fp ? fp : 1u; /* 0 marks an empty slot */
}

static inline uint64_t calt(const cuckoo *f, uint64_t i, uint32_t fp)
{
#ifdef MUTANT_CUCKOO_ALT
    return (i + hash64(fp, f->seed ^ 0xA17)) & (f->nbuckets - 1);
#else
    return (i ^ hash64(fp, f->seed ^ 0xA17)) & (f->nbuckets - 1);
#endif
}

int cuckoo_init(cuckoo *f, size_t capacity, int bits, uint64_t seed)
{
    memset(f, 0, sizeof *f);
    if (bits != 8 && bits != 12 && bits != 16)
        return 1;
    uint64_t nb = 1;
    while (nb * CUCKOO_SLOTS < capacity)
        nb <<= 1;
    f->nbuckets = nb;
    f->bits = bits;
    f->seed = seed;
    f->rng = seed ^ 0x5DEECE66Dull;
    f->table = alloc64(nb * (uint64_t)bits / 2 + 8);
    return f->table ? 0 : 1;
}

void cuckoo_free(cuckoo *f)
{
    if (f->table)
        free64(f->table);
    f->table = NULL;
}

static int try_put(cuckoo *f, uint64_t b, uint32_t fp)
{
    uint64_t v = bucket_read(f, b);
    for (int s = 0; s < CUCKOO_SLOTS; s++)
        if (!slot_get(v, s, f->bits)) {
            bucket_write(f, b, slot_set(v, s, f->bits, fp));
            return 1;
        }
    return 0;
}

static uint64_t crand(cuckoo *f)
{
    f->rng ^= f->rng << 13;
    f->rng ^= f->rng >> 7;
    f->rng ^= f->rng << 17;
    return f->rng;
}

/* place fp starting at bucket i (or its alternate), evicting as needed;
 * if it fails, the last homeless fingerprint becomes the victim */
static void place(cuckoo *f, uint64_t i, uint32_t fp)
{
    if (try_put(f, i, fp) || try_put(f, calt(f, i, fp), fp))
        return;
    uint64_t b = crand(f) & 1 ? calt(f, i, fp) : i;
    for (int n = 0; n < CUCKOO_MAX_KICKS; n++) {
        int s = (int)(crand(f) % CUCKOO_SLOTS);
        uint64_t v = bucket_read(f, b);
        uint32_t out = slot_get(v, s, f->bits);
        bucket_write(f, b, slot_set(v, s, f->bits, fp));
        fp = out;
        f->kicks++;
        b = calt(f, b, fp);
        if (try_put(f, b, fp))
            return;
    }
    f->has_victim = 1;
    f->victim_bucket = b;
    f->victim_fp = fp;
}

int cuckoo_add(cuckoo *f, uint64_t key)
{
    if (f->has_victim)
        return 1;
    uint64_t h = hash64(key, f->seed);
    place(f, h & (f->nbuckets - 1), cfp(f, h));
    f->count++;
    return 0;
}

static int bucket_has(const cuckoo *f, uint64_t b, uint32_t fp)
{
    uint64_t v = bucket_read(f, b);
    for (int s = 0; s < CUCKOO_SLOTS; s++)
        if (slot_get(v, s, f->bits) == fp)
            return 1;
    return 0;
}

int cuckoo_contains(const cuckoo *f, uint64_t key)
{
    uint64_t h = hash64(key, f->seed);
    uint32_t fp = cfp(f, h);
    uint64_t i1 = h & (f->nbuckets - 1), i2 = calt(f, i1, fp);
    if (bucket_has(f, i1, fp) || bucket_has(f, i2, fp))
        return 1;
    return f->has_victim && f->victim_fp == fp && (f->victim_bucket == i1 || f->victim_bucket == i2);
}

static int bucket_del(cuckoo *f, uint64_t b, uint32_t fp)
{
    uint64_t v = bucket_read(f, b);
    for (int s = 0; s < CUCKOO_SLOTS; s++)
        if (slot_get(v, s, f->bits) == fp) {
            bucket_write(f, b, slot_set(v, s, f->bits, 0));
            return 1;
        }
    return 0;
}

int cuckoo_remove(cuckoo *f, uint64_t key)
{
    uint64_t h = hash64(key, f->seed);
    uint32_t fp = cfp(f, h);
    uint64_t i1 = h & (f->nbuckets - 1), i2 = calt(f, i1, fp);
    int found = bucket_del(f, i1, fp) || bucket_del(f, i2, fp);
    if (!found && f->has_victim && f->victim_fp == fp &&
        (f->victim_bucket == i1 || f->victim_bucket == i2)) {
        f->has_victim = 0;
        f->count--;
        return 1;
    }
    if (!found)
        return 0;
    f->count--;
    if (f->has_victim) { /* a slot is free now: give the victim a home */
        f->has_victim = 0;
        place(f, f->victim_bucket, f->victim_fp);
    }
    return 1;
}

size_t cuckoo_bytes(const cuckoo *f) { return (size_t)(f->nbuckets * (uint64_t)f->bits / 2); }

double cuckoo_load(const cuckoo *f) { return (double)f->count / (double)(f->nbuckets * CUCKOO_SLOTS); }
