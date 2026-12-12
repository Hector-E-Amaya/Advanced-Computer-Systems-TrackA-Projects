/*
 * test_win.c - Windows tests for plat_win.c. Usage: test_win ENV_TXT
 * ENV_TXT is the committed capture (A1-os-cpu-features/data/raw/env.txt); the
 * topology read here must match its "core K: ... logical=0:a,0:b" lines.
 * Prints one line per check and "test_win: N/N passed"; exit 1 on any
 * failure. Mutants MUTANT_WRONG_SIBLING, MUTANT_NO_AFFINITY and
 * MUTANT_FALLBACK must fail here.
 */
#define WIN32_LEAN_AND_MEAN
#include "../src/plat.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass, g_total;
static volatile uint64_t g_spin_sink;

static void check(int ok, const char *name)
{
    g_total++;
    g_pass += ok != 0;
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, ok ? "" : " | last error: ",
           ok ? "" : plat_last_error());
    fflush(stdout);
}

/* env.txt core lines: env_core[cpu] = core number, env_n = CPUs listed */
static int env_core[PLAT_MAX_CPUS], env_n, env_cores;

static int read_env(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 1;
    char line[512];
    for (int i = 0; i < PLAT_MAX_CPUS; i++) env_core[i] = -1;
    while (fgets(line, sizeof line, f)) {
        int core;
        if (sscanf(line, "core %d:", &core) != 1) continue;
        char *l = strstr(line, "logical=");
        if (!l) continue;
        env_cores++;
        for (char *tok = strtok(l + 8, ",\r\n"); tok; tok = strtok(NULL, ",\r\n")) {
            int grp, cpu;
            if (sscanf(tok, "%d:%d", &grp, &cpu) == 2 && grp == 0 && cpu >= 0 &&
                cpu < PLAT_MAX_CPUS) {
                env_core[cpu] = core;
                env_n++;
            }
        }
    }
    fclose(f);
    return env_n == 0;
}

static void test_topology(void)
{
    plat_topology t;
    check(plat_topology_read(&t) == 0, "topology: read");
    check(t.n_cpus == env_n && t.n_cores == env_cores, "topology: CPU and core counts match env.txt");
    int consistent = 1, matches = 1;
    for (int c = 0; c < t.n_cpus; c++) {
        int s = t.sibling_of[c];
        if (s >= 0 && (s == c || t.sibling_of[s] != c || t.core_of[s] != t.core_of[c]))
            consistent = 0;
        for (int d = 0; d < t.n_cpus; d++) {
            int same_plat = t.core_of[c] == t.core_of[d];
            int same_env = env_core[c] >= 0 && env_core[c] == env_core[d];
            if (same_plat != same_env) matches = 0;
            if (d != c && same_plat && s != d) consistent = 0;
        }
    }
    check(consistent, "topology: siblings are symmetric and on the same core");
    check(matches, "topology: every pair of CPUs shares a core here iff it does in env.txt");
    int o = plat_other_core_cpu(&t, 2);
    check(o >= 0 && t.core_of[o] != t.core_of[2] && t.core_of[o] != t.core_of[0],
          "topology: other-core CPU for vcpu 2 avoids its core and CPU 0's core");
}

static void test_pinning(void)
{
    plat_topology t;
    plat_topology_read(&t);
    for (int cpu = 0; cpu < t.n_cpus; cpu++) {
        if (t.core_of[cpu] == t.core_of[0]) continue; /* rule 4: not used */
        char name[96];
        int ok = plat_pin_current_thread(cpu) == 0;
        int stays = ok;
        for (int i = 0; i < 20000 && stays; i++) {
            if (i % 1000 == 0) Sleep(0);
            stays = plat_current_cpu() == cpu;
        }
        snprintf(name, sizeof name, "pin: CPU %d read back and 20000 samples on CPU %d", cpu, cpu);
        check(ok && stays, name);
    }
    check(plat_pin_current_thread(PLAT_MAX_CPUS) != 0, "pin: out-of-range CPU is refused");
}

static void test_memory(void)
{
    void *p;
    size_t sz;
    int ok = plat_alloc(3u << 20, PAGE_2M, &p, &sz) == 0;
    check(ok, "large pages: 3 MiB request allocated (needs Lock pages in memory)");
    if (ok) {
        check(sz == 4u << 20, "large pages: size rounded up to 4 MiB");
        check(((uintptr_t)p & ((2u << 20) - 1)) == 0, "large pages: buffer is 2 MiB aligned");
        check(plat_verify_pages(p, sz, 1) == 0, "large pages: independent re-check, every page large");
        check(plat_verify_pages(p, sz, 0) != 0, "large pages: verifier refuses to call them 4 KiB");
        plat_free(p);
    }
    ok = plat_alloc(1u << 20, PAGE_4K, &p, &sz) == 0;
    check(ok && sz == 1u << 20, "4 KiB pages: 1 MiB allocated");
    if (ok) {
        check(plat_verify_pages(p, sz, 0) == 0, "4 KiB pages: every page valid and small");
        check(plat_verify_pages(p, sz, 1) != 0, "4 KiB pages: verifier rejects them as large pages");
        plat_free(p);
    }
    check(plat_alloc(0, PAGE_4K, &p, &sz) != 0 && p == NULL, "alloc: size 0 is refused");
    check(plat_avail_phys() > 0, "available physical memory is readable");
}

static void test_timer_and_busy(void)
{
    uint64_t hz = plat_tick_hz(), a = plat_ticks();
    Sleep(100);
    uint64_t b = plat_ticks();
    double ms = (double)(b - a) * 1000.0 / (double)hz;
    check(hz > 0 && ms > 80.0 && ms < 400.0, "timer: 100 ms sleep measures 80-400 ms");

    plat_topology t;
    plat_topology_read(&t);
    plat_pin_current_thread(2);
    uint64_t i0[PLAT_MAX_CPUS], t0[PLAT_MAX_CPUS], i1[PLAT_MAX_CPUS], t1[PLAT_MAX_CPUS];
    int ok = plat_cpu_times(t.n_cpus, i0, t0) == 0;
    uint64_t end = plat_ticks() + hz / 5; /* spin 200 ms on CPU 2 */
    volatile uint64_t x = 0;
    while (plat_ticks() < end) x = x + 1;
    g_spin_sink = x; /* consumed: gcc 16 flags a set-but-unused volatile */
    ok = ok && plat_cpu_times(t.n_cpus, i1, t1) == 0;
    double busy = ok && t1[2] > t0[2] ? 1.0 - (double)(i1[2] - i0[2]) / (double)(t1[2] - t0[2]) : 0;
    char name[96];
    snprintf(name, sizeof name, "per-CPU times: CPU 2 busy while spinning (measured %.2f, need >= 0.90)", busy);
    check(ok && busy >= 0.90, name);
    check(plat_cpu_times(0, i0, t0) != 0, "per-CPU times: n = 0 is refused");
}

int main(int argc, char **argv)
{
    if (argc != 2 || read_env(argv[1])) {
        fprintf(stderr, "usage: test_win ENV_TXT (with core lines)\n");
        return 2;
    }
    test_topology();
    test_pinning();
    test_memory();
    test_timer_and_busy();
    printf("test_win: %d/%d passed\n", g_pass, g_total);
    return g_pass == g_total ? 0 : 1;
}
