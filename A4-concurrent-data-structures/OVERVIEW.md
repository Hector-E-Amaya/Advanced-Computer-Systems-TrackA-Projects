# A4 overview: concurrent hash table, locking strategies and coherence

Plan written before any code (handoff rule 1). Hector asked for progress
without waiting on his input (2026-12-11 12:49 UTC), so this plan is
logged and followed. He can push back on any part of it later (A4
decision D1 in `reports/AI-USE.md`). The machine and process are the same
as in A1 to A3: environment capture, hypotheses with falsifiers committed
before measuring, three gated batches, and every number traced to a
processed CSV.

## Question

On this laptop (i3-1125G4, 4 cores / 8 threads, L2 1.25 MiB per core, L3
8 MiB, one DDR4-3200 channel, Windows 11 with VBS), how does a hash table
protected by one global lock compare with the same table using lock
striping? Where do coherence traffic and false sharing set the limits of
each, and how much of the measured scaling can Amdahl's law explain?

## Fixed choices

| Choice | Choice made | Why |
| --- | --- | --- |
| Data structure | Separate-chaining hash table. 64-bit integer keys, 64-bit values. API: `insert` (fails if present), `find` (copies the value out), `erase`, plus `size` and a structural check for tests. The bucket count is fixed at creation (bucket = n keys, load factor 1.0, via a multiply-shift range reduction), so there is no resize. | The PDF allows a hash table. Leaving out resize keeps every operation inside one lock, which makes the lock order trivial and the comparison clean. This is documented as a limitation. |
| Baseline (mandatory) | Coarse: one global lock taken by every operation | PDF |
| Second strategy | Lock striping: S = 1024 stripes. Bucket b is guarded by stripe `b mod S`. Each stripe holds its lock and its own element count, padded to a 64-byte line. | The coarse table is the same code with S = 1. The only difference between the two is how finely the lock is split, so any difference in results comes from the locking. |
| Variants (one knob each) | (a) coarse with a reader-writer lock (`find` takes it shared); (b) striping with unpadded stripes (16 bytes, 4 per line); (c) striping with one shared atomic element count in place of the per-stripe counts | (a) tests whether shared-mode locking scales: taking it still writes the lock's cache line. (b) is the false-sharing experiment on the table's own metadata. (c) is a classic coherence hot spot. Each variant changes exactly one thing. |
| Lock | Windows SRWLOCK (one 8-byte word, exclusive or shared); `pthread_mutex` / `pthread_rwlock` on Linux, which is used only for the tests and ThreadSanitizer | It is the native lightweight lock. It is the same lock for every strategy, so the lock implementation is not the thing being compared. |
| Memory | Nodes come from per-thread free lists refilled with 64 KiB chunks. Erased nodes go to the eraser's list. Chunks are freed only when the table is destroyed. No node pointer is used outside its stripe's critical section. | This keeps the allocator's own lock out of the measurement, and it makes use-after-free impossible by construction (the memory-safety assumption is stated and tested). |
| Keys | Key i is the splitmix64 finalizer of (i + offset), which is a bijection, so the keys are distinct. Universe U = 2n; the table is prefilled with keys 0..n-1, so a uniformly random key is present half the time. | Lookups are 50% hits. Inserts and erases succeed equally often, so the size stays near n during a run (it is checked after every repetition). |
| Threads | 1, 2, 4 and 8, pinned in the A2 order (one per core first, then the SMT siblings). 8 is the machine's limit, and 16 is not possible. | PDF: "up to available cores" |

## Experiments (each maps to a PDF requirement)

| # | Experiment | Knobs |
| --- | --- | --- |
| E1 | Correctness: a sequential random test against a reference set; a multi-threaded stress test with overlapping keys (each thread counts its successful inserts and erases, and the final presence of every key must equal its prefill state plus inserts minus erases, which must be 0 or 1); a disjoint-partition stress test compared exactly with a sequential replay; values checked for the right key; the structural check (every node in its right bucket, no duplicates, the counts add up). Run on the laptop, and under ThreadSanitizer and Helgrind on Linux. Five mutants that must be caught (below). | all variants, 1 to 8 threads |
| E2 | Synchronization comparison: throughput and speedup over 1 thread. Coarse vs. striped, on 4 workloads: lookup-only; insert-only (from empty to n keys, threads insert disjoint parts); update-heavy (50% insert / 50% erase); mixed 70/30 (70% find, 15% insert, 15% erase). n = 10^4, 10^5, 10^6. | threads 1, 2, 4, 8 |
| E3 | Reader-writer lock: coarse-RW vs. coarse vs. striped, on lookup-only and mixed | n = 10^4, 10^6; threads 1, 2, 4, 8 |
| E4 | False sharing: (a) a counter microbenchmark, with each thread incrementing its own counter at 8-, 64- and 128-byte spacing, with the threads on different cores and on the two SMT siblings of one core; (b) padded vs. unpadded stripes in the table, at S = 16 and S = 1024 | (a) 2 and 4 threads; (b) update-heavy, n = 10^5, threads 2 and 4 |
| E5 | Hot spot: per-stripe counts vs. one shared atomic count, on update-heavy and lookup-only | n = 10^5; threads 1, 2, 4, 8 |
| E6 | Tail latency: every operation timed with `rdtscp` (minus the empty-timer cost); p50, p95 and p99 per operation | coarse and striped; lookup-only and mixed; n = 10^4, 10^6; threads 1, 4, 8 |
| E7 | Hardware counters (VTune, which needs elevation): cycles, instructions, LLC misses, cross-core snoop hits (loads served by a line modified in another core), memory-ordering machine clears; for a few E2/E4 points that run for a fixed time | about 10 short runs |

