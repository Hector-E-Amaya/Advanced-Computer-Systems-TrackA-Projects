# AI-use note

## Tools
- **Claude Code** (Anthropic, Claude Opus 5.5) in cloud sessions with this
  repository and a Linux shell: it wrote the code, tests, scripts and
  drafts, built and tested them in the container (gcc 13), and committed
  after each verified batch. On the laptop it worked through a Remote
  Control session that could build, test and run the measurements but
  never commit.
- gcc 16.2 (MSYS2) and Python 3 on the laptop; numpy in the container
  for the Monte Carlo check of the Bloom model (B3-2). No VTune run for
  A3 (REPORT section 10).

## What the AI generated
- All source (`src/`: the three filters with their models, the key
  generator, the pinned pool and platform layers reused from A2, the
  runner), all tests (`tests/`, with the 5 mutants) and scripts
  (`scripts/`: plans, the measurement run, the build rerun, processing,
  plots).
- The plots, and the drafts of OVERVIEW, HYPOTHESES, the REPORT, the
  requirements audit and this note.

The work ran in batches. Every batch passed a correction gate before it
was committed: line-by-line review, a regression test for each bug,
failure-path tests, a check of every raw row, a value review of the data,
and a check that every number in the text traces to `data/processed/`.
Findings are numbered by the step that found them (B3/T3: the build and
the gate, A-: the closing audit, F-: the final review). The full record
is the development log at the end of this note.

## Student review contributions

| # | Date | Decision (student) |
| --- | --- | --- |
| D1 | 2026-12-11 | "progress as far as you can regardless of my input ... for A2 then so on for the others", while keeping every established standard. The A3 overview is therefore logged and followed without a separate approval; Hector can push back on any of it afterwards. |
| D2 | 2026-12-11 | Format the final submission like the student's earlier class project: README cover page, REPORT in rubric order, generated RESULTS_TABLES, this note. |

| # | Concern (student) | Verdict after checking | Outcome |
| --- | --- | --- | --- |
| 1 | Every audit must check that the work "actually relates to what is being asked for", not only that it is correct | Valid | [REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md) quotes every A3 requirement and rubric item with its evidence and a judgement; it found two gaps (A-2, A-4), both closed |
| 2 | (raised in A2, concern 7, and applied here) The pitfall case must be an actual observed failure, not a predetermined conclusion | Valid | REPORT 8.1 is taken from what happened in this project: B3-1 to B3-3, B3-6 and B3-4 |
| 3 | "for the report you had a section of implementation and correctness. where in the previous project the report md file was formatted like an actual report with the graphs and points following what the guidelines wanted" (raised after formatting all four projects) | Valid. The report opened with an implementation and correctness section before the experiments. | REPORT sections now follow the PDF's required experiments in order (space vs accuracy, lookup throughput and tail latency, insert/delete vs load factor, thread scaling, the correctness/pitfall case), each opening with the expected trend from HYPOTHESES.md. Filter internals and every check moved to [IMPLEMENTATION.md](IMPLEMENTATION.md). No measured number changed. |

The student raised no concern specific to A3 while it was built; D1 let
the work proceed and left every choice open to review afterwards.

## Caught by the AI's own testing and review

Each row is detailed in the development log.

| # | Finding | Fix |
| --- | --- | --- |
| B3-1 | Bloom bits chosen by double hashing inside a block: the 0.1% filter measured 0.222% | Bits drawn from hash slices |
| B3-2 | The AI blamed the in-block FPR model; it differed from the exact model by 2% | Exact model kept, checked against a 2,000,000-trial simulation; the real cause was B3-3 |
| B3-3 | A used-up hash word was re-hashed, so bit positions 8 and up were the same for every key | Fresh hash words; 0.0974% against the model's 0.0998% |
| B3-4 | Sizes rounded to the nearest key exceeded 0.95 x 2^p, doubling the cuckoo table (47.5% load) | Floor; a check that every planned size is at 95% load, with a negative control |
| T3-1 | A `format(printf, ...)` attribute rejected `%zu` under MinGW-w64, so the laptop build failed | `format(gnu_printf, ...)` |
| B3-6 | The Bloom parameter search ran inside the timed build (a fixed 0.19 s) | Moved out; a test and mutant `MUTANT_BUILD_PARAMS_TIMED`; all 16 build points remeasured under a rule fixed first |
| B3-5 | Rule R3 (a failed insert stops the run) applies to the measured filter, not to the discarded timed builds; one cuckoo8 build refused 0.41% | Reported as a result (REPORT 4); R3's narrower practice recorded |
| A-1 to A-6 | Closing audit: cuckoo build ratios for cuckoo8 only, and the Bloom comparison fixed after the data; latency vs. negative share missing; no frequency row; negative cases not collected; a timer note too broad; the mutant check read grep's `$?` | Each corrected (REPORT 1, 3.2, 6, 8.2) |
| F-1 | A 1.57x ratio quoted without its size and negative share | Point named, both ratios given (REPORT 3.2) |
| F-2 | Final review: the runner's bookkeeping `malloc` calls were unchecked (a3bench.c), and two error paths of the insert/delete runner leaked the key array and the table | `xmalloc` stops with "out of memory"; the error paths free both |
| F-3 | Final review: N2 had accuracy only; lookups, latency and builds had two sizes | Extension run `mid.*` (56 points at N2), processed with the main data, not used for verdicts (REPORT 3.1, 3.2, 6) |

