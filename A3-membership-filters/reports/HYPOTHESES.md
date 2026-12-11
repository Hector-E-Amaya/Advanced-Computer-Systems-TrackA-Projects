# A3 hypotheses and analysis rules (frozen before any measurement)

Committed before the Batch 2 run and not changed after data exists; a
wrong prediction is reported as falsified, with the reason. Experiments
E1-E6 are those of `OVERVIEW.md`; the plan is `scripts/make_plans.py`.

## Models the predictions use

- Same machine as A1 and A2: L2 is 1.25 MiB per core and L3 is 8 MiB.
  A2's measurements of this laptop's bandwidth and clock are used only as
  context.
- **FPR models.**
  - Blocked Bloom: the exact in-block model in `filters.c` (B3-2), with
    a Poisson block load.
  - XOR: 2^-f.
  - Cuckoo: 2 x 4 x load / (2^f - 1). That is two buckets of four slots,
    each slot occupied with probability equal to the load, and nonzero
    fingerprints.
- **Bits per entry (BPE).**
  - Bloom: the chosen bits per key, about 6.35, 9.95 and 15.55 for 5%,
    1% and 0.1%, plus block rounding.
  - XOR: 1.23 f, plus 32 slots of slack.
  - Cuckoo: f / load, so about f / 0.95.
- **Space overhead.** BPE / log2(1 / FPR), the bits paid per bit of
  information. Model values:
  - xor8 1.23, xor16 1.23;
  - cuckoo16 1.29, cuckoo12 1.40, cuckoo8 1.66;
  - bloom 5% 1.47, bloom 1% 1.50, bloom 0.1% 1.56.
- **Memory accesses per query.**
  - Bloom: one 64-byte block.
  - XOR: three slots in three different thirds of the table.
  - Cuckoo: bucket 1, then bucket 2 if not found. A member is found in
    bucket 1 about half the time; a non-member always reads both.
- **Sizes.**
  - N1 = 996,147 keys: Bloom 1% is 1.2 MiB, xor8 1.2 MiB, cuckoo12
    1.5 MiB. These live in L3.
  - N3 = 7,969,177 keys: 8-20 MiB, beyond L3 (DRAM).

## Rules

- **R1 (statistic).** The median of all repetitions of a point, including
  spread-rule repetitions, is the only statistic. The spread is reported.
- **R2 (a difference counts).** More than 5% between points in one group
  (same filter), more than 10% across groups. Otherwise "no difference".
- **R3 (correctness).** The runner checks every member of every filter
  before timing. One false negative or failed insert stops the run.
- **R4 (FPR check).** A measured FPR agrees with its model if
  |FP - Np| <= 5 sqrt(Np(1-p)) + 0.05 Np, with N = 10^7 independent
  negatives. The report gives each FPR with its 95% Wilson interval.
- **R5 (latency).** Percentiles are taken after subtracting the median
  cost of an empty timed region. A percentile below that region's own
  p99 is reported as "below timer resolution", not as a number.
- **R6 (sizes).** N = floor(0.95 x 2^20, 2^22 and 2^23) keys, so cuckoo load is
  95% at every size. Bloom and XOR use the same N. The PDF's 1M/5M/10M is
  an example "scaled to available memory".
- **R7 (background load).** As in A2: every verdict is recomputed from
  unflagged repetitions; if it changes, it is marked load-sensitive.
- **R9 (load-hit points, from A2 gate finding G2-1).** A point whose
  rows are all busy-flagged is measured once more at the end of the same
  run (`make_plans.py rerun`, same plan line and seed), and the rerun
  replaces it whatever it shows; both are kept. In A2, such points ran
  1.29x slower on average than their unflagged neighbours.
- **R8 (threads).** Threads use A2's pinned order (one per core, CPU 0's
  core last, then siblings). Lookups are read-only, so no synchronization
  is needed. That is the scope of "concurrency" here.

## Hypotheses

Each hypothesis gives a prediction and the result that would falsify it.

**H1 (E2, accuracy).**
- Prediction: every configuration's FPR agrees with its model (R4) at
  all three sizes.
- Falsifier: any configuration outside R4.

**H2 (E2, space).**
- Prediction: the measured space overhead orders as
  xor (8 and 16) < cuckoo16 < cuckoo12 < every Bloom < cuckoo8.
- Falsifier: any pair out of this order by more than 2%.

**H3 (E3, negative share).** At N3.
- Prediction:
  - XOR throughput is the same at 0%, 50% and 90% negatives (R2): it
    always reads three slots.
  - Cuckoo is at least 10% slower at 90% negatives than at 0%: a
    non-member reads two buckets.
  - Bloom is no slower at 90% negatives than at 0%: it reads one block,
    and exits early.
- Falsifier: any of these fails.

**H4 (E3, size).**
- Prediction:
  - Every filter's 1-thread lookup throughput at N1 (in L3) is at least
    1.5x its throughput at N3 (DRAM).
  - At N3 with 50% negatives, Bloom 1% is at least 20% faster than xor8:
    one cache line against three.
- Falsifier: either fails.

**H5 (E3, tail latency).** At N3 with 50% negatives.
- Prediction:
  - p99 is at least 2x p50 for every filter, because some queries miss
    in the TLB as well as the caches;
  - xor8's p50 is at least Bloom 1%'s p50.
- Falsifier: either fails.

**H6 (E4, cuckoo inserts and deletes vs load).** 2^22 slots.
- Prediction:
  - Insert throughput in the 90-95% band is at least 5x lower than in
    the 0-5% band.
  - Evictions per insert in the 90-95% band are at least 10x those in the
    50-55% band.
  - No insert fails up to 95%.
  - Delete throughput varies by at most 25% across bands. A delete is a
    lookup plus a write, and its cost does not depend on evictions.
- Falsifier: any of these fails.

**H7 (E5, read-only thread scaling).** N3, 50% negatives.
- Prediction:
  - 4 threads give 2.5-4.0x the 1-thread throughput. The queries are
    independent; one DRAM channel at about 20 GB/s carries about 300 M
    lines/s, above what 4 threads ask for.
  - 8 threads give at least 1.1x 4 threads, because SMT overlaps cache
    misses.
- Falsifier: a speedup outside these ranges for any filter.

**H8 (E6, build).**
- Prediction:
  - Building XOR costs at least 3x per key what a Bloom build costs:
    three passes over random slots, plus peeling.
  - Building cuckoo to 95% costs at least 2x a Bloom build per key,
    because of evictions.
  - XOR needs no retries at these sizes.
- Falsifier: any of these fails.

## Required discussion (PDF)

The "subtle correctness issue, false-positive validation pitfall, or
measurement artifact" is taken from what actually happened (A2
concern 7). Batch 1 already has real cases:
- B3-1 to B3-3: a Bloom filter whose FPR was 2.2x its model, and an
  initially wrong diagnosis;
- the cuckoo delete hazard, measured in `test_a3`.
