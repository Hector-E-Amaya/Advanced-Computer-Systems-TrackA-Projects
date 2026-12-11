/*
 * plat.h - the Windows services A1 needs: timer, topology, pinning,
 * verified memory allocation, free memory. Implemented in plat_win.c.
 *
 * Every function that can fail returns 0 on success and a nonzero code on
 * failure, and plat_last_error() describes the failure. Nothing falls back
 * silently: asking for 2 MiB pages either returns a buffer whose every page
 * is verified large, or fails.
 */
#ifndef A1_PLAT_H
#define A1_PLAT_H

#include <stddef.h>
#include <stdint.h>

#define PLAT_MAX_CPUS 64

typedef enum { PAGE_4K = 1, PAGE_2M = 2 } page_kind;

typedef struct {
    int n_cpus;                    /* logical processors in group 0 */
    int core_of[PLAT_MAX_CPUS];    /* physical core index of each CPU */
    int sibling_of[PLAT_MAX_CPUS]; /* the other CPU on the same core, or -1 */
    int n_cores;
} plat_topology;

const char *plat_last_error(void);

/* Timer: QPC ticks and their frequency. */
uint64_t plat_ticks(void);
uint64_t plat_tick_hz(void);

/* Topology from GetLogicalProcessorInformationEx (never assumed). */
int plat_topology_read(plat_topology *t);
/* A CPU on a different physical core from cpu, avoiding the core that holds
 * CPU 0 (left to Windows, rule 4). -1 if none. */
int plat_other_core_cpu(const plat_topology *t, int cpu);

/* Pin the calling thread to one logical CPU, then confirm it by reading the
 * affinity back. */
int plat_pin_current_thread(int cpu);
/* The logical CPU the calling thread is running on right now. */
int plat_current_cpu(void);

/* Allocate size bytes of committed, touched memory with the given page
 * size, then verify every page (plat_verify_pages). For PAGE_2M, size is
 * rounded up to a multiple of 2 MiB. */
int plat_alloc(size_t size, page_kind kind, void **out, size_t *out_size);
void plat_free(void *p);

/* Where 2 MiB pages come from: "shared pool NAME (M MiB)" when lp_holder
 * holds one, "VirtualAlloc(MEM_LARGE_PAGES)" otherwise, or "unusable: ..."
 * when a holder exists but cannot be mapped (then 2 MiB requests fail). */
const char *plat_large_source(void);

/* QueryWorkingSetEx on every page-size step of the buffer: every page must
 * be valid, and large exactly when expect_large is 1. */
int plat_verify_pages(void *p, size_t size, int expect_large);

/* Cumulative idle and total (kernel + user) time of logical CPUs 0..n-1,
 * in 100 ns units. Busy fraction over an interval = 1 - d_idle / d_total. */
int plat_cpu_times(int n, uint64_t *idle, uint64_t *total);

/* Available physical memory right now, in bytes. */
uint64_t plat_avail_phys(void);

#endif
