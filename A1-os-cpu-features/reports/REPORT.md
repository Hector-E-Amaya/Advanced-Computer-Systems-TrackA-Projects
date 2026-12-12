# Project A1: Advanced OS and CPU Feature Exploration, Report

ECSE 4320/6320 Advanced Computer Systems, Track A (100 points). Intel Core
i3-1125G4 (Tiger Lake) laptop, Windows 11 with VBS, single-channel
DDR4-3200.

Two mechanisms and one interaction: SMT interference (microarchitectural
behaviour), large pages (memory management), and large pages x SMT on the
shared TLB. Pre-registered predictions and measurement rules:
[HYPOTHESES.md](HYPOTHESES.md), committed before any measurement (commit
5e3927b) and not edited afterwards; each verdict is tested against the
falsifier written there and scored in section 5. Every number below comes
from a file in `data/processed/` (also rendered in
[RESULTS_TABLES.md](RESULTS_TABLES.md)), made by `scripts/process.py` from
`data/raw/`; the file is named next to each table. AI-use note, including
the student's concerns about the tests and results: [AI-USE.md](AI-USE.md).

**Headline.**
- **SMT interference depends on the bottleneck.** A sibling running FMA
  throughput code slows each thread 1.87x (1.82x in cycles), a thread on
  another core 1.04x; latency-bound kernels lose nothing (0.82-1.02x).
  Two streaming siblings get 18.7 GB/s together, less than one thread
  alone (20.5 GB/s): "memory-bound" is not one resource.
- **Translation cost by TLB level (4 KiB pages):** 0 inside the 64-entry
  L1 DTLB, about 1.9 ns (7 cycles) per access for an STLB hit, a 9.72 ns
  step at the 2048-entry STLB, and 18-56 ns beyond it, where every walk is
  two-level under VBS. VTune confirms the levels (0.93-0.97 STLB hits per
  load between the knees; 0.58 walks per load at 8192 pages).
- **The interaction exists:** at 1536 pages per thread a busy sibling
  raises translation cost 3.2x (+12.2 ns per access), a co-runner on
  another core adds 0.09 ns, and 2 MiB pages remove the effect.
- **Where large pages do not help:** random chases over 64-128 MiB gain
  only 1.08-1.10x, because the walk is cheap next to the DRAM miss; and on
  this 8 GB laptop 2 MiB pages are only obtainable at boot.
- **AI-resilience checkpoint:** the FMA "throughput" kernel compiled to the
  latency kernel's single chain; caught by a physically impossible result,
  fixed, regression-checked and rerun (section 5.1).
- **Hypotheses:** 8 confirmed (one only in the planned run), 4 falsified,
  1 inconclusive (section 6).

## 1. System configuration and methodology

The PDF asks for two mechanisms and one interaction between them:

| Part | Mechanism | Question |
| --- | --- | --- |
| M1 | SMT interference (microarchitectural) | How much does a thread slow down when its SMT sibling is busy, compared with a busy thread on another core? Does the answer depend on what the thread bottlenecks on? |
| M2 | Large pages (memory management) | What does address translation cost at each TLB level, and how much of it do 2 MiB pages remove? |
| Interaction | Large pages x SMT on the shared TLB | Does a busy sibling raise translation cost, and do 2 MiB pages remove that extra cost? |

The source is `data/raw/env.txt` (commit 7324198) unless stated otherwise.

