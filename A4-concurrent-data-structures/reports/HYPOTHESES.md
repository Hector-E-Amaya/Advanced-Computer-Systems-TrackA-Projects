# A4 hypotheses and fixed analysis rules

Committed before any laptop measurement (handoff rule 3), and not edited
after the sweep starts. A result that contradicts a hypothesis is
reported as it is, and the hypothesis stays as written.

What was known when this was written: the design in `OVERVIEW.md`, the
tests, and smoke runs of the runner in the Linux container (a 4-vCPU
Xeon VM, not the laptop). The smoke runs showed one thing that shaped H5.
A counter incremented with a plain load and store was not slower when
two threads shared its cache line, but the lock-prefixed (atomic)
version was 4.6x slower (AI-USE B4-1). The counter experiment therefore
measures both, and H5 predicts both. No other container number is used
below.

## Machine facts used

| Fact | Value | Source |
| --- | --- | --- |
| Cores | 4 cores, 8 threads; siblings {0,1} {2,3} {4,5} {6,7}; pool order 2, 4, 6, 0, then 3, 5, 7, 1 | env.txt (A1-A3) |
| Caches | L1d 48 KiB, L2 1.25 MiB per core; L3 8 MiB shared; 64-byte lines | env.txt |
| Table footprint (model) | n buckets x 8 B + n nodes x 24 B + stripes: about 0.3 MiB at 10^4 (inside one core's L2), 3.1 MiB at 10^5 (inside L3), 31 MiB at 10^6 (DRAM) | arithmetic |
| Lock | SRWLOCK: acquire and release are each one locked read-modify-write of the lock word; contended waiters spin briefly, then block | Microsoft documentation; the implementation is not public |
| Earlier measurements on this laptop | DRAM latency about 91 ns (A1 H3), 2 MiB-page chase; L3 bandwidth 51 GB/s (A2) | A1, A2 reports |

## Fixed rules

- **R1 (statistic).** The median over repetitions is the statistic.
  Speedup S(p) = median ns per operation at 1 thread / median at p
  threads, for the same workload, strategy and n.
- **R2 (repetitions).** 7 repetitions per point, all points shuffled
  in each round, and at least 100 ms per repetition. A point whose
  repetitions spread more than 10% gets one more set of 7 (A2 concern 8).
- **R3 (correctness gate).** After every repetition: the structural check,
  size = size before + inserts - erases, and no find returning another
  key's value. Any failure stops the run, and the run is not used.
- **R4 (background load, A2 R7 / A3 R9).** A repetition is flagged when
  a CPU outside the run is more than 10% busy. Every verdict is
  recomputed from unflagged repetitions; if it changes, it is marked
  load-sensitive. A point whose repetitions are all flagged is rerun once
  at the end, and the rerun replaces it whatever it shows. At 8 threads
  there is no CPU outside the run, so this cannot be tested, and that is
  stated.
- **R5 (Amdahl).** The serial fraction is estimated with the Karp-Flatt
  metric e(p) = (1/S(p) - 1/p) / (1 - 1/p) at p = 2 and 4, one thread per
  core. 8 threads (SMT) are not used for e, because two siblings are
  not two processors.
- **R6 (frequency).** The clock is not fixed on this laptop. Speedups
  therefore include any turbo drop as more cores become busy. If E7 runs,
  CPU_CLK_UNHALTED.THREAD / REF_TSC per run measures it (A1 rule 10).
- **R7 (counters).** E7 needs VTune, which needs elevation. Without E7,
  H10 is "not measured", never guessed.
- **R8 (where a bound is tested).** Every bound below is tested on the
  medians as stated, with no extra tolerance.

## Hypotheses

**H1 (E2, coarse lock does not scale).**
- Prediction: with one global lock, every operation's critical section
  is serialized, and the lock word moves between cores on every
  acquisition.
  - At n = 10^4 and 10^5, S(2) and S(4) are at most 1.0 for every
    workload (the handoff costs more than the work it protects).
  - At n = 10^6, S(4) is at most 1.3: the critical section holds the
    lock across DRAM misses.
- Falsifier: S(2) or S(4) above 1.1 at 10^4 or 10^5 for any workload, or
  S(4) above 1.5 at 10^6.

**H2 (E2, striping scales, and least where the data are cached).**
- Prediction: with 1024 stripes, two threads rarely want the same lock.
  But every operation, including a lookup, writes its stripe's lock
  word, and that line was usually last written by another core. At
  n = 10^4 the whole table sits in L2, so a 1-thread operation is short
  and this transfer dominates. At 10^6 each operation already waits for
  DRAM, so the transfer is a small addition.
  - S(4) is at least 2.5 for every workload at n = 10^6.
  - For lookup-only, S(4) at 10^4 is at most 2.5 and lower than S(4) at
    10^6.
- Falsifier: S(4) below 2.5 for any workload at 10^6, or lookup-only
  S(4) at 10^4 above 3.0, or not lower than at 10^6.

**H3 (E2, SMT).**
- Prediction: at n = 10^6 a second thread per core hides DRAM latency,
  so striped lookup-only gains at least 15% from 4 to 8 threads.
- Falsifier: the gain is below 5%.

**H4 (E3, a reader-writer lock is still one hot line).**
- Prediction: coarse_rw lets lookups hold the lock together. Taking it in
  shared mode still writes the lock word, though, so every lookup moves
  the same line.
  - For lookup-only, coarse_rw S(4) is at most 1.5 at every n.
  - Striped is at least 2x faster than coarse_rw at 4 threads, at every
    n.
  - At n = 10^6, coarse_rw is faster than coarse at 4 threads, because
    readers overlap their DRAM misses.
- Falsifier: coarse_rw S(4) above 2.0 at any n, striped less than 2x
  coarse_rw, or coarse_rw slower than coarse at 10^6 with 4 threads.

**H5 (E4a, false sharing between counters).**
- Prediction:
  - Atomic increments, 2 threads on different cores: counters 8 bytes
    apart (same line) take at least 3x as long per increment as counters
    64 bytes apart.
  - The same with 4 threads: at least 3x.
  - On the two SMT siblings of one core, same line vs 64 bytes apart is
    within 1.5x, because the siblings share L1 and no coherence transfer
    is needed.
  - Atomic, different cores: 128-byte spacing is within 10% of 64-byte
    spacing (the adjacent-line prefetcher does not create false
    sharing).
  - Plain increments (load + store), different cores: same line is
    within 1.5x of 64 bytes apart. The store buffer lets each core retire
    many stores per ownership of the line, so the textbook "volatile
    counter" demonstration shows little (B4-1).
- Falsifier: any of these ratios is outside its bound.

**H6 (E4b, false sharing among the table's own stripes).**
- Prediction: update-heavy, n = 10^5, 4 threads.
  - With 16 stripes, unpadded stripes (4 per line) are at least 15%
    slower than padded ones: a lock operation on one stripe takes the
    line away from threads using its three neighbours.
  - With 1024 stripes, padding makes no difference (within 5%): two
    threads rarely touch neighbouring stripes at the same time. This
    is a negative case: padding costs 4x the memory and gains nothing
    here.
- Falsifier: the S = 16 difference is below 5%, or the S = 1024
  difference is above 10%.

**H7 (E5, a shared element count is a coherence hot spot).**
- Prediction: n = 10^5.
  - Update-heavy at 4 threads: striped_gsize (one atomic count) is at
    least 20% slower than striped (per-stripe counts). Every successful
    insert and erase does a locked add on the same line.
  - Lookup-only: within 5% at every thread count (finds do not touch the
    count).
  - Update-heavy at 1 thread: within 10% (no other core, so the line
    stays in L1).
- Falsifier: the update-heavy 4-thread difference is below 10%, the
  lookup-only difference is above 5%, or the 1-thread update difference
  is above 10%.

**H8 (E2, Amdahl).**
- Prediction:
  - Coarse is essentially serial: e(4) is at least 0.8 for every workload
    and n.
  - Striped at n = 10^6 has e(4) at most 0.15 for lookup-only and mixed.
  - Striped lookup-only at 10^4 has e(4) at least 0.15. This is not a
    serial fraction of the code: it is the coherence cost that grows with
    the number of cores. Amdahl's model mislabels it, and the report has
    to say so.
- Falsifier: coarse e(4) below 0.5 anywhere; striped e(4) at 10^6 above
  0.3 (lookup or mixed); or striped lookup e(4) at 10^4 below 0.05.

**H9 (E6, tail latency).**
- Prediction:
  - Coarse lock, mixed, n = 10^4: p99 at 4 threads is at least 5x p99 at
    1 thread. The SRWLOCK waiters queue, and some block.
  - Striped, mixed, n = 10^6: p99 at 4 threads is at most 3x p99 at 1
    thread.
  - At 8 threads, coarse p99 is at least as high as at 4 threads.
- Falsifier: coarse p99 ratio (4t / 1t) below 3; striped ratio above 5;
  or coarse 8-thread p99 below its 4-thread p99.

**H10 (E7, counters; only if VTune runs).**
- Prediction:
  - Striped lookup-only, n = 10^4, 4 threads: at least 0.3 loads per
    operation are served by another core's modified line
    (MEM_LOAD_L3_HIT_RETIRED.XSNP_FWD), against under 0.05 at 1 thread.
    Coherence transfers of lock lines are what limits it (H2).
  - Coarse at 4 threads: at least 0.5 per operation.
  - Counter microbenchmark, atomic, same line, 2 cores: at least 0.5 per
    increment; 64 bytes apart: under 0.05.
- Falsifier: any of these bounds fails. If the event cannot be collected
  under VBS, H10 is "not testable", as in A1.

## Required discussion (PDF)

- "Explain why the fine-grained/atomic design helps or hurts": H1, H2,
  H4.
- "Identify contention points and coherence hot spots": H4 (the
  reader-writer lock word), H6 (packed stripes), H7 (the shared count),
  H10.
- "Use Amdahl's Law and cache-coherence reasoning": H8 together with
  H2.
- "Discuss one concurrency bug, race, deadlock risk, or false-sharing
  issue that AI-generated code could easily miss": taken from what
  actually happens (A2 concern 7). Candidates already seen: B4-1 (the
  volatile-counter demonstration that shows no false sharing) and the
  mutants (check-then-act and a plain read-modify-write of the count are
  invisible to ThreadSanitizer, because no access is unsynchronized).
