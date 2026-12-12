# Project A4: Concurrent Data Structures and Memory Coherence, Report

ECSE 4320/6320 Advanced Computer Systems, Track A (130 points). Intel Core
i3-1125G4 (Tiger Lake) laptop, Windows 11, single-channel DDR4-3200.

Pre-registered predictions: [HYPOTHESES.md](HYPOTHESES.md), committed before
any measurement (commit 578a4f0) and not edited afterwards; each verdict is
tested against the falsifier written there and scored in section 7. Every
number below comes from a file in `data/processed/` (also rendered in
[RESULTS_TABLES.md](RESULTS_TABLES.md)), made by `scripts/process.py` (E2-E6)
or `scripts/process_vtune.py` (E7, hardware counters) from `data/raw/`. The
file is named next to each table; differences and ratios in the text are
plain arithmetic on those numbers. AI-use note, including the student's
concerns about the tests and results: [AI-USE.md](AI-USE.md).

**Headline.**
- **The coarse lock never scales:** all 36 multi-thread coarse points are
  slower than 1 thread (S(4) 0.40-0.91). Its Karp-Flatt "serial fraction"
  is 1.14-2.97 at 4 threads, above Amdahl's ceiling of 1: the lock handoff
  is a cost that grows with p, not serial work.
- **Lock striping (1024 stripes) scales:** lookups reach S(4) = 3.25-3.42
  at every size and 106 Mops/s at 8 threads (coarse 13.3), and the mixed
  p99 stays within 1.17x of 1 thread at 10^6 while coarse's grows 75x.
- **Coherence hot spots, measured:** same-line atomic counters are 4.5x
  (2 cores) and 9.4x (4 cores) slower; one shared element count costs 42%
  at 8 threads; on a cached table, updates take 0.67 loads per operation
  from another core's cache (bucket heads and nodes) against 0.0009 for
  lookups (VTune).
- **Where techniques do not help:** a reader-writer lock is 1.37x *slower*
  than a plain lock for short reads; padding 1024 stripes buys nothing.
- **Correctness:** 59 table checks, randomized and sequential-replay stress,
  ThreadSanitizer and Helgrind, 5 mutants, and an invariant gate after
  every one of the 1,848 timed repetitions (0 failures). Two of the
  mutants are race-free bugs that no race detector reports.
- **Hypotheses:** 5 confirmed, 3 falsified, 2 inconclusive (section 7).

## 1. System configuration and methodology

The source is `data/raw/env.txt` (captured at commit 578a4f0), unless stated
otherwise. Same laptop as A1 to A3.

| Item | Value |
| --- | --- |
| CPU | Intel Core i3-1125G4: 4 cores, 8 threads, siblings {0,1} {2,3} {4,5} {6,7} |
| Caches | L1d 48 KiB per core, L2 1.25 MiB per core, L3 8 MiB shared, 64-byte lines |
| Memory | 8 GB, one DDR4-3200 channel; at least 980 MiB free during the run (`checks.csv`) |
| OS | Windows 11 Home build 26300, VBS and HVCI on |
| Compiler | gcc 16.2.0 (MSYS2), `-std=c11 -O2 -g -Wall -Wextra -Werror` |
| Lock | SRWLOCK on Windows (measured); `pthread_rwlock` on Linux (used only for ThreadSanitizer and Helgrind) |
| Frequency | Windows Balanced plan; the turbo mode is hidden in this plan (`env.txt`: PERFBOOSTMODE). The clock is not fixed. Speedups therefore include any turbo drop as more cores get busy (R6). E7 measures it for the counter runs (5.2): about 4-10% lower with 4 busy cores than with 1. SMT is on. |
| Threads | Pinned in A2's order (CPUs 2, 4, 6, 0, then 3, 5, 7, 1), so 1-4 threads use one CPU per core and 8 threads use both siblings of every core. Each thread records rdtsc after a spin barrier; wall time runs from the earliest start to the latest end. A migration would invalidate the row; none happened. |
| Repetitions | 7 per point, interleaved in a shuffled order. A point that spread more than 10% got one more set of 7 (76 of 188 points). The median is the statistic (R1). Operations per repetition were calibrated to about 150 ms; 20 repetitions of 2 points came in under the 100 ms target (`checks.csv`; shortest 59.6 ms; the two points, from `run.csv`, are insert-only striped at n = 10^4 with 2 and 4 threads). |
| Correctness gate | After every repetition, outside the timer: the structural check, size = size before + inserts - erases, and no find returning another key's value (R3). 0 failures in 1,848 repetitions. |
| Latency (E6) | 2^16 single operations per thread, each timed with `rdtscp` and fences; the median cost of an empty timed region (15-17 ns) is subtracted |
| Background load | Per repetition, the busiest CPU outside the run; flagged above 10% (R4). Verdicts are recomputed from unflagged repetitions. At 8 threads there is no CPU outside the run, and latency repetitions shorter than one 15.6 ms clock tick cannot be checked: those 456 rows are "untestable" and stated as such. |
| Run | `data/raw/b2_20261211T161939Z/` (188 points, 6.6 minutes, seed 4004). It was started through a Remote Control session on the otherwise idle laptop on AC power; that session's own process is background load the run could not remove. `meta.txt`: 271 processes, uptime 5.4 h. |

Run-level checks (`checks.csv`):

| Rows | Points | Migrated | Flagged rows | Untestable rows | All-flagged points | Median spread | Spread > 10% after the extra set |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1848 | 188 | 0 | 405 | 456 | 0 | 9.4% | 75 |

No point was load-hit, so the R4 rerun was empty. The spread is high, and
section 5.4 shows why. In 12 points the repetitions fall into two
clusters, so the median (and with it some verdicts) depends on how many
repetitions land in each.

**Hardware counters (E7)** were collected in a separate elevated VTune
run; its method (two runs per configuration, difference of the two) is in
section 5.2.

