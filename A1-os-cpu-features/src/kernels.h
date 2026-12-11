/*
 * kernels.h - M1 victim and co-runner kernels (portable C + AVX2/FMA).
 *
 *   fma_tp      FMA throughput: 10 independent 256-bit accumulators,
 *               more than the 8 needed to cover a 4-cycle FMA latency on
 *               2 FMA ports, so one thread can saturate the FMA units (H1).
 *   fma_lat     FMA latency: one dependent 256-bit chain (H2).
 *   stream_read sum of a buffer with 8 independent 256-bit accumulators,
 *               bandwidth-bound for buffers far larger than the L3 (H4).
 * The DRAM pointer chase (H3) is chase_run() from chase.h.
 *
 * Each returns a value derived from all its work, so the compiler cannot
 * remove it. Values are deterministic for the same arguments.
 * One "iteration" of fma_tp is 10 FMAs, of fma_lat 1 FMA, and one pass of
 * stream_read reads the whole buffer once.
 */
#ifndef A1_KERNELS_H
#define A1_KERNELS_H

#include <stddef.h>
#include <stdint.h>

double fma_tp(uint64_t iters);
double fma_lat(uint64_t iters);
double stream_read(const double *buf, size_t n_doubles, uint64_t passes);

#endif
