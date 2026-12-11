/*
 * plat.h - the OS services A2 to A4 need (copied from A3, unchanged): timer, topology, pinning with read-back,
 * per-CPU busy time, free memory. plat_win.c (the measured platform) and
 * plat_posix.c (Linux, used to run the portable tests in CI-like settings).
 * Topology, pinning and busy time on Windows are A1's verified code
 * (A1-os-cpu-features/src/plat_win.c), without the large-page parts.
 *
 * Every function that can fail returns 0 on success and nonzero on failure;
 * plat_last_error() describes it.
 */
#ifndef A4_PLAT_H
#define A4_PLAT_H

#include <stddef.h>
#include <stdint.h>

#define PLAT_MAX_CPUS 64

typedef struct {
    int n_cpus;                    /* logical processors */
    int core_of[PLAT_MAX_CPUS];    /* physical core index of each CPU */
    int sibling_of[PLAT_MAX_CPUS]; /* the other CPU on the same core, or -1 */
    int n_cores;
} plat_topology;

const char *plat_last_error(void);
uint64_t plat_ticks(void);
uint64_t plat_tick_hz(void);
int plat_topology_read(plat_topology *t);
/* Pin the calling thread to one logical CPU and confirm by reading back. */
int plat_pin_current_thread(int cpu);
int plat_current_cpu(void);
/* Cumulative idle and total time of CPUs 0..n-1 (any unit, same for both). */
int plat_cpu_times(int n, uint64_t *idle, uint64_t *total);
uint64_t plat_avail_phys(void);
/* Start a thread running fn(arg); join it. */
typedef struct plat_thread plat_thread;
int plat_thread_start(plat_thread **t, void (*fn)(void *), void *arg);
void plat_thread_join(plat_thread *t);
/* Give up the rest of the time slice (used while waiting). */
void plat_yield(void);

#endif
