/*
 * test_chase.c - portable tests for chase.c and kernels.c (any OS).
 * Prints one line per check and "test_chase: N/N passed"; exit 1 on any
 * failure. Mutants MUTANT_POW2_STRIDE and MUTANT_TWO_CYCLE must fail here.
 */
#include "../src/chase.h"
#include "../src/kernels.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass, g_total;

static void check(int ok, const char *name)
{
    g_total++;
    g_pass += ok != 0;
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
}

#define KIB ((size_t)1024)
#define MIB ((size_t)1024 * 1024)

/* Zeroed buffer for n nodes (malloc alignment is enough for these
 * logic tests; the runner uses page-aligned VirtualAlloc memory). */
static void *alloc_layout(chase_layout L, size_t n)
{
    return calloc(1, chase_bytes(L, n));
}

/* Index of the node at address a, or (size_t)-1. */
static size_t index_of(chase_layout L, size_t n, const char *base, const node *a)
{
    size_t off = (size_t)((const char *)a - base);
    size_t i = L.kind == CHASE_PACKED ? off / CHASE_LINE : off / L.page_size;
    return i < n && chase_offset(L, i) == off ? i : (size_t)-1;
}

static void test_order(void)
{
    enum { N = 1000 };
    static uint32_t a[N], b[N], c[N];
    unsigned char seen[N];
    chase_order(a, N, 42);
    chase_order(b, N, 42);
    chase_order(c, N, 43);
    memset(seen, 0, sizeof seen);
    int perm = 1;
    for (int i = 0; i < N; i++) {
        if (a[i] >= N || seen[a[i]]) perm = 0;
        else seen[a[i]] = 1;
    }
    check(perm, "chase_order is a permutation of 0..n-1");
    check(memcmp(a, b, sizeof a) == 0, "chase_order is deterministic for one seed");
    check(memcmp(a, c, sizeof a) != 0, "chase_order differs between seeds");
    int fixed = 0;
    for (int i = 0; i < N; i++) fixed += a[i] == (uint32_t)i;
    check(fixed < 10, "chase_order is not close to the identity (fixed points < 10 of 1000)");
}

static void test_offsets(void)
{
    chase_layout p4 = {CHASE_ONE_PER_PAGE, 4 * KIB}, p2 = {CHASE_ONE_PER_PAGE, 2 * MIB};
    chase_layout pk = {CHASE_PACKED, 0};
    int ok = 1;
    for (size_t i = 0; i < 8192; i++) {
        size_t o = chase_offset(p4, i);
        if (o / (4 * KIB) != i || o % CHASE_LINE || o + CHASE_LINE > chase_bytes(p4, 8192)) ok = 0;
    }
    check(ok, "4K one-per-page: node i in page i, line aligned, inside buffer");
    ok = 1;
    for (size_t i = 0; i < 64; i++) {
        size_t o = chase_offset(p2, i);
        if (o / (2 * MIB) != i || o % CHASE_LINE || o + CHASE_LINE > chase_bytes(p2, 64)) ok = 0;
    }
    check(ok, "2M one-per-page: node i in page i, line aligned, inside buffer");
    check(chase_offset(pk, 5) == 5 * CHASE_LINE && chase_bytes(pk, 7) == 7 * CHASE_LINE,
          "packed: node i at line i, n lines");

    /* slots are a permutation within each run of S consecutive pages */
    unsigned char seen[1024];
    memset(seen, 0, 64);
    ok = 1;
    for (size_t i = 0; i < 64; i++) {
        size_t s = (chase_offset(p4, i) % (4 * KIB)) / CHASE_LINE;
        if (seen[s]++) ok = 0;
    }
    check(ok, "4K: 64 consecutive pages use 64 distinct line slots");
    memset(seen, 0, sizeof seen);
    ok = 1;
    for (size_t i = 0; i < 1024; i++) {
        size_t s = (chase_offset(p2, i) % (2 * MIB)) / CHASE_LINE;
        if (s >= 1024 || seen[s]++) ok = 0;
    }
    check(ok, "2M: 1024 consecutive pages use 1024 distinct slots in the first 64 KiB");

    size_t mx, mn;
    chase_l1_spread(p4, 64, &mx, &mn);
    check(mx == 1 && mn == 1, "4K N=64: exactly one node per L1 set");
    chase_l1_spread(p4, 8192, &mx, &mn);
    check(mx == 128 && mn == 128, "4K N=8192: 128 nodes per L1 set (even spread)");
    chase_l1_spread(p4, 48, &mx, &mn);
    check(mx - mn <= 1, "4K N=48: L1 sets differ by at most 1 node");
    chase_l1_spread(p2, 64, &mx, &mn);
    check(mx == 1 && mn == 1, "2M N=64: exactly one node per L1 set");
}

/* Build, verify, and walk one full lap counting distinct nodes. */
static int lap_ok(chase_layout L, size_t n, uint64_t seed)
{
    char *base = alloc_layout(L, n);
    if (!base) return 0;
    node *s = chase_build(base, L, n, seed);
    int ok = s && chase_verify(s, n) == 0;
    /* independent check, without chase_verify: n steps return to start,
     * and every node index appears once */
    if (ok) {
        unsigned char *seen = calloc(n, 1);
        node *p = s;
        for (size_t k = 0; k < n && ok; k++) {
            size_t i = index_of(L, n, base, p);
            if (i == (size_t)-1 || seen[i]++) ok = 0;
            p = p->next;
        }
        ok = ok && p == s;
        for (size_t i = 0; ok && i < n; i++) ok = seen[i] == 1;
        free(seen);
        /* marks were cleared */
        for (size_t i = 0; ok && i < n; i++)
            ok = ((node *)(base + chase_offset(L, i)))->mark == 0;
    }
    free(base);
    return ok;
}

