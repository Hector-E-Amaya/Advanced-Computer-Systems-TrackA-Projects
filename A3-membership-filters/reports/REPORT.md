# Project A3: Approximate Membership Filters, Report

ECSE 4320/6320 Advanced Computer Systems, Track A (180 points). Intel Core
i3-1125G4 (Tiger Lake, 4 cores / 8 threads) laptop, Windows 11,
single-channel DDR4-3200.

A blocked Bloom filter, an XOR filter (static) and a cuckoo filter
(dynamic): how they trade bits per entry for false-positive rate (FPR),
lookup throughput, tail latency and update cost, and how those trade-offs
follow from each filter's memory accesses per query, its branches and
its load. Pre-registered predictions and rules:
[HYPOTHESES.md](HYPOTHESES.md), committed before any measurement (commit
ef11fea) and not edited afterwards; each verdict is tested against the
falsifier written there and scored in section 6. Every number below comes
from a file in `data/processed/` (also rendered in
[RESULTS_TABLES.md](RESULTS_TABLES.md)), made by `scripts/process.py` from
`data/raw/`; the file is named next to each table. AI-use note, including
the student's concerns about the tests and results: [AI-USE.md](AI-USE.md).

**Headline.**
- **Space:** every measured FPR matches its model (24 of 24). Over the
  information-theoretic minimum, XOR pays 1.22-1.23x, cuckoo 1.29-1.66x
  (shrinking as the fingerprint grows) and blocked Bloom 1.46-1.56x.
- **Lookups depend on table bytes against the caches, and on branches,
  more than on the work per query.** xor8 falls 3.8x from 1M keys (in L2)
  to 8M (9.3 MiB), while Bloom 5% (6.0 MiB, in L3) falls only 1.28-1.41x.
  Negatives slow Bloom down (91 to 45 M/s at 1M keys) and speed cuckoo up
  (7-13% at 8M), the opposite of the work saved: branch predictability
  decides.
- **Throughput and latency rank the filters differently:** at 8M keys
  xor8 does 44.5 M lookups/s against Bloom 1%'s 28.3, yet a single xor8
  query takes 91 ns at p50 against 37 ns. p99 is 4-7x p50 for every
  filter.
- **Cuckoo inserts collapse near full:** evictions grow about tenfold
  every 15 points of load past 60%, to 11 per insert at 90-95%, and the
  insert rate falls 12-14x; deletes do not depend on load. One of 7
  cuckoo8 builds at 95% load refused 0.41% of its keys.
- **Threads:** branchy filters gain 13-33% from SMT; XOR saturates the
  single DRAM channel (xor16 2.48x at 4 threads).
- **Pitfall:** a Bloom filter whose 0.1% target measured 0.222%; the AI's
  first fix and diagnosis were wrong, and only the measured-vs-model test
  with an interval caught all three faults (section 8.1).
- **Hypotheses:** 4 confirmed, 4 falsified (section 9).

## 1. System configuration and methodology

Three filters, all my own code (`src/filters.c`): a blocked Bloom filter
(the baseline), an XOR filter (static) and a cuckoo filter (dynamic). The
quotient filter, the third option, was not built (the PDF asks for two of
the three).

| Filter | Design | Configurations |
| --- | --- | --- |
| Blocked Bloom | 512-bit (one cache line) blocks; k bits per key inside one block; bits per key and k chosen from an exact in-block FPR model | target FPR 5% (6.35 bits/key, k = 4), 1% (9.95, k = 6), 0.1% (15.55, k = 9) |
| XOR (static) | 3-way XOR filter, capacity 1.23 n + 32, built by peeling; a failed peel retries with a new seed (counted) | 8- and 16-bit fingerprints |
| Cuckoo (dynamic) | 4-slot buckets, partial-key cuckoo hashing, at most 500 evictions, one-victim stash; insert, lookup and delete | 8-, 12- (packed) and 16-bit fingerprints, 95% load |

Keys are 64-bit values from a seeded generator; members and negatives
differ in the top bit, so the negative set is disjoint by construction
(tested). Sizes are N1 = 996,147, N2 = 3,984,588 and N3 = 7,969,177 keys
(floor(0.95 x 2^20, 2^22, 2^23)), so the power-of-two cuckoo table is at
95% load at every size (R6; see B3-4 in section 8.1).

The source is `data/raw/env.txt` (captured at commit ef11fea) unless stated
otherwise. Same laptop as A1 and A2.