Before the first commit of the report, four more statements were
corrected in the number-by-number check (development log, Batch 3).

## AI errors caught and retracted

| # | Claim | What the evidence showed | Correction |
| --- | --- | --- | --- |
| W1 | The Bloom FPR excess came from the textbook model (B3-2) | The exact and textbook models differ by 2%; the bug was in the code (B3-3) | The diagnosis is retracted in this note and in REPORT 8.1 |
| W2 | A 200,000-trial simulation suggested the exact model was about 2 standard errors low | A 2,000,000-trial run agreed with the model (0.000682 vs 0.000683) | The small run is not used as evidence |

## Rejected data
- The 16 original build points (B3-6) are replaced by `build_fix.*` under
  the rule fixed before the rerun; the originals stay in `data/raw/`.
- No other row was replaced; no point was load-hit, so the R9 rerun was
  empty.

## Independent checks
- A separate script (csv module and medians only, not `process.py`)
  recomputed from the raw data every lookup rate, every E5 speedup, every
  N3 FPR with its Wilson interval, every N3 latency percentile and every
  build cost (closing audit).
- `tests/test_process.py` regenerates `data/processed/` and
  `reports/RESULTS_TABLES.md` and compares the bytes.
- Every decimal number in the REPORT prose was traced to
  `data/processed/` (final review).
- The N2 extension: a separate script (csv module and medians only)
  recomputed all 56 N2 point medians from `mid.csv`; all match
  `data/processed/` (lookup and build ns per op, latency p50).

## Development log (chronological)

The record below was written as the work happened. Section numbers in it
have been updated to the current REPORT. The complete history is in the
git log (the last commit before the submission formatting is 4ad39d6).

### What the AI did, and how it was checked

#### Batch 1: filters and tests (2026-12-11)

- Wrote `src/filters.c` (blocked Bloom, XOR 8/16, cuckoo 8/12/16 with a
  victim stash and delete) and `tests/test_a3.c`. The FPR of every filter
  is tested against its model on an independent negative set (bound:
  5 standard deviations plus 5%), and false negatives must be zero.
- **B3-1 (AI design bug, caught by the FPR test).** The Bloom filter first
  chose its k bits by double hashing, (a + i * step) mod 512. Two keys in
  one block with the same (a, step) share all k bits; at a 0.1% target
  this measured FPR 0.00222 against the model's 0.00100 (2.2x; checked
  again afterwards with a standalone copy of the old code).
- **B3-2 (AI wrong diagnosis).** After the first fix the FPR was still 28%
  high (0.00128). The AI blamed the textbook in-block formula and replaced
  it with an exact one (inclusion-exclusion over the distinct query
  positions). The exact model differs from the textbook one by only 2%
  (0.00100 vs 0.00098), so that was not the cause. The exact model is kept
  because it is the correct one. Checked against a Monte Carlo simulation
  of one block (2,000,000 trials, numpy): 300 bits set, k = 9: exact
  0.000683, simulated 0.000682; 100 set, k = 4: exact 0.000999, simulated
  0.000969 (1.3 standard errors). A first, 200,000-trial simulation gave
  0.000805 and 0.001125, about 2 standard errors high; the larger run
  shows that was chance, and the AI does not use the small run as evidence.
- **B3-3 (AI bug, the real cause).** The fix drew 9-bit slices from a hash
  word and, after 7 slices, re-hashed the used-up word, which by then was
  0 or 1. Positions 8 and up were therefore the same for every key. With
  fresh words (hash of h2 + round) the 0.1% filter measures 0.00097
  against the model's 0.00100.
- Before any A3 data: rule R9 added to HYPOTHESES.md from A2's gate
  finding G2-1 (points whose repetitions are all busy-flagged were
  background-load episodes, 1.29x slow on average). `run_batch2.sh`
  reruns such points at the end of the same run; `make_plans.py rerun`
  selects them (tests/test_make_plans.py, 3 checks).
