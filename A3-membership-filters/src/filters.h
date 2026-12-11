/*
 * filters.h - the three A3 filters, all my own code.
 *
 * Keys are 64-bit integers. Every filter hashes a key with hash64(key, seed)
 * (the splitmix64 finalizer of key + seed); no filter sees the raw key twice.
 *
 *   Blocked Bloom: 512-bit blocks, k bits per key inside one block.
 *   XOR filter:    static, 3-wise, 8- or 16-bit fingerprints (Graf & Lemire).
 *   Cuckoo filter: 4-slot buckets, 8/12/16-bit fingerprints packed tightly,
 *                  partial-key cuckoo hashing, a one-entry victim stash
 *                  (Fan et al.), delete supported.
 *
 * Contract common to all: after a key is added (and, for cuckoo, not
 * deleted), contains() returns 1 for it (no false negatives). A cuckoo
 * delete of a key that was never inserted is outside the contract: it can
 * remove another key's matching fingerprint (tested and reported).
 */
#ifndef A3_FILTERS_H
#define A3_FILTERS_H

#include <stddef.h>
#include <stdint.h>

static inline uint64_t hash64(uint64_t x, uint64_t seed)
{
    x += seed + 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

/* x * n / 2^32 without division: maps a 32-bit hash onto [0, n) */
static inline uint32_t reduce32(uint32_t x, uint32_t n) { return (uint32_t)(((uint64_t)x * n) >> 32); }

/* ---------------- blocked Bloom ---------------- */
typedef struct {
    uint64_t *bits;   /* nblocks * 8 words, 64-byte aligned */
    uint32_t nblocks;
    int k;
    uint64_t seed;
} bloom;

/* Bits per key and k for a target FPR, from the blocked-Bloom model
 * (Poisson load per block, standard Bloom FPR inside a block). */
void bloom_params(double target_fpr, double *bits_per_key, int *k);
/* Predicted FPR of a blocked Bloom filter with these parameters. */
double bloom_model_fpr(double bits_per_key, int k);
int bloom_init(bloom *f, size_t n, double bits_per_key, int k, uint64_t seed);
void bloom_free(bloom *f);
void bloom_add(bloom *f, uint64_t key);
int bloom_contains(const bloom *f, uint64_t key);
size_t bloom_bytes(const bloom *f);

/* ---------------- XOR filter ---------------- */
typedef struct {
    void *fp;         /* uint8_t or uint16_t, 3 * block_len entries */
    uint32_t block_len;
    int bits;         /* 8 or 16 */
    uint64_t seed;
    int retries;      /* construction attempts that failed before success */
} xorf;

/* Build over n distinct keys. 0 on success; 1 on allocation failure; 2 if
 * 100 seeds all failed (duplicate keys make peeling impossible). */
int xor_build(xorf *f, const uint64_t *keys, size_t n, int bits, uint64_t seed);
void xor_free(xorf *f);
int xor_contains(const xorf *f, uint64_t key);
size_t xor_bytes(const xorf *f);

/* ---------------- cuckoo filter ---------------- */
#define CUCKOO_SLOTS 4
#define CUCKOO_MAX_KICKS 500
typedef struct {
    uint8_t *table;   /* nbuckets * 4 * bits / 8 bytes, plus 8 bytes of padding */
    uint64_t nbuckets; /* a power of two */
    int bits;         /* 8, 12 or 16 */
    uint64_t seed;
    uint64_t count;   /* fingerprints stored, including the victim */
    int has_victim;
    uint64_t victim_bucket;
    uint32_t victim_fp;
    uint64_t kicks;   /* total evictions so far */
    uint64_t rng;
} cuckoo;

/* Room for `capacity` slots (rounded up to a power-of-two bucket count). */
int cuckoo_init(cuckoo *f, size_t capacity, int bits, uint64_t seed);
void cuckoo_free(cuckoo *f);
/* 0 inserted; 1 table full (the stash is occupied; nothing was stored,
 * nothing was lost). */
int cuckoo_add(cuckoo *f, uint64_t key);
int cuckoo_contains(const cuckoo *f, uint64_t key);
/* 1 if one copy of the key's fingerprint was removed, 0 if none found. */
int cuckoo_remove(cuckoo *f, uint64_t key);
size_t cuckoo_bytes(const cuckoo *f);
double cuckoo_load(const cuckoo *f);

#endif