| Item | Value |
| --- | --- |
| CPU | Intel Core i3-1125G4: 4 cores, 8 threads, siblings {0,1} {2,3} {4,5} {6,7} |
| Caches | L1d 48 KiB per core, L2 1.25 MiB per core, L3 8 MiB shared |
| Memory | 8 GB, one DDR4-3200 channel |
| OS | Windows 11 Home build 26300, VBS and HVCI on |
| Compiler | gcc 16.2.0 (MSYS2), `-std=c11 -O2 -Wall -Wextra -Werror -mavx2 -mfma` |
| Frequency | Windows Balanced plan; the turbo boost mode is hidden in this plan (`env.txt`: PERFBOOSTMODE), so the clock is neither fixed nor measured in A3 (no VTune). Comparisons are made inside one sitting. SMT is on (8 logical CPUs). |
| Threads | Pinned in A2's order (2, 4, 6, 0, then the siblings); a migration would invalidate the row (none happened) |
| Throughput | A stream of 2^21 queries (the given share negative, members in random order), calls calibrated to at least 100 ms per repetition, 7 repetitions interleaved in a shuffled order, one more set of 7 when the spread exceeds 10%; the median is the statistic (R1) |
| Latency | 2^16 single queries timed with `rdtscp` and fences; the median cost of an empty timed region (15 ns) is subtracted; a percentile below the timer's own p99 would be reported as "below timer resolution" (R5): none at N3; at N1 with 0% negatives, xor8's p50 (16 ns) is under that point's timer p99 (16.5 ns) and is not interpreted |
| FPR | 10^7 independent negatives per configuration and size, with the 95% Wilson interval |
| Correctness | `scripts/test.sh`, 17 checks, and `src/test_a3.c`, 23 checks, plus 5 mutants that must fail, all passing (below). Before any timing, every member is looked up in the group's filter; one false negative or refused insert stops the run (R3, see B3-5) |
| Background load | Per repetition, the busiest CPU outside the run; flagged above 10%. Points with every repetition flagged are rerun at the end (R9); verdicts are recomputed from unflagged repetitions (R7) |
| Runs | `data/raw/b2_20261211T133430Z/`: the main run (163 points, 3.5 minutes, seed 3003, through a remote session on the otherwise idle laptop, on AC power) `build_fix.*` (the 16 build points remeasured after B3-6) and `mid.*` (the N2 extension: 56 lookup, latency and build points at N2, 1.5 minutes, seed 3003, commit 6ac41dd, run after every verdict was fixed and not used for any). Each has its `meta.txt`. |

**Correctness tests (PDF common requirement 4).**
- `src/test_a3.c` (23 checks): disjoint key sets; no false negative for
  any filter after build, after inserts and after deletes; FPR against
  each model on independent negatives; bits per entry; XOR edge cases (a
  duplicate key fails cleanly); cuckoo fill to full without losing a
  member, and deletes; the delete hazard: deleting a key that was never
  inserted but matches as a false positive removes a member's
  fingerprint, which the test shows and `src/filters.h` documents.
- `scripts/test.sh` (17 checks; 16/16 on the laptop before the processing
  test was added to it): -Werror build, runner failure paths, CSV
  invariants and the spread rule, the false-negative stop (exit 3, no
  timed row), the plan, the 95% cuckoo load at every planned size (B3-4),
  the Bloom build timing (B3-6).
- 5 mutants, each caught: a Bloom filter that sets one bit k times, an XOR
  assignment that skips a neighbour slot, a wrong cuckoo alternate
  bucket, a lost fingerprint bit, and the Bloom parameter search inside
  the timed build.
- `scripts/test_process.py` reprocesses the raw data and compares the
  bytes with the committed `data/processed/`.

Run-level checks (`checks.csv`):

| Stage | Rows | Timed points | Migrated | Flagged rows | All-flagged points | Median spread | Spread > 10% |
| --- | --- | --- | --- | --- | --- | --- | --- |
| run | 2075 | 250 | 0 | 246 | 0 | 9.7% | 122 |
| build_fix | 126 | 16 | 0 | 28 | 0 | 2.1% | 2 |
| mid | 665 | 56 | 0 | 195 | 0 | 25.4% | 39 |

No point was load-hit, so the R9 rerun was empty. The spread is high for
lookups: a repetition of a 10-50 ns operation is sensitive to any
interruption, which is why the median is the only statistic and the
spread rule added a second set of repetitions to many points. The N2
extension is noisier still (median spread 25.4%, with 781-953 MiB of
memory available during the run), so its values place the cache
transitions but carry no verdict.

## 2. Space vs. accuracy (E2; H1, H2)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Every FPR agrees with its model at all three sizes (H1); the space overhead orders xor < cuckoo16 < cuckoo12 < every Bloom < cuckoo8 (H2).

Source: `e2_accuracy.csv`, plot `plots/e2_fpr_space.png`. N3 shown; all
three sizes agree within their intervals.

![e2_fpr_space](../plots/e2_fpr_space.png)

