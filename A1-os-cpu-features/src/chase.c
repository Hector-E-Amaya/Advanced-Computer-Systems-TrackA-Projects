/* chase.c - see chase.h. Portable C11; mutants are compile-time flags used
 * only by tests/run_tests.sh to prove the tests catch these faults. */
#include "chase.h"

#include <stdlib.h>
#include <string.h>

uint64_t chase_rng(uint64_t *s)
{
    uint64_t z = (*s += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

static size_t slots_per_page(size_t page_size)
{
    size_t span = page_size < 65536 ? page_size : 65536;
    return span / CHASE_LINE;
}

size_t chase_offset(chase_layout L, size_t i)
{
    if (L.kind == CHASE_PACKED)
        return i * CHASE_LINE;
#ifdef MUTANT_POW2_STRIDE
    size_t slot = 0 * slots_per_page(L.page_size); /* all nodes in one L1 set */
#else
    size_t slot = (17u * i) % slots_per_page(L.page_size);
#endif
    return i * L.page_size + slot * CHASE_LINE;
}

size_t chase_bytes(chase_layout L, size_t n)
{
    return L.kind == CHASE_PACKED ? n * CHASE_LINE : n * L.page_size;
}

void chase_order(uint32_t *order, size_t n, uint64_t seed)
{
    uint64_t s = seed;
    for (size_t i = 0; i < n; i++)
        order[i] = (uint32_t)i;
    for (size_t i = n; i > 1; i--) { /* Fisher-Yates */
        size_t j = (size_t)(chase_rng(&s) % i);
        uint32_t t = order[i - 1];
        order[i - 1] = order[j];
        order[j] = t;
    }
}

node *chase_build(void *base, chase_layout L, size_t n, uint64_t seed)
{
    if (n == 0)
        return NULL;
    uint32_t *order = malloc(n * sizeof *order);
    if (!order)
        return NULL;
    chase_order(order, n, seed);
    char *b = base;
    for (size_t k = 0; k < n; k++) {
        size_t next_k = k + 1 == n ? 0 : k + 1;
#ifdef MUTANT_TWO_CYCLE
        /* close the first half on itself: two cycles instead of one */
        if (n >= 4 && k + 1 == n / 2)
            next_k = 0;
        else if (n >= 4 && k + 1 == n)
            next_k = n / 2;
#endif
        node *cur = (node *)(b + chase_offset(L, order[k]));
        cur->next = (node *)(b + chase_offset(L, order[next_k]));
        cur->mark = 0;
    }
    node *first = (node *)(b + chase_offset(L, order[0]));
    free(order);
    return first;
}

int chase_verify(node *start, size_t n)
{
    int rc = 0;
    node *p = start;
    size_t k = 0;
    for (; k < n; k++) {
        if (p->mark) { rc = -2; break; }
        p->mark = 1;
        p = p->next;
        if (p == start && k + 1 < n) { rc = -1; k++; break; }
    }
    if (rc == 0 && p != start)
        rc = -3;
    /* clear the marks we set: walk again for the same number of steps */
    node *q = start;
    for (size_t i = 0; i < k; i++) {
        q->mark = 0;
        q = q->next;
    }
    return rc;
}

node *chase_run(node *start, uint64_t steps)
{
    node *p = start;
    uint64_t i = 0;
    for (; i + 8 <= steps; i += 8) {
        p = p->next; p = p->next; p = p->next; p = p->next;
        p = p->next; p = p->next; p = p->next; p = p->next;
    }
    for (; i < steps; i++)
        p = p->next;
    return p;
}

void chase_l1_spread(chase_layout L, size_t n, size_t *max, size_t *min)
{
    size_t count[64];
    memset(count, 0, sizeof count);
    for (size_t i = 0; i < n; i++)
        count[(chase_offset(L, i) >> 6) & 63]++;
    size_t hi = 0, lo = (size_t)-1;
    for (int s = 0; s < 64; s++) {
        if (count[s] > hi) hi = count[s];
        if (count[s] < lo) lo = count[s];
    }
    *max = hi;
    *min = lo;
}
