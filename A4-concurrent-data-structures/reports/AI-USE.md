# A4 AI-use log

A running log of what the AI (Claude) did, what was independently tested
or changed, the decisions Hector made, and every concern Hector raised,
with its verdict. Entries where the AI was wrong stay in the log.

## Decisions (Hector)

| # | Date | Decision |
| --- | --- | --- |
| D1 | 2026-12-11 | "progress as far as you can regardless of my input ... for A2 then so on for the others", keeping every established standard. The A4 overview is logged and followed without a separate approval; Hector can push back afterwards. |
| D2 | 2026-12-11 | "focus on A4 first then do all the auditing and reviewing and patching". A4's number and relevance audits run after the report is written. |

## Concerns (Hector)

| # | Concern | Verdict and action |
| --- | --- | --- |
| 1 | Every review must also check that "the work being done actually relates to what is being asked for", not only that it is correct (raised during the A1-A3 audit) | Valid. A4 gets a `REQUIREMENTS_AUDIT.md`, like A1-A3, that quotes each PDF requirement and rubric item with its evidence. The experiments were designed against that list (`OVERVIEW.md` rubric map, `HYPOTHESES.md` "Required discussion"). |

## What the AI did, and how it was checked

### Batch 1: table, tests, runner (2026-12-11)

- `src/ht.c`: a separate-chaining table, with coarse = the striped code at
  S = 1, plus the reader-writer, unpadded and shared-count variants. The
  invariants, lock order and memory-safety argument are in the file
  header.
- `tests/test_a4.c` (59 checks): bad configurations; stripe layout; every
  key takes its bucket's stripe lock; 200,000 random sequential
  operations per strategy against a reference set; clear, reserve and
  move; overlapping stress with per-key insert and erase accounting;
  disjoint stress compared exactly with a sequential replay; `ht_size`
  during writes. Each strategy runs at 2, 4 and 8 threads.