| Filter | Bits per entry | Table (MiB) | Measured FPR (95% interval) | Model FPR | Overhead: BPE / log2(1/FPR) |
| --- | --- | --- | --- | --- | --- |
| Bloom 5% | 6.35 | 6.0 | 0.04931 (0.04918-0.04945) | 0.04931 | 1.462 |
| Bloom 1% | 9.95 | 9.5 | 0.009823 (0.009762-0.009885) | 0.009868 | 1.492 |
| Bloom 0.1% | 15.55 | 14.8 | 0.0009744 (0.0009553-0.0009939) | 0.0009983 | 1.555 |
| xor8 | 9.84 | 9.3 | 0.003945 (0.003906-0.003984) | 0.003906 | 1.232 |
| xor16 | 19.68 | 18.7 | 1.43e-5 (1.21e-5 to 1.68e-5) | 1.53e-5 | 1.223 |
| cuckoo8 | 8.42 | 8 | 0.02954 (0.02943-0.02964) | 0.0298 | 1.657 |
| cuckoo12 | 12.63 | 12 | 0.001864 (0.001838-0.001891) | 0.001856 | 1.393 |
| cuckoo16 | 16.84 | 16 | 1.196e-4 (1.13e-4 to 1.27e-4) | 1.16e-4 | 1.293 |

- **Every model holds (H1).** The Bloom model is the exact in-block model
  with a Poisson number of keys per block; it predicts 0.0998% at 0.1%,
  measured 0.0974%. The XOR model is 2^-f; the cuckoo model is
  8 x load / (2^f - 1), two buckets of four slots, each slot occupied
  with probability equal to the load.
- **Why the order (H2).** The information-theoretic minimum is
  log2(1/FPR) bits per key. XOR pays a constant 1.23x for its 1.23n
  slots. Cuckoo pays 1/0.95 for the empty slots plus log2(8) = 3 bits
  for having 8 candidate slots, so its overhead shrinks as f grows:
  1.66 at 8 bits, 1.39 at 12, 1.29 at 16. Blocked Bloom pays about 1.44x
  (ln 2 inefficiency of any Bloom filter) plus a little for blocking,
  growing with k (1.46 at k = 4 to 1.56 at k = 9) because uneven block
  loads hurt more when more bits must all be set.
- **Cuckoo8 is the least space-efficient filter** despite the smallest
  table at a given FPR among cuckoos: an 8-bit fingerprint shared by 8
  candidate slots gives 3% FPR.

## 3. Lookup throughput and tail latency vs. negative-lookup share

### 3.1 Throughput vs. negative share and set size (E3; H3, H4)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** XOR's throughput does not depend on the negative share (it always reads three slots); cuckoo is at least 10% slower at 90% negatives (a non-member reads two buckets); Bloom is no slower (it exits early) (H3). Every filter is at least 1.5x faster at N1 than at N3, and at N3 Bloom 1% is at least 20% faster than xor8: one cache line against three (H4).

Source: `e3_lookup.csv`, plot `plots/e3_lookup.png`. Million lookups per
second, 1 thread.

![e3_lookup](../plots/e3_lookup.png)

| Filter | N1: 0% | 50% | 90% | N3: 0% | 50% | 90% |
| --- | --- | --- | --- | --- | --- | --- |
| Bloom 5% | 91.0 | 55.0 | 44.8 | 64.4 | 41.4 | 35.0 |
| Bloom 1% | 72.1 | 48.6 | 43.1 | 37.0 | 28.3 | 28.0 |
| Bloom 0.1% | 51.7 | 41.0 | 40.9 | 20.8 | 20.0 | 23.2 |
| xor8 | 168.2 | 168.0 | 167.8 | 43.2 | 44.5 | 44.2 |
| xor16 | 144.6 | 145.3 | 145.6 | 33.9 | 33.9 | 34.1 |
| cuckoo8 | 41.3 | 47.0 | 56.5 | 25.3 | 27.0 | 28.5 |
| cuckoo12 | 39.2 | 44.7 | 54.3 | 19.7 | 19.9 | 21.1 |
| cuckoo16 | 38.2 | 43.6 | 52.9 | 17.9 | 18.7 | 19.1 |

- **XOR does not care about negatives (confirmed part of H3).** It
  always reads three slots and compares once, with no data-dependent
  branch: within 3% across 0-90% at both sizes.
- **Negatives slow Bloom down, even when the filter is in cache.** H3
  predicted the opposite: a negative stops at the first zero bit, so it
  does less work. At N1, where Bloom 5% (0.75 MiB) sits in L2, its
  throughput still halves from 0% to 90% negatives (91 to 45 M/s). Memory
  cannot explain that. The early exit is a data-dependent branch: for a
  member all k bits are set and the loop always runs to the end, which the
  branch predictor learns; for a negative the exit position is random.
  With k = 4 the saved work is small and the mispredictions dominate. With
  k = 9 (0.1%) more work is saved and the two effects almost cancel (at N3,
  90% negatives are even 11% faster). This mechanism fits all three
  Bloom configurations but was not confirmed with counters.
- **Negatives make cuckoo faster, not slower** (7-13% at N3, 37-39% at
  N1). H3 assumed that the second bucket costs a second memory access.
  Both bucket indices are computed before either is read, so the
  out-of-order core issues both loads together, and the second costs
  little. What differs is the branch: a member is found in the first
  bucket about half the time, an unpredictable branch; a negative always
  goes on to the second bucket, a predictable one.
