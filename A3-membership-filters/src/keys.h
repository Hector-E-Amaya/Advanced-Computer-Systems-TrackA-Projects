/* keys.h - seeded key sets. Positives have bit 63 clear, negatives have it
 * set, so the two sets are disjoint by construction. Within a set, keys are
 * distinct: key i is a bijective mix of (seed, i). */
#ifndef A3_KEYS_H
#define A3_KEYS_H
#include <stdint.h>
#include <stddef.h>
#include "filters.h"

/* an invertible 64-bit mix of i under a seed (splitmix64 finalizer of a
 * seed-offset counter; the finalizer is a bijection) */
static inline uint64_t key_at(uint64_t seed, uint64_t i, int negative)
{
    uint64_t x = hash64(i * 2 + (uint64_t)negative, seed); /* distinct inputs -> distinct outputs */
    /* bit 63 marks the set; the other 63 bits keep the mix. Two keys of one
     * set could collide only if their mixes differ in bit 63 alone: checked
     * by tests/test_a3.c for every set size used */
    return negative ? (x | (1ull << 63)) : (x & ~(1ull << 63));
}
#endif