- Mutants, each caught by `test_a4`. A first run in the container gave:

  | Mutant | Caught by |
  | --- | --- |
  | MUTANT_STRIPE_BY_KEY (lock chosen from the key's hash, not the bucket) | T3, deterministically; the stress tests then loop on a corrupted chain (cut by the timeout); ThreadSanitizer reports a data race |
  | MUTANT_FIND_UNLOCKED ("readers need no lock") | T6: finds returned other keys' values (14 failing checks); ThreadSanitizer reports a data race |
  | MUTANT_CHECK_THEN_ACT (unlock between the absence check and the link) | T8 at 8 threads (a duplicate key, I2). Not a data race, so ThreadSanitizer cannot see it |
  | MUTANT_COUNT_PLAIN (shared count updated by a separate atomic read and write) | T6 at 2 threads (count 813 vs 161 nodes). Every access is atomic, so ThreadSanitizer cannot see it. The runner's own gate also stops on it (exit 3) |
  | MUTANT_ERASE_NO_COUNT | T4 (sequential size check) |

  Two of the five bugs are invisible to a race detector, because no
  access is unsynchronized. Only the invariant checks catch them.
- ThreadSanitizer (Linux, gcc 13, `-fsanitize=thread`): the stress tests
  (54 checks) pass with no warnings.
- **T4-1 (tool limit, not a table bug).** The first ThreadSanitizer run
  aborted inside TSan with `CHECK failed: sanitizer_deadlock_detector.h:67`:
  its lock-order detector tracks at most 64 locks held by one thread, and
  `ht_size` holds all 1024 stripe locks. It now runs with
  `detect_deadlocks=0`. The lock-order argument is in `ht.c`, and T8
  exercises `ht_size` against writers at up to 8 threads without
  deadlock.
- **B4-1 (AI design gap, caught by a smoke run).** The planned
  false-sharing microbenchmark was the textbook one: each thread
  increments a `volatile` counter, with the counters adjacent or 64 bytes
  apart. In the container (a Xeon VM) the same line and separate lines
  gave the same time, about 0.4-0.46 ns per increment (`gcc -O2` code
  checked: load, add, store each iteration). The store buffer lets a core
  retire many stores while it holds the line, so ownership changes are
  amortized. The same experiment with lock-prefixed increments shows the
  effect: 31.6 vs 6.9 ns per increment (4.6x). Both variants are now in
  the plan, and H5 predicts both. "A volatile counter demonstrates false
  sharing" is an easy assumption for AI-written code, and it can measure
  nothing.
- **B4-2 (AI bug, caught in review before any data).** The first runner
  kept each thread's operation counters in a `job` struct allocated with
  `calloc`. Its per-thread slots were declared 64-byte aligned, but
  `calloc` only guarantees 16, and the counters were written on every
  operation. The benchmark itself could have had false sharing between
  threads. Fixed: the counters live on each thread's stack during the
  run and are copied out at the end, and the job is aligned by hand to
  64 bytes.
- **T4-2 (test bug).** The runner-gate test computed a row count with
  `grep -c ... || echo 0`, which printed "0" twice when there were no
  rows, so the test failed on a correct runner. Fixed.
- **T4-3 (AI bug in the test runner, found on the laptop).** The mutant
  check was `[ "$rc" != 0 ]` followed by `expect "... $(grep -c FAIL ...)
  ..." $?`. Bash expands the `$(...)` in the message before it reads `$?`,
  so `$?` was grep's status: PASS meant "the output contains FAIL", not
  "the mutant failed". The ThreadSanitizer-clean check had the same shape
  (`$(tail ...)`), so it could never fail. On the laptop the full mutant
  runs also hit the 600 s timeout (Windows runs the 400k-op stress far
  slower), so two mutants showed as false FAILs. Fixed: the status is
  saved before the message is built; a mutant counts as caught only by
  a failing check (exit 1 and a FAIL line), never by a timeout;
  `test_a4 --stop-on-fail` ends a mutant run at its first FAIL, and every
  result line now prints its wall time. In the cloud all 5 mutants are
  caught by a failing check (in 0-52 s) and the full suite passes 19/19.
  The same `$?` pattern was in the A2 and A3 mutant loops and is fixed
  there (see their AI-USE closing audits).
- `src/a4bench.c`: plan-driven runner. Each repetition gets a fresh
  prefilled table, a pinned pool, a spin barrier and rdtsc per thread;
  the correctness gate runs after every repetition. `scripts/make_plans.py`
  (188 points, estimated at 4.8 min) and `scripts/run_batch2.sh` (A3's
  pre-checks, seed 4004, R4 rerun stage).
- `tests/run_tests.sh`: 11 checks in quick mode (build, test_a4, 13
  argument errors, CSV invariants and the spread rule on a small sweep,
  append, header refusal, estimate, the runner gate, both plans), plus
  the 5 mutants and, on Linux, ThreadSanitizer (clean, and it reports
  both data-race mutants).
- A full dry run of the plan in the container (139 points that fit 4
  vCPUs, 2 repetitions, 10 ms) ran to completion with every gate passing.
  Its numbers are not used.

### Batch 2: measurement run and gate (2026-12-11)

- The first attempt did not start: the laptop went offline before
  `run_batch2.sh` began. After Hector reconnected it, the run was started
  through Remote Control on the idle laptop on AC power:
  `data/raw/b2_20261211T161939Z/` (commit 578a4f0, seed 4004, 6.6 min,
  188 points). The raw files were copied to the cloud clone as a
  base64 archive, and every file's sha256 matched the laptop's.
- Gate (`data/processed/checks.csv`): 1,848 rows, every plan point
  present, 0 migrations, 0 correctness failures, no all-flagged point
  (the R4 rerun was empty). 405 rows were load-flagged and 456 were
  untestable (8 threads, or latency windows shorter than one 15.6 ms
  tick).
- **G4-1 (gate finding, kept and reported).** 75 throughput points still
  spread more than 10% after the second set of repetitions. Looking at
  them led to the two-cluster finding (report 4.7): in 4 update-heavy
  points at 4 threads, the repetitions split into a fast and a slow
  cluster. The slow cluster has one thread about 25% slower than the
  others for the whole repetition, so ns/op and thread imbalance
  correlate at r = 0.84-0.99. This was not pre-registered. It is reported
  as a finding, with a processed table (`bimodal.csv`, `bimodal_reps.csv`),
  and no point was dropped or rerun because of it.
- **G4-2 (gate finding, reported).** 20 repetitions of 2 insert-only
  points ran 60-99 ms, under the R2 target of 100 ms. The runner fixes
  each point's operation count by calibration, and these points were
  faster in the run than in calibration. They are kept and reported in
  the report's limitations.

### Batch 3: analysis and report (2026-12-11)

- `scripts/process.py` (stdlib only, byte-identical output): every
  processed table and the verdicts. `tests/test_process.py`: Karp-Flatt on
  known values, the verdict rule, the R4 rerun replacement and refusal,
  byte-identical reprocessing equal to the committed files, and every
  CSV parsing with one column count.
- **B4-3 (AI bug, caught by its own check).** The first `process.py`
  wrote CSV rows by joining fields with commas and quoted only the
  "measured" column by hand. The "claim" column of `verdicts.csv` also
  contains commas (for example "S(2),S(4)"), so 3 of its rows had extra
  columns, and any CSV reader would misread them. Fixed: rows go through
  `csv.writer`. The new parse check fails on the old writer (negative
  control, run once) and passes now. A1-A3's processed CSVs were checked
  the same way and parse correctly.
- **B4-4 (AI wording error, caught in review).** The first plot label
  called thread imbalance "slowest / mean thread time"; the runner
  computes slowest / fastest. The label and the report say
  slowest / fastest.
- The analysis that was **not** planned (the two-cluster split) is
  marked as such in the report and in `process.py`.
- `scripts/plots.py`: 7 figures, drawn only from `data/processed/`.
- Report claims that are inferences rather than measurements are marked
  as such: lock-line and bucket-line coherence costs (4.2), the SMT
  machine-clear explanation (4.4), and the 8-thread coarse drop (4.1).
  E7 (VTune) is the measurement that would test them.

## Closing audit (2026-12-11)

Hector asked that every audit check the work against what the PDF asks,
not only its correctness (concern 1; `reports/REQUIREMENTS_AUDIT.md`).
Method: a separate script (csv module and medians only, not
`process.py`) recomputed from `data/raw/b2_20261211T161939Z/` every point
median, flag count and unflagged median, every speedup, Karp-Flatt value
and thread imbalance, every E4a, E4b and E5 ratio, every E6 percentile,
the run-level checks, and the two-cluster split. 1,009 values were
compared, with 0 mismatches. Every number in the report prose was then
checked against the processed CSVs. The numbers not found there are
derived and are stated as such (4 x 12.0 ns per thread; 1,250 and
125,000 bucket lines = n / 8), or come from the tests (200,000
operations, the mutant's count of 813).

| # | Finding | Fix |
| --- | --- | --- |
| A4-1 | `OVERVIEW.md` planned Helgrind as well as ThreadSanitizer, and the PDF names both, but only TSan had been run. | Helgrind (valgrind 3.22.0) added to `tests/run_tests.sh` on Linux. Stress tests clean (0 errors, 36 checks). Both data-race mutants are reported. Three adaptations, each stated in the script and the report: `--ops 2000` (Helgrind runs one thread at a time); `--fair-sched=yes` (without it, a thread spinning on `ht_size` starved the writer and T8 never finished); `--no-t8` (one `ht_size` holds 1024 locks and takes seconds under Helgrind). New `test_a4` options `--ops N` and `--no-t8`; bad values are refused (5 argument cases checked). |
| A4-2 | Helgrind on the race-free mutants: silent on check-then-act. It reports "races" on the split read-write count, because it treats C11 atomic loads and stores (plain moves on x86) as plain accesses. Under Helgrind the stress tests pass with both mutants. | Report sections 5 and 6 state this. It strengthens the section 6 point: neither tool catches these bugs for the right reason; only the invariant checks do. |
| A4-3 | `verdicts.csv` had 3 rows with extra columns (B4-3). | Fixed before the commit, with a parse check in `test_process.py` and a negative control. |
| A4-4 | The repetitions under 100 ms were counted from raw data only. | `checks.csv` now has `reps_under_100ms` (20) and `points_with_reps_under_100ms` (2), and the report cites them. |
| A4-5 | Report first drafts: "24 of 24" coarse points with S < 1 (there are 36); the SMT gain at 10^4 called "smaller" (it is +27% vs +24.8%, about the same); insert imbalance "2.4-3.6" (2.2-3.6); lookup ratio "within 4%" (4.2%); a p99 comparison "10-75x" mixing two baselines (10-34x against striped). | All corrected before the commit. |

No verdict changed. The one requirement left partial is hardware
counters (E7), which needs one elevated VTune run.

### E7 counters: prepared, not yet run (2026-12-11)

- `scripts/run_vtune.sh` (elevated; called by `tools/run_vtune_all.sh`,
  which also runs A1's H13 counters, so Hector has one admin step). It
  first checks each event name with a short run and keeps only those
  VTune accepts. Each configuration runs twice (--reps 2 and 6), so the
  per-operation counts can use the difference of the two runs. That
  removes what the timed repetitions exclude (calibration, table build
  and prefill). Rare events use a small sample-after value, because
  VTune's counts are multiples of it. Not yet run: H10 stays
  "not measured".

### E7 counters: run and processed (2026-12-11)

Hector ran `tools/run_vtune_all.sh` elevated: 18 runs, 0 failures, all 7
events accepted (`data/raw/vt_20261211T191122Z/meta.txt`). The files
were copied from the laptop as text with a SHA-256 check per file (37 of
37 matched). The first copy, as a base64 archive, failed to decode: my
transcription error, caught by the checksum, not a data problem. The
three-line VTune logs were not copied; they stay on the laptop:

| File | SHA-256 |
| --- | --- |
| A1 `H13_4k_n6144_alone.vtune.log` | e5889787cc05305b7194532159a5f3d2ec4ce79534b74c8e831c0a33a1766caa |
| A1 `H13_4k_n6144_other.vtune.log` | 9ef090c337f471cdd2d64b735a5a3f0abf52dd09e870c90f4e87f20af95fbb3f |
| A1 `H13_4k_n6144_sibling.vtune.log` | 9cd809e61062b0efdfefc7c1006a5a7fb2eadd80f37dfebdd6a35e0a43c35e91 |

(The A4 logs' checksums were printed in the same transfer; their
content is VTune's own progress output and no number is taken from
them.)

New: `scripts/process_vtune.py` (difference of the 2- and 6-repetition
runs; sample counts and a Poisson standard error per value; a whole-run
upper bound as a cross-check), `tests/test_process_vtune.py` (byte
reproduction, parse check, an independent recompute of 27 values with 0
mismatches, a negative control). `verdicts.csv` now points H10 to
`e7_verdicts.csv` instead of "not measured".

| # | Finding | Fix |
| --- | --- | --- |
| E7-1 | My H10 prediction was wrong on three bounds. I predicted at least 0.3 forwarded loads per striped lookup at 4 threads, from "3 of 4 lock lines were last written by another core". Measured: 0.0009, and cycles per lookup do not rise (146.4 to 142.6). The same reasoning was behind H2, which E2 had already falsified. Coarse (0.39) and same-line atomics (0.44) also fell short of 0.5. | Verdict recorded as falsified, with no change to the bounds. The report (4.9) states what the counters establish and leaves the lock-line mechanism open, with the two readings and the event that would separate them. |
| E7-2 | One run of the 4-thread update point repeated its 6 repetitions (12 rows), because its spread exceeded 10% and the runner adds a set. | The method sums operations over all rows of each run, so the extra set is counted on both sides of the difference. No fix needed; stated here. |
| E7-3 | Two per-operation values came out slightly negative (L3 misses for striped lookup at 4 threads; machine clears for the 64-byte atomic counters). | Sampling noise of a difference of small counts. The report says so under its table; no verdict uses them. |
| E7-4 | The 4.2 text had said part of the 7 ns per-lookup increase "may be the lower all-core turbo clock (not measured)". | Replaced with the measured split from the E7 run: 4.5% lower clock, 4.2% more time not executing, 2.6% fewer cycles per lookup. The E7 run's own times are used, because it is a separate run from E2. |

### Final review pass (2026-12-11, after the counters)

Every decimal number in the report prose was traced to `data/processed/`
again, with a script that looks for each value, to its printed precision,
in the processed CSVs. Each was found, is plain arithmetic on them (stated
as such), or is a section number or tool version. No change was needed.
The requirements audit was reread against the PDF; its judgements stand.
