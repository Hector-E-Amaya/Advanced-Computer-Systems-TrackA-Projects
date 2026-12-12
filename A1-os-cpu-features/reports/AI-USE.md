# AI-use note

## Tools
- **Claude Code** (Anthropic, Claude Opus 5.5) in cloud sessions with this
  repository and a Linux shell: it wrote code, cross-compiled and tested it
  with MinGW-w64, and committed after each verified batch. On the laptop
  it worked through a Remote Control session that could build, test and
  run measurements but never commit.
- **Intel VTune Profiler 2026.6:** hardware counters (rule 10, H10, H13),
  run as administrator by the student.
- gcc 16.2 (MSYS2 UCRT64), Python 3.14, git and Git Bash on the laptop.

## What the AI generated
- All source (`src/`): the pointer chase, the FMA and stream kernels, the
  Windows layer (pinning, large pages, timers), the sweep runner, the
  boot-time large-page holder and the tests with their mutants.
- All scripts (`scripts/`): environment capture, build, test, runs, VTune,
  processing, plots and results tables; the run plans (`plans/`).
- The plots, and the drafts of HYPOTHESES and the REPORT.

The work ran in batches the student approved. Every batch passed a
correction gate before it was committed: line-by-line review, a regression
test for each bug, the seven mutants, a check of every raw row, a
first-principles check of every counter, and a check that every number in
the text traces to `data/processed/`.

## Student review contributions
The student's decisions and his concerns about the tests and measurements,
with what checking showed. The REPORT's catalog (section 5.2) cites them
as "concern N".

| # | Decision | Effect |
|---|---|---|
| D1 | "There can't be a single error": hypotheses with falsifiers before measuring, and a correction gate on every batch | HYPOTHESES.md frozen at commit 5e3927b; the gate above |
| D2 | Keep VBS / Memory Integrity on and report it | every TLB miss is a two-level walk; stated as a caveat in REPORT section 1 |
| D3 | Grant "Lock pages in memory" (`src/grant_lock_pages.c`) | large pages available without elevation (W1) |
| D4 | Take large pages from a boot-time holder (`src/lp_holder.c`, 256 MiB) | the only way to get 2 MiB pages on this 8 GB laptop (H8) |

| # | Concern (student) | Verdict after checking | Outcome |
|---|---|---|---|
| 1 | Which two mechanisms and which interaction does the PDF ask for, and does the design measure exactly that? | valid | the PDF's A1 structure became the report's structure: mechanism, mechanism, interaction, AI checkpoint |
| 2 | **The TLB benchmark does not isolate TLB misses**: a random chase from 4 KB to 1 GB changes TLB, cache, DRAM traffic and locality at once | **valid; the AI's design did not isolate translation** | new experiment E2a: one line per page, data inside L2, a packed control with the same lines in one 2 MiB page; Delta = test - control |
| 3 | **The knee rule (1.5x the L2-resident time) is unreliable**, and there are several TLB levels | **valid; the AI was wrong** | that rule would fire at the L2 boundary, and STLB reach (8 MiB) equals L3; knees defined on Delta(N) (rule 7), one prediction per testable level (H5, H7) |
| 4 | Using minima and medians is contradictory | valid: it allowed choosing a statistic per claim | the median is the only test statistic; compared points are interleaved in one run |
| 5 | Exact VTune counts, no cache conflicts at all and byte-identical plots are unrealistic checks | valid for counters, conflicts and plots | counters checked against an estimate within a band; cache effects measured by the control; processed CSVs stay byte-identical |
| 6 | Depth, rigor and analysis are 80% of the grade | agreed | fewer, larger batches; the time went into E2a and the counter checks |
| 7 | **Large pages kept failing although no extra apps were open** | **valid; the AI was wrong twice** (W2) | the ~300 processes are Windows services; the runner allocated per test group. One verified 256 MiB pool per sweep (B1-6) |
| 8 | Do all tests have to be rerun after each fix? | valid | `scripts/test.sh --quick` reruns only what depends on the runner and on large pages |
| 9 | **"wdym go quiet"**: a start gate waiting for CPU load under 15% may never pass | **partly valid; 15% was set without measuring idle load** | idle load measured at 15-22%; the gate now excludes only start-up bursts, and load is recorded per repetition and judged under rule 9 (REPORT section 1) |
| 10 | Does every test actually relate to what the PDF asks, not only run correctly? | valid | every script and test mapped to the requirement it serves; the counter evidence covered only some runs, which led to concern 16 |
| 11 | Is VBS really running? He asked for evidence instead of the capture's reading | valid: VBS changes every TLB miss | five read-only checks confirmed VBS with HVCI and a hypervisor; it also explains why CPUID gives no TLB sizes |
| 12 | Recheck free RAM with apps closed | valid | still about 1 GB free with 312 processes, which fits the large-page failures (B1-9) |
| 13 | "is batch 1 all good and correct" | valid question | evidence given (all planted bugs caught, B1-1 to B1-8 fixed with tests) with two caveats: passing tests are not proof, and the busy-CPU logger was unconfirmed. Checking the logger first led to concern 9 |
| 14 | **"thats all it said"**: the chained rerun stopped with no message | **valid; the AI's first diagnosis was wrong** (W6) | the rerun script had quit silently (B2-1); an ERR trap now prints the failing line |
| 15 | The expected H13 lines never printed, so he stopped the run | valid | the interrupted attempt is not used (H13-2); only the complete rerun is |
| 16 | Can the partial items (counters on only some runs) be closed? | valid | H13 counter run: a walk costs the same in every placement, and time per access follows L3 misses (REPORT 4.2) |

