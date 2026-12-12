# AI-use note

## Tools
- **Claude Code** (Anthropic, Claude Opus 5.5) in cloud sessions with this
  repository and a Linux shell: it wrote code, built and tested it in the
  container (gcc 13), and committed after each verified batch. On the
  laptop it worked through a Remote Control session that could build, test
  and run the measurements but never commit.
- gcc 16.2 (MSYS2 UCRT64), Python 3.14, git and Git Bash on the laptop;
  numpy in the container for the Monte Carlo check of the Bloom model
  (B3-2). No VTune run for A3 (REPORT section 10).

## What the AI generated
- All source (`src/`): the three filters with their models, the key
  generator, the pinned pool and platform layers reused from A2, the
  runner, and the tests with their 5 mutants.
- All scripts (`scripts/`): environment capture, build, test, plans, the
  measurement run, the build rerun, processing, plots and results tables.
- The plots, and the drafts of HYPOTHESES and the REPORT.

The work ran in batches. Every batch passed a correction gate before it
was committed: line-by-line review, a regression test for each bug,
failure-path tests, a check of every raw row, a value review of the data,
and a check that every number in the text traces to `data/processed/`.

## Student review contributions
The student's decisions and his concerns about the tests and measurements,
with what checking showed. The REPORT's catalog (section 8.2) cites them.

| # | Decision | Effect |
|---|---|---|
| D1 | Proceed through A3 without a separate approval, keeping every standard set in A1 and A2 (hypotheses before measuring, correction gate, traceable numbers) | every choice stayed open to his review afterwards |

| # | Concern (student) | Verdict after checking | Outcome |
|---|---|---|---|
| 1 | Do the tests actually measure what the PDF asks, not only run correctly? | **valid; two required items were missing** | tail latency vs negative share added (A-2, a new plot), and the cases where a filter did not help collected and labelled (A-4); the frequency row added (A-3) |
| 2 | The pitfall case must be an observed failure, not a predetermined conclusion (raised in A2, concern 7) | valid | REPORT 8.1 is taken from what happened: the Bloom FPR bug (B3-1 to B3-3), the cuckoo sizing (B3-4) and the timed parameter search (B3-6) |
| 3 | Can the partial items be closed? Lookups, latency and builds had only two set sizes | valid | 56-point N2 extension (`mid.*`): the lookup rate drops where the table passes the 8 MiB L3 (F-3, REPORT 3.1); not used for verdicts, which were fixed before it |

## Caught by the AI's own testing and review
- Bloom bits chosen by double hashing inside a block: the 0.1% filter
  measured 0.222% (B3-1). The AI first blamed the FPR model (B3-2, W1);
  the cause was a used-up hash word re-hashed, so bit positions 8 and up
  were the same for every key (B3-3). Fixed: 0.0974% against the model's
  0.0998%;
- sizes rounded to the nearest key exceeded 0.95 x 2^p, doubling the
  cuckoo table to 47.5% load (B3-4); now floored, with a check of every
  planned size and a negative control;
- the laptop build failed on a `format(printf, ...)` attribute with `%zu`
  under MinGW-w64 (T3-1);
- the Bloom parameter search ran inside the timed build, a fixed 0.19 s
  (B3-6); moved out, with a test and a mutant, and all 16 build points
  remeasured under a rule fixed first;
- rule R3 (a failed insert stops the run) applies to the measured filter,
  not the discarded timed builds; one cuckoo8 build refused 0.41%,
  reported as a result (B3-5, REPORT 4);
- closing audit: cuckoo build ratios for cuckoo8 only, and the Bloom
  comparison fixed after the data (A-1); latency vs negative share
  missing (A-2); no frequency row (A-3); negative cases not collected
  (A-4); a timer note too broad (A-5); the mutant check read grep's `$?`
  (A-6);
- final review: a 1.57x ratio quoted without its size and negative share
  (F-1); unchecked bookkeeping `malloc` calls and two leaking error paths
  (F-2).

**AI errors that were caught and retracted:**
- W1: the Bloom FPR excess came from the textbook model; the two models
  differ by 2%, and the bug was in the code (B3-3);
- W2: a 200,000-trial simulation "suggested" the exact model was about 2
  standard errors low; a 2,000,000-trial run agreed with it (0.000682 vs
  0.000683);
- four statements in the first report draft, corrected in the
  number-by-number check before commit.

**Rejected data:** the 16 original build points (B3-6) are replaced by
`build_fix.*` under the rule fixed before the rerun; the originals stay in
`data/raw/`. No point was load-hit, so the R9 rerun was empty.

**Independent checks:** a separate script (csv module and medians only)
recomputed every lookup rate, every E5 speedup, every N3 FPR with its
Wilson interval, every N3 latency percentile, every build cost, and all
56 N2 point medians from the raw data; `scripts/test_process.py`
regenerates `data/processed/` and `reports/RESULTS_TABLES.md` byte for
byte; every decimal in the REPORT was traced to `data/processed/`.

The full chronological development log is preserved in the repository's
history at commit 3d8ce57 (`reports/DEVELOPMENT_LOG.md`).
