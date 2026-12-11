/*
 * test_a3.c - the A3 Batch 1 tests: key sets, no false negatives ever, FPR
 * against each filter's model on an independent negative set (with a
 * binomial bound), bits per entry, XOR construction edge cases, cuckoo
 * fill/full/delete behavior and 12-bit packing.
 * Prints PASS/FAIL per check and "test_a3: P/T passed"; exit 1 on failure.
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/filters.h"
#include "../src/keys.h"

static int g_pass, g_total;
static void report(int ok, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static void report(int ok, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("%s ", ok ? "PASS" : "FAIL");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    g_total++;
    g_pass += ok;
}

static uint64_t *make_keys(size_t n, uint64_t seed, int neg)
{
    uint64_t *k = malloc((n ? n : 1) * sizeof *k);
    for (size_t i = 0; i < n; i++)
        k[i] = key_at(seed, i, neg);
    return k;
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/* measured FPR within the model: |fp - n p| <= 5 sqrt(n p (1-p)) + 0.05 n p */
static int fpr_ok(double fp, double n, double p)
{
    return fabs(fp - n * p) <= 5.0 * sqrt(n * p * (1 - p)) + 0.05 * n * p + 1.0;
}

static void test_keys(void)
{
    size_t n = 2000000;
    uint64_t *a = make_keys(n, 42, 0), *b = make_keys(n, 42, 1);
    int ok = 1;
    for (size_t i = 0; i < n; i++)
        ok &= !(a[i] >> 63) && (b[i] >> 63);
    qsort(a, n, sizeof *a, cmp_u64);
    for (size_t i = 1; i < n; i++)
        ok &= a[i] != a[i - 1];
    report(ok, "key sets: 2M positives distinct, every positive has bit 63 clear, every negative set");
    free(a);
    free(b);
}

static void test_bloom(void)
{
    double b;
    int k;
    bloom_params(0.01, &b, &k);
    report(b > 9.0 && b < 12.0 && k >= 5 && k <= 8,
           "bloom_params(1%%): %.2f bits/key, k = %d (standard Bloom would need 9.59, k = 7)", b, k);
    const double targets[] = {0.05, 0.01, 0.001};
    for (int t = 0; t < 3; t++) {
        bloom_params(targets[t], &b, &k);
        size_t n = 200000, q = 2000000;
        uint64_t *pos = make_keys(n, 7 + t, 0);
        bloom f;
        bloom_init(&f, n, b, k, 99);
        for (size_t i = 0; i < n; i++)
            bloom_add(&f, pos[i]);
        int fn = 0;
        for (size_t i = 0; i < n; i++)
            fn += !bloom_contains(&f, pos[i]);
        double fp = 0;
        for (size_t i = 0; i < q; i++)
            fp += bloom_contains(&f, key_at(7 + t, i, 1));
        double p = bloom_model_fpr(b, k);
        report(fn == 0 && fpr_ok(fp, (double)q, p),
               "bloom target %.3g: %.2f bits/key, k=%d: 0 false negatives (%d), FPR %.5f vs model %.5f "
               "(%.2f bytes per key stored)",
               targets[t], b, k, fn, fp / q, p, (double)bloom_bytes(&f) * 8 / n / 8);
        bloom_free(&f);
        free(pos);
    }
}

static void test_xor(void)
{
    const size_t sizes[] = {0, 1, 2, 3, 10, 1000, 300000};
    for (int bits = 8; bits <= 16; bits += 8) {
        int ok = 1, retries = 0;
        for (int s = 0; s < 7; s++) {
            uint64_t *pos = make_keys(sizes[s], 300 + s, 0);
            xorf f;
            if (xor_build(&f, pos, sizes[s], bits, 5)) {
                ok = 0;
                free(pos);
                continue;
            }
            retries += f.retries;
            for (size_t i = 0; i < sizes[s]; i++)
                ok &= xor_contains(&f, pos[i]);
            xor_free(&f);
            free(pos);
        }
        report(ok, "xor%d: builds for n = 0..300000 and finds every member (%d retries in total)", bits,
               retries);
        size_t n = 300000, q = bits == 8 ? 2000000 : 20000000;
        uint64_t *pos = make_keys(n, 77, 0);
        xorf f;
        xor_build(&f, pos, n, bits, 6);
        double fp = 0;
        for (size_t i = 0; i < q; i++)
            fp += xor_contains(&f, key_at(77, i, 1));
        double p = ldexp(1.0, -bits), bpe = (double)xor_bytes(&f) * 8 / n;
        report(fpr_ok(fp, (double)q, p) && bpe < 1.24 * bits + 0.01,
               "xor%d: FPR %.6f vs 2^-%d = %.6f on %zu negatives; %.3f bits per entry (1.23 x %d = %.2f)",
               bits, fp / q, bits, p, q, bpe, bits, 1.23 * bits);
        xor_free(&f);
        free(pos);
    }
    uint64_t dup[4] = {5, 6, 5, 7};
    xorf f;
    int rc = xor_build(&f, dup, 4, 8, 1);
    report(rc == 2, "xor build with a duplicate key fails cleanly (rc %d), not silently", rc);
}

