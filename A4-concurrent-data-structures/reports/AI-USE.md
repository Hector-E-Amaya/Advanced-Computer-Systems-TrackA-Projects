# AI-use note

## Tools
- **Claude Code** (Anthropic, Claude Opus 5.5) in cloud sessions with this
  repository and a Linux shell: it wrote the code, tests, scripts and
  drafts, ran the Linux checks (ThreadSanitizer, Helgrind), and committed
  after each verified batch. On the laptop it worked through a Remote
  Control session that could build, test and run the measurements but
  never commit.
- **Intel VTune Profiler 2026.6:** hardware counters (E7), run as
  administrator by the student.
- gcc 16.2 (MSYS2) and Python 3 on the laptop; gcc 13, ThreadSanitizer
  and valgrind 3.22.0 (Helgrind) in the Linux container.

## What the AI generated
- All source (`src/`): the table (`ht.c`, with its invariants, lock order
  and memory-safety argument), the runner (`a4bench.c`), the thread pool
  (from A2) and the platform layers.
- All tests (`tests/`) and scripts (`scripts/`): plans, the measurement
  run, the VTune run, processing, plots.
- The plots, and the drafts of OVERVIEW, HYPOTHESES, the REPORT, the
  requirements audit and this note.

The work ran in batches. Every batch passed a correction gate before it
was committed: line-by-line review, a regression test for each bug,
failure-path tests, a value review of the data, and a check that every
number in the text traces to `data/processed/`. Each finding below is
numbered by the batch that found it (B: build and design, T: tests, G:
the measurement gate, A4-: the closing audit, E7-: the counter run, R-:
the final review).

## Student review contributions

Hector (the student) set the direction, approved each plan before any
code, and reviewed and validated the work while it ran. This section
records all of it:

- **Decisions:** the choices he made.
- **Concerns:** every concern he raised, with what checking showed. A
  verdict in **bold** marks a case where the AI was wrong.
- **Steps he ran and checked:** the steps he ran on the laptop himself,
  and what he caught while running them.
- **Reviews and audits he ordered:** each one, with what it found.

What the AI's own testing caught is listed in the next section.

### Decisions

| # | Decision (student) | Effect |
|---|---|---|
| D1 | "progress as far as you can regardless of my input ... for A2 then so on for the others", keeping every established standard | the A4 overview was logged and followed without a separate approval; the student could push back afterwards |
| D2 | "focus on A4 first then do all the auditing and reviewing and patching" | A4's number and relevance audits ran after the report was written |
| D3 | One bundled administrator step for every counter run | `tools/run_vtune_all.sh` runs A4's E7 and A1's H13 counters together |
| D4 | Format the final submission like the student's earlier class project | this layout: README cover page, REPORT in rubric order, RESULTS_TABLES, this note |

### Concerns raised by the student

| # | Concern (student) | Verdict after checking | Outcome |
|---|---|---|---|
| 1 | Every review must check that "the work being done actually relates to what is being asked for", not only that it is correct | valid | [REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md) quotes each PDF requirement and rubric item with its evidence; the experiments were designed against that list (`OVERVIEW.md` rubric map, HYPOTHESES "Required discussion") |
| 2 | (raised in A2, concern 7, and applied here) The AI-resilience case must be an actual observed failure, not a predetermined conclusion | valid | REPORT 6.1 is taken from what happened in this project: the `volatile`-counter design (B4-1), the race-free mutants that ThreadSanitizer cannot see, and the benchmark's own false-sharing risk (B4-2) |
| 3 | "for the report you had a section of implementation and correctness. where in the previous project the report md file was formatted like an actual report with the graphs and points following what the guidelines wanted" (raised after formatting all four projects) | Valid. The report had an implementation and correctness section with the test list in the main body, and the stress and false-sharing tests came after the synchronization comparison, not in the PDF's order. | REPORT follows the PDF's order: the design with invariants and lock order (2, which the PDF asks to document), correctness under stress, race detection and false sharing (3), the synchronization comparison across workloads (4), and the required analysis (5, 6). Experiment sections open with the expected trend from HYPOTHESES.md. The test list moved to [IMPLEMENTATION.md](IMPLEMENTATION.md). No measured number changed. |
| 4 | "does it follow similar formatting in terms of submission to the other repo" (asked after the first formatting pass) | **The AI answered yes, and was wrong.** The README, AI-USE and RESULTS_TABLES matched the template, but the report body still opened with implementation, correctness and process sections instead of reading like the template's reports. Hector pointed this out the next day. | The reports were restructured under concern 3. |
| 5 | "do the same for the ai use md file cause i made more review and validation than that" | **Valid.** This note listed his overview concerns but left out most of his review and validation: the steps he ran and checked on the laptop, and the reviews and audits he ordered. | This section was rewritten to record all of it, and the development log moved to its own file, as in the template. |

### Steps the student ran and checked on the laptop