| Item | Value |
| --- | --- |
| CPU | Intel Core i3-1125G4 (Tiger Lake, Willow Cove): 4 cores, 8 threads, sibling pairs {0,1} {2,3} {4,5} {6,7} |
| Caches | L1d 48 KiB per core, L2 1.25 MiB per core (shared by the two siblings), L3 8 MiB |
| Memory | 8 GB, one DDR4-3200 DIMM, single channel, 25.6 GB/s peak |
| OS | Windows 11 Home build 26300, with VBS and Memory Integrity (HVCI) on, so every TLB miss is a two-level guest + SLAT walk |
| Compiler | gcc 16.2.0 (MSYS2, x86_64-w64-mingw32), `-std=c11 -O2 -Wall -Wextra -Werror -mavx2 -mfma` |
| Timer | QueryPerformanceCounter, 10 MHz; every timed repetition is at least 200 ms |
| Pinning | Victim on CPU 2. Sibling co-runner on CPU 3. Other-core co-runner on CPU 4. Core 0 is left to Windows. Each thread reads back its CPU throughout; a repetition with a migration would be discarded (none happened). |
| Frequency | The Balanced plan hides turbo control, so frequency is measured instead: VTune's CPU_CLK_UNHALTED.THREAD / REF_TSC per run (rule 10) |
| Large pages | Windows could not supply 2 MiB pages minutes after boot. A boot-time holder (`src/lp_holder.c`, scheduled task) keeps 256 MiB of 2 MiB pages. Every large-page buffer is checked page by page with QueryWorkingSetEx before timing. |
| Repetitions | 1 warm-up plus 11 timed repetitions per point. The median is the statistic; spread is (max - min) / median. Points within a comparison are interleaved in one run, with a recorded shuffle seed. |
| Effect threshold (rule 8) | A difference counts only if it is at least 5% and at least 3 times the larger spread of the two points |
| Counters | Intel VTune 2026.6, event-based sampling, elevated. Counts are sampled estimates (multiples of the sampling interval). |
| Runs | `b2_20261211T112129Z` (all plans), `b2_20261211T114509Z` (H1 rerun after B1-11), `b2_20261211T115059Z` (H7 extension, rule 9 reruns, allocation repeats, H8), and `vt_20261211T112716Z` plus `vt_20261211T114531Z` (counters). Each folder's `meta.txt` holds the commit, uptime, free memory, power, load and plan hashes. |

**Correctness (PDF common requirement 4).**
- `scripts/test.sh` passes on the laptop (30 of 30 in its quick mode after
  the last change): topology against `data/raw/env.txt`, pinning read-back,
  page-by-page large-page verification, CSV invariants and seed
  determinism. `src/test_chase.c` adds 36 portable checks of the chase
  layouts and kernels.
- 7 deliberate bugs (mutants) are each caught by their test: power-of-two
  stride, two-cycle chase, wrong sibling, no affinity, silent 4 KiB
  fallback, missing co-runner, and the merged FMA chains of B1-11.
- Every raw row passed the gate: no migration, minimum time met, co-run
  overlap confirmed, expected counts and seeds.
- VTune counters were checked against first principles before use; for
  example, fma_tp retires about 13 instructions per 5.4 cycles (IPC 2.33).
- `scripts/test_process.sh` regenerates every processed CSV from the raw
  data and compares the bytes.

**Background load (rule 9; `data/processed/rule9_busy.csv`, `rule9_rerun.csv`).**
This laptop idles at 15-22% total CPU, so rule 9's 10% threshold flags 217
of the 935 timed repetitions in the main run (the 33 excluded pre-fix H1
rows are not counted). The extension run started right after test runs
(load 27/19/24%), so 416 of its 429 repetitions are flagged. Rule 9 says
to rerun a point only where the flag moves the value (the median):
- 60 points have a spread under 5%, so no subset of their repetitions can
  move the median by 5%.
- 33 points have enough unflagged repetitions, and dropping the flagged
  ones moves the median by less than 5%.
- 5 points could not be tested or moved. They were rerun with their
  partner points (9 points in `rule9_rerun.csv`), and 6 of the 9 reran
  within 5% of the original. Two packed controls (N = 256 and 512) were
  9.5% and 6.5% high, inflated by interference; the rerun values (1.38 ns)
  match every other L1d control. H1 other-core went from 1.566 to 1.666
  ns; within the rerun, S_other is 1.666 / 1.524 = 1.09, still at or below
  1.15. No verdict changes.
- The extension run (H7 extension, the allocation repeats of section 3.3,
  and the reruns above) was not rerun: 17 of its 39 points have fewer than
  3 unflagged repetitions. Its conclusions still hold: the largest effect
  of the flag on any testable point is 7.5% (the E2a N = 512 control),
  while the H7 knee is a 140% step (1.38 to 3.31 ns) and the section 3.3
  discrepancy is a factor of 3, also seen in the tested interaction-run
  point (5.59 ns, not moved). Individual values from that run carry this
  caveat.

## 2. Mechanism 1: SMT interference (microarchitectural behaviour)

### 2.1 Question, hypotheses and design

