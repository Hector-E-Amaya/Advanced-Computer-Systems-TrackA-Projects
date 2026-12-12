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
is the development log ([DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md)).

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

| # | Date | Decision (student) |
| --- | --- | --- |
| D1 | 2026-12-11 | "progress as far as you can regardless of my input ... for A2 then so on for the others", while keeping every established standard. The A3 overview is therefore logged and followed without a separate approval; Hector can push back on any of it afterwards. |
| D2 | 2026-12-11 | Format the final submission like the student's earlier class project: README cover page, REPORT in rubric order, generated RESULTS_TABLES, this note. |

### Concerns raised by the student

| # | Concern (student) | Verdict after checking | Outcome |
| --- | --- | --- | --- |
| 1 | Every audit must check that the work "actually relates to what is being asked for", not only that it is correct | Valid | [REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md) quotes every A3 requirement and rubric item with its evidence and a judgement; it found two gaps (A-2, A-4), both closed |
| 2 | (raised in A2, concern 7, and applied here) The pitfall case must be an actual observed failure, not a predetermined conclusion | Valid | REPORT 8.1 is taken from what happened in this project: B3-1 to B3-3, B3-6 and B3-4 |
| 3 | "for the report you had a section of implementation and correctness. where in the previous project the report md file was formatted like an actual report with the graphs and points following what the guidelines wanted" (raised after formatting all four projects) | Valid. The report opened with an implementation and correctness section before the experiments. | REPORT sections now follow the PDF's required experiments in order (space vs accuracy, lookup throughput and tail latency, insert/delete vs load factor, thread scaling, the correctness/pitfall case), each opening with the expected trend from HYPOTHESES.md. Filter internals and every check moved to [IMPLEMENTATION.md](IMPLEMENTATION.md). No measured number changed. |
| 4 | "does it follow similar formatting in terms of submission to the other repo" (asked after the first formatting pass) | **The AI answered yes, and was wrong.** The README, AI-USE and RESULTS_TABLES matched the template, but the report body still opened with implementation, correctness and process sections instead of reading like the template's reports. Hector pointed this out the next day. | The reports were restructured under concern 3. |
| 5 | "do the same for the ai use md file cause i made more review and validation than that" | **Valid.** This note listed his overview concerns but left out most of his review and validation: the steps he ran and checked on the laptop, and the reviews and audits he ordered. | This section was rewritten to record all of it, and the development log moved to its own file, as in the template. |

The student raised no concern specific to A3 while it was built; D1 let
the work proceed and left every choice open to review afterwards.

### Steps the student ran and checked on the laptop

Hector did not need to run any A3 step himself. The sweep and the N2
extension ran through a remote session while he kept the laptop plugged
in and idle ("alright do you need me to run them": no). His validation of
A3 was the reviews below.

### Reviews and audits the student ordered

| Request (Hector's words) | What was done | What it found or changed |
| --- | --- | --- |
| "do analysis on the hypotheses and the testing done whether anything was missed or any bugs or errors in analysis" | Closing audit, with every headline number recomputed from raw data by a separate script | 5 findings (A-1 to A-5), all corrected. No verdict changed. A-6 was found later, during A4's testing. |
| "analyze if the work being done actually relates to what is being asked for" (concern 1) | Requirement-by-requirement audit ([REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md)) | Two gaps closed: tail latency vs. negative share (A-2, a new plot) and the negative cases collected and labelled (A-4). The frequency/governor row was also added (A-3). |
| "those final partial items, could they be taken care of or are they unimportant" | The missing middle set size (N2) was measured | A 56-point extension (`mid.*`). REPORT 3.1 shows the lookup drop where the table passes the 8 MiB L3 (F-3). |
| "do another passover over everything while checking what you deem to be important to review" | Every decimal in the report traced to `data/processed/` again | F-1: a 1.57x ratio was quoted without its size and negative share. Fixed. |
| "review all the scripts and test and ensure it relates to the project/guidelines ... no errors" | Every script and test mapped to the PDF; C compiled with `-fanalyzer`; Python and shell linted | F-2: four unchecked bookkeeping `malloc` calls and two leaking error paths, fixed. Processing and plots now accept N2, with tests. No measured number changed. |
| Format like his earlier repo (D2), then the report restructure (concern 3) | Reformatted, then restructured by the PDF's required experiments | REPORT sections 2-8. The filter internals and checks moved to IMPLEMENTATION.md. |

## Caught by the AI's own testing and review

Each row is detailed in [DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md).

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
corrected in the number-by-number check ([DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md), Batch 3).

## AI errors caught and retracted

| # | Claim | What the evidence showed | Correction |
| --- | --- | --- | --- |
| W1 | The Bloom FPR excess came from the textbook model (B3-2) | The exact and textbook models differ by 2%; the bug was in the code (B3-3) | The diagnosis is retracted in this note and in REPORT 8.1 |
| W2 | A 200,000-trial simulation suggested the exact model was about 2 standard errors low | A 2,000,000-trial run agreed with the model (0.000682 vs 0.000683) | The small run is not used as evidence |
| W3 | "Yes, it follows your earlier submission's layout" (answer to concern 4) | The report body still opened with implementation and correctness (concern 3) | Reports restructured |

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

## Development log

The chronological record of the work, batch by batch with every check, is
in [DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md).