- **B3-4 (AI bug, found by reading the container smoke data before any
  laptop run).** The sizes were written as 0.95 x 2^p rounded to the
  nearest key: 3,984,589 and 7,969,178. Both are above 0.95 x 2^p, so
  N / 0.95 needs one slot more than 2^p and the power-of-two cuckoo table
  doubled: the smoke data showed cuckoo8 at N3 with load 0.475 and 16.84
  bits per entry instead of 0.95 and 8.42. Every cuckoo result at N2 and
  N3 would have been at half load, against R6 and H2. Fixed: N =
  floor(0.95 x 2^p) = 996,147; 3,984,588; 7,969,177. New check in
  `run_tests.sh`: the 8-bit cuckoo built at every planned size has load
  0.949-0.95 and BPE < 8.43; negative control: 7,969,178 gives 0.475 and
  16.84, and the check fails.
- **T3-1 (AI test bug, found on the laptop by the remote session).**
  `test_a3.c` declared its report function with
  `format(printf, 2, 3)`; on MinGW-w64 that checks against the Microsoft
  printf, which rejects `%zu`, so the laptop build failed under -Werror
  (the container's gcc accepted it). Fixed with `format(gnu_printf, 2, 3)`,
  matching the C11 stdio the build uses.

#### Batch 2: measurement run and gate (2026-12-11)

- Run `data/raw/b2_20261211T133430Z` (commit ef11fea, seed 3003): 163
  points in 3.5 minutes through the remote session on the idle laptop;
  0 migrated rows, every lookup filter checked with no false negative and
  no refused insert before timing; no point had all rows busy-flagged, so
  the R9 rerun was empty. All 24 FPRs within R4; cuckoo load 0.95 at every
  size (B3-4 fixed).
- **B3-6 (AI bug, found at the gate).** Bloom build time per key was 2.4x
  higher at N1 than at N3 (55 vs 23 ns at 5%; 249 vs 81 ns at 0.1%). A
  fixed cost of about 0.19 s per build explains both sizes: `filter_build`
  ran the Bloom parameter search (the FPR model summed over block loads)
  inside the timed region. Lookups and FPRs are unaffected (their filters
  are built untimed). Fixed: the search runs before the timer. New check
  in `run_tests.sh` (Bloom build cost per key at 20,000 keys within 3x of
  400,000 keys) and mutant `MUTANT_BUILD_PARAMS_TIMED`, which fails it.
  Rule for the rerun, fixed before it runs: every E6 build point is
  measured again with the same plan lines and seed
  (`scripts/rerun_build.sh`, `build_fix.csv`); process.py uses the rerun
  for all of them, whatever it shows. In the container, the fixed build
  gives Bloom 14-35 ns per key at both sizes.
- **B3-5 (rule R3 versus the runner).** R3 says a failed insert stops the
  run. The runner enforces it for the filter whose lookups are measured
  (built once per group, seed 3003). The timed E6 builds use seed 3003 ^
  repetition and are discarded after timing; their refused inserts are
  recorded, not stopped on. One of them refused inserts: cuckoo8 at N3,
  repetition 5, 32,646 of 7,969,177 keys (0.41%), deterministic for that
  seed (the container reproduces it). Once a victim is parked in the
  stash, the filter refuses further inserts, so no stored key is lost.
  This is reported as a result (cuckoo8 does not reliably reach 95% load:
  1 of 7 seeds at N3), not hidden, and R3's wording is recorded here as
  narrower in practice than written.
- B3-6 rerun (`build_fix_meta.txt`, laptop, commit 0209ff7): Bloom build
  11-52 ns per key at both sizes (was 23-249), XOR and cuckoo unchanged
  within their spread. The cuckoo8 N3 seed-5 repetition refused the same
  32,646 inserts again, as the container predicted. The four files were
  copied from the laptop as a base64 tar and checked against their
  sha256 sums before commit.

#### Batch 3: analysis and report (2026-12-11)

- `scripts/process.py`, `scripts/plots.py`, `tests/test_process.py`
  (8 checks: R4 bound, Wilson interval, the Python port of the Bloom
  model picks the C code's parameters, the R9 and B3-6 replacements, and
  byte-identical reproduction of `data/processed/`).
- Report numbers were checked against the processed CSVs before commit.
  Corrections in that pass: the cuckoo gain at 90% negatives (7-13%,
  first written 6-11%), the statement that no latency percentile fell
  under the timer p99 (xor8 at N1 does; it is now named and not
  interpreted), the description of the Bloom mutant, and the test count.
- Not expected by the hypotheses, and reported as such: negatives slow
  Bloom down and speed cuckoo up (branch behaviour, H3); throughput and
  latency rank xor8 and Bloom 1% in opposite orders (3.1, 3.2); XOR
  reaches the DRAM line rate at 4 threads (H7).

### Closing audit (2026-12-11)

Hector asked for an audit of the hypotheses, the tests and the analysis,
and of whether the work answers what the PDF asks
(`reports/REQUIREMENTS_AUDIT.md`). Method: a separate script (csv module
and medians only, not `process.py`) recomputed from
`data/raw/b2_20261211T133430Z/` every lookup rate (all 48), every E5
speedup, every N3 FPR with its Wilson interval and overhead, every N3
latency percentile, every build cost (with `build_fix` replacing the
original builds) and the flag counts. Every number in the report prose
was compared with these values or with the processed CSVs. Except for the
items below, they matched to the printed precision. Rates whose median
falls between two repetitions differ in the last digit from 1000 /
median ns, because the processed CSV takes the median of the rates.
These are consistent and are not errors.

| # | Finding | Fix |
| --- | --- | --- |
| A-1 | Report 6 (then 4.6) said "cuckoo costs only 1.44-1.85x the slowest Bloom build". Those are cuckoo8's ratios only. Cuckoo12 and cuckoo16 cost 1.99-2.43x. Also, H8 did not say which Bloom to compare against. `process.py`, written after the data, used the slowest (0.1%), the strictest reading. Against Bloom 1% or 5% every cuckoo build is at least 2.3x, so that part of H8 would hold. | 3.6 now gives the per-filter ratios, says that the comparison was fixed after the data, and gives the result under the other reading. The verdict stays falsified under the strictest reading, with this stated. |
| A-2 | The PDF asks for "tail latency vs. negative-lookup share". The data existed (0/50/90% at both sizes), but the report and plot showed 50% only. | Report 3.2 now states the trend: Bloom 1% p99 186 / 209 / 259 ns, the others flat. A new plot, `plots/e3_latency_neg.png`, is drawn from `e3_latency.csv`. |
| A-3 | PDF common requirement 3 names "frequency/governor". The environment table had no frequency row. | Row added: Balanced plan, turbo hidden, frequency not fixed or measured. The same row was added to A2. |
| A-4 | PDF common requirement 6 (negative/failure case): the cases were measured but not collected or labelled. | New report section 6b (now catalog A in REPORT 8.2). |
| A-5 | The xor8 timer note applied to the 0% negative point only: at 50% and 90% the timer p99 is 15 ns. | Wording made specific. |
| A-6 | Found during A4 testing: the mutant loop in `tests/run_tests.sh` built its message with `$(grep -c FAIL ...)` and then passed `$?`, which bash had already set to grep's status. The check therefore meant "the output has a FAIL line", not "the mutant exited non-zero". Every recorded mutant result still holds (each had failing checks, which is the stricter test), but the code did not do what it said. | Status saved before the message; caught now means exit non-zero and at least one FAIL line. Suite rerun in the cloud: all mutants caught. |

No verdict changes.

#### Final review pass (2026-12-11, after the A4 counters)

Every decimal number in the report prose was traced to `data/processed/`
again (a script that looks for each value, to its printed precision, in
the processed CSVs). All were found or are plain arithmetic on them.

| # | Finding | Fix |
| --- | --- | --- |
| F-1 | Section 3.2 (then 4.3) said "in a stream, xor8 is 1.57x faster than Bloom 1%" without the size or negative share. The ratio holds at N = 7.97M with 50% negatives (22.49 against 35.38 ns); with no negatives it is 1.17x. | The sentence now names the point and gives both ratios. |

#### Final review, second pass (2026-12-11, scripts and tests)

Every script and test was read against the PDF (the map is in
REQUIREMENTS_AUDIT, "Scripts and tests"), compiled with `-fanalyzer`, and
the Python and shell scripts were linted (pyflakes, shellcheck).

| # | Finding | Fix |
| --- | --- | --- |
| F-2 | `a3bench.c` did not check four bookkeeping `malloc` calls, and two error returns in the insert/delete runner leaked the key array and the cuckoo table. Neither path ran in any measurement. | `xmalloc` (stops with "out of memory"); the error returns free both. Suite 17/17. |
| F-3 | The size sweep for lookups, latency and builds had only N1 and N3 (a stated limitation). | `make_plans.py mid` (the same E3/E6 lines as the main plan's N3 points, at N2; two new checks in `test_make_plans.py`, one with a negative control), `run_mid.sh`, `process.py` stage `mid` with `check_mid` (four new checks in `test_process.py`). Run on the laptop at commit 6ac41dd (1.5 minutes, seed 3003); the files were copied with their sha256 checked. Without `mid.csv` the processed output is byte-identical to before. No verdict uses N2. |

The N2 data were measured at commit 6ac41dd, before F-2; F-2 changes only
allocation failure and error paths, not the timed code.