Fixed in [HYPOTHESES.md](HYPOTHESES.md) before any measurement (the PDF's required structure).

| Item | Design |
| --- | --- |
| Question | How much does a thread slow down when its SMT sibling is busy, compared with a busy thread on another core? Does the answer depend on what the thread bottlenecks on? |
| Microbenchmark | victim and co-runner run the same kernel (FMA throughput, FMA latency, DRAM chase, stream) with a start barrier and measured overlap |
| Controlled variables | pinning (victim CPU 2, sibling 3, other core 4), clock measured (rule 10), interleaved points, 11 timed repetitions |
| Metrics | slowdown S, S in cycles, IPC |
| Expected failure mode | SMT does not hurt latency-bound work; a frequency drop can look like interference |

**Hypotheses (prediction; falsifier in HYPOTHESES.md).**

- **H1**, FMA throughput: sibling S 1.7-2.1 (one thread already fills the FMA units); other-core S at most 1.15, any excess explained by frequency.
- **H2**, FMA latency: sibling S at most 1.10 (one chain leaves the FMA units mostly idle).
- **H3**, DRAM chase, 64 MiB, 2 MiB pages: both S at most 1.15 (each thread waits on DRAM latency).
- **H4**, stream read, 64 MiB: S at least 1.30 in both placements (one shared DRAM channel), sibling and other-core within 10% of each other.

### 2.2 Results: SMT interference depends on the bottleneck (H1-H4)

![m1_slowdown](../plots/m1_slowdown.png)

Source: `data/processed/m1_slowdown.csv`, `vtune.csv`.

| Kernel | Alone (ns) | S sibling | S other | S sibling in cycles | Clock ratio alone / sibling / other |
| --- | --- | --- | --- | --- | --- |
| H1 FMA throughput (10 chains, per 10 FMAs) | 1.511 | 1.866 | 1.036 | 1.815 | 1.798 / 1.749 / 1.776 |
| H2 FMA latency (1 chain, per FMA) | 1.341 | 0.822 | 1.010 | 0.822 | 1.834 / 1.835 / 1.821 |
| H3 DRAM chase, 64 MiB, 2 MiB pages | 90.67 | 1.023 | 1.022 | 1.023 | 1.740 / 1.740 / 1.737 |
| H4 stream read, 64 MiB (per 64 B line) | 3.122 | 2.195 | 1.729 | 2.186 | 1.835 / 1.827 / 1.797 |

- **H1, throughput-bound.**
  - Alone, 10 independent FMAs take 1.511 ns, which is 5.4 cycles at the measured clock (1.798 x the TSC rate, 3.59 GHz; the TSC runs at 1.997 GHz, measured against QPC by the A3 runner on this laptop, `A3-membership-filters/data/raw/b2_20261211T133430Z/build_fix.log`). That is close to the 5-cycle floor of 2 FMA ports, so one thread fills the FMA units.
  - A sibling running the same code nearly halves each thread's share: S = 1.87, or 1.82 in cycles, because the busy sibling lowers the clock by about 3%.
  - On another core, S = 1.04, or 1.02 in cycles: the two-core turbo drop that rule 10 anticipated (clock ratio 1.798 to 1.776) accounts for about a third of the 3.6%. The remaining 2% is under rule 8's threshold (28%, from the 9.4% other-core spread), so it is no measurable difference.
  - VTune agrees: IPC is 2.33 alone (about 13 instructions per 5.4 cycles) and 1.47 per thread with the sibling.
- **H2 and H3, latency-bound.** One dependent chain, whether an FMA chain or DRAM misses, leaves the core idle most of the time, so a sibling costs nothing: S is 0.82 and 1.02. The H2 result goes further than predicted: the chain runs about 4.9 cycles per FMA alone and 4.0 with a busy sibling, at the same clock (1.834 vs 1.835). The prediction did not foresee this. A plausible cause is that the core's issue or forwarding behaviour changes when both threads are active, but it was not isolated. Rule 8 says the difference does not count (the 0.18 drop is under 3 x the 11% sibling spread), so it stays an observation.
- **H4, bandwidth-bound: falsified, and the reason is instructive.**
  - One reader streams 64 B / 3.122 ns = 20.5 GB/s.
  - Two readers on different cores get 2 x 64 / 5.40 = 23.7 GB/s together, 93% of the 25.6 GB/s peak. So other-core S = 1.73 is DRAM sharing, as predicted.
  - Two siblings get only 2 x 64 / 6.85 = 18.7 GB/s, less than one thread alone. The siblings share one core's miss-handling resources (fill buffers, the L2 queue to memory), so the bottleneck moves from DRAM to the core.
  - The hypothesis assumed both placements share only the DRAM channel. That is the failure mode: "memory-bound" is not one resource.

## 3. Mechanism 2: large pages and the TLB (memory management)

### 3.1 Question, hypotheses and design

Fixed in [HYPOTHESES.md](HYPOTHESES.md) before any measurement (the PDF's required structure).

| Item | Design |
| --- | --- |
| Question | What does address translation cost at each TLB level, and how much of it do 2 MiB pages remove? |
| Microbenchmark | E2a: one line in each of N pages against a packed control in one 2 MiB page (Delta = test - control); E2b: chase over all lines of W bytes, 4 KiB vs 2 MiB |
| Controlled variables | cache footprint held equal by the packed control, large pages verified page by page, data inside L2 |
| Metrics | Delta(N) and its knees, B(W), walks and STLB hits per load |
| Expected failure mode | large pages remove nothing inside L1 DTLB reach; they become unavailable when memory fragments |

**Hypotheses (prediction; falsifier in HYPOTHESES.md).**

- **H5**, E2a, 4 KiB: two knees, in [48, 96] pages (64-entry L1 DTLB) and [1536, 3072] pages (2048-entry STLB); Delta indistinguishable from 0 below the first.
- **H6**: the step at the second knee (a two-level walk under VBS) is at least 3x the step at the first (an STLB hit).
- **H7**, E2a, 2 MiB: one knee in [24, 48] pages (32-entry L1 DTLB for 2 MiB pages), Delta about 0 below it.
- **H8**: right after a fresh boot a 2 MiB-page buffer of at least 256 MiB can be allocated; later in a session allocation fails (error 1450) before free memory runs out.
- **H9**, E2b: B(64 KiB) within 0.95-1.05; B(W) at least 1.20 at 64 and 128 MiB.
- **H10**, counters: between the knees most loads are STLB hits with under 0.1 walks per access; at least 0.5 walks per access at 8192 pages.

### 3.2 Translation cost by TLB level (E2a; H5, H6, H10)

![e2a_tlb](../plots/e2a_tlb.png)

Source: `data/processed/e2a_delta.csv`, `e2a_knees.csv`; counters in `vtune.csv`.

![vtune_h10](../plots/vtune_h10.png)

E2a chases one cache line in each of N pages, against a packed control that holds the same N lines in one 2 MiB page. Delta = test - control removes the cache effect. With 4 KiB pages:

| N range | Delta (ns) | What it is |
| --- | --- | --- |
| 8-64 | 0.00 | all translations in the 64-entry L1 DTLB |
| 96-1536 | about 1.9 (7 cycles) | L1 DTLB miss, STLB hit (VTune: 0.93-0.97 STLB hits per load, 0 walks) |
| 2048 | 11.6 | STLB capacity (2048) reached: page walks begin |
| 3072-8192 | 18.1 to 55.6 | more walks, each slower as the page-table entries fall out of the caches (VTune: 0.58 walks per load at 8192) |

- The knees fall at (64,96] and (1536,2048], inside the predicted intervals and matching the documented 64-entry L1 DTLB and 2048-entry STLB (H5).
- The first step is 1.91 ns and the step at the STLB knee is 9.72 ns, a ratio of 5.1 (H6). The cost keeps climbing past the knee with no second plateau, because a walk's own loads (guest page tables, plus the SLAT tables under VBS) miss in more cache levels as N grows.
- The packed control rises once, from 1.37 to 3.81 ns between N = 768 and 1024, which is the L1d boundary (48 KiB / 64 B = 768 lines). The control exists so that this step does not look like a TLB effect; Delta removes it.

### 3.3 The STLB knee depends on the allocation (negative result)

Source: `data/processed/alloc_repeat.csv`.

| Measurement of 4 KiB, N = 1536, alone | Delta (ns) |
| --- | --- |
| planned E2a run | 1.92 |
| interaction run | 5.59 |
| four separate allocations, one later run | 5.71, 5.94, 5.98, 6.08 |

In 5 of 6 measurements, 1536 pages already partly miss the STLB. Within each run the point is tight (spread 1-12%), so this is not noise: it depends on which buffer and run it is. At N = 6144 the four allocations give Delta from 32.4 to 48.8 ns.

The likely cause is that the STLB's usable capacity is below 2048 for some address layouts, or that it is shared with whatever Windows runs on the idle sibling CPU 3. The design cannot tell these apart.

Consequence: the second knee of H5 is "near 1536-2048 pages", not reliably inside (1536, 2048]. The H5 and H6 verdicts stand for the planned run only.

### 3.4 2 MiB pages (H7)

The planned 2 MiB series ended at N = 64, one size after the expected knee. Rule 7 needs two sizes after a rise to call it a knee, so the planned run could not confirm one. This was a planning error, logged in AI-USE as B3-1.

The extension run (same design, N = 8 to 96) gives Delta about 0 up to N = 32 and 1.93 ns from N = 48 to 96. That is the 32-entry 2 MiB L1 DTLB, with the same STLB-hit cost as for 4 KiB pages.

### 3.5 Large pages over a session (H8)

Source: `data/processed/h8_large_pages.csv`.

- The boot-time holder got 256 MiB of 2 MiB pages in one section at 18 s uptime.
- One hour into the session, with the holder disabled for the test, Windows gave one 2 MiB page and refused a 4 MiB buffer (error 1450) while 1887 MiB were free. That matches the prediction.
- But AI-USE B1-7 records a 64 MiB refusal at 4 min uptime, which meets the falsifier's condition if "right after boot" means minutes. The verdict is inconclusive.

The practical finding is stronger than the hypothesis: on an 8 GB laptop, large pages must be taken in the first seconds after boot or not at all.

### 3.6 Realistic working sets: large pages barely help (H9, negative case)

![e2b_benefit](../plots/e2b_benefit.png)

Source: `data/processed/e2b_benefit.csv`.

| W | 4 KiB (ns) | 2 MiB (ns) | B |
| --- | --- | --- | --- |
| 64 KiB | 3.802 | 3.804 | 0.999 |
| 64 MiB | 98.48 | 91.13 | 1.081 |
| 128 MiB | 104.97 | 95.74 | 1.096 |

- A random chase over 64-128 MiB costs about 91-96 ns per step in DRAM latency.
- 4 KiB pages add only 7-9 ns, so B is about 1.1, short of the predicted 1.20. Under rule 8 neither difference even counts, because the 4 KiB spreads are 10-21%.
- The page walk is cheap next to the miss it precedes: for 128 MiB the leaf page-table entries take 256 KiB, which stays cached, so a walk costs about one L2 or L3 hit.
- This is the PDF's "where the technique does not help" case: large pages pay off when translation is a large share of the access (E2a), not when DRAM latency dominates.

## 4. Interaction: large pages x SMT on the shared TLB

### 4.1 Question, hypotheses and design

Fixed in [HYPOTHESES.md](HYPOTHESES.md) before any measurement (the PDF's required structure).

| Item | Design |
| --- | --- |
| Question | Does a busy sibling raise translation cost, and do 2 MiB pages remove that extra cost? |
| Microbenchmark | E2a's chase run by victim and co-runner over their own N pages, 4 KiB or packed control |
| Controlled variables | as M2, plus placements alone / sibling / other core |
| Metrics | I(N) = S_4k / S_ctrl, and the additive Delta with and without a co-runner |
| Expected failure mode | a statically split STLB; a turbo drop when the sibling wakes |

**Hypotheses (prediction; falsifier in HYPOTHESES.md).**

- **H11**: at 1536 pages per thread (the pair's 3072 overflow the STLB), I_sibling at least 1.20 and I_other within 0.95-1.05.
- **H12**: at 512 pages per thread (the pair fits), I_sibling within 0.95-1.05.
- **H13**: at 6144 pages per thread (the victim already misses alone), I_sibling at most 1.10.

### 4.2 Results: a busy sibling raises translation cost (H11-H13)

![interaction](../plots/interaction.png)

Source: `data/processed/interaction.csv`.

| N per thread | Delta alone | Delta with sibling | Delta with other core | I_sibling | I_other |
| --- | --- | --- | --- | --- | --- |
| 512 (pair 1024) | 1.91 | 1.92 | 1.92 | 0.626 | 0.999 |
| 1536 (pair 3072) | 5.59 | 17.81 | 5.69 | 2.297 | 1.007 |
| 6144 (pair 12288) | 40.69 | 86.65 | 82.76 | 2.031 | 1.937 |

- **N = 1536 (H11, confirmed): the interaction exists.**
  - One thread's 1536 pages fit the 2048-entry STLB, but the pair's 3072 do not.
  - With a sibling, translation cost rises by 12.2 ns per access, a 3.2 x increase. A co-runner on another core, which has its own STLB, adds 0.09 ns.
  - With the packed 2 MiB control (one STLB entry per thread) the sibling adds nothing (S_ctrl = 1.001). So 2 MiB pages remove the SMT interference here.
  - This is the "huge pages x TLB misses" interaction the PDF names, measured directly.
- **N = 512 (H12, falsified): the hypothesis's metric was flawed.**
  - I = S_4k / S_ctrl is 0.63 because the control itself slows 2.79 x with a sibling: two packed 32 KiB sets overflow the shared 48 KiB L1d.
  - The 4 KiB test slows by the same absolute amount (+2.45 ns), so its ratio is smaller.
  - In absolute terms, translation cost does not change with a sibling at all: Delta is 1.91 alone and 1.92 with the sibling. That is exactly the mechanism H12 described.
  - A ratio of ratios is misleading when the two baselines differ. The additive Delta is the right measure, and the table shows it. Logged as W4.
- **N = 6144 (H13, falsified): an unexplained cross-core effect.**
  - The sibling doubles translation cost (+46 ns), as predicted against. A co-runner on another core does almost the same (+42 ns), even though it shares no TLB and no L2 with the victim.
  - So at this size the extra cost is not STLB sharing. It is something both placements share: the L3 and memory path that the page walks use, or the hypervisor's second-level tables, which are the same for both threads of one process.
  - A later VTune run traced the victim thread in each placement (below). It narrows the cause but does not settle it.
  - Together with 3.3, this shows that past the STLB, page-walk cost on this machine is sensitive to everything around it.

**H13 counters (follow-up run).** Source: `data/processed/h13_threads.csv`,
from `data/raw/vt_20261211T191823Z/` (VTune, per thread). The victim is
the thread that retired the most instructions (the main thread, which
runs the victim chase); per-load values use its own counts.

| Victim, N = 6144, 4 KiB | Walks per load | Cycles with a walk active, per walk | L3 misses per load | Cycles per load | Clock / TSC | Median ns per access (this run) |
| --- | --- | --- | --- | --- | --- | --- |
| alone | 0.613 | 42.9 | 0.178 | 107.4 | 1.828 | 44.96 |
| other-core co-runner | 0.538 | 43.6 | 0.273 | 120.1 | 1.617 | 74.30 |
| sibling co-runner | 0.789 | 45.2 | 0.005 | 54.6 | 1.663 | 20.34 |

- **This run did not reproduce the main run's sibling result.** In the
  main run the sibling made the victim 2.0x slower (90.5 against 44.5 ns,
  `points.csv`); here its accesses took 20.2-39.6 ns, faster than alone.
  The alone (45.0 against 44.5 ns) and other-core (74.3 against 86.6 ns)
  points are near the main run. The sibling run had the least free memory
  (386 MiB, against 1,051 alone) and 3 of 3 timed repetitions
  busy-flagged. So these counters describe this run, and H13's verdict,
  which rests on the main run, stands.
- **A walk takes the same time in every placement** (42.9-45.2 cycles).
  Longer walks, which second-level (hypervisor) tables or a contended
  walk path would cause, are not what slows the victim here.
- **Within this run, time per access follows L3 misses, not walks.**
  Other-core: fewer walks per load than alone (0.538 against 0.613) but
  53% more L3 misses per load (0.273 against 0.178), and slower. Sibling:
  more walks (0.789) but almost no L3 misses (0.005), and faster. The
  victim's 6144 lines (384 KiB) should fit its 1.25 MiB L2, yet alone it
  misses L3 on 18% of its loads. Why the same working set misses L3 at
  such different rates in three runs of one process was not measured. Its
  physical page placement differs per run, and cache-set conflicts from
  it are a candidate that this study did not control.
- The clock with a busy co-runner is 1.617-1.663 against 1.828 alone,
  which accounts for part of the other-core slowdown, as rule 10 says.
- What remains open: why the main run's other-core point is 2x alone.
  The counters point to the data's L3 misses rather than translation, but
  that is from a different run, so it is a lead, not a result.

## 5. AI-resilience checkpoint and pitfalls



### 5.1 AI-resilience checkpoint (PDF A1 requirement)

The plausible but flawed design is B1-11 in [AI-USE.md](AI-USE.md).

- The FMA-throughput kernel (written with AI help) declared 10 independent accumulators, but started them all at the same value.
- Every accumulator then computed identical numbers, and gcc -O2 proved it and merged them into one dependency chain. The "throughput" kernel compiled to exactly the latency kernel's loop.
- Timing alone could not show it: one chain at about 5 cycles per iteration and 10 chains at 5 cycles take the same time alone.
- The Batch 2 gate caught it because the sibling run came out faster than physically possible: 10 FMAs in 4 cycles on 2 FMA ports. VTune showed identical IPC for both kernels, and disassembly confirmed it.
- Fix: distinct starting values. A regression check counts the distinct FMA registers in the generated code (10), and a mutant with equal starts must fail it.
- H1 was rerun. The wrong data stays in the raw folder and is excluded, listed in `data/processed/excluded.csv`.

### 5.2 Catalog: every case where a technique did not help or a naive setup would mislead

Section 5.1 is the featured case. The tables list every such case found
during the project (PDF common requirement 6). IDs such as B1-11, W4 or
"concern 2" refer to [AI-USE.md](AI-USE.md).

**A. The expected technique did not help**

| # | Expected | Measured | Why | Evidence |
| --- | --- | --- | --- | --- |
| A1 | 2 MiB pages speed up a random chase over a large working set | B = 1.081 at 64 MiB and 1.096 at 128 MiB (predicted >= 1.20); neither difference counts under rule 8 | the walk's page-table entries stay cached, so a walk costs about one L2 or L3 hit next to a 91-96 ns DRAM miss | 3.6, `e2b_benefit.csv` |
| A2 | 2 MiB pages help a small working set | Delta 0.00 for N <= 64 pages; B(64 KiB) = 0.999 | every translation already hits the L1 DTLB | 3.2, 3.6 |
| A3 | Large pages can be requested when needed | one hour into the session, one 2 MiB page succeeds and 4 MiB fails (error 1450) with 1887 MiB free | physical memory fragments; only a holder started at boot keeps a pool | 3.5, `h8_large_pages.csv` |
| A4 | A second hardware thread adds throughput | FMA throughput: S = 1.87 per thread (one thread already fills the FMA units); stream: two siblings 18.7 GB/s, below one thread's 20.5 | the siblings share the FMA ports, and one core's miss-handling resources | 2.2, `m1_slowdown.csv` |
| A5 | The STLB knee is a fixed 2048 pages | Delta at 1536 pages is 1.92 ns in the planned run but 5.59-6.08 ns in five other allocations | usable STLB capacity depends on the address layout, or on what Windows runs on the sibling | 3.3, `alloc_repeat.csv` |

**B. A naive or AI-generated setup or claim would have misled**

| # | Naive setup / claim | What it would have reported | Caught by, and fix | Evidence |
| --- | --- | --- | --- | --- |
| B1 | FMA "throughput" kernel with 10 accumulators started at the same value (AI-written) | a latency chain measured as throughput; a sibling result faster than 2 FMA ports allow | Batch 2 gate, VTune IPC and disassembly (B1-11, W3); distinct starts, a register-count check and a mutant; H1 rerun | 5.1, `excluded.csv` |
| B2 | A random chase over a growing working set as the TLB benchmark (the AI's first design) | TLB, cache, DRAM traffic and locality changing at once | **concern 2**: E2a with a packed control isolates translation | 2, 3.2 |
| B3 | A knee at 1.5x the L2-resident time | a "TLB knee" at the L2 boundary (1.25 MiB), and STLB reach (8 MiB) indistinguishable from L3 | **concern 3**: knees defined on Delta(N) (rule 7) | 3.2 |
| B4 | One large-page allocation per test group | error 1450 per group and a restart per run | **concern 7**, B1-6: one verified pool per sweep | 1 |
| B5 | "Close your apps" and "large pages need elevation" (AI claims) | wasted restarts; a wrong setup requirement | W1, W2: measured and retracted | AI-USE |
| B6 | A 64 MiB large-page allocation as a code test | a failing test caused by the machine's memory state, not the code | B1-7: the test checks one verified page; the refusal became H8 evidence | 3.5 |
| B7 | `expect "msg $(tail ...)" $?` in the test runner | a failing test printed as PASS | B1-8: status saved first; A/B in bash | AI-USE |
| B8 | A start gate waiting for CPU load under 15% | a run that waits 10 minutes and fails on this laptop (idle load 15-22%) | **concern 9**: the gate excludes only start-up bursts; load is recorded per repetition (rule 9) | section 1 (background load) |
| B9 | A ratio of ratios, I = S_4k / S_ctrl (the AI-written H12 metric) | I = 0.63 although translation cost did not change (Delta 1.91 vs 1.92) | W4: the additive Delta is reported beside the frozen metric | 4.2 |
| B10 | VTune's "PASS" as proof the counters are right | it only meant that a report existed | each counter checked against a first-principles estimate before use | section 1 (correctness) |
| B11 | A packed control rising at the L1d boundary | a cache step mistaken for a TLB step | Delta = test - control removes it | 3.2 |
| B12 | Report claims not traced to data | "every untestable point was rerun", "269 of 1056", the turbo drop overstated; wrong section numbers in the scorecard | closing audit A-1 to A-3 and the final review (R-1) | AI-USE |

## 6. Hypotheses scorecard

Source: `data/processed/verdicts.csv`.

| # | Prediction (short) | Measured | Verdict |
| --- | --- | --- | --- |
| H1 | FMA throughput: sibling S 1.7-2.1, other S <= 1.15 | sibling 1.866, other 1.036 | confirmed |
| H2 | FMA latency: sibling S <= 1.10 | sibling 0.822, other 1.010 | confirmed (sibling is faster, see 2.2) |
| H3 | DRAM chase: both S <= 1.15 | sibling 1.023, other 1.022 | confirmed |
| H4 | Stream: both S >= 1.30, within 10% of each other | sibling 2.195, other 1.729 (27% apart) | falsified |
| H5 | 4 KiB knees in [48,96] and [1536,3072] | (64,96] and (1536,2048] in the planned run | confirmed in the planned run; the second knee did not reproduce (3.3) |
| H6 | STLB-miss step >= 3 x STLB-hit step | 9.72 / 1.91 = 5.09 | confirmed (planned run) |
| H7 | 2 MiB knee in [24,48] | (32,48] | confirmed (extension run, see 3.4) |
| H8 | >= 256 MiB right after boot; error 1450 later | 256 MiB at 18 s uptime; at 1 h, 2 MiB passes and 4 MiB fails with 1887 MiB free | inconclusive (3.5) |
| H9 | B(64 KiB) ~ 1; B >= 1.20 at 64 and 128 MiB | 0.999, 1.081, 1.096 | falsified (3.6) |
| H10 | walks per load < 0.1 between the knees, >= 0.5 at N = 8192 | 0.000-0.003, and 0.580 | confirmed |
| H11 | N = 1536: I_sibling >= 1.20, I_other 0.95-1.05 | 2.297 and 1.007 | confirmed |
| H12 | N = 512: I_sibling 0.95-1.05 | 0.626 | falsified (metric flaw, see 4.2) |
| H13 | N = 6144: I_sibling <= 1.10 | 2.031 | falsified (4.2) |

Of the 13 hypotheses, 8 are confirmed (H5 only in the planned run), 4 are falsified and 1 is inconclusive.

## 7. Limitations

- One machine and one boot. Each verdict comes from one run of interleaved points, as rule 2 requires. Section 3.3 shows that page-walk-bound points can move between runs.
- VTune counts are sampled. Small counts (one sampling interval) are coarse. Counters were collected for the H10, rule 10 and H13 runs only, not for every point.
- The STLB sizes come from Sunny Cove documentation, because CPUID leaf 0x18 is empty under the hypervisor. The knees agree with them.
- The cause of the H2 latency change with a busy sibling, and of the cross-core walk cost at N = 6144, was not isolated. The H13 counter run (4.2) rules out longer walks and points to L3 misses, but it did not reproduce the main run's sibling slowdown.

Build, test, measurement and processing commands are in
[../README.md](../README.md).