**Workloads and sizes.** Workloads (E2): lookup-only (50% hits); insert-only (from empty to n
keys, threads insert disjoint parts); update-heavy (50% insert, 50%
erase); mixed 70/30 (70% find, 15% insert, 15% erase). Table sizes are
n = 10^4, 10^5 and 10^6 keys. The table is about 0.3 MiB at 10^4 (inside
one core's L2), 3.1 MiB at 10^5 (inside L3) and 31 MiB at 10^6 (DRAM).
Threads: 1, 2, 4 and 8. 8 is every logical CPU of this machine, so 16 is
not possible.

## 2. Data structure and synchronization strategies

How does a hash table behind one global lock compare with the same table
behind lock striping? Where do lock contention, coherence traffic and
false sharing set the limits of each? All code is my own (`src/ht.c`).

| Part | Design |
| --- | --- |
| Data structure | Separate chaining, 64-bit keys and values; `insert` (fails if present), `find` (copies the value out), `erase`, `size`, and a structural check. The bucket count is fixed (load factor 1.0), so there is no resize. |
| Baseline (PDF: mandatory) | **coarse**: one global lock (Windows SRWLOCK, exclusive) taken by every operation |
| Second strategy | **striped**: S = 1024 stripes; bucket b is guarded by stripe b mod S; each stripe holds its lock and its own element count on its own 64-byte line. Coarse is the same code with S = 1, so the only difference is how finely the lock is split. |
| Variants (one knob each) | **coarse_rw**: `find` takes the global lock in shared mode (E3). **striped_unpad**: 16-byte stripes, 4 per line (E4b). **striped_gsize**: one shared atomic element count instead of per-stripe counts (E5). |
| Memory | Per-thread free lists refilled from 64 KiB chunks; chunks are freed only at destroy, so a reused node is never read through a stale pointer |

Invariants (I1-I5), the lock order and the memory-safety argument are
written in the header of `src/ht.c`; the tests check every invariant
(below and section 3.1). In short: a key lives only in its own bucket's chain; no key
appears twice; each stripe's count equals its nodes; chains have no
cycles; a node is in exactly one chain or free list. `insert`, `find` and
`erase` hold exactly one stripe lock and take nothing else while holding
it. `size` takes all stripe locks in ascending order. No cycle of waits
can therefore form.

**Correctness checks (PDF common requirement 4).** The stress and
race-detection results are in section 3.1.
- `src/test_a4.c` (59 checks), for every strategy: bad configurations, the
  stripe layout, every key taking its bucket's stripe lock, a
  **randomized sequential test** of 200,000 random operations against a
  reference set, values checked for the right key, the structural check
  (I1-I5), and `size` while writers run.
- **5 mutants, each caught by a failing check:** lock chosen from the key
  instead of the bucket; find without the lock; check-then-act insert;
  shared count updated by a separate read and write; erase that forgets
  the count. Two of them (check-then-act and the split read-write count)
  have **no data race** (every access is locked or atomic), so only the
  invariant checks catch them (sections 3.1 and 6.1). Their bug is a
  short window between two correct steps; on the laptop the unwidened
  window was too short to hit reliably (one was not caught in a suite
  run), so the two mutant builds, and only they, add a fixed delay inside
  the window (`MUTANT_WINDOW` in `src/ht.c`; the normal build's object
  file is unchanged). With it, each was caught in 3 of 3 extra runs on
  the laptop and in the cloud (T4-4).
- **The runner's gate** checks the invariants after every timed
  repetition: 0 failures in 1,848 (`checks.csv`: `size_identity_failures`
  0; any failure stops the run).
- `scripts/test.sh`: 23/23 in the cloud, including 3 ThreadSanitizer and 3
  Helgrind checks. The laptop runs the other 17 (neither tool runs on
  Windows): 17/17 in 77 s at commit ededa18. The checks: build with
  -Werror, runner argument and failure paths, CSV invariants and the
  spread rule, the runner's correctness gate, both plans, the 5 mutants,
  `scripts/test_process.py`; `scripts/test_process_vtune.py` checks the
  E7 processing.

## 3. Correctness under stress, race detection and false sharing

### 3.1 Randomized stress and race detection

- **Stress tests** (`src/test_a4.c`, every strategy at 2, 4 and 8
  threads):
  - **overlapping-key stress:** each thread counts its successful inserts
    and erases per key. The final presence of every key must equal its
    prefill state plus inserts minus erases, and must be 0 or 1;
  - **disjoint-partition stress:** compared exactly with a sequential
    replay (the PDF's "compare final state to a sequential reference").

- **Race detection.**
  - ThreadSanitizer (Linux, gcc 13, the same table code with
    `pthread_rwlock`): the stress tests are clean. It reports a data race
    for both mutants that have one. It runs with `detect_deadlocks=0`,
    because its deadlock detector tracks at most 64 held locks and
    `size` holds 1024 (T4-1).
  - Helgrind (valgrind 3.22.0, the same Linux build): the T6 and T7
    stress tests for every strategy at 2, 4 and 8 threads (36 checks)
    report 0 errors. It reports data races in both mutants that have one
    (24 and 25 reports). Helgrind runs one thread at a time, so it uses
    a smaller stress (2,000 operations per thread), fair scheduling, and
    no T8: one `size` call holds 1024 locks and takes seconds under its
    bookkeeping. ThreadSanitizer keeps T8.
  - The Windows build cannot use either tool (no TSan in MinGW gcc, no
    valgrind on Windows), so
    on the laptop the stress tests and the invariant gate in every timed
    repetition are the checks.
- **What the race detectors miss.** The check-then-act insert and the
  split read-write count have no data race. ThreadSanitizer is silent on
  both; only the invariant checks catch them (section 6.1). Helgrind is
  silent on check-then-act. It does flag the split count, but for the
  wrong reason: it does not model C11 atomic loads and stores, which
  compile to plain moves on x86, so it would flag a correct use of them
  too. Under Helgrind the stress tests themselves pass with both mutants,
  because Helgrind runs one thread at a time and the losing interleavings
  rarely happen.

### 3.2 False sharing: counters (E4a; H5)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Atomic increments on counters 8 bytes apart take at least 3x as long as on counters 64 bytes apart, with 2 and with 4 threads on different cores; on two SMT siblings the gap is within 1.5x (shared L1); 128-byte spacing is within 10% of 64; plain increments show little (within 1.5x), because the store buffer retires many stores per ownership of the line (H5).

![counters](../plots/e4a_counters.png)

Source: `e4a_counters.csv`. Each thread increments its own counter, with
the counters 8, 64 or 128 bytes apart.

| ns per increment | 1 thread | 2 threads, 2 cores | 4 threads, 4 cores | 2 threads, SMT siblings |
| --- | --- | --- | --- | --- |
| atomic, 8 B apart (same line) | 5.50 | 25.36 | 57.95 | 10.65 |
| atomic, 64 B apart | 5.65 | 5.64 | 6.15 | 11.19 |
| plain, 8 B apart (same line) | 2.06 | 2.24 | 2.53 | 5.00 |
| plain, 64 B apart | 2.06 | 2.08 | 2.30 | 1.99 |

- **Atomic increments show false sharing at full strength:** 4.5x with 2
  cores and 9.4x with 4. Each locked add needs the line in Modified
  state, so the line moves on every increment, and with 4 cores it
  queues.
- **128 bytes is no better than 64** (1.02x): the adjacent-line
  prefetcher does not create false sharing between neighbouring lines
  here, so 64-byte padding is enough on this machine.
- **SMT siblings share L1**, so the same line costs nothing extra
  (0.95x). Their atomics do serialize, though: 11.2 ns per increment
  each, about twice the 1-thread cost at any spacing. A locked operation
  occupies the core, so two siblings get the throughput of one thread.
- **Plain increments hide false sharing across cores** (1.08x and 1.10x,
  as H5 predicted from B4-1). The store buffer lets a core retire many
  increments while it owns the line, so ownership moves rarely.
- **Unpredicted:** plain increments on SMT siblings *are* 2.51x slower on
  one line (5.00 vs 1.99 ns). H5 bounded only the atomic sibling case,
  so this is outside every verdict. A likely cause is memory-ordering
  machine clears. The siblings' loads and stores to the same line are
  checked for ordering at line granularity, so a sibling's store
  squashes the other thread's speculative loads. E7 confirms it (5.2):
  0.129 memory-ordering machine clears per increment on one line,
  against 0 at 64 bytes apart, and 14.2 against 7.1 cycles per increment.

### 3.3 False sharing in the table's own metadata (E4b; H6)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Update-heavy, n = 10^5, 4 threads: with 16 stripes, unpadded stripes (4 per line) are at least 15% slower than padded; with 1024 stripes padding makes no difference (within 5%) (H6).

![ratios](../plots/e4b_e5_ratios.png)

Source: `e4b_padding.csv`. With update-heavy at n = 10^5:

- **16 stripes:** unpadded stripes (4 per line) are 16% slower at 2
  threads, 28% at 4 and 32% at 8. With only 16 stripes in 4 lines,
  almost every lock operation writes a line that a thread using a
  neighbouring stripe also writes.
- **1024 stripes:** the medians differ by 11% at 2 and 4 threads (H6
  predicted under 5%; falsified by rule), and by 1% at 8.

The S = 1024 result at 4 threads is a mixture artifact (section 5.4).
Both variants have two clusters of repetitions, at about 19.7 and 25.5
ns. Within each cluster, padded and unpadded agree within 2% (19.73 vs
20.12 and 25.71 vs 25.46, `bimodal.csv`). The padded point drew 7
repetitions from each cluster, so its median (22.1) lies between them;
the unpadded point drew 8 from the slow cluster (median 24.5). On
unflagged repetitions only, the verdict is "confirmed". At 2 threads the
two variants' repetitions overlap (spreads 25% and 31%, `points.csv`).
The honest reading is that padding does not matter at 1024 stripes,
which is what H6 predicted. The rule still records the falsification,
and this paragraph is the reason not to trust it.

**Where padding does not help:** at 1024 stripes, padding quadruples the
stripe array (16 to 64 KiB) for no measurable gain. Stripes that are
rarely shared do not false-share. Padding matters when there are few
stripes compared with threads, and E4a showed it matters for any hot
per-thread datum.

## 4. Synchronization comparison across workloads

Coarse (one global lock, the PDF's mandatory baseline) against lock
striping (the second strategy), with a reader-writer coarse lock as a
third design point. The design reasoning for each is in section 2.

### 4.1 Why the coarse lock does not scale (E2; H1, H8)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** With one global lock, S(2) and S(4) are at most 1.0 at n = 10^4 and 10^5, and S(4) at most 1.3 at 10^6 (H1); the Karp-Flatt serial fraction e(4) is at least 0.8 everywhere (H8).

![speedup](../plots/e2_speedup.png)
![throughput](../plots/e2_throughput.png)

Source: `e2_scaling.csv`. With one lock, coarse never beats 1 thread: all
36 multi-thread points have S(p) < 1. Lookup-only at 10^4 takes 38.7
ns per operation with 1 thread, and 43.3, 59.0 and 75.1 ns of wall time
per operation with 2, 4 and 8 threads. The work per operation is the
same, so the added time is the cost of passing the lock (and the data
it protects) between cores. Each acquisition is a locked
read-modify-write on one line that the previous holder, on another core,
just wrote. The waiting threads also keep reading that line. Every
handoff is therefore at least one core-to-core transfer, on the critical
path of every operation.

The table's size changes how much this matters. At 10^6 each operation
waits about 130 ns for DRAM inside the critical section, so the handoff
is a small share: S(4) is 0.85-0.91. At 10^4 the operation itself takes
about 40 ns, and S(4) falls to 0.40-0.66. Insert-only at 10^4 is worst
(S(4) 0.40, S(8) 0.25), because its operation is the shortest (22 ns).

At 8 threads (both SMT siblings on every core), coarse at 10^6 drops
again: 263.7 ns per lookup against 156.9 at 4 threads. The holder now
shares its core with a sibling that is spinning on, or contending for,
the lock. This is a likely reading, not a measured one (the counter
runs, 5.2, do not cover 8 threads).

**Amdahl.** Karp-Flatt turns a speedup into the serial fraction e that
Amdahl's law would need: e = (1/S - 1/p)/(1 - 1/p). Coarse gives e(4) =
1.14-2.97, and e(2) up to 2.01. That breaks the model. Amdahl caps the
serial fraction at 1: a fully serial program has S(p) = 1, never less. A
value above 1 says the parallel run does *more* work than the serial one,
and the extra work grows with p. That extra work is the coherence cost
of the lock handoff, a term Amdahl's law does not have. H8's coarse
bound (e(4) >= 0.8) holds, but the honest model for coarse is
T(p) = T(1) + c(p), with a handoff cost c(p) that grows with p, not a
serial fraction.

### 4.2 Why striping helps, and where it stops (E2; H2, H3, H8)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Striping reaches S(4) of at least 2.5 for every workload at n = 10^6, but lookup-only S(4) at 10^4 is at most 2.5 and lower than at 10^6, because every operation writes its stripe's lock line (H2); SMT adds at least 15% for striped lookups at 10^6 (H3); e(4) is at most 0.15 at 10^6 and at least 0.15 for lookups at 10^4, which is coherence cost, not serial code (H8).

Source: `e2_scaling.csv`. With 1024 stripes, lookup-only reaches S(4) =
3.25-3.42 at all three sizes, and 106 Mops/s at 10^4 with 8 threads
(coarse: 13.3). Mixed reaches S(4) = 2.44 at 10^4, 2.92 at 10^5 and 3.34
at 10^6. Two threads rarely want the same lock (1 in 1024 per pair of
operations), so the lock no longer serializes anything.

H2 predicted that striping would scale *least* where the table is cached.
The reasoning was that every lookup still writes its stripe's lock line,
which another core usually wrote last, and that at 10^4 this transfer
would dominate a 40 ns operation. This was falsified for lookups. S(4)
is 3.41 at 10^4 and 3.37 at 10^6. Each thread's time per lookup at 4
threads (4 x 12.0 = 48.0 ns) is only 7 ns above the 1-thread time (41.0
ns). The naive model, about one cross-core transfer per lookup with 3 of
4 lock lines last written elsewhere, predicts far more. The counters
(5.2) settle what the extra time is *not*: a lookup at 4 threads costs
142.6 core cycles against 146.4 at 1 thread, and only 0.0009 of its
loads per operation are served by another core's cache (H10 predicted at
least 0.3). In the E7 run the per-thread time rose 6.0%, and all of it is
explained by a 4.5% lower clock and 4.2% more time not executing, with
2.6% fewer cycles per lookup (5.2). The lock lines cost nothing
measurable; why they show no forwarded loads is discussed in 5.2.

Workloads that **write** the table scale much worse when it is cached.
Update-heavy has S(4) = 1.80 at 10^4, 2.13 at 10^5 and 3.22 at 10^6, while
lookup is about 3.4 at every size. Under striping, the stripe lock is
not the only shared line a writer touches:

- the bucket array: 8-byte heads, 8 per line, and neighbouring buckets
  belong to *different* stripes, so two threads holding different locks
  write the same line;
- the nodes: 24 bytes, and a line can hold nodes that different threads
  insert or erase;
- the lock line itself, which a lookup also writes.

At 10^4 these lines are few (1,250 bucket lines) and all cached, so most
writes hit a line another core holds modified. At 10^6 there are 125,000
bucket lines, collisions are rare, and DRAM dominates. This is false
sharing *inside* a correctly striped table, which padding the stripes
cannot fix. It fits the pattern by size and by workload, and E4b and E5
show that this machine punishes shared written lines. E7 measures it
(5.2): at 10^4, an update at 4 threads takes 0.67 loads per operation
from another core's cache, against 0.0007 at 1 thread, and 305.8 cycles
against 153.6. Lookups take the same exclusive stripe lock and show only
0.0009, so these transfers come from the bucket heads and nodes, not the
lock lines.

Insert-only is the weakest case: S(4) = 0.91 at 10^4 and 0.92 at 10^5,
and 2.18 at 10^6 (H2's insert bound fails). Its thread imbalance (slowest
/ fastest thread time) is 2.2-3.6 at 4 threads, against 1.01-1.03 for
lookups. Each insert round fills an empty table of n keys, so a thread
inserts only 2,500 keys per round at 10^4 (about 60 microseconds) and
then waits for the slowest. The table was cleared by the main thread
before the round (not timed). Every bucket line therefore starts in one
core's cache, and every insert writes a bucket head. The round is too
short to amortize any of this. Insert-only measures the cost of
populating a table in parallel, not steady-state insertion.

**Amdahl, again.** Striped e(4) is 0.057-0.077 for lookups, 0.07-0.21 for
mixed, 0.08-0.41 for update and 0.28-1.13 for insert. None of the code
is serial: no lock is shared by every thread. So e here is not a serial
fraction at all. It measures how much coherence and imbalance cost grows
with p. H8 predicted that this cost would show as e(4) >= 0.15 for
lookups at 10^4. It came out at 0.057, between the prediction and the
falsifier (0.05), so the verdict is inconclusive. Amdahl's model fits
only in name: a fitted "serial fraction" for code with no serial section
is the signature of a cost that grows with p (coherence transfers,
waiting for the slowest thread), not of serial work.

**SMT (H3).** At 10^6, striped lookups go from 24.9 to 31.0 Mops/s
(+24.8%) from 4 to 8 threads. A lookup at 10^6 waits on DRAM, and a
second thread per core uses the idle pipeline during that wait. At 10^4
(cached) the gain is about the same (+27%, 83.3 to 106.2 Mops/s), so SMT
also hides the cost of on-chip misses and lock-line transfers, not only
DRAM. Coarse gains nothing from SMT (it falls).

### 4.3 A reader-writer lock is still one hot line (E3; H4)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** A shared-mode lock still writes the lock word: coarse_rw lookup-only S(4) is at most 1.5, striped is at least 2x faster than coarse_rw at 4 threads, and coarse_rw beats coarse at 10^6 (H4).

![rw](../plots/e3_rwlock.png)

Source: `e2_scaling.csv` (E3 rows). Making lookups shared does not make
the coarse table scale. At 10^4 and 10^5, coarse_rw is *slower* than the
plain coarse lock at 4 threads (80.9 vs 59.0 ns and 87.0 vs 68.6 ns per
operation): S(4) = 0.50 and 0.56. Taking an SRWLOCK in shared mode is
still a locked read-modify-write of the lock word. Every reader moves
the same line, twice per operation (acquire and release), and that is
more traffic than the exclusive lock's handoff. Only at 10^6, where each
reader spends about 130 ns in DRAM while holding the lock, do readers
overlap usefully: S(2) = 1.22, and coarse_rw beats coarse at 4 threads
(120.9 vs 156.9 ns, a ratio of 0.77). Even there, striped is 3.0x
faster. For mixed 70/30, coarse_rw is within a few percent of coarse at
every point (73.9 vs 70.5 ns at 10^4, 4 threads). Writers break up the
shared phases.

This is the PDF's "where the technique does not help" for reader-writer
locks. They help only when the read-side critical section is long
compared with a cache-line transfer.

## 5. Contention, coherence and Amdahl

Where the PDF's required analysis is answered:

| Required analysis (PDF) | Where |
| --- | --- |
| Why the fine-grained design helps or hurts relative to coarse locking | 4.1 (lock handoff), 4.2 (striping; writes to shared bucket and node lines; insert-only), 4.3 (reader-writer lock) |
| Contention points and coherence hot spots | the global lock word (4.1), the reader-writer lock word (4.3), same-line counters (3.2), packed stripes (3.3), the shared count (5.1), bucket heads and nodes, measured with counters (5.2) |
| Amdahl's law and coherence reasoning for scalability limits | Karp-Flatt for coarse (4.1) and striping (4.2); clock and halted time (5.2) |
| A concurrency bug AI-generated code could easily miss | 6.1 |

### 5.1 Coherence hot spot: one shared element count (E5; H7)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Update-heavy at 4 threads, one shared atomic count is at least 20% slower than per-stripe counts; lookup-only is within 5%, and update-heavy at 1 thread within 10% (H7).

Source: `e5_gsize.csv`. Replacing the per-stripe counts with one atomic
count makes update-heavy 7% slower at 1 thread, 4% at 2, 14% at 4 and
42% at 8. Lookups do not touch the count and stay within 4.2% at
every thread count. Every successful insert and erase now does a locked add on
one line that every core writes: the same hot spot as E4a's same-line
atomic counter, but diluted by the rest of the operation. It grows with
the number of writers (42% at 8 threads). H7's 4-thread bound (>= 20%) was
not reached and its falsifier (< 10%) was not crossed, so the verdict is
inconclusive. The 4-thread striped baseline is itself one of the
two-cluster points (5.4): its median 24.67 ns mixes 4 fast and 10 slow
repetitions. The 1-thread cost (7%, inside the 10% bound) is the locked
add itself, with no other core involved.

### 5.2 Hardware counters (E7; H10, R6)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Striped lookup-only at 10^4, 4 threads: at least 0.3 loads per operation served from another core's modified line, against under 0.05 at 1 thread; coarse at 4 threads at least 0.5; the same-line counter at least 0.5 per increment (H10).

Source: `e7_counters.csv` and `e7_verdicts.csv`, from
`data/raw/vt_20261211T191122Z/` (VTune 2026.6, elevated, 7 events, 18
runs, 0 failures). VTune counts the whole process, including start-up,
calibration and the table fill. So each configuration ran twice, with 2
and with 6 repetitions, and every per-operation value below is the
difference of the two runs divided by the difference of their timed
operations. This removes the fixed part. VTune's counts are multiples of
each event's sample-after value (10,007 for the load events), so a small
count is a small number of samples; `e7_counters.csv` lists the samples
and a Poisson standard error for each.

All runs are at n = 10^4 (the cached table) or are the E4a counters.
"Per op" is per table operation or per counter increment.

| Configuration | Loads from another core (XSNP_FWD) per op | L3 misses per op | Memory-ordering clears per op | Core cycles per op | IPC | Core clock / TSC |
| --- | --- | --- | --- | --- | --- | --- |
| striped lookup, 1 thread | 0 | 0.0014 | 0.0007 | 146.4 | 1.12 | 1.708 |
| striped lookup, 4 threads | 0.0009 | -0.0004 | 0.0006 | 142.6 | 1.14 | 1.635 |
| coarse lookup, 4 threads | 0.388 | 0.0040 | 0.033 | 836.0 | 0.40 | 1.656 |
| striped update, 1 thread | 0.0007 | 0 | 0.0021 | 153.6 | 1.12 | 1.812 |
| striped update, 4 threads | 0.672 | 0.0002 | 0.068 | 305.8 | 0.60 | 1.637 |
| atomic counters, same line, 2 cores | 0.436 | 0.0005 | 0 | 96.6 | 0.08 | 1.758 |
| atomic counters, 64 B apart, 2 cores | 0.0001 | 0.0001 | 0.0000 | 17.4 | 0.12 | 1.801 |
| plain counters, same line, SMT siblings | 0 | 0 | 0.129 | 14.2 | 0.32 | 1.867 |
| plain counters, 64 B apart, SMT siblings | 0 | 0 | 0 | 7.1 | 0.54 | 1.775 |

A difference of two sampled counts can come out slightly negative when
the true value is near zero (two cells above); those are noise.

**H10 is falsified.** Two of its five bounds hold (1 thread under 0.05;
64 bytes apart under 0.05) and three fail:

- Striped lookup at 4 threads: 0.0009 per operation, against a predicted
  0.3 or more. This value rests on few samples (15 and 20; standard
  error about 118%), but even the whole-run upper bound, which charges
  every count in the run to the timed operations, is 0.0027.
- Coarse lookup at 4 threads: 0.388 (standard error 7%), against 0.5 or
  more.
- Atomic counters on one line: 0.436 per increment (standard error 4%),
  against 0.5 or more. The direction holds, 4,000 times the 64-byte value:
  the line changes owner about once every 2.3 increments, not on every
  increment, so each core gets short runs of increments while it holds it.
  That is 96.6 cycles per increment against 17.4.

What the counters establish:

- **The cached table never leaves the caches.** L3 misses are at most
  0.004 per operation in every run, so at 10^4 the LLC plays no part, and
  every cost above is on-chip.
- **The coarse lock spins.** At 4 threads a lookup costs 836 cycles, 5.7
  times the striped 1-thread cost, at a third of the IPC. It retires 338
  instructions per lookup against 165 (`inst_per_op`): about half of the
  work is spinning in the lock. The lock line arrives from another core in
  0.39 of the operations.
- **Update traffic is data lines, not lock lines.** Striped lookups and
  striped updates take the same exclusive stripe lock (`src/ht.c`:
  `find` uses the exclusive lock unless the table is `coarse_rw`).
  Lookups show 0.0009 forwarded loads per operation, updates 0.672. The
  difference is the bucket heads and nodes that updates write, which
  confirms the false-sharing explanation in 4.2. Update cycles double
  (153.6 to 305.8) and IPC halves.
- **Machine clears explain the SMT plain-counter case** (3.2): 0.129
  clears per increment on one line and 0 when 64 bytes apart, with 7.1
  more cycles per increment. If all of the extra cycles came from the
  clears, each would cost about 55 cycles, which is the scale of a
  pipeline flush. That last figure is arithmetic on the table, not a
  measurement of one clear.
- **The clock drops with busy cores (R6).** The core clock over the
  reference (TSC) clock is 1.635-1.656 in all three 4-thread runs, and
  1.708 and 1.812 in the two 1-thread runs. Speedups at 4 threads
  therefore include a 4-10% lower clock. The 1-thread ratio itself varies
  by 6% between runs, so this is a range, not a constant.
- **Striped lookups at 4 threads lose time to not executing.** One thread
  that never halts counts 2.00 reference cycles per wall nanosecond
  (`ref_cycles_per_wall_ns`, 1-thread lookup). At 4 threads it is 1.92, so
  each thread spent about 4% of the run halted: blocked on an SRWLOCK it
  could not get at once, or not scheduled. Together with the lower clock
  this accounts for the 6.0% higher per-thread time (42.8 to 45.4 ns),
  with 2.6% fewer cycles per lookup.

**Not established: why the lock lines show no forwarded loads.** With
1024 lock lines spread over 4 cores, about 3 of 4 lookups should find
their lock line last written by another core. The atomic counters show
that a locked instruction's load *is* counted as forwarded when another
core took the line between two increments. Two readings remain. Either
the lock lines move but the ownership request is issued early (the
next key's stripe is known long before its locked instruction runs),
so the locked load finds the line already local and the transfer is
hidden; or Windows' SRWLOCK path touches the line in a way this event
does not attribute. The cycle counts rule out a measurable cost either
way: 142.6 cycles per lookup at 4 threads against 146.4 at 1. Telling the
two apart would need an event for ownership requests (offcore RFO
responses), which this run did not collect.

Caveats: the VTune runs are separate from the E2 sweep, so their times
differ (the per-thread lookup time at 4 threads here is 45.4 ns, against
48.0 in E2). The counts are per process, so the R4 background-load
filter cannot be applied per repetition. One VTune run per configuration
and repetition count.

### 5.3 Tail latency (E6; H9)

**Expected (written in [HYPOTHESES.md](HYPOTHESES.md) before measuring).** Coarse, mixed, 10^4: p99 at 4 threads at least 5x p99 at 1 thread, and no lower at 8; striped, mixed, 10^6: at most 3x (H9).

![latency](../plots/e6_latency.png)

Source: `e6_latency.csv`.

| Mixed 70/30 | p50, 1T / 4T / 8T (ns) | p99, 1T / 4T / 8T (ns) |
| --- | --- | --- |
| coarse, n = 10^4 | 44.1 / 101.2 / 133.2 | 76.1 / 5,716 / 14,430 |
| coarse, n = 10^6 | 209.3 / 237.4 / 301.5 | 590.9 / 6,734 / 34,030 |
| striped, n = 10^4 | 42.1 / 78.1 / 81.1 | 72.1 / 178.3 / 179.3 |
| striped, n = 10^6 | 208.3 / 224.4 / 234.4 | 588.9 / 688.1 / 795.3 |

With the coarse lock, the median operation is only 2.3x slower at 4
threads, but the p99 is 75x slower (5.7 microseconds). SRWLOCK waiters
spin briefly and then block in the kernel, and a blocked waiter's
wake-up takes microseconds. At 8 threads the p99 reaches 14-34
microseconds. Throughput hides this: coarse at 4 threads loses "only"
42% of its throughput (mixed, 10^4), while 1% of its operations become
75x slower. Striped keeps the p99 within 1.17x of 1 thread at 10^6 (H9
confirmed). Every latency number is net of the 15-17 ns timer cost, and
none is close to it except the 1-thread p50s.

### 5.4 A measurement finding: two-cluster repetitions and a straggler thread

![bimodal](../plots/bimodal.png)

Source: `bimodal.csv` and `bimodal_reps.csv`. This analysis was
**not pre-registered**: it was added after the gate showed high spreads.
A point is listed when its sorted repetitions split at a gap of at least
10% of the median, with at least 2 repetitions on each side. 12 of 188
points qualify.

| Point (n = 10^5 unless noted, 4 threads) | Fast cluster (reps, median ns) | Slow cluster | Imbalance fast / slow | r(ns, imbalance) |
| --- | --- | --- | --- | --- |
| E2 update striped, n = 10^4 | 7, 20.31 | 7, 25.77 | 1.02 / 1.27 | 0.86 |
| E2 update striped | 4, 19.81 | 10, 24.91 | 1.01 / 1.25 | 0.99 |
| E4b update striped (padded) | 7, 19.73 | 7, 25.71 | 1.01 / 1.28 | 0.92 |
| E4b update striped_unpad | 6, 20.12 | 8, 25.46 | 1.01 / 1.26 | 0.84 |

In the four update points above, the slow cluster is about 1.26-1.30x
slower. Its repetitions have a thread imbalance of about 1.25 (the
slowest thread takes 25% longer than the fastest), against 1.01 in the
fast cluster. ns per operation and imbalance correlate at r = 0.84-0.99.
So a slow repetition is one where **one thread runs about 25% slower for
the whole 150 ms**, and the wall time waits for it. The clusters do not
follow time order: the mean row number of each cluster in `run.csv` is
1017 vs 1188, 1506 vs 982, 1203 vs 1025 and 767 vs 1371. They are not
explained by the background-load flag either: in three of the four
points, flagged repetitions sit in both clusters. Lookups at the same size and thread count show no
straggler (imbalance 1.01-1.03, `e2_scaling.csv`). So it is tied to
writing. The cause is not identified. The runner does not record which
thread straggled, nor per-thread counters. Candidates include placement
of one thread's free-list chunks, the core that also takes interrupts
(CPU 0 is the fourth worker), and the clock. The other 8 points are
insert-only (imbalance 1.4-3.8 in both clusters, from the short rounds in
4.2), two 2-thread reader-writer lookups, and two points with 2 or 3
outliers.

Consequences: (1) H6's S = 1024 "falsified" comes from this mixture
(3.3); (2) H7's baseline is a mixture (5.1); (3) the median is the right
statistic for a unimodal point, but for these 12 points it depends on
the cluster counts. A future run should record per-thread times and the
straggler's CPU.

## 6. Pitfalls, negative cases and AI use



### 6.1 A concurrency bug AI-generated code could easily miss (PDF A4 requirement)

Taken from what actually happened (A2 concern 7). The details are in
`reports/AI-USE.md`.

1. **The false-sharing demonstration that demonstrates nothing (B4-1).**
   The AI's first design was the textbook microbenchmark: each thread
   increments its own `volatile` counter, adjacent or 64 bytes apart. On
   the container's Xeon it showed *no* difference. On this laptop the
   plain version is 1.08x (2 cores) and 1.10x (4 cores), while the
   locked version is 4.5x and 9.4x (3.2). The store buffer amortizes
   line ownership over many plain stores. AI-written code that "shows"
   false sharing this way will either report no effect or report an
   effect for the wrong reason. Here the effect shows only on SMT
   siblings (2.5x), which is a different mechanism.
2. **Race-free bugs that a race detector cannot see.** A check-then-act
   insert (look up under the lock, unlock, relock, link) and a shared
   count updated as `store(load() + 1)` both use only locked or atomic
   accesses. ThreadSanitizer reports nothing for either. The first lets
   a duplicate key in (caught by the duplicate-key invariant at 8
   threads). The second loses updates (count 813 vs 161 nodes, caught by
   the count invariant and by the runner's gate). Both are patterns an AI
   produces when it "makes each access thread-safe" rather than making
   each *operation* atomic. Helgrind misses the first too, and flags the second
   only because it treats atomic loads and stores as plain accesses
   (section 3.1).
3. **The benchmark itself false-sharing (B4-2).** The first runner kept
   each thread's operation counters in per-thread slots declared 64-byte
   aligned, inside a block from `calloc`, which only guarantees 16. The
   counters were written on every operation, so the benchmark could have
   shared lines between threads and measured its own false sharing. It
   was caught in review before any data. The counters now live on each
   thread's stack.

### 6.2 Catalog: every case where a technique did not help or a naive setup would mislead

Section 6.1 features three cases. The tables list every such case found
during the project (PDF common requirement 6). "Bxx", "Txx", "Gxx" and
"Exx" refer to [AI-USE.md](AI-USE.md).

**A. The expected technique did not help**

| # | Expected | Measured | Why | Evidence |
| --- | --- | --- | --- | --- |
| A1 | A reader-writer lock lets short reads scale | coarse_rw is 1.37x *slower* than a plain lock at 4 threads and 10^4 keys (80.9 vs 59.0 ns) | taking it in shared mode is still a locked write of one line, twice per operation | 4.3, `e2_scaling.csv` |
| A2 | Padding the stripes avoids false sharing | at 1024 stripes no measurable gain within either cluster, for 4x the memory (16 to 64 KiB) | stripes that are rarely shared do not false-share | 3.3, `e4b_padding.csv`, `bimodal.csv` |
| A3 | Striping lets a small table be filled in parallel | insert-only at 10^4 and 10^5: S(4) = 0.91 and 0.92 | rounds are short (about 60 microseconds) and the bucket array starts in one core's cache | 4.2 |
| A4 | SMT helps a locked table | coarse at 10^6 falls from 156.9 to 263.7 ns per lookup from 4 to 8 threads | the holder shares its core with a sibling contending for the lock (an inference; no counters at 8 threads) | 4.1 |
| A5 | Amdahl's serial fraction diagnoses the limit | e(4) above 1 for coarse, and nonzero for code with no serial section | it labels a coherence cost that grows with p as serial work | 4.1, 4.2 |
| A6 | Throughput shows how badly a lock behaves | coarse keeps 58% of its 1-thread throughput at 4 threads while its p99 grows 75x | waiters block in the kernel; throughput averages the stalls away | 5.3 |

**B. A naive or AI-generated setup or claim would have misled**

| # | Naive setup / claim | What it would have reported | Caught by, and fix | Evidence |
| --- | --- | --- | --- | --- |
| B1 | A `volatile` counter per thread demonstrates false sharing (the AI's first design) | no effect: 0.4-0.46 ns per increment on one line and on separate lines (container); 1.08-1.10x on this laptop | smoke run (B4-1); lock-prefixed increments added, which show 4.5x and 9.4x | 3.2, 6.1 |
| B2 | "Make each access thread-safe": check-then-act insert, count updated as `store(load() + 1)` | no race report from ThreadSanitizer; a duplicate key and lost updates (count 813 vs 161 nodes) | invariant checks and the runner's gate; kept as mutants | 3.1, 6.1 |
| B3 | Per-thread counters in 64-byte-aligned slots of a `calloc` block | the benchmark's own false sharing (`calloc` guarantees 16 bytes) | review before any data (B4-2); counters moved to each thread's stack | 6.1 |
| B4 | Running ThreadSanitizer with defaults | an abort inside TSan: its deadlock detector tracks 64 held locks and `size` holds 1024 | T4-1: `detect_deadlocks=0`; the lock order is argued in `src/ht.c` | 3.1 |
| B5 | A mutant check that builds its message with `$(grep ...)` before reading `$?` | "caught" meant "the output contains FAIL", not "the mutant failed" | T4-3 (found on the laptop): status saved first; caught only by a failing check | AI-USE |
| B6 | CSV rows joined with commas | 3 rows of `verdicts.csv` with extra columns | B4-3: `csv.writer` and a parse check with a negative control | AI-USE |
| B7 | Helgrind as the race detector of record | silent on check-then-act; flags the atomic split count for the wrong reason | A4-2: both tools' limits stated; the invariant checks are the evidence | 3.1 |
| B8 | The median of every point as its value | H6 "falsified" at 1024 stripes, from a two-cluster mixture | G4-1: clusters analysed (not pre-registered); within each cluster the variants agree within 2% | 3.3, 5.4 |
| B9 | "Every lookup moves its stripe's lock line" (my H2 and H10 reasoning) | a predicted coherence limit at 10^4 | E2 (H2 falsified) and counters (0.0009 forwarded loads per lookup, cycles unchanged): E7-1 | 4.2, 5.2 |
| B10 | Report numbers written from memory of the data | "24 of 24" or "24 of 36" coarse points with S < 1 (all 36 are), and four other drafted values | A4-5 and the final review (R-1): every prose number traced to `data/processed/` | AI-USE |

AI use, and what was independently checked, corrected or rejected:
[AI-USE.md](AI-USE.md).

## 7. Hypotheses scorecard

Source: `data/processed/verdicts.csv`. S(p) is speedup over 1 thread of
the same strategy; e(p) is the Karp-Flatt serial fraction (R5).

| # | Prediction (short) | Measured | Verdict | Unflagged only (R4) |
| --- | --- | --- | --- | --- |
| H1 | coarse: S(2), S(4) <= 1.0 at 10^4 and 10^5; S(4) <= 1.3 at 10^6 | S(4) 0.40-0.70 at 10^4-10^5; 0.85-0.91 at 10^6 | confirmed | confirmed |
| H2 | striped: S(4) >= 2.5 at 10^6 for all workloads; lookup S(4) at 10^4 <= 2.5 and below 10^6 | insert 10^6 S(4) 2.18; lookup S(4) 3.41 at 10^4 vs 3.37 at 10^6 | falsified | falsified |
| H3 | striped lookup 10^6: 4 -> 8 threads (SMT) gains >= 15% | +24.8% | confirmed | confirmed |
| H4 | coarse_rw lookup S(4) <= 1.5; striped >= 2x coarse_rw at 4T; rw faster than coarse at 10^6 | rw S(4) 0.50 / 0.56 / 1.10; striped 6.74x / 5.66x / 3.0x; rw/coarse time 0.77 at 10^6 | confirmed | confirmed |
| H5 | atomic counters on one line >= 3x slower (2 and 4 cores); SMT siblings <= 1.5x; 128 B = 64 B within 10%; plain counters <= 1.5x | 4.50x, 9.42x; 0.95x; 1.02x; plain 1.08x, 1.10x | confirmed | confirmed |
| H6 | update 10^5, 4T: unpadded stripes >= 15% slower at S = 16; within 5% at S = 1024 | 1.28x at 16; 1.11x at 1024 | falsified (S = 1024) | confirmed: load-sensitive |
| H7 | one shared count: update 4T >= 20% slower; lookup within 5%; update 1T within 10% | update 4T 1.14x; 1T 1.07x; lookup 0.96-1.04x | inconclusive | insufficient data |
| H8 | coarse e(4) >= 0.8; striped 10^6 lookup and mixed e(4) <= 0.15; striped lookup 10^4 e(4) >= 0.15 | coarse min 1.14; 0.063 and 0.066; 0.057 | inconclusive | inconclusive |
| H9 | mixed p99: coarse 10^4 4T/1T >= 5; striped 10^6 4T/1T <= 3; coarse 8T >= 4T | 75.1x; 1.17x; 2.52x | confirmed | confirmed |
| H10 | XSNP_FWD per op: striped lookup 10^4 4T >= 0.3 and 1T < 0.05; coarse 4T >= 0.5; atomic same line >= 0.5 per increment, 64 B apart < 0.05 | 0.0009 and 0; 0.39; 0.44 and 0.0001 (`e7_verdicts.csv`) | falsified (3 of 5 bounds fail) | not applicable: counters cover whole runs |

5 hypotheses are confirmed, 3 falsified (H2 fully; H6 on one bound; H10
on three bounds, see 5.2) and 2 inconclusive (H7, H8). Two verdicts are
load-sensitive. H6's S = 1024 bound holds on unflagged repetitions (it is
a mixture effect, see 5.4). H7's 1-thread point keeps only 2 unflagged
repetitions of 7. With 1 thread there are 7 other CPUs to watch, so a
flag is more likely.

## 8. Limitations

- **Counters cover 9 configurations, not the sweep.** E7 ran separately
  from E2-E6, with whole-process counts and one run per repetition count
  (5.2). Ownership requests (RFOs) were not collected, so why lock lines
  show no forwarded loads is open.
- **Clock not fixed.** Speedups include the turbo drop as more cores
  become busy (R6). E7 measures it as 4-10% at 4 cores.
- **Two-cluster repetitions** in 12 points, cause unknown (5.4).
- **Background-load checks are incomplete:** untestable at 8 threads
  and for latency windows shorter than a 15.6 ms tick (456 rows). The
  run was started through a remote session, which is load the run could
  not remove.
- **Short repetitions:** 20 repetitions of 2 insert-only points ran 60-99
  ms, under the 100 ms target.
- **No resize:** the table's bucket count is fixed. Resizing would need
  all stripe locks (or a more complex scheme) and is out of scope.
- **The race detectors check the Linux build** (pthread rwlock), not
  SRWLOCK; the table logic is the same source.
- One machine, one sitting.

## 9. Recommendations (from these measurements)

- Never ship a single global lock for a shared table that more than one
  core uses: at 4 threads it is slower than 1 thread for every workload
  and size here, and its p99 is 10-34x the striped table's.
- Stripe the locks (1024 stripes here) and keep each stripe on its own
  line when there are few stripes per thread; with many stripes, padding
  is optional.
- Keep per-stripe (or per-thread) counts; never one shared atomic count
  on the write path (42% at 8 threads).
- Do not reach for a reader-writer lock to fix read scaling unless the
  read section is long (DRAM-bound); fix the lock granularity instead.
- For write-heavy use on a cached table, the next limit is false sharing
  on bucket heads and nodes. Padding buckets or partitioning bucket
  ranges per stripe (stripe = bucket / (n/S) instead of bucket mod S)
  would be the next experiment.

Build, test, measurement and processing commands are in
[../README.md](../README.md).