- **Size matters by table bytes, not by key count (H4).** H4 assumed
  every filter at N3 is in DRAM. But Bloom 5% at N3 is 6.0 MiB, under the
  8 MiB L3, so it slows only 1.28-1.41x (falsifying H4's first part),
  while xor8 drops 3.8x from N1 (1.17 MiB, in L2) to N3 (9.3 MiB).
- **At N3, xor8 beats Bloom 1% (44.5 vs 28.3 M/s at 50%), against H4's
  prediction.** Both tables are about 9.4 MiB. Bloom reads one cache line
  but follows it with a branchy loop; XOR reads three lines with no
  branch. Across a stream of independent queries the core overlaps XOR's
  misses from many queries, while each Bloom misprediction discards the
  loads already in flight. The latency results (3.2) show the other side.

**Middle size N2 = 3,984,588 keys (extension, not used for any verdict).**
Same metric, from the `mid.*` run (section 1); table size at N2 in MiB.

| Filter | N2 table (MiB) | N2: 0% | 50% | 90% |
| --- | --- | --- | --- | --- |
| Bloom 5% | 3.02 | 79.0 | 47.2 | 39.7 |
| Bloom 1% | 4.73 | 59.3 | 38.7 | 36.4 |
| Bloom 0.1% | 7.39 | 33.2 | 28.1 | 29.7 |
| xor8 | 4.67 | 121.8 | 120.3 | 125.7 |
| xor16 | 9.35 | 41.2 | 42.2 | 42.2 |
| cuckoo8 | 4.0 | 34.0 | 37.5 | 44.5 |
| cuckoo12 | 6.0 | 28.2 | 32.3 | 37.0 |
| cuckoo16 | 8.0 | 23.7 | 24.5 | 26.4 |

- **The third size puts each filter's drop where its table passes the
  8 MiB L3, not at a key count.** At the same 3.98M keys, xor8 (4.67 MiB)
  keeps 121.8 M/s, 0.72x its N1 rate, and falls to 43.2 only at N3
  (9.3 MiB); xor16 (9.35 MiB) has already fallen to 41.2, 0.29x its N1
  rate and close to its N3 value (33.9). Cuckoo16, at exactly 8 MiB, is
  already much nearer its N3 rate (23.7 against 17.9) than its N1 rate
  (38.2): the L3 also holds code, the query stream and other data, so a
  table of the L3's size does not fit.
- The negative-share patterns of N1 and N3 repeat at N2: XOR within 5%,
  Bloom slower with more negatives at k = 4 and 6, cuckoo faster.

### 3.2 Tail latency (E3; H5)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** p99 is at least 2x p50 for every filter, because some queries miss in the TLB as well as the caches, and xor8's p50 is at least Bloom 1%'s (H5).

Source: `e3_latency.csv`, plot `plots/e3_latency.png`. N3, 50% negatives,
1 thread, ns per query with the 15 ns timer cost removed.

![e3_latency](../plots/e3_latency.png)
![e3_latency_neg](../plots/e3_latency_neg.png)

| Filter | p50 | p95 | p99 | Table (MiB) |
| --- | --- | --- | --- | --- |
| Bloom 5% | 31.0 | 103.7 | 132.2 | 6.0 |
| Bloom 1% | 37.1 | 114.7 | 209.3 | 9.5 |
| Bloom 0.1% | 97.2 | 126.2 | 397.6 | 14.8 |
| xor8 | 91.1 | 130.2 | 425.7 | 9.3 |
| xor16 | 102.2 | 147.2 | 465.7 | 18.7 |
| cuckoo8 | 38.1 | 118.7 | 266.9 | 8 |
| cuckoo12 | 100.2 | 145.2 | 456.7 | 12 |
| cuckoo16 | 105.2 | 151.7 | 461.7 | 16 |

- **p99 is 4-7x p50 for every filter (H5).** The p99 of 400-470 ns for
  the large tables is longer than one DRAM access (about 100 ns here,
  the p50 of the DRAM-bound filters): it includes TLB misses, which
  under VBS mean a two-level page walk (A1, section 3.2).
- **Latency and throughput rank the filters differently.** One query on
  its own: Bloom 1% needs one line and is mostly an L3 hit (p50 37 ns),
  while xor8 needs all three lines to hit, and with a 9.3 MiB table at
  least one usually misses (p50 91 ns, confirming H5's second part). In a
  stream (3.1) at N = 7.97M and 50% negatives, xor8 is 1.57x faster
  than Bloom 1% (22.49 against 35.38 ns per lookup, `points.csv`; 1.17x
  with no negatives). A filter for a
  latency-critical single lookup and one for batch throughput are not
  the same choice.
- The p50 values split into two groups, about 31-38 ns and 91-105 ns,
  by whether a query's lines are usually in the 8 MiB L3.
- **Tail latency vs. negative share (N3, 0% / 50% / 90%, `e3_latency.csv`, plot `plots/e3_latency_neg.png`).**
  - Only the Bloom filters that are mostly in L3 move. Bloom 1% has p50
    28.5 / 37.1 / 41.6 ns and p99 186 / 209 / 259 ns; Bloom 5% has p50
    26.0 / 31.0 / 33.1 ns. The more negatives, the slower: the same
    direction as their throughput (3.1), consistent with the early-exit
    branch.
  - XOR, cuckoo12, cuckoo16 and Bloom 0.1% stay within 4% at p50 and
    within 8% at p99. Their queries are dominated by misses that do not
    depend on the answer.
  - Cuckoo8's p99 is not monotonic (300 / 267 / 336 ns), so its tail is
    not interpreted beyond "no trend".
- **The p50 split at N2 (extension, 50% negatives, `e3_latency.csv`).**
  Every table under 8 MiB has a p50 of 24.5-38.1 ns (Bloom 5% 28.0,
  1% 32.1, 0.1% 38.1; xor8 24.5; cuckoo8 32.1, cuckoo12 36.1); the two
  tables of 8 MiB or more have 94.2 (xor16) and 99.2 ns (cuckoo16). Xor8's
  p50 goes from 24.5 ns at N2 to 91.1 ns at N3 as its table grows from
  4.67 to 9.3 MiB. A single query's latency follows the same L3 boundary
  as the stream throughput.

## 4. Insert and delete throughput vs. load factor (E4; H6)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Inserts in the 90-95% band are at least 5x slower than at 0-5%; evictions per insert at least 10x those at 50-55%; no insert fails up to 95%; deletes vary by at most 25% (H6).

Source: `e4_insdel.csv`, plot `plots/e4_insdel.png`. 2^22 slots, filled
in 5% bands from empty to 95% and emptied again.

![e4_insdel](../plots/e4_insdel.png)

| | 0-5% | 50-55% | 90-95% |
| --- | --- | --- | --- |
| cuckoo8 insert (M/s) | 45.3 | 29.6 | 3.64 |
| cuckoo12 insert | 38.9 | 26.4 | 3.15 |
| cuckoo16 insert | 31.7 | 21.0 | 2.29 |
| evictions per insert (cuckoo8 / 12 / 16) | 0 / 0 / 0 | 0.045 / 0.044 / 0.044 | 11.1 / 10.8 / 10.9 |
| cuckoo8 delete (M/s) | 30.9 | 30.1 | 30.4 |

- **Inserts collapse near full (H6).** Evictions per insert stay under
  0.1 up to 60% load, then grow about tenfold every 15 points, to 11 per
  insert in the last band. The insert rate falls 12-14x. The three
  fingerprint widths evict at the same rate: eviction depends on the
  load, not on f.
- **Deletes do not care about load** (within 4-14% across all bands): a
  delete is a lookup plus one write, and never evicts.
- **No insert failed up to 95% in E4.** In E6, one timed build of cuckoo8
  at N3 (hash seed 3003 ^ 5) did fail: it refused 32,646 of 7,969,177
  keys (0.41%) after its stash filled (`e6_build.csv`). The other 6 seeds
  of that point, and all 7 seeds of every other cuckoo build, refused
  none. So 95% is close to the limit for 8-bit partial-key cuckoo
  hashing: with 8-bit fingerprints a bucket's alternate is one of only
  256 buckets, which constrains the eviction paths. Refused keys are
  counted and never silently dropped (no key that was accepted is lost).

## 5. Read-only thread scaling (E5; H7)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** 4 threads give 2.5-4.0x one thread, since one DRAM channel carries about 300 M lines/s, more than 4 threads ask for; 8 threads give at least 1.1x 4, as SMT overlaps misses (H7).

Source: `e5_threads.csv`, plot `plots/e5_threads.png`. N3, 50% negatives.

![e5_threads](../plots/e5_threads.png)

| Filter | 1t (M/s) | 4t speedup | 8t / 4t |
| --- | --- | --- | --- |
| Bloom 5% | 41.4 | 3.53 | 1.33 |
| Bloom 1% | 28.3 | 3.70 | 1.26 |
| Bloom 0.1% | 20.0 | 3.57 | 1.23 |
| xor8 | 44.5 | 3.35 | 1.02 |
| xor16 | 33.9 | 2.48 | 1.11 |
| cuckoo8 | 27.0 | 3.72 | 1.13 |
| cuckoo12 | 19.9 | 3.66 | 1.15 |
| cuckoo16 | 18.7 | 3.47 | 1.15 |

- **Branchy filters scale best, including with SMT.** Bloom and cuckoo
  stall on mispredictions and misses; a second thread per core fills
  those stalls (+13-33% from 4 to 8 threads).
- **XOR saturates memory first.** xor16 at N3 reads three lines from a
  18.7 MiB table per query; at 4 threads it reaches 84 M/s, about 250 M
  line reads per second, close to the DRAM line rate A2 measured (23.9
  GB/s over 64 B, about 370 M/s, with some hits in L3). It scales only
  2.48x, and SMT adds 11%. xor8 gains 2% from SMT. H7 predicted that one
  channel would not limit 4 threads; for XOR it does.

## 6. Build cost: static vs. dynamic (E6; H8)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** An XOR build costs at least 3x a Bloom build per key, a cuckoo build to 95% at least 2x; XOR needs no retries (H8).

Source: `e6_build.csv`, plot `plots/e6_build.png` (from the B3-6 rerun).

![e6_build](../plots/e6_build.png)

| Filter | ns per key, N1 | N2 (extension) | N3 |
| --- | --- | --- | --- |
| Bloom 5% / 1% / 0.1% | 11.3 / 14.6 / 21.5 | 13.5 / 18.1 / 36.3 | 17.3 / 32.6 / 52.5 |
| xor8 / xor16 | 119.9 / 119.6 | 214.4 / 222.2 | 221.2 / 225.7 |
| cuckoo8 / 12 / 16 | 39.8 / 42.8 / 44.4 | 54.0 / 68.3 / 86.9 | 75.4 / 110.2 / 127.6 |

- **XOR costs at least 4.2x the slowest Bloom build** (H8 part 1): it
  hashes every key into three slots, counts, then peels, touching random
  slots several times. It needed no retries at any size.
- **Cuckoo8 costs only 1.44x (N3) and 1.85x (N1) the slowest Bloom
  build** (0.1%), under the 2x H8 predicted, so H8 is falsified. Cuckoo12
  and cuckoo16 cost 2.0-2.4x it (1.99x for cuckoo12 at N1). The verdict
  uses the strictest reading of "a Bloom build", the slowest one. H8 did
  not say which Bloom, and `process.py` fixed this choice after the data
  existed. Against Bloom 1% or 5%, every cuckoo build costs at least 2.3x,
  and that part of H8 would hold. Its evictions are cheap on average:
  about 0.9 per key over the whole fill (`kicks` / n), since most inserts
  happen at low load (section 4).
- Bloom's cost rises with k and with table size: it sets k bits in one
  random line per key.
- At N2 (extension), XOR's cost per key is already at its N3 level
  (214.4-222.2 against 221.2-225.7 ns), while Bloom and cuckoo rise across
  all three sizes. This fits XOR's build touching more memory than its
  final table (the keys' slot counts and the peeling order as well), so
  its working set leaves the L3 before N2; that was not measured. Cuckoo8
  costs 1.49x the slowest Bloom build at N2, also under H8's 2x.

## 7. Analysis: internals and cache behaviour

The PDF's learning goals, each tied to the filter's internals and to the
caches of this machine:

| Learning goal (PDF) | What explains the measurements | Evidence |
| --- | --- | --- |
| Bits per entry vs. FPR | Overhead over log2(1/FPR) is fixed by the layout: XOR's 1.23n slots (1.23x), cuckoo's empty slots at 95% load plus log2(8) = 3 bits for 8 candidate slots (1.66x at 8 bits, 1.29x at 16), Bloom's ln 2 inefficiency plus uneven block loads (1.46x at k = 4 to 1.56x at k = 9) | 2 |
| Lookup throughput and cache behaviour | What matters is the table's size in bytes against L2 (1.25 MiB) and L3 (8 MiB), not the key count: xor8 drops 3.8x from 1.17 MiB to 9.3 MiB; Bloom 5% at 6.0 MiB stays in L3 and drops 1.28-1.41x. At the middle size (extension) xor8 at 4.67 MiB keeps 0.72x of its N1 rate while xor16 at 9.35 MiB falls to 0.29x, and single-query p50 is 24.5-38.1 ns under 8 MiB and 94.2-99.2 ns at 8 MiB or more | 3.1, 3.2 |
| Memory accesses per query | XOR reads three lines with no data-dependent branch, so a stream of queries overlaps their misses (best batch throughput); Bloom reads one line but runs a branchy loop, so a single query is cheaper (p50 37 vs 91 ns at 8M keys) | 3.1, 3.2 |
| Negative-lookup-heavy workloads | Branch predictability, not work saved, decides: Bloom's early exit makes negatives slower at k = 4 and about even at k = 9; cuckoo's negatives always take the predictable second-bucket path and are faster. Not confirmed with counters (section 10) | 3.1, 3.2 |
| Tail latency | p99 is 4-7x p50; the 400-470 ns tails of the large tables exceed one DRAM access and include page walks, which are two-level under VBS (A1) | 3.2 |
| Load factor and evictions | Evictions depend on load, not on fingerprint width: under 0.1 per insert up to 60%, then about tenfold every 15 points; inserts fall 12-14x. 8-bit fingerprints constrain alternate buckets to 256 candidates, and one cuckoo8 build of 7 failed at 95% | 4 |
| Static vs. dynamic | XOR: lowest overhead and highest in-cache throughput (145-168 M/s at 1M keys), but no updates and a build at least 4.2x the slowest Bloom build. Cuckoo: inserts and deletes, with 12- or 16-bit overhead (1.29-1.39x) better than any Bloom | 2, 6 |
| Thread scaling | Branchy filters stall on mispredictions and misses that a sibling thread fills (+13-33% from 4 to 8 threads); XOR reaches about 250 M line reads per second at 4 threads, near the DRAM line rate, so it scales 2.48x (xor16) and gains 2-11% from SMT | 5 |

## 8. Correctness issue, pitfalls and AI use

### 8.1 A subtle correctness issue, a false-positive validation pitfall and a measurement artifact (PDF A3 requirement)

Taken from what actually happened (A2 concern 7, applied here as concern 2); details in [AI-USE.md](AI-USE.md).

1. **A false-positive validation pitfall: the Bloom filter that missed its
   FPR (B3-1 to B3-3).** The first Bloom design chose k bits by double
   hashing inside a 512-bit block. Its 0.1% filter measured 0.222% on
   independent negatives, 2.2x the model. The AI's first fix still
   measured 0.128%, and the AI then blamed the model and replaced it with
   an exact one. That was a wrong diagnosis: the exact and textbook
   models differ by 2%, and the exact one was checked against a 2-million
   trial simulation. The real bug was in the fix: after 7 slices of a hash
   word, the used-up word was re-hashed, so bit positions 8 and up were
   identical for every key. Fixed, the filter measures 0.0974% against
   0.0998%. The lesson: a FPR that "looks about right" proves nothing
   without the model and an interval; only the measured-vs-model test
   caught all three.
2. **A measurement artifact: the build that timed the wrong thing
   (B3-6).** Bloom build time per key was 2.4x higher at 1M keys than at
   8M. A fixed 0.19 s inside the timed region (the parameter search over
   the FPR model) explained both sizes. It was moved out, a test and a
   mutant were added, and all 16 build points were remeasured under a rule
   fixed before the rerun.
3. **A sizing error that would have halved the cuckoo load (B3-4).** Key
   counts rounded up from 0.95 x 2^p need one slot more than 2^p, so the
   power-of-two table doubled and cuckoo ran at 47.5% load. Caught in
   container smoke data before any laptop run; a check now builds every
   planned size and requires 95% load.

### 8.2 Catalog: every case where a technique did not help or a naive setup would mislead

Section 8.1 is the featured case. The tables list every such case found
during the project (PDF common requirement 6). IDs such as B3-3 or A-2
refer to [AI-USE.md](AI-USE.md).

**A. The expected technique did not help**

| # | Expected | Measured | Why | Evidence |
| --- | --- | --- | --- | --- |
| A1 | SMT adds lookup throughput | xor8 at 8M keys gains 2% from 4 to 8 threads | its three random line reads per query already saturate the memory path | 5, `e5_threads.csv` |
| A2 | Cuckoo with 8-bit fingerprints reaches 95% load | one of 7 timed builds at 8M keys refused 0.41% of its keys | with 8-bit fingerprints a bucket's alternate is one of only 256 buckets | 4, `e6_build.csv` |
| A3 | Bloom's early exit makes negatives cheaper | negatives halve Bloom 5%'s throughput at 1M keys, in cache | the exit position is an unpredictable branch | 3.1, `e3_lookup.csv` |
| A4 | XOR's branch-free lookup is the fastest choice | for single queries its p50 is 2.5x Bloom 1%'s at 8M keys | all three lines must hit, and with a 9.3 MiB table one usually misses | 3.2, `e3_latency.csv` |
| A5 | A second bucket access makes cuckoo negatives slower | 7-13% faster at 8M keys | both bucket loads issue together; the negative's path is the predictable one | 3.1 |

**B. A naive or AI-generated setup or claim would have misled**

| # | Naive setup / claim | What it would have reported | Caught by, and fix | Evidence |
| --- | --- | --- | --- | --- |
| B1 | Bloom bits chosen by double hashing in a block (AI-written) | FPR 0.222% at a 0.1% target | B3-1: the FPR-vs-model test on independent negatives | 8.1 |
| B2 | Blaming the FPR model when the filter missed it (the AI's diagnosis) | a "model error" hiding a code bug | B3-2: the exact model was checked against a 2-million-trial simulation and differed by 2%; the real bug was B3-3 | 8.1 |
| B3 | Re-hashing a used-up hash word (AI-written) | bit positions 8 and up identical for every key | B3-3: fresh hash words; 0.0974% against 0.0998% | 8.1 |
| B4 | Key counts rounded to the nearest 0.95 x 2^p (AI-written) | cuckoo at 47.5% load instead of 95% | B3-4: floor, and a check that every planned size is at 95% load | 1, 8.1 |
| B5 | The parameter search inside the timed build (AI-written) | Bloom build 2.4x costlier per key at 1M than at 8M keys | B3-6: search moved out, a test and a mutant, all 16 build points remeasured under a rule fixed first | 6, 8.1 |
| B6 | Reporting tail latency at 50% negatives only | the PDF's "tail latency vs. negative-lookup share" missing | A-2: trend stated and `e3_latency_neg.png` drawn | 3.2 |
| B7 | Comparing cuckoo's build against "a Bloom build" chosen after the data | a verdict that depends on an unstated choice | A-1: per-filter ratios, the choice and the other reading stated | 6 |
| B8 | A latency percentile below the timer's own p99 | a number that measures the timer | R5: such percentiles are named and not interpreted (xor8, 1M keys, 0% negatives) | 1 |
| B9 | `$(grep -c FAIL ...)` before reading `$?` in the mutant check | "caught" meaning "output has a FAIL line" | A-6: status saved first | AI-USE |
| B10 | A ratio quoted without its point | "1.57x" that holds only at 8M keys and 50% negatives | F-1: point named, both ratios given | 3.2 |

Reproducibility: [README.md](../README.md) lists every command, from the build to the processed CSVs; `scripts/test_process.py` regenerates `data/processed/` and RESULTS_TABLES from the raw data and compares the bytes.

## 9. Hypotheses scorecard

Source: `data/processed/verdicts.csv`.

| # | Prediction (short) | Measured | Verdict | Unflagged only (R7) |
| --- | --- | --- | --- | --- |
| H1 | every FPR within R4 of its model at all sizes | 24 of 24 | confirmed | confirmed |
| H2 | space overhead xor < cuckoo16 < cuckoo12 < Bloom < cuckoo8 | xor16 1.223, xor8 1.232, cuckoo16 1.293, cuckoo12 1.393, Bloom 1.462-1.555, cuckoo8 1.657 (N3) | confirmed | confirmed |
| H3 | N3: XOR flat across negative share; cuckoo >= 10% slower at 90% negatives; Bloom no slower | XOR within 3%; cuckoo 7-13% *faster*; Bloom 5% and 1% 1.84x and 1.32x slower | falsified | not testable: xor8 at 0% has 2 unflagged repetitions |
| H4 | N1 >= 1.5x N3 for every filter and negative share; Bloom 1% >= 1.2x xor8 at N3 | Bloom 5% only 1.28-1.41x; Bloom 1% is 0.64x xor8 | falsified | not testable (same point) |
| H5 | N3, 50%: p99 >= 2 p50; xor8 p50 >= Bloom 1% p50 | p99/p50 4.1-7.0; 91.1 vs 37.1 ns | confirmed | confirmed |
| H6 | insert 90-95% >= 5x slower than 0-5%; evictions >= 10x 50-55%; no failed insert; delete within 25% | 12.3-13.8x; 246-250x; 0; 1.04-1.14 | confirmed | confirmed |
| H7 | N3, 50%: 4 threads 2.5-4.0x; 8 threads >= 1.1x 4 | xor16 2.48x; xor8 8/4 threads 1.02 | falsified | falsified |
| H8 | XOR build >= 3x Bloom per key; cuckoo >= 2x; no XOR retries | XOR >= 4.2x; cuckoo >= 1.44x; 0 retries | falsified (cuckoo) | falsified |

Of 8 hypotheses, 4 are confirmed and 4 falsified. No verdict changes with
unflagged repetitions; H3 and H4 cannot be recomputed that way because one
of their points (xor8, N3, 0% negatives) has only 2 unflagged repetitions.

## 10. Limitations

- One machine, one sitting. Lookup spreads are high (median 9.7%), and
  one point (xor8, N3, 0% negatives) had 12 of 14 repetitions flagged, so
  H3 and H4 could not be rechecked on unflagged repetitions.
- No hardware counters: the branch-misprediction explanations in 3.1 and
  5 fit every configuration but are not measured.
- N2 lookups, latency and builds come from a later extension run
  (`mid.*`) with a median spread of 25.4%, noisier than the main run.
  They locate the cache transitions but are not used for any verdict, and
  thread scaling (E5) was not run at N2.
- Read-only concurrency only: the filters are not updated while read.
- The quotient filter was not built (the PDF requires two of three
  advanced filters; XOR and cuckoo cover the static and dynamic ends).
- Cuckoo8 at 95% load failed one build in 7 seeds; how often in general
  would need many more seeds than this design ran.

## 11. Recommendations (from these measurements)

- Static set, throughput first: XOR. It has the lowest space overhead
  (1.23x), the highest batch throughput when its table fits in cache
  (145-168 M/s at 1M keys), and no sensitivity to the negative share. Pay
  4x Bloom's build time, once.
- Static set, single-query latency first, table near L3 size: Bloom
  (1% or 5%): one line per query, p50 31-37 ns at 8M keys.
- Dynamic set with deletes: cuckoo with 12 or 16 bits (overhead 1.29-1.39,
  better than any Bloom). Keep the load under about 90% if inserts must
  stay fast (evictions grow tenfold every 15 points), and do not rely on
  8-bit fingerprints reaching 95%.
- Size by table bytes against L2 and L3, not by key count.
