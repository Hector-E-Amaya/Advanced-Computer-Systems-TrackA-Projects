/*
 * chase.h - pointer-chase layouts for A1 (portable C, no OS calls).
 *
 * A chase is one random cycle through n nodes. Each node sits at the start
 * of its own 64-byte cache line: { next pointer, mark word }.
 *
 * Layouts (see reports/HYPOTHESES.md, E2a and E2b):
 *   CHASE_ONE_PER_PAGE  node i is in page i, at line slot (17*i) mod S,
 *                       S = min(page_size, 64 KiB) / 64. 17 is odd, so the
 *                       slots are a permutation: lines spread evenly over
 *                       L1 sets (address bits 6-11) and, for 2 MiB pages,
 *                       over bits 6-15 too.
 *   CHASE_PACKED        node i is line i of one contiguous buffer: the
 *                       E2a control (same n lines, same order, one page).
 *   For E2b (all lines of W bytes) use CHASE_PACKED with n = W / 64.
 *
 * The visiting order depends only on (n, seed), never on the layout, so a
 * test and its control visit "the same lines in the same order".
 */
#ifndef A1_CHASE_H
#define A1_CHASE_H

#include <stddef.h>
#include <stdint.h>

#define CHASE_LINE 64u

typedef enum { CHASE_ONE_PER_PAGE = 1, CHASE_PACKED = 2 } chase_kind;

typedef struct {
    chase_kind kind;
    size_t page_size; /* used by CHASE_ONE_PER_PAGE only */
} chase_layout;

typedef struct node {
    struct node *next;
    uint64_t mark;
} node;

/* splitmix64 step: deterministic, seedable. */
uint64_t chase_rng(uint64_t *state);

/* Byte offset of node i in the buffer. */
size_t chase_offset(chase_layout L, size_t i);

/* Buffer bytes needed for n nodes. */
size_t chase_bytes(chase_layout L, size_t n);

/* order[k] = node index visited k-th; a uniform random permutation. */
void chase_order(uint32_t *order, size_t n, uint64_t seed);

/* Link n nodes in base as one cycle in random order. Returns the first
 * node, or NULL if n is 0 or a scratch allocation fails. */
node *chase_build(void *base, chase_layout L, size_t n, uint64_t seed);

/* Check the cycle from start: exactly n distinct nodes, then back to
 * start. Returns 0 if correct, -1 if it returns early (short cycle),
 * -2 if a node repeats before returning, -3 if it does not return after
 * n steps. Leaves all marks cleared. */
int chase_verify(node *start, size_t n);

/* Follow the chain for steps steps; returns the final node so the work
 * cannot be optimized away. */
node *chase_run(node *start, uint64_t steps);

/* L1 set spread of the layout: counts nodes per 64 sets (address bits
 * 6-11 of the offset). Writes max and min counts. */
void chase_l1_spread(chase_layout L, size_t n, size_t *max, size_t *min);

#endif