## Caught by the AI's own testing and review
- the environment capture reported "status: OK" after a git failure, and
  `check_env.sh` passed a capture whose large-page test had failed (S1-1
  to S1-7, each with a regression test);
- a use-after-free on an error path, and the "other core" chosen by index
  instead of by topology (B1-1, B1-2);
- `$?` read after a `$(...)`, so a failing test printed PASS (B1-8);
- one large-page allocation per test group (B1-6), and a code test that
  measured the machine's free memory instead of the code (B1-7);
- the FMA "throughput" kernel compiled to one chain: the AI-resilience
  checkpoint (B1-11, REPORT 5.1), found because the sibling result was
  faster than two FMA ports allow;
- the 2 MiB series ended one size too early (B3-1), the STLB knee moved
  between allocations (B3-2, reported as a negative result), and
  `process.py` read every CSV as timing data (B3-3);
- closing audit: "every untestable point was rerun" was not true for the
  extension run (A-1), "269 of 1056" did not trace to a CSV (A-2), the
  turbo drop was overstated (A-3), the TSC rate was assumed (A-4);
- the counter run did not reproduce the sibling slowdown (H13-1), so
  counters describe their own run only;
- scorecard references pointed to the wrong sections (R-1).

**AI errors that were caught and retracted:**
- W1: large pages "most likely" need administrator rights; a non-elevated
  capture showed the privilege enabled;
- W2: large pages failed because of open apps (concern 7);
- W3: `fma_tp` "saturates the FMA units"; the compiled code had one chain
  (B1-11);
- W4: the H12 metric I = S_4k / S_ctrl; at N = 512 the control itself
  slows 2.79x, so I = 0.63 while translation cost did not change. H12 is
  reported falsified as frozen, with the additive Delta beside it;
- W5: a parallel session "would run nothing on your laptop" while writing
  into the laptop's folder; nothing now runs during a measurement;
- W6: the silent stop blamed on the test script (concern 14).

**Rejected data:** the 36 H1 rows measured with the merged FMA kernel stay
in `data/raw/b2_20261211T112129Z/` and are listed in
`data/processed/excluded.csv`; H1 uses the rerun, and the R10_fma_tp VTune
run is replaced the same way. The first environment capture after the
grant (large-page test failed, error 1450) is kept in `data/raw/archive/`,
not used. The interrupted first H13 counter attempt was not kept.

**Independent checks:** every headline number was recomputed from the raw
CSVs by a script that does not use `process.py`; the raw-row gate was
rerun on all 1644 timing rows (0 failures); `scripts/test_process.sh`
regenerates `data/processed/` and `reports/RESULTS_TABLES.md` byte for
byte; every decimal in the REPORT was traced to `data/processed/`.

The full chronological development log is preserved in the repository's
history at commit 3d8ce57 (`reports/DEVELOPMENT_LOG.md`).
