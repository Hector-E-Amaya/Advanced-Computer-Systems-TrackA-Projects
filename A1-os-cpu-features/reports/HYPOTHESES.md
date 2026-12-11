# A1 hypotheses and fixed measurement rules

Committed before any benchmark code exists (handoff rule 3). Nothing in
this file is edited after measuring starts. If a result contradicts a
hypothesis, the hypothesis stays as written and the report states the
deviation.

PDF requirements this file answers: "state the expected trend before
presenting results" (Common requirement 2), and, for each mechanism,
"define the question, hypothesis, ... and expected failure mode"
(A1 Required Structure).

## Machine facts the predictions use

From `env.txt` (commit 7324198) unless a source is given.

| Fact | Value | Source |
| --- | --- | --- |
| CPU | Intel Core i3-1125G4 (Tiger Lake, Willow Cove cores), 4 cores, 2 SMT threads each, not hybrid | env.txt |
| Caches | L1d 48 KiB 12-way per core, L2 1.25 MiB 20-way per core (shared by the 2 siblings), L3 8 MiB shared by all cores | env.txt |
| Memory | one DDR4-3200 DIMM, single channel, 25.6 GB/s theoretical peak (3200 MT/s x 8 B) | env.txt, arithmetic |
| Pages | 4 KiB base pages, 2 MiB large pages, large-page smoke test PASS | env.txt |
| Hypervisor | VBS and Memory Integrity running, so every TLB miss is a two-level (guest + SLAT) walk | env.txt |
| TLB sizes | CPUID leaf 0x18 is empty under the hypervisor, so the sizes below are from documentation | env.txt (`tlb_valid_subleaves: 0`) |
| L1 DTLB (loads) | 64 entries for 4 KiB, 32 entries for 2 MiB, "competitively shared" | [WikiChip, Sunny Cove](https://en.wikichip.org/wiki/Sunny_Cove) |
| STLB | 2048 entries, 4 KiB pages can use all 2048, 2 MiB pages up to 1024 | [WikiChip, Sunny Cove](https://en.wikichip.org/wiki/Sunny_Cove) |
| Willow Cove = Sunny Cove TLBs | "same re-order buffers and TLBs" | [AnandTech, Tiger Lake](https://at-web1.www.anandtech.com/show/15971/intels-11th-gen-core-tiger-lake-soc-detailed-superfin-willow-cove-and-xelp/3) |

Derived TLB reach (entries x page size):

| TLB | 4 KiB pages | 2 MiB pages |
| --- | --- | --- |
| L1 DTLB | 64 x 4 KiB = 256 KiB | 32 x 2 MiB = 64 MiB |
| STLB | 2048 x 4 KiB = 8 MiB | 1024 x 2 MiB = 2 GiB |

Two caveats are written down now. First, the documented TLB sizes are for
Sunny Cove and are only claimed to be the same for Willow Cove; E2a measures
them. Second, the 4 KiB STLB reach (8 MiB) equals the L3 size (8 MiB), so a
working-set sweep alone cannot separate the two. E2a's cache-resident design
and packed control exist for that reason.

## Fixed measurement rules

These are fixed before any data exists.

1. **Timer.** QPC (10 MHz, from env.txt). Each timed repetition runs at
   least 200 ms, so timer resolution adds under 0.001% error.
2. **Repetitions and the one statistic.** 1 warm-up plus 11 timed
   repetitions per point. The median is the only statistic used to test a
   hypothesis or fill a results table; min and max are shown as the spread.
   Every comparison inside a hypothesis (4 KiB vs. 2 MiB, test vs. control,
   alone vs. co-run) is measured in the same run with the points
   interleaved, so no hypothesis compares numbers from different runs.
   Minima are used in one place only: the closing re-run audit, to compare
   a whole run with its re-run, and it is labelled as such.
3. **Order.** The order of points is shuffled with a recorded seed, so
   drift is not aligned with any variable.
4. **Placement.** Sibling pairs come from the topology in env.txt
   (cores 0-3 = logical {0,1}, {2,3}, {4,5}, {6,7}). Measured threads use
   cores 1 to 3; core 0 (logical 0 and 1) is left to Windows. Every thread
   checks its CPU number throughout. A repetition with any migration is
   discarded and counted.
5. **Large pages.** Every page of every large-page buffer is checked with
   `QueryWorkingSetEx` before timing. One 4 KiB page in a "large" buffer
   fails the run. There is no fallback.
6. **Free memory.** Recorded at the start of every run. The largest
   buffer in any sweep is capped by the largest large-page buffer that
   Batch 1 actually allocates (H8).
7. **Definitions.**
   - Slowdown S = victim time with co-runner / victim time alone, at the
     same working set and page size.
   - Large-page benefit B(W) = time per access with 4 KiB pages / time per
     access with 2 MiB pages, at working set W.
   - Translation cost per access, Delta(N) = time per access of the TLB
     test minus time per access of its packed control at the same N (E2a).
   - Interaction I(N) = S with 4 KiB pages / S with the packed 2 MiB
     control, computed separately for the sibling and other-core
     placements.
   - Knee: the smallest N where Delta(N) rises above the previous plateau
     by more than the rule 8 threshold (taken relative to the control's
     time per access) and stays above it at the next two
     N. A knee is reported as the interval between the last N below and
     the first N above, never as a single number.
8. **When an effect counts.** A difference counts only if it is at least 5%
   and at least 3 times the larger relative spread ((max - min) / median)
   of the two points compared. Otherwise it is reported as "no measurable
   difference". A result that falls between a prediction and its falsifier
   is reported as "inconclusive": neither confirmed nor falsified.
9. **Interference.** A per-CPU logger runs beside every sweep. A repetition
   is flagged if any logical CPU not used by the benchmark averages over
   10% busy during it. Flagged points are re-run only where the flag is
   shown to move the value; originals are kept.
10. **Frequency.** Turbo cannot be pinned on this laptop (boost mode is
    hidden in the Balanced plan). Wherever VTune works under VBS, results
    are also given in cycles, so a frequency drop is not read as
    interference.
11. **Validation tolerances.** No check demands an exact count. VTune
    counters are compared with a first-principles estimate within a stated
    band, and if VTune does not work under VBS the counter checks are
    reported as not testable, not faked. Cache-set conflicts are not claimed
    to be absent: the access pattern spreads lines over sets by design, and
    the packed control measures whatever cache effect remains. Processed
    CSVs must reproduce byte for byte from raw data (deterministic code,
    achieved in ECSE 4320). Plots only have to regenerate without error;
    they are not byte-compared.

## Mechanism 1: SMT interference

**Question.** How much does a thread slow down when a second thread runs on
its SMT sibling, compared with a second thread on another physical core?

**Microbenchmark.** Victim and co-runner run the same kernel, with a start
barrier and measured overlap. Placements: alone, sibling (same core),
other core.

| # | Kernel | Prediction | Falsified if |
| --- | --- | --- | --- |
| H1 | FMA throughput (AVX2, at least 8 independent accumulators, enough to cover a 4-cycle FMA latency on 2 FMA ports; registers only) | Sibling S between 1.7 and 2.1: the two threads share the core's FMA units, which one thread already saturates. Other-core S at most 1.15, with anything above 1.00 explained by frequency. | Sibling S < 1.5, or other-core S > 1.15 once frequency is accounted for |
| H2 | FMA latency (one dependent chain) | Sibling S at most 1.10: one chain leaves the FMA units mostly idle, so two threads fit. | Sibling S > 1.20 |
| H3 | DRAM pointer chase, 64 MiB per thread, 2 MiB pages (no TLB effect) | Sibling and other-core S both at most 1.15: each thread waits on DRAM latency and leaves core resources free. | Either S > 1.30 |
| H4 | Streaming read, 64 MiB per thread | S at least 1.30 in both placements, because two readers share one DRAM channel (25.6 GB/s peak). Sibling and other-core S within 10% of each other. | S < 1.15 in both placements, or they differ by more than 10% |

**Expected failure mode.** SMT does not hurt latency-bound work (H2, H3),
so "SMT interference" is not one number. A frequency drop with two active
cores can look like interference. A sibling map that is assumed instead of
read puts both threads on separate cores and shows no effect.

## Mechanism 2: large pages

**Question.** How much does address translation cost per access at each
TLB level, and how much of it do 2 MiB pages remove?

**Why two experiments.** A random chase over a growing working set changes
TLB occupancy, cache occupancy, DRAM traffic and latency all at once, and
the 4 KiB STLB reach (8 MiB) equals the L3 size (8 MiB). So translation is
isolated first (E2a), and the realistic working-set sweep (E2b) is only
read through E2a's numbers.

**E2a: translation isolated from the caches.** A single thread chases a
random cycle through N cache lines, one line in each of N consecutive
pages. The line offset rotates through the cache set-index bits, so the N
lines spread over L1 and L2 sets. The data footprint is N x 64 B, at most
512 KiB at N = 8192, so it always fits the 1.25 MiB L2. Every test has a
packed control: the same N lines, in the same random order, stored
contiguously in one 2 MiB page. The control has the same cache footprint
and needs one TLB entry. Delta(N) = test - control is the translation cost. The page-table entries
the walker loads (64 KiB of PTEs at N = 8192) belong to the test only; they
are part of what translation costs, not a confound.
Variants:
- 4 KiB pages, N = 8, 16, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512, 768,
  1024, 1536, 2048, 3072, 4096, 6144, 8192.
- 2 MiB pages, one line per 2 MiB page, N = 8, 16, 24, 32, 48, 64 (128 MiB
  at N = 64). The 2 MiB STLB knee (1024 entries = 2 GiB) cannot be reached
  with 8 GB of RAM and is not tested.

**E2b: realistic working sets.** A random chase over all lines of W bytes,
with 4 KiB and 2 MiB pages in the same run, at three sizes only:
W = 64 KiB, 64 MiB and 128 MiB (capped by H8). Only B(W) is tested; it is
the realistic case the PDF's "huge pages x TLB misses" example points to.

| # | Prediction | Falsified if |
| --- | --- | --- |
| H5 | E2a, 4 KiB: two knees. The first lies in [48, 96] pages (64-entry L1 DTLB). The second lies in [1536, 3072] pages (2048-entry STLB). Below the first knee, Delta(N) is within the rule 8 threshold of 0. | No knee in either interval, or a knee anywhere else, or Delta below the first knee is not distinguishable from 0 |
| H6 | E2a, 4 KiB: the step at the second knee (STLB miss, a two-level page walk under VBS) is at least 3 times the step at the first knee (STLB hit). | The second step is under 2 times the first |
| H7 | E2a, 2 MiB: one knee in [24, 48] pages (32-entry L1 DTLB for 2 MiB pages), and Delta within the threshold of 0 below it. | No knee in [24, 48], or Delta distinguishable from 0 below 24 |
| H8 | Right after a fresh boot, a single 2 MiB-page buffer of at least 256 MiB can be allocated. Later in a session, allocation fails with error 1450 well before free memory runs out, as attempt 1 already showed for one page. | Less than 64 MiB can be allocated right after a fresh boot |
| H9 | E2b: B(64 KiB) is between 0.95 and 1.05, and B(W) is at least 1.20 at 64 MiB and 128 MiB. | B(64 KiB) outside 0.95-1.05, or B(128 MiB) < 1.10 |
| H10 | Counters, if VTune works under VBS (checked in Batch 2). In E2a with 4 KiB pages, between the knees most loads are STLB hits and almost none walk (walks per access below 0.1). At N = 8192, walks per access are at least 0.5 (with 2048 entries and 8192 pages in random order, about 1 - 2048/8192 = 0.75 is expected). | Walks per access at least 0.1 between the knees, or below 0.5 at N = 8192 |

**Expected failure mode.** Large pages remove nothing inside L1 DTLB reach
(H5, H9 at 64 KiB). They become unavailable when physical memory is
fragmented (H8, attempt 1). A chase whose lines share a few cache sets, or
a "large" buffer that silently got 4 KiB pages, would fake a TLB effect;
the packed control and the per-page check (rule 5) catch both.

## Interaction: large pages x SMT on the shared TLB

**Question.** Does sharing a core with a sibling thread raise translation
cost, and do 2 MiB pages remove that extra cost?

**Design.** E2a's chase is run by a victim and a co-runner, each over its
own N pages. Both use 4 KiB pages, or both use the packed 2 MiB control.
Placements are alone, sibling and other core. Caches are held equal
between the 4 KiB test and its control (rule 7), so I(N) compares SMT
slowdown with and without TLB pressure. The other-core placement shares no
TLB or L2 with the victim, so it is the control for the placement.

| # | Prediction | Falsified if |
| --- | --- | --- |
| H11 | At N = 1536 pages per thread, one thread's pages fit the STLB but the pair's (3072) do not. I_sibling is at least 1.20, and I_other is within 0.95-1.05. | I_sibling < 1.10, or I_other outside 0.95-1.05 |
| H12 | At N = 512 per thread (pair 1024, inside the STLB), I_sibling is within 0.95-1.05. | I_sibling outside 0.95-1.05 |
| H13 | At N = 6144 per thread, the victim already misses the STLB when alone, so I_sibling is at most 1.10. (6144 rather than 8192 keeps the pair's data, 768 KiB, well inside the shared 1.25 MiB L2.) | I_sibling > 1.20 |

**Expected failure mode.** If the STLB were statically split between
siblings whenever SMT is enabled, H11's extra cost would appear when
alone too, and H12 would fail. A turbo drop when the sibling wakes is
handled by rule 10.

## What is not predicted

NUMA (one node), cgroups and THP (Linux only), and prefetcher control
(no safe MSR access on Windows) are outside A1's design. The overview
explains why.