| Stage | What Hector ran or checked | Result, and what it caught |
| --- | --- | --- |
| Counters (E7) | Ran `tools/run_vtune_all.sh` in an administrator Git Bash and pasted the output. His first report was "it says no such file". | **The AI's instruction was wrong:** the script had been pushed after his last pull, so it was not on the laptop yet. The corrected command pulled first. The pull was then blocked by the laptop's own copies of the A4 raw data and `env.txt`; he moved them aside (`../a4_aside`, nothing deleted) and ran it: 18 collected, 0 failed (`data/raw/vt_20261211T191122Z/`). |
| Sweep and tests | Kept the laptop plugged in and idle for the A4 sweep and the laptop test runs, which ran through a remote session | 188 points. The laptop suite (15/17 at first) led to T4-4 and T4-5, and is now 17/17. |

### Reviews and audits the student ordered

| Request (Hector's words) | What was done | What it found or changed |
| --- | --- | --- |
| "focus on A4 first then do all the auditing and reviewing and patching" (D2) | A4 audit after the report. A separate script recomputed 1,009 values from raw data. | 0 mismatches. Helgrind was added because the PDF names it (A4-1), and its limits are stated (A4-2). Drafted report numbers were corrected (A4-5). |
| "analyze if the work being done actually relates to what is being asked for" (concern 1) | Requirement-by-requirement audit ([REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md)) | The only open item was H10, which could not be tested without counters |
| "those final partial items, could they be taken care of or are they unimportant" | The E7 counters were collected (he ran them) | H10 is falsified on 3 of 5 bounds: lookups show 0.0009 forwarded loads per operation, so lock-line traffic is not the cost (REPORT 5.2) |
| "do another passover over everything while checking what you deem to be important to review" | Every decimal in the report traced to `data/processed/` again | No change was needed. R-1 ("24 of 36" should be all 36) was found in the formatting pass that followed. |
| "review all the scripts and test and ensure it relates to the project/guidelines ... no errors" | Every script and test mapped to the PDF; the suite rerun on the laptop | T4-4: a race-free mutant was not caught reliably on the laptop. T4-5: a test hung from SRW-lock starvation. R-2: an unchecked `malloc`. All fixed, and the laptop suite passes 17/17. |
| Format like his earlier repo (D4), then the report restructure (concern 3) | Reformatted, then restructured in the PDF's order | REPORT sections 2-6. The test list moved to IMPLEMENTATION.md. |

## Caught by the AI's own testing and review

| # | Finding | Fix |
|---|---|---|
| B4-1 | The planned false-sharing microbenchmark (each thread increments a `volatile` counter, adjacent or 64 B apart) showed no difference in the container: 0.4-0.46 ns per increment either way. The store buffer amortizes line ownership over many plain stores. | Lock-prefixed increments added (31.6 vs 6.9 ns in the container); both variants measured and predicted (H5). REPORT 3.2, 6.1. |
| B4-2 | The first runner kept per-thread counters in 64-byte-aligned slots of a `calloc` block (16-byte guarantee) and wrote them on every operation: the benchmark could false-share. Caught in review before any data. | Counters live on each thread's stack during the run; the job is aligned by hand. |
| T4-1 | ThreadSanitizer aborted inside its deadlock detector (64 held locks at most; `ht_size` holds 1024). A tool limit, not a table bug. | `detect_deadlocks=0`; the lock order is argued in `ht.c`, and T8 runs `ht_size` against writers at up to 8 threads. |
| T4-2 | A runner-gate test counted rows with `grep -c ... \|\| echo 0`, which printed "0" twice on no rows and failed a correct runner. | Fixed. |
| T4-3 | The mutant check built its message with `$(grep -c FAIL ...)` before reading `$?`, so "caught" meant "the output contains FAIL". The TSan-clean check had the same shape. On the laptop two mutants hit the 600 s timeout and showed as false FAILs. | Status saved first; a mutant counts as caught only by a failing check, never a timeout; `--stop-on-fail`. All 5 caught in 0-52 s. The same pattern was fixed in A2 and A3. |
| G4-1 | 75 throughput points still spread more than 10% after the extra set. In 4 update points at 4 threads the repetitions split into two clusters, the slow one with one thread about 25% slower. | Reported as a finding that was not pre-registered (`bimodal.csv`, REPORT 5.4); no point dropped or rerun. |
| G4-2 | 20 repetitions of 2 insert-only points ran 60-99 ms, under the 100 ms target. | Kept, counted in `checks.csv`, stated in REPORT 8. |
| B4-3 | `process.py` joined CSV fields with commas; 3 rows of `verdicts.csv` had extra columns. | `csv.writer`, a parse check, and a negative control. A1-A3's CSVs checked the same way. |
| B4-4 | A plot label said thread imbalance is "slowest / mean"; the runner computes slowest / fastest. | Label and report corrected. |
| A4-1 | The plan and the PDF name Helgrind, but only ThreadSanitizer had run. | Helgrind added on Linux: stress tests 0 errors (36 checks), both data-race mutants reported; adaptations `--ops 2000`, `--fair-sched=yes`, `--no-t8`, each stated. |
| A4-2 | Helgrind is silent on check-then-act and flags the atomic split count for the wrong reason (it treats C11 atomic loads and stores as plain accesses). | Stated in REPORT 3.1 and 6.1: only the invariant checks catch these bugs for the right reason. |
| A4-4 | The repetitions under 100 ms were counted from raw data only. | `checks.csv` now holds them. |
| A4-5 | Drafted report numbers: "24 of 24" coarse points with S < 1, the SMT gain at 10^4 called "smaller", insert imbalance "2.4-3.6", lookup ratio "within 4%", a p99 range mixing two baselines. | Corrected before the commit (36; about the same, +27% vs +24.8%; 2.2-3.6; 4.2%; 10-34x). |
| E7-2 | One counter run of the 4-thread update point added an extra set of 6 repetitions (spread above 10%). | Operations are summed over all rows of each run, so the difference method holds. |
| E7-3 | Two per-operation counter values came out slightly negative. | Sampling noise of a difference of small counts; stated under the table; no verdict uses them. |
| E7-4 | REPORT 4.2 had said part of the 7 ns per-lookup increase "may be the lower turbo clock (not measured)". | Replaced by the measured split: 4.5% lower clock, 4.2% more time not executing, 2.6% fewer cycles per lookup. |
| R-1 | Final review: section 4.1 still said "24 of 36" coarse points have S < 1; all 36 do (`e2_scaling.csv`). The 8-thread coarse inference said "no counters", which became inexact once E7 ran. | Corrected ("all 36"; "the counter runs do not cover 8 threads"). |
| T4-4 | Final review, laptop suite at 6ac41dd: 15/17. The check-then-act mutant passed all 59 checks (its race window, between dropping and retaking a lock, was too short to hit on that run), so "each mutant caught" was not reliable on the laptop. T4-3's "all 5 caught in 0-52 s" was one run. | The two race-free mutant builds add a fixed delay inside their window (`MUTANT_WINDOW`, `ht.c`; the normal object file is byte-identical). Laptop at ededa18: suite 17/17 in 77 s; check-then-act caught 3/3 (3.98-4.87 s), split count 3/3 (11.88-12.08 s). Cloud: 23/23, each 3/3. |
| T4-5 | In the same laptop run the split-count mutant hung in T8 (`size` during writes) for striped_unpad 2T until the 900 s timeout. Windows SRW locks are not fair: the reader calling `size` in a loop retook all stripe locks before the writers ran. A test liveness bug, not a table bug; T4-3's rule counted it as not caught. | After each `size` the T8 reader waits until a writer has made progress (or all are done). The run_tests.sh header now says, as the code does, that a timeout or crash is not "caught". |
| R-2 | Final review: one bookkeeping `malloc` in `a4bench.c` was unchecked. | `xmalloc` (stops with "out of memory"). |

**AI errors that were caught and retracted:**
- the `volatile`-counter false-sharing design (B4-1);
- H10's and H2's reasoning that every lookup moves its lock line. The
  counters show 0.0009 forwarded loads per lookup at 4 threads, with no
  rise in cycles (E7-1; REPORT 5.2). The verdicts stand as falsified; the
  bounds were not changed.
- drafted numbers not traced to data (A4-5, R-1).
- an instruction to run `tools/run_vtune_all.sh` before it was on the laptop ("it says no such file"; corrected with a pull first);
- "Yes, it follows your earlier submission's layout" (answer to concern 4): the report body still opened with implementation and correctness (concern 3).

**Rejected data:** none of the sweep. A dry run in the container (139
points, 2 repetitions, 10 ms) checked the plan and gates; its numbers are
not used.

## Independent checks
- A separate script (csv module and medians only, not `process.py`)
  recomputed 1,009 values from `data/raw/b2_20261211T161939Z/`: every
  point median, flag count, speedup, Karp-Flatt value, imbalance, E4a/E4b/E5
  ratio, E6 percentile, run-level check and the two-cluster split. 0
  mismatches.
- `tests/test_process_vtune.py` recomputes 27 counter values from the raw
  VTune exports independently of `process_vtune.py` (0 mismatches) and
  checks a negative control.
- Every number in the report prose was traced to `data/processed/` (a
  script finds each value at its printed precision; the rest are stated
  arithmetic, section numbers or tool versions).
- A fresh clone of the repository reproduces every processed file byte for
  byte, and `reports/RESULTS_TABLES.md` is checked against it.
- The counter data were copied from the laptop as text with a SHA-256
  check per file (37 of 37). A first copy as a base64 archive failed to
  decode (a transcription error caught by the checksum). The VTune
  progress logs (`*.vtune.log`) stayed on the laptop; no number comes
  from them.

The full chronological log (batch by batch, with dates) is in the
repository history at commit 4ad39d6, before the submission formatting.
