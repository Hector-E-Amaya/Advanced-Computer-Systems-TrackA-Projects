# A3 overview: approximate membership filters

Plan written before any code (handoff rule 1). Hector asked for progress
without waiting on his input (2026-12-11 12:49 UTC), so this plan is
logged and followed; he can push back on any of it later (A3 decision D1
in `reports/AI-USE.md`). Same machine and process as A1 and A2:
environment capture, hypotheses with falsifiers committed before
measuring, three gated batches, every number traced to a processed CSV.

## Question

On this laptop (i3-1125G4, 4 cores / 8 threads, L2 1.25 MiB per core, L3
8 MiB, one DDR4-3200 channel), how do a blocked Bloom filter, an XOR filter
and a cuckoo filter trade bits per entry for false-positive rate (FPR),
lookup speed, tail latency and update behavior? How do these trade-offs
follow from each filter's memory accesses per query and its fill
(load factor)?

## Fixed choices

| Choice | Choice made | Why |
| --- | --- | --- |
| Filters | Blocked Bloom (baseline); XOR filter (static); cuckoo filter (dynamic: insert, query, delete) | The PDF requires blocked Bloom plus two of XOR, cuckoo and quotient. XOR gives the static end and cuckoo the dynamic end, so both ends of the static-vs-dynamic trade-off are covered. The quotient filter is not built; its cluster behavior is discussed only from the literature, and labelled as such. |
| Keys | 64-bit keys from a seeded generator. Positives have the top bit 0, negatives the top bit 1, so the negative set is disjoint by construction. | An FPR measured on keys that might be members is wrong; disjointness is checked, not assumed. |
| Hashing | One 64-bit mixer (the splitmix64 finalizer) with per-filter seeds. Derived hashes come from its high and low halves. | It is cheap and the same for all filters, so hashing cost does not decide comparisons. |
| Bloom | 512-bit (cache-line) blocks; k bits per key within one block; k and bits per key chosen for each target FPR from the blocked-Bloom formula | One cache miss per query; the formula's prediction is tested |
| XOR | 3-way XOR filter, 8- and 16-bit fingerprints, built over a fixed key set; capacity 1.23 n + 32 | The standard construction; peeling failures are retried with a new seed and counted |
| Cuckoo | 4-slot buckets, fingerprints of 8, 12 and 16 bits (12 packed), partial-key cuckoo hashing, at most 500 evictions; a failed insert is counted, not hidden | These are the PDF's fingerprint widths. Bucket size 4 is the standard choice for 95% fill. |
| Threads | Read-only lookup scaling at 1, 2, 4 and 8 threads (the filter does not change while it is read), reusing the A2 pinned pool | The PDF asks for thread scaling only if concurrency exists. Read-only is the honest scope. |
| Latency | Per-query time from the TSC, read with `rdtscp` around single queries in a sampled subset, minus the measured empty-timer cost; p50, p95 and p99 | Throughput is timed over batches, because one TSC read per query would distort it |

## Experiments (each maps to a PDF requirement)

| # | Experiment | Knobs |
| --- | --- | --- |
| E1 | Correctness: no false negatives, ever (every inserted key found after build and after each insert/delete phase); deletes remove exactly one copy; the API's error paths; FPR checked on an independent negative set of 10^6 keys or more, with a binomial confidence interval | sizes 10^3 to 10^7 |
| E2 | Space vs. accuracy: measured bits per entry and achieved FPR, against each filter's formula | target FPR 5%, 1%, 0.1% (Bloom); fingerprint width 8, 12, 16 (cuckoo), 8 and 16 (XOR); n = 1M, 5M, 10M |
| E3 | Lookup throughput and p50/p95/p99 latency vs. negative share 0%, 50%, 90% | the same filters at n = 1M (fits L3 for small widths) and 10M (DRAM) |
| E4 | Cuckoo insert and delete throughput vs. load factor (40% to 95%); evictions per insert; failure rate | 8, 12, 16-bit fingerprints |
| E5 | Read-only thread scaling, 1/2/4/8 threads | n = 10M, 50% negatives |
| E6 | Build cost: XOR build time and retries vs. Bloom/cuckoo bulk insert | n = 1M, 5M, 10M |

The required "subtle correctness issue, false-positive validation pitfall,
or measurement artifact" will be taken from what actually happens
(A2 concern 7 applied here): candidates to watch are a negative set that
overlaps the positives, an FPR quoted without its confidence interval, a
cuckoo delete of a key never inserted, and a lookup loop whose result is
unused and optimized away.

## Controls (as in A1 and A2)

Pinned threads, with migration detected. Each point gets a calibrated
number of calls (at least 100 ms per repetition) and 7 repetitions,
interleaved, with the spread rule from A2. The median is the only
statistic. Inputs come from recorded seeds. Background load is recorded
per repetition. One gated sweep, estimated before it runs.

## Batches

1. **Tools.** Environment capture; the three filters; exhaustive and
   randomized tests; mutants (a lost fingerprint bit, a wrong alternate
   bucket, a Bloom bit index outside the block, an off-by-one in XOR
   peeling); runner with CSV output; plan generator.
2. **Measure.** One gated sweep (target: about 10 minutes, printed by
   the runner's estimate).
3. **Analyse.** Processing script (byte-identical output), verdicts,
   plots, report, README rubric map.

## Rubric map (180 points)

| Rubric item | Points | Where it will be |
| --- | --- | --- |
| Implementation: blocked Bloom plus two advanced filters, API, validation | 60 | `src/`, `tests/`, mutants; E1 |
| Experiment design: FPR, load factor, negative rate, size sweeps, fair parameters | 35 | `reports/HYPOTHESES.md`, `scripts/make_plans.py`, E2-E5 |
| Performance results: throughput, tail latency, insert/delete, statistics | 40 | E3, E4, E5, E6 with `data/processed/` |
| Analysis and insight: BPE/FPR/throughput tied to internals and caches | 30 | `reports/A3_REPORT.md` |
| Reproducibility and AI use | 15 | README, scripts, raw data, `reports/AI-USE.md`, the pitfall |

## Risks

- **8 GB RAM.** 10M keys need 80 MB per set, and the filters are at most
  about 40 MB, so this is safe.
- **TSC latency on Windows under VBS.** The timer overhead is measured and
  subtracted. If it is unstable, only percentiles above the overhead's own
  p99 are reported.
- **Background load.** Recorded per repetition and analysed as in A2 (R7).