The analysis uses Amdahl's law: it fits the serial fraction from each
speedup curve (the Karp-Flatt metric), then checks whether the coherence
reasoning explains the fitted fractions. The required "concurrency bug
AI-generated code could easily miss" is taken from what actually happens
(A2 concern 7). The candidates are listed below as mutants, and an
unplanned real bug replaces them if one occurs.

## Mutants (each must fail the tests that are meant to catch it)

1. Stripe chosen from the key's hash instead of from the bucket index:
   two keys in one bucket are then guarded by different locks.
2. `find` without the lock ("readers do not need locks").
3. Check-then-act: insert looks for the key, unlocks, relocks and links it,
   so a duplicate can get in.
4. The shared count updated with a plain read and write instead of an
   atomic add (lost updates).
5. `erase` forgets to decrement the count.

## Controls (as in A1 to A3)

- Pinned threads, with migration detected.
- Before timing, all threads wait at a start barrier. Wall time runs from
  the earliest thread's start to the latest thread's end (TSC, calibrated
  against QPC).
- Each thread gets a fixed, calibrated number of operations per
  repetition, at least 100 ms in total. 7 interleaved repetitions, with
  the A2 spread rule, and the median is the statistic.
- After every timed repetition, outside the timer: the structural check,
  and the size must equal the size before plus the inserts minus the
  erases. A failure stops the run.
- Background load on the CPUs the run does not use is recorded per
  repetition, with the A3 R9 rerun rule for points whose repetitions were
  all flagged. At 8 threads no CPU is left free to watch, and this is
  stated.
- One gated sweep, timed in advance by the runner's estimate (target:
  under 15 minutes). It is started through Remote Control while the
  laptop is idle, and that load is recorded as a caveat.

## Batches

1. **Tools.** Environment capture; table and variants; tests, mutants,
   TSan/Helgrind runs; the runner with CSV output; the plan generator;
   the VTune event check.
2. **Measure.** One gated sweep (E2 to E6); E7 counters if Hector runs
   the elevated script.
3. **Analyse.** A processing script with byte-identical output, verdicts,
   plots, the report, and the README rubric map.

## Rubric map (130 points)

| Rubric item | Points | Where it will be |
| --- | --- | --- |
| Correctness and implementation: correct under concurrency; invariants documented | 25 | `src/ht.c` header (invariants, lock order, memory safety), `tests/`, E1 |
| Synchronization comparison: coarse baseline plus second strategy, design reasoning | 25 | E2, E3; report section on design |
| Stress, race detection and false-sharing tests | 20 | E1 (stress, TSan, Helgrind, mutants), E4 |
| Experimental rigor: thread scaling, counters, repetitions, scripts | 20 | E2 to E7, `scripts/`, `data/` |
| Analysis and insight: contention, coherence, Amdahl | 25 | `reports/A4_REPORT.md` |
| Report and AI use | 15 | report, README, `reports/AI-USE.md` |

## Risks

- **VTune needs elevation**, and so needs one step from Hector. Without
  it, E7 is reported as not measured, and the analysis relies on the
  experiments built to separate the causes (E4, E5).
- **8 threads use every CPU.** The busy logger has no free CPU to watch,
  and Windows' own threads compete with the run. This is stated for
  those points.
- **SRWLOCK is unfair and may spin, then sleep.** At high contention,
  throughput can be good while the tail latency is very bad. E6 measures
  this rather than assuming it.
- **Thermal and turbo limits.** Clocks change with the number of busy
  cores, so speedup mixes parallelism with frequency. E7 measures the
  clock ratio (as in A1 rule 10). Without E7, this is stated as a caveat.
