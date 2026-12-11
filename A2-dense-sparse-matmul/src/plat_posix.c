/* plat_posix.c - Linux implementation of plat.h, so the portable tests and
 * the kernels can be checked off the laptop. Not used for measurements.
 * MUTANT_NO_AFFINITY is the same compile-time fault as on Windows. */
#define _GNU_SOURCE
#include "plat.h"

#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static char g_err[256];

const char *plat_last_error(void) { return g_err; }

uint64_t plat_ticks(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

uint64_t plat_tick_hz(void) { return 1000000000ull; }

int plat_topology_read(plat_topology *t)
{
    memset(t, 0, sizeof *t);
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n < 1 || n > PLAT_MAX_CPUS) {
        snprintf(g_err, sizeof g_err, "%ld CPUs not supported", n);
        return 1;
    }
    t->n_cpus = (int)n;
    /* core ids from sysfs when present; otherwise one core per CPU */
    int ids[PLAT_MAX_CPUS];
    for (int c = 0; c < n; c++) {
        char p[128];
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/topology/core_id", c);
        FILE *f = fopen(p, "r");
        ids[c] = c;
        if (f) {
            if (fscanf(f, "%d", &ids[c]) != 1)
                ids[c] = c;
            fclose(f);
        }
        t->sibling_of[c] = -1;
    }
    int ncore = 0, map[PLAT_MAX_CPUS];
    for (int c = 0; c < n; c++) {
        int found = -1;
        for (int d = 0; d < c; d++)
            if (ids[d] == ids[c]) {
                found = t->core_of[d];
                t->sibling_of[c] = d;
                t->sibling_of[d] = c;
            }
        t->core_of[c] = found >= 0 ? found : ncore;
        if (found < 0)
            map[ncore++] = c;
    }
    (void)map;
    t->n_cores = ncore;
    return 0;
}

int plat_pin_current_thread(int cpu)
{
    cpu_set_t want;
    CPU_ZERO(&want);
    CPU_SET(cpu, &want);
#ifndef MUTANT_NO_AFFINITY
    if (pthread_setaffinity_np(pthread_self(), sizeof want, &want)) {
        snprintf(g_err, sizeof g_err, "pthread_setaffinity_np(%d) failed", cpu);
        return 1;
    }
#endif
    cpu_set_t now;
    if (pthread_getaffinity_np(pthread_self(), sizeof now, &now) || !CPU_EQUAL(&now, &want)) {
        snprintf(g_err, sizeof g_err, "affinity read back differs from cpu %d", cpu);
        return 1;
    }
    sched_yield();
    return 0;
}

int plat_current_cpu(void) { return sched_getcpu(); }

int plat_cpu_times(int n, uint64_t *idle, uint64_t *total)
{
    FILE *f = fopen("/proc/stat", "r");
    if (!f) {
        snprintf(g_err, sizeof g_err, "cannot open /proc/stat");
        return 1;
    }
    char line[512];
    int got = 0;
    while (got < n && fgets(line, sizeof line, f)) {
        int c;
        unsigned long long v[8] = {0};
        if (sscanf(line, "cpu%d %llu %llu %llu %llu %llu %llu %llu %llu", &c, &v[0], &v[1], &v[2],
                   &v[3], &v[4], &v[5], &v[6], &v[7]) == 9 && c >= 0 && c < n) {
            idle[c] = v[3] + v[4];
            total[c] = v[0] + v[1] + v[2] + v[3] + v[4] + v[5] + v[6] + v[7];
            got++;
        }
    }
    fclose(f);
    if (got < n) {
        snprintf(g_err, sizeof g_err, "/proc/stat had %d of %d CPUs", got, n);
        return 1;
    }
    return 0;
}

uint64_t plat_avail_phys(void)
{
    long pages = sysconf(_SC_AVPHYS_PAGES), sz = sysconf(_SC_PAGESIZE);
    return pages > 0 && sz > 0 ? (uint64_t)pages * (uint64_t)sz : 0;
}

struct plat_thread {
    pthread_t t;
    void (*fn)(void *);
    void *arg;
};

static void *thread_main(void *p)
{
    plat_thread *t = p;
    t->fn(t->arg);
    return NULL;
}

int plat_thread_start(plat_thread **out, void (*fn)(void *), void *arg)
{
    plat_thread *t = calloc(1, sizeof *t);
    if (!t) {
        snprintf(g_err, sizeof g_err, "calloc failed");
        return 1;
    }
    t->fn = fn;
    t->arg = arg;
    if (pthread_create(&t->t, NULL, thread_main, t)) {
        free(t);
        snprintf(g_err, sizeof g_err, "pthread_create failed");
        return 1;
    }
    *out = t;
    return 0;
}

void plat_thread_join(plat_thread *t)
{
    if (!t)
        return;
    pthread_join(t->t, NULL);
    free(t);
}

void plat_yield(void) { sched_yield(); }
