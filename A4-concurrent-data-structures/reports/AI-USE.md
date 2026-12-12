# AI-use note

## Tools
- **Claude Code** (Anthropic, Claude Opus 5.5) in cloud sessions with this
  repository and a Linux shell: it wrote code, ran the Linux checks
  (ThreadSanitizer, Helgrind), and committed after each verified batch. On
  the laptop it worked through a Remote Control session that could build,
  test and run the measurements but never commit.
- **Intel VTune Profiler 2026.6:** hardware counters (E7), run as
  administrator by the student.
- gcc 16.2 (MSYS2 UCRT64), Python 3.14, git and Git Bash on the laptop;
  gcc 13, ThreadSanitizer and valgrind 3.22.0 (Helgrind) in the Linux
  container.

## What the AI generated
- All source (`src/`): the table (`ht.c`, with its invariants, lock order
  and memory-safety argument), the runner (`a4bench.c`), the thread pool
  (from A2), the platform layers, and the tests with their 5 mutants.
- All scripts (`scripts/`): environment capture, build, test, plans, the
  measurement run, the VTune run, processing, plots and results tables.
- The plots, and the drafts of HYPOTHESES and the REPORT.

The work ran in batches. Every batch passed a correction gate before it
was committed: line-by-line review, a regression test for each bug,
failure-path tests, a value review of the data, and a check that every
number in the text traces to `data/processed/`.

## Student review contributions
The student's decisions and his concerns about the tests and measurements,
with what checking showed. The REPORT's catalog (section 6.2) cites the
findings below by ID.

| # | Decision | Effect |
|---|---|---|
| D1 | Proceed through A4 without a separate approval, keeping every standard set in A1-A3 | every choice stayed open to his review afterwards |
| D2 | Collect hardware counters for A4 (E7) in one administrator step with A1's | H10 could be tested instead of left open |

| # | Concern (student) | Verdict after checking | Outcome |
|---|---|---|---|
| 1 | Do the tests actually measure what the PDF asks, not only run correctly? | valid; one item open | the PDF names Helgrind but only ThreadSanitizer had run: Helgrind added (A4-1) with its limits stated (A4-2). H10 could not be tested without counters, which led to concern 3 |
| 2 | The AI-resilience case must be an observed failure, not a predetermined conclusion (raised in A2, concern 7) | valid | REPORT 6.1 is taken from what happened: the `volatile`-counter design (B4-1), the race-free mutants ThreadSanitizer cannot see, and the benchmark's own false-sharing risk (B4-2) |
| 3 | Can the partial item (H10, coherence traffic) be closed? | valid | E7 counters collected: H10 falsified on 3 of 5 bounds; lookups show 0.0009 forwarded loads per operation with cycles unchanged, so lock-line traffic is not the cost (REPORT 5.2) |
| 4 | **Are the tests themselves correct?** (final review of every script and test, rerun on the laptop) | **valid; two test bugs found** | T4-4: a race-free mutant passed all 59 checks on the laptop, so "each mutant caught" was not reliable; T4-5: a test hung from SRW-lock starvation. Both fixed; laptop suite 17/17, each race-free mutant caught 3 of 3 |
| 5 | **"it says no such file"** when running the counter script | **valid; the AI's instruction was wrong** | the script had been pushed after his last pull; the corrected command pulled first. 18 collected, 0 failed (`data/raw/vt_20261211T191122Z/`) |

## Caught by the AI's own testing and review
- the planned false-sharing microbenchmark (a `volatile` counter per
  thread) showed no difference: 0.4-0.46 ns per increment either way,
  because the store buffer amortizes line ownership (B4-1). Lock-prefixed
  increments added (31.6 vs 6.9 ns in the container);
- per-thread counters in 64-byte slots of a `calloc` block (16-byte
  guarantee) could make the benchmark false-share; caught before any data
  (B4-2);
- ThreadSanitizer aborted in its deadlock detector (64 held locks at most;
  `size` holds 1024): `detect_deadlocks=0`, lock order argued in `ht.c`
  (T4-1);
- a runner-gate test counted rows with `grep -c ... || echo 0` and failed
  a correct runner (T4-2);
- the mutant check read `$?` after `$(grep ...)`, so "caught" meant "the
  output contains FAIL"; two timeouts showed as false FAILs (T4-3). A
  mutant now counts as caught only by a failing check;
- 75 points still spread more than 10%; in 4 update points at 4 threads
  the repetitions split into two clusters, the slow one with one thread
  about 25% slower (G4-1, reported as a finding that was not
  pre-registered, REPORT 5.4);
- 20 repetitions of 2 insert-only points ran 60-99 ms, under the 100 ms
  target; kept and counted (G4-2, A4-4);
- `process.py` joined CSV fields with commas; 3 rows of `verdicts.csv`
  had extra columns (B4-3); a plot label said "slowest / mean" for
  slowest / fastest (B4-4);
- Helgrind is silent on check-then-act and flags the atomic split count
  for the wrong reason (A4-2);
- counter runs: one point added an extra set of repetitions (E7-2); two
  per-operation values came out slightly negative from sampling noise
  (E7-3); the 7 ns lookup increase, first guessed to be the turbo clock,
  is now the measured split (E7-4);
- final review: one unchecked `malloc` (R-2).

**AI errors that were caught and retracted:**
- the `volatile`-counter false-sharing design (B4-1);
- H2's and H10's reasoning that every lookup moves its lock line: the
  counters show 0.0009 forwarded loads per lookup at 4 threads, with no
  rise in cycles (E7-1, REPORT 5.2). The verdicts stand as falsified; the
  bounds were not changed;
- drafted numbers not traced to data: "24 of 24" and later "24 of 36"
  coarse points with S < 1 (all 36 are), and four other values (A4-5,
  R-1);
- "each mutant caught" claimed from one run (T4-4);
- the counter-script instruction before the script was on the laptop
  (concern 5).

**Rejected data:** none of the sweep. A dry run in the container (139
points, 2 repetitions, 10 ms) checked the plan and gates; its numbers are
not used. The VTune progress logs (`*.vtune.log`) stayed on the laptop; no
number comes from them.

**Independent checks:** a separate script (csv module and medians only)
recomputed 1,009 values from `data/raw/b2_20261211T161939Z/` (every point
median, flag count, speedup, Karp-Flatt value, imbalance, ratio,
percentile, run-level check and the two-cluster split): 0 mismatches.
`scripts/test_process_vtune.py` recomputes 27 counter values from the raw
VTune exports independently of `process_vtune.py` (0 mismatches) with a
negative control. The counter data were copied from the laptop with a
SHA-256 check per file (37 of 37). Every number in the REPORT was traced
to `data/processed/`, and a fresh clone reproduces every processed file
byte for byte.

The full chronological development log is preserved in the repository's
history at commit 3d8ce57 (`reports/DEVELOPMENT_LOG.md` in A1-A3, and this
note's earlier version for A4).