static void test_cuckoo(void)
{
    for (int bits = 8; bits <= 16; bits += 4) {
        size_t cap = 1 << 18, n = (size_t)(0.95 * cap);
        cuckoo f;
        cuckoo_init(&f, cap, bits, 11);
        uint64_t *pos = make_keys(n, 500 + bits, 0);
        int full = 0;
        for (size_t i = 0; i < n; i++)
            full += cuckoo_add(&f, pos[i]) != 0;
        int fn = 0;
        for (size_t i = 0; i < n; i++)
            fn += !cuckoo_contains(&f, pos[i]);
        size_t q = 4000000;
        double fp = 0;
        for (size_t i = 0; i < q; i++)
            fp += cuckoo_contains(&f, key_at(500 + bits, i, 1));
        /* model: 2 buckets x 4 slots x load / (2^f - 1) */
        double p = 2.0 * CUCKOO_SLOTS * cuckoo_load(&f) / (double)((1u << bits) - 1);
        report(full == 0 && fn == 0 && fpr_ok(fp, (double)q, p),
               "cuckoo%d: 95%% load (%.4f), %llu evictions, 0 false negatives (%d), FPR %.6f vs model %.6f",
               bits, cuckoo_load(&f), (unsigned long long)f.kicks, fn, fp / q, p);

        /* delete every other key: the rest stay, the count is right, and
         * most deleted keys are gone (a few remain as false positives) */
        int del_ok = 1, still = 0;
        for (size_t i = 0; i < n; i += 2)
            del_ok &= cuckoo_remove(&f, pos[i]) == 1;
        for (size_t i = 1; i < n; i += 2)
            del_ok &= cuckoo_contains(&f, pos[i]);
        for (size_t i = 0; i < n; i += 2)
            still += cuckoo_contains(&f, pos[i]);
        del_ok &= f.count == n / 2;
        report(del_ok && still < 0.05 * (n / 2.0),
               "cuckoo%d: delete half: all kept keys found, count %llu, deleted keys still matching %d "
               "(false positives)",
               bits, (unsigned long long)f.count, still);

        /* fill until full: inserts stop with "full", nothing is lost */
        cuckoo g;
        cuckoo_init(&g, 4096, bits, 12);
        uint64_t *more = make_keys(8192, 900 + bits, 0);
        size_t added = 0;
        while (added < 8192 && cuckoo_add(&g, more[added]) == 0)
            added++;
        int lost = 0;
        for (size_t i = 0; i < added; i++)
            lost += !cuckoo_contains(&g, more[i]);
        report(added < 8192 && lost == 0 && cuckoo_load(&g) > 0.9,
               "cuckoo%d: filled until full at load %.3f: %zu keys in, none lost; then 'full' is returned",
               bits, cuckoo_load(&g), added);
        /* after a delete there is room again, and the victim gets a home */
        cuckoo_remove(&g, more[0]);
        int again = cuckoo_add(&g, more[added]) == 0;
        lost = 0;
        for (size_t i = 1; i <= added; i++)
            lost += !cuckoo_contains(&g, more[i]);
        report(again && lost == 0, "cuckoo%d: after one delete the full filter accepts a key again, none lost",
               bits);
        cuckoo_free(&g);
        cuckoo_free(&f);
        free(pos);
        free(more);
    }
    /* the delete hazard (filters.h contract): removing a key that was never
     * inserted can remove a member's fingerprint. Find such a pair and show
     * it, so the report can describe it with a real case. */
    cuckoo f;
    cuckoo_init(&f, 1 << 12, 8, 3);
    uint64_t *pos = make_keys(3000, 31, 0);
    for (int i = 0; i < 3000; i++)
        cuckoo_add(&f, pos[i]);
    long hits = 0, broke = 0;
    for (uint64_t i = 0; i < 200000 && !broke; i++) {
        uint64_t neg = key_at(31, i, 1);
        if (!cuckoo_contains(&f, neg))
            continue;
        hits++;
        cuckoo_remove(&f, neg);
        for (int j = 0; j < 3000; j++)
            broke += !cuckoo_contains(&f, pos[j]);
    }
    report(broke > 0, "cuckoo delete of a never-inserted key (a false positive) removed a member: %ld "
                      "member(s) lost after %ld such delete(s) (documented hazard)",
           broke, hits);
    cuckoo_free(&f);
    free(pos);
}

int main(void)
{
    test_keys();
    test_bloom();
    test_xor();
    test_cuckoo();
    printf("test_a3: %d/%d passed\n", g_pass, g_total);
    return g_pass == g_total ? 0 : 1;
}