static void test_cycles(void)
{
    chase_layout p4 = {CHASE_ONE_PER_PAGE, 4 * KIB}, p2 = {CHASE_ONE_PER_PAGE, 2 * MIB};
    chase_layout pk = {CHASE_PACKED, 0};
    int ok = 1;
    for (size_t n = 1; n <= 300 && ok; n++)
        for (uint64_t seed = 1; seed <= 3 && ok; seed++)
            ok = lap_ok(pk, n, seed) && lap_ok(p4, n, seed);
    check(ok, "one cycle through all n nodes, n = 1..300, 3 seeds, packed and 4K");
    check(lap_ok(p4, 8192, 7) && lap_ok(pk, 8192, 7), "one cycle at n = 8192 (4K and packed)");
    check(lap_ok(p2, 64, 7), "one cycle at n = 64 (2M one-per-page)");
    check(lap_ok(pk, 2 * MIB, 9), "one cycle at n = 2097152 (packed 128 MiB, E2b)");
    check(chase_build(NULL, pk, 0, 1) == NULL, "n = 0 builds nothing");
}

static void test_same_order(void)
{
    /* the test (one per page) and its control (packed) visit the same node
     * indices in the same order */
    chase_layout p4 = {CHASE_ONE_PER_PAGE, 4 * KIB}, pk = {CHASE_PACKED, 0};
    size_t n = 1536;
    char *a = alloc_layout(p4, n), *b = alloc_layout(pk, n);
    node *sa = chase_build(a, p4, n, 11), *sb = chase_build(b, pk, n, 11);
    int ok = a && b && sa && sb;
    for (size_t k = 0; ok && k < n; k++) {
        ok = index_of(p4, n, a, sa) == index_of(pk, n, b, sb);
        sa = sa->next;
        sb = sb->next;
    }
    check(ok, "test and packed control visit the same lines in the same order");
    free(a);
    free(b);
}

static void test_verify_detects(void)
{
    node v[5];
    memset(v, 0, sizeof v);
    /* short cycle: 3-cycle checked as n = 4 */
    v[0].next = &v[1]; v[1].next = &v[2]; v[2].next = &v[0];
    check(chase_verify(&v[0], 4) == -1, "verify: short cycle -> -1");
    check(v[0].mark == 0 && v[1].mark == 0 && v[2].mark == 0, "verify: marks cleared after -1");
    /* rho: 0 -> 1 -> 2 -> 3 -> 1, checked as n = 5 so the walk reaches the
     * repeat (with n = 4 it stops first and reports -3, also a failure) */
    v[2].next = &v[3]; v[3].next = &v[1];
    check(chase_verify(&v[0], 5) == -2, "verify: repeat before return -> -2");
    check(chase_verify(&v[0], 4) == -3, "verify: same rho checked as n = 4 -> -3");
    int clear = 1;
    for (int i = 0; i < 4; i++) clear &= v[i].mark == 0;
    check(clear, "verify: marks cleared after -2");
    /* 5-cycle checked as n = 4: does not return after 4 steps */
    v[3].next = &v[4]; v[4].next = &v[0];
    check(chase_verify(&v[0], 4) == -3, "verify: no return after n -> -3");
    check(chase_verify(&v[0], 5) == 0, "verify: correct 5-cycle -> 0");
}

static void test_run(void)
{
    chase_layout pk = {CHASE_PACKED, 0};
    size_t n = 1000;
    char *b = alloc_layout(pk, n);
    node *s = chase_build(b, pk, n, 3);
    check(chase_run(s, n) == s && chase_run(s, 7 * n) == s, "chase_run: n and 7n steps return to start");
    int ok = 1;
    for (uint64_t steps = 0; steps < 40 && ok; steps++) {
        node *p = s;
        for (uint64_t i = 0; i < steps; i++) p = p->next;
        ok = chase_run(s, steps) == p;
    }
    check(ok, "chase_run: k steps equals k single steps, k = 0..39 (unrolled tail)");
    free(b);
}

static void test_kernels(void)
{
    check(fma_tp(100000) == fma_tp(100000), "fma_tp deterministic");
    check(fma_lat(100000) == fma_lat(100000), "fma_lat deterministic");
    /* 40 lanes (10 vectors x 4) of acc*A+B from 0 converge to 1 */
    double t = fma_tp(50000000);
    check(t > 39.99 && t < 40.01, "fma_tp: 40 lanes converge to 1 (sum within 0.01 of 40)");
    double l = fma_lat(50000000);
    check(l > 3.999 && l < 4.001, "fma_lat: 4 lanes converge to 1 (sum within 0.001 of 4)");
    check(fma_tp(0) == 0.0 && fma_lat(0) == 0.0, "fma kernels: 0 iterations sum to 0");

    size_t n = 1000 + 7; /* not a multiple of 32: exercises the scalar tail */
    double *buf = malloc(n * sizeof *buf);
    for (size_t i = 0; i < n; i++) buf[i] = 1.0;
    check(stream_read(buf, n, 3) == 3.0 * (double)n, "stream_read: exact sum, 3 passes, tail");
    for (size_t i = 0; i < n; i++) buf[i] = (double)(i % 7);
    double want = 0;
    for (size_t i = 0; i < n; i++) want += buf[i];
    check(stream_read(buf, n, 1) == want, "stream_read: exact sum of 0..6 pattern");
    check(stream_read(buf, 0, 5) == 0.0, "stream_read: empty buffer");
    free(buf);
}

int main(void)
{
    test_order();
    test_offsets();
    test_cycles();
    test_same_order();
    test_verify_detects();
    test_run();
    test_kernels();
    printf("test_chase: %d/%d passed\n", g_pass, g_total);
    return g_pass == g_total ? 0 : 1;
}
