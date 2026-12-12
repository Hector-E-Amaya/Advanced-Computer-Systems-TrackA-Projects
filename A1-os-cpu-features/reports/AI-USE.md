# AI-use note

## Tools
- **Claude Code** (Anthropic, Claude Opus 5.5) in cloud sessions with this
  repository and a Linux shell: it wrote the code, tests, scripts and
  drafts, cross-compiled and tested them with MinGW-w64 gcc 13, and
  committed after each verified batch. On the laptop it worked through a
  Remote Control session that could build, test and run the measurements
  but never commit.
- **Intel VTune Profiler 2026.6:** hardware counters (rule 10, H10, H13),
  run as administrator by the student.
- gcc 16.2 (MSYS2 ucrt64) and Python 3 on the laptop.

## What the AI generated
- The environment tools (`tools/`), all benchmark source (`src/`: the
  pointer chase, the kernels, the Windows layer, the runner and the
  boot-time large-page holder), the tests and mutants (`tests/`), the run
  plans (`plans/`) and the scripts (`scripts/`: runs, VTune, processing,
  plots).
- The plots, and the drafts of HYPOTHESES, the REPORT, the requirements
  audit and this note.

The work ran in batches. Every batch passed a correction gate before it
was committed: line-by-line review, a regression test for each bug, the
seven mutants, a check of every raw row, a first-principles check of
every counter, and a check that every number in the text traces to
`data/processed/`. Findings are numbered by the step that found them (S1:
environment capture, B1/T: Batch 1 tools and tests, B1-11: the Batch 2
gate, B2/B3: Batch 3, A-: the closing audit, H13-: the counter run, R-:
the final review). The full record, with each check, is the development
log at the end of this note.

## Student review contributions

| # | Date | Decision (student) |
| --- | --- | --- |
| D1 | 2026-12-11 | All four Track A projects are required. Start with A1. |
| D2 | 2026-12-11 | New repo, `Advanced-Computer-Systems-TrackA-Projects`, one folder per project. |
| D3 | 2026-12-11 | Same process as ECSE 4320: overview before code, environment capture (Step 1), hypotheses before measuring (Step 2), approved batches behind a correction gate, "there can't be a single error." |
| D4 | 2026-12-11 | Step 1 (environment tools) approved before the full A1 plan. The A1 plan needs separate approval before Step 2. |
| D5 | 2026-12-11 | Layout approved: this repo holds all four projects, one subfolder each, A1 first. The due date is set aside. Priority is correctness of scripts and tests and strict adherence to the PDF; report and submission structure come later. |
| D6 | 2026-12-11 | Hector will grant "Lock pages in memory" (needed for large pages) using `tools/grant_lock_pages.c`, and will close unneeded apps before the final capture and all measurements. |
| D7 | 2026-12-11 | Large pages come from a boot-time holder: `lp_holder`, started at every boot by the scheduled task "A1LargePagePool" (installed once with `scripts/install_lp_holder.ps1`, removable with `-Remove`), holds 256 MiB of 2 MiB pages, and `a1bench` takes its pages from that pool. Chosen over trimming startup apps, because 9 minutes after a restart Windows could not supply even one 2 MiB page. |
| D8 | 2026-12-11 | Standing approval to push after a passing gate and to rerun; proceed through A1, then A2-A4, without waiting for input, with any manual steps batched. |
| D9 | 2026-12-11 | Format the final submission like the student's earlier class project: README cover page, REPORT in rubric order, generated RESULTS_TABLES, this note. |

| # | Concern | Verdict | Outcome |
| --- | --- | --- | --- |
| 1 | How do we know the overview follows what the PDF requires, for correctness and the guidelines? Which two mechanisms and which interaction, exactly? | Valid. The first overview described a design but did not quote the PDF's A1 requirements or show where each one is met. | The overview now quotes every A1 requirement from the PDF and maps each to a section and file, and the A1 section follows the PDF's Required Structure. |
| 2 (Hector's 1) | The TLB benchmark does not isolate TLB misses: a random chase from 4 KB to 1 GB changes TLB occupancy, cache occupancy, DRAM traffic, latency and locality at once. | Valid, with a caveat. The draft did compare 4 KiB and 2 MiB pages at the same working set, which holds cache footprint and DRAM traffic equal. That still leaves page-walk loads, and the scattered physical placement of 4 KiB frames (L2/L3 set mapping, DRAM row locality), differing from contiguous 2 MiB pages. The overview's design also read a knee off one curve. The AI's design did not isolate translation. | New experiment E2a: one line per page, data kept inside L2 (at most 512 KiB), with a packed control that has the same lines in one 2 MiB page. Delta = test - control is the translation cost. The working-set sweep (E2b) stays only as the realistic case, cut to 3 sizes. Hector then clarified that the goal is to cover what the PDF asks, not perfect isolation. E2a is kept because it reuses the same chase code with a different layout, and it is what makes the knees in concern 3 defensible (analysis, 30 points). |
| 3 (Hector's 2) | The knee rule (first working set above 1.5x the L2-resident time) is unreliable: a cache boundary can trigger it, and there are several TLB levels. | Valid. That rule would fire at the L2 boundary (1.25 MiB), long before the 4 KiB STLB reach. The 4 KiB STLB reach (8 MiB) also equals the L3 size, so the AI's rule could not tell them apart. There are four reaches: 256 KiB and 8 MiB for 4 KiB pages, 64 MiB and 2 GiB for 2 MiB pages. The first HYPOTHESES draft had dropped the rule but given no knee definition. The AI was wrong here. | Knee defined on Delta(N) (rule 7), reported as an interval, with one prediction per testable level (H5 and H7). The 2 MiB STLB level (2 GiB) cannot be reached with 8 GB of RAM and is stated as untested. |
| 4 (Hector's 7) | Using minima and medians is contradictory. | Valid, with a caveat. It is not a logical contradiction, because the two were meant for different purposes. But it left a choice of statistic for each comparison, which allows picking the one that supports a claim. | Rule 2: the median is the only statistic for every hypothesis test and table, all compared points are measured interleaved in the same run, and minima appear only in the re-run audit, labelled as such. |
| 5 (Hector's 11) | Relax unrealistic validation: exact VTune counts, guaranteed absence of cache conflicts, and byte-identical plots are not achievable. | Agreed for VTune counts, cache conflicts and plots. The overview did ask for VTune counts to "match a hand count" and for a fixed bound on lines per set. Not agreed for processed data: byte-identical CSVs come from deterministic code, are cheap, and were achieved in all three ECSE 4320 projects. | Rule 11: counters are checked against an estimate within a band, or reported as not testable if VTune fails under VBS. Cache effects are measured by the packed control, not claimed to be absent. CSVs stay byte-identical; plots only have to regenerate. |
| 6 (Hector's 12) | Manage scope: less time on infrastructure and approval gates. Depth, rigor and analysis are 80% of the grade. | Agreed. Technical depth 25 + experimental rigor 25 + analysis 30 = 80 of 100 points. | A1 now has 3 batches instead of 5. The correction gate is proportionate: failure-path tests only for the sweep runner, and an A/B only for bugs found after data exists. The realistic-working-set interaction grid is cut, and the interaction uses E2a. Approval is asked only at batch boundaries. |
| 7 | Asked to restart and close apps before rerunning: "but i have no extra apps open". Restarting before every run will not scale to the measurement sweeps. | Valid, and the AI was wrong twice. The ~300 processes are Windows and HP services, not Hector's apps, so "close apps" did nothing (W2). And the runner started a new process for every test group, each allocating and freeing its own large pages, so every group could hit error 1450 on its own. After about an hour of use even two adjacent 2 MiB pages (a 4 MiB request) failed. | `a1bench sweep` runs all groups of a plan in one process. It allocates one large-page pool at start-up, sized for the largest group (256 MiB covers E2b's two 128 MiB buffers), verifies it, and reuses it for every group. Large-page checks run first in `run_tests.sh`. One restart per sweep, not per test (B1-6). |
| 8 | "am i going to have to rerun all the tests?? we need to improve effeciency on progress being made" | Valid. Rerunning unchanged code costs Hector a wait and proves nothing new. | `run_tests.sh --quick` reruns only what depends on the runner and on large pages. Laptop runs are batched so each one needs at most one action from Hector, and push approval is asked in advance ("push if it all passes"). |
| 9 | "but that will never happen, wdym go quiet": the run script waited for CPU load under 15%, which this laptop may never reach. | Partly valid. Measured: idle total load is 15-22% (per CPU 7-32%) from Windows services, the Claude app and its remote session; it did dip under 15% twice (4/4/8% and 25/11/4%), so the wait was not endless, and it already stopped with an error after 10 minutes. But "quiet" was the wrong word and 15% was set without measuring the idle baseline: on this machine it would often have waited 10 minutes and then failed. | The gate now only excludes start-up bursts (search indexing measured at 40-90%): 3 samples under 30%, at most 10 minutes, then a loud error. Background load during the run is recorded per repetition and analysed under rule 9, not used to block. The measurement run is started by Hector in his own elevated Git Bash with the remote session stopped, so Claude's session adds no load. |
| 10 | Every audit must check that the work "actually relates to what is being asked for", not only that it is correct. | Valid. | [REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md) quotes every A1 requirement and rubric item with its evidence and a judgement. |
| 11 | "for the report you had a section of implementation and correctness. where in the previous project the report md file was formatted like an actual report with the graphs and points following what the guidelines wanted" (raised after formatting all four projects) | Valid. The report opened with configuration, correctness and rule-9 process detail, and put the PDF's per-mechanism structure in one table, apart from the results. | REPORT reorganized by the PDF's Required Structure: section 2 is mechanism 1 (question, hypotheses, design, then results), section 3 mechanism 2, section 4 the interaction, section 5 the AI-resilience checkpoint. Correctness checks and the rule-9 treatment moved to [IMPLEMENTATION.md](IMPLEMENTATION.md), with a summary in REPORT section 1. No measured number changed. |

Concerns 2-6 were raised on the overview and changed the design before
any measurement: E2a with its packed control (concern 2), knees on
Delta(N) (concern 3), the median as the only test statistic (concern 4),
counter checks within a band (concern 5). Concerns 7-9 changed how the
laptop runs work.

## Caught by the AI's own testing and review

Each row is detailed, with its regression check, in the development log.

| # | Finding | Fix |
| --- | --- | --- |
| S1-1 to S1-7 | Environment capture: a git failure still gave "status: OK"; SIGPIPE under `pipefail`; duplicate power-plan and WSL lines; missing TLB sizes under the hypervisor printed nothing; a hidden power setting printed nothing; `check_env.sh` passed a capture whose large-page test had failed | Each fixed with a regression test; `--final` mode checks values (19/19 stub tests) |
| B1-1, B1-2 | Use-after-free on an error path; the "other core" chosen by index, not by lookup | Fixed; the build and `test_win` check them |
| B1-3, B1-8, T-1 | Test bugs: a measured column in the determinism check; `$?` read after a `$(...)` so a failing test printed PASS; one wrong test expectation | Fixed; A/B in bash for B1-8 |
| B1-4, B1-5, B1-10 | Laptop-only build and test failures (the `TMP` variable, gcc 16.2 warnings) | Fixed; the laptop build is the check |
| B1-6, B1-7, B1-9 | Large pages: one allocation per test group; a code test that measured the machine's free memory; no 2 MiB page at all 9 minutes after boot | One verified pool per sweep; the boot-time holder (D7); the 64 MiB refusal became H8 evidence |
| B1-11 | The FMA "throughput" kernel compiled to one chain (the AI-resilience checkpoint, REPORT 5.1) | Distinct starting values, a generated-code check, mutant `MUTANT_FMA_SAME_INIT`, H1 rerun |
| B2-1 | A chained laptop command stopped with no message | ERR trap prints the failing line |
| B3-1 to B3-4 | The 2 MiB series ended one size too early; the STLB knee moved between allocations; `process.py` read every CSV as timing data; `diff -r` compared `.gitkeep` | Extension plan; reported as a negative result (REPORT 3.3); header check with a fixture; `diff -x .gitkeep` |
| A-1 to A-4 | Closing audit: "every untestable point was rerun" was not true for the extension run; "269 of 1056" did not trace to a CSV; the turbo drop was overstated; the TSC rate was assumed | Each corrected and bounded in REPORT 1.2 (now IMPLEMENTATION.md, rule 9) and 2.2 |
| H13-1, H13-2 | The counter run did not reproduce the sibling slowdown; an interrupted first attempt | Counters describe their own run only (REPORT 4.2); only the complete run is used |
| R-1 | Scorecard references for H12 and H13 pointed to the SMT section, not the interaction section, and H9 cited no section | Fixed while formatting (now 4.2 and 3.6) |

## AI errors caught and retracted

| # | Claim | What the evidence showed | Correction |
| --- | --- | --- | --- |
| W1 | Large-page benchmarks "most likely" must run as administrator, because UAC strips "Lock pages in memory" from the non-elevated token (overview, README, `grant_lock_pages.c`) | After the grant and a sign-in, a non-elevated capture showed `lock_memory_privilege_in_token: 1` and `lock_memory_privilege_enabled: 1` | Claim removed from the tool comment, README and overview. Elevation is not required. |
| W2 | Large pages failed because of Hector's open apps, so he should close them before rerunning | He had no extra apps open; the ~300 processes are Windows and HP services. The cause is fragmentation over time plus a runner that allocated per group | Stopped asking for it. The runner now allocates once per sweep (B1-6) |
| W3 | `fma_tp` has "10 independent 256-bit accumulators ... so one thread can saturate the FMA units" (kernels.h) | The compiler merged the 10 identical chains into one; the claim was about the source, not the code that ran. Found from the Batch 2 data and disassembly | B1-11: distinct starting values, and a test on the generated code |
| W4 | H12's metric I = S_4k / S_ctrl would show SMT x translation interference, with caches held equal by the packed control (HYPOTHESES.md, written by the AI) | At N = 512 the control itself slows 2.79x with a sibling (two packed 32 KiB sets overflow the 48 KiB L1d), so I = 0.63 although translation cost did not change at all (Delta 1.91 alone, 1.92 with the sibling). A ratio of ratios is misleading when the baselines move differently | H12 is reported falsified as frozen. The report adds the additive measure (Delta with and without the co-runner) and explains why it is the right one |

## Rejected data
- The 36 H1 rows measured with the merged FMA kernel
  (`data/raw/b2_20261211T112129Z/m1_smt.csv`, B1-11) stay in the raw data
  and are listed in [`excluded.csv`](../data/processed/excluded.csv); H1
  uses the rerun. The R10_fma_tp VTune run of the same code is likewise
  replaced by its rerun.
- The first environment capture after the grant (large-page test failed,
  error 1450) is kept in `data/raw/archive/`, not used.
- An interrupted first H13 counter attempt was not copied (H13-2).

## Independent checks
- Every headline number was recomputed from the raw CSVs by a separate
  script that does not use `process.py` (closing audit); the raw-row gate
  was rerun on all 1644 timing rows (0 failures).
- `tests/test_process.sh` regenerates `data/processed/` and
  `reports/RESULTS_TABLES.md` and checks them byte for byte.
- Every decimal number in the REPORT prose was traced to
  `data/processed/` (final review).

## Development log (chronological)

The record below was written as the work happened. Section numbers in it
have been updated to the current REPORT. The complete history is in the
git log (the last commit before the submission formatting is 4ad39d6).

### What the AI did, and how it was checked

#### Step 1: environment capture (2026-12-11)

AI wrote: `tools/env_probe.c`, `tools/env_windows.ps1`,
`tools/capture_env.sh`, `tools/check_env.sh`, `tools/test_capture_env.sh`,
the folder skeleton, `.gitattributes`, `.gitignore`, and the READMEs.

Checked before handing over (on Linux, before any run on the real machine):

- `env_probe.c` cross-compiled with MinGW-w64 gcc 13 using
  `-std=c11 -O2 -Wall -Wextra -Werror`.
- All shell scripts passed `shellcheck`.
- `test_capture_env.sh` passed 13 of 13 tests against stub `gcc` and
  `powershell` commands: missing folder, refusing to overwrite, forced
  required failure, forced optional failure, a clean capture passing the
  checker, 7 corrupted files the checker must reject (CRLF, NUL, UTF-8,
  missing section, missing field, a required failure, no final newline), and
  an interrupt.

Issues found and fixed during this step:

- The probe first failed to build: older MinGW headers have no
  `EfficiencyClass` field. It now reads that byte by its offset, which is
  defined by the Windows SDK layout. This is needed to tell P-cores from
  E-cores.
- `shellcheck` flagged a directive placed inside an `&&` chain in
  `capture_env.sh`. The flags are now passed as an array.

First run on Hector's machine (Git Bash, gcc 16.2.0 MSYS2 ucrt64): 13 of 13
tests passed, and the capture passed all 19 checks. That run was on an
uncommitted tree with 5 dirty files, so it is not the committed `env.txt`.
It showed that VBS is running (hypervisor bit 1, VBS status 2), that the
process was not elevated and did not hold the large-page right, and that
only about 0.8 GB of 8 GB was free. It also showed that CPUID leaf 0x18
(TLB sizes) came back empty under the hypervisor, so TLB sizes must come
from another source; see S1-5.

Second pass (line-by-line review after the first run), bugs found and fixed:

| # | Bug | Effect | Fix and regression test |
| --- | --- | --- | --- |
| S1-1 | `capture_info` printed `git rev-parse` inside `echo`, so a git failure still gave "status: OK" with an empty commit | A capture outside the repo would look valid but name no commit | Values computed and checked first; test 8 ("no git repo") fails on the old code (exit 0) and passes on the new code |
| S1-2 | `vtune --version \| head` and `gcc --version \| head` under `pipefail` can fail with SIGPIPE when the tool prints more lines | A spurious FAIL is possible, never a false OK | Replaced with `sed -n`, which reads all input |
| S1-3 | The power-plan section repeated the scheme and subgroup header lines once per setting | Duplicate lines in env.txt, reported on the first run | Only the setting GUID and its AC/DC values are kept |
| S1-5 | When CPUID leaf 0x18 returned no valid TLB entries, the probe printed only "max_subleaf: 0" and nothing else | On the first run the TLB sizes were silently missing, and A1's TLB-reach predictions depend on them | Every subleaf is printed raw, a `tlb_valid_subleaves` count and a warning are added, leaf 2 is dumped raw, and `check_env.sh` requires the count line |
| S1-6 | A power setting that is hidden in the plan (PERFBOOSTMODE on this laptop) printed only header lines | The boost-mode value was missing without saying so | It now prints "hidden in this power plan" |
| S1-7 | `check_env.sh` only checked that fields existed, not their values. A capture with `large_page_test: ALLOC_FAILED` reported "all checks passed" | Caught on the laptop before commit: the capture looked valid but large pages had failed | New `--final` mode checks values (clean tree, privilege enabled, large-page test PASS). A/B: the failed capture exits 0 under the basic check and 1 under `--final`. 5 new tests (one good file, four bad values) |
| S1-4 | The WSL section printed the "not installed" message twice | Duplicate lines, reported on the first run | One `--status` call; "not installed" is detected after removing the UTF-16 NULs |

Added after the first run: VBS registry configuration (as a cross-check of
the running state), free memory and process count at capture time, and the
`grant_lock_pages` tool (`--check`, `--grant`, `--revoke`, with the account
printed and the result re-read after the change).

After the fixes, on Linux: both C tools build with `-Werror`, `shellcheck` is
clean, and 19 of 19 tests pass against stubs (after S1-7). The no-git regression test fails
on the old `capture_info` (exit 0) and passes on the new one.

#### Batch 1: benchmark tools and their tests (2026-12-11)

AI wrote: `src/chase.{h,c}` (pointer-chase layouts and cycle check),
`src/kernels.{h,c}` (FMA throughput, FMA latency, streaming read),
`src/plat.h` and `src/plat_win.c` (timer, topology, pinning, verified
allocation, per-CPU busy time), `src/a1bench.c` (the runner: `topo`,
`maxalloc`, `run`), `tests/test_chase.c` (portable), `tests/test_win.c`
(Windows), `tests/run_tests.sh` and `scripts/build.sh`. No measurement was
taken in this batch.

How the tests are themselves tested: six deliberate bugs (mutants), each a
compile-time flag, are built by `run_tests.sh`, and each must make its test
fail.

| Mutant | Fault it plants | Test that must fail |
| --- | --- | --- |
| `MUTANT_POW2_STRIDE` | every chase node at the same page offset (one L1 set) | `test_chase` set-spread and slot checks |
| `MUTANT_TWO_CYCLE` | the chase splits into two cycles | `test_chase` cycle checks |
| `MUTANT_WRONG_SIBLING` | sibling assumed to be CPU+2 instead of read | `test_win` topology vs env.txt |
| `MUTANT_NO_AFFINITY` | thread never pinned | `test_win` pin read-back |
| `MUTANT_FALLBACK` | "large" buffer silently gets 4 KiB pages | `test_win` independent page re-check |
| `MUTANT_NO_CORUNNER` | co-runner thread does no work | `run_tests.sh` CSV check (overlap, co-runner work) |

Checked on Linux before handing over: everything cross-compiles with
MinGW-w64 gcc 13 and `-std=c11 -O2 -Wall -Wextra -Werror`, including each
mutant build; `shellcheck` is clean; `test_chase` passes 36 of 36 natively;
the two portable mutants are caught; the CSV checker in `run_tests.sh` was
fed one good file and eight broken ones (wrong header, row count, overlap,
co-runner work, CPU, warm-up flag, short repetition, migration) and
rejected exactly the eight.

Bugs found by the correction gate (compile, tests, line-by-line review):

| # | Bug | Effect | Fix and check |
| --- | --- | --- | --- |
| B1-1 | `plat_topology_read` read the processor-group number after freeing the buffer that held it, on its error path | Undefined behaviour on a multi-group machine (not this laptop, which has one group) | Number copied before `free`. Caught by gcc `-Werror=use-after-free` on the first build; the build is the regression check |
| B1-2 | `plat_other_core_cpu` skipped the core with index 0, assuming Windows numbers the core that holds CPU 0 as core 0 | If the numbering differed, the "other core" placement could land on CPU 0's core, breaking rule 4 | Now skips the core of CPU 0 by lookup; `test_win` checks the chosen CPU avoids both CPU 0's core and the victim's core |
| B1-3 | The seed-determinism check in `run_tests.sh` compared 12 columns, the 12th being the calibrated work count, which is measured | It would have failed on correct code (a false alarm, never a false pass) | Compares columns 1 to 11 (the run plan) only. Found in review, before the first Windows run |
| B1-4 | `run_tests.sh` named its scratch folder `TMP`, which is the Windows temp variable that Git Bash exports; the build ran before the folder was created | On the laptop gcc could not create temporary files and the whole suite stopped at "FAIL build" (never a false pass). Missed here because Linux gcc uses `TMPDIR`, not `TMP` | Renamed to `TMPD`. Found on the first laptop run, which reproduced it by pointing `TMP` at a missing folder (same error) and the normal `TMP` (no error). The laptop rerun with `TMP` exported is the regression check |
| B1-5 | `test_win.c` spun on a `volatile` counter it never read; gcc 16.2 (laptop) reports this as set-but-unused, gcc 13 (here) does not, and `-Werror` made it a build error | `test_win.exe` did not build on the laptop | The counter is now stored to a `volatile` sink. Found on the first laptop run; with only that warning demoted the build succeeded, so it was the only compile error |
| B1-6 | Design bug: every test group ran in its own process and allocated and freed its own 2 MiB pages | On a long-running 8 GB laptop each group could fail with error 1450, forcing a restart per run (concern 7) | One large-page pool per sweep (`a1bench sweep --plan`), 2 MiB-aligned slices cleared and re-verified before each group; `run` uses the same path with one group. New checks: a 2-group sweep appends 24 rows and reports one 4 MiB pool; three bad plans exit 2 and write nothing |
| B1-7 | The `run_tests.sh` check "maxalloc: 64 MiB of verified 2 MiB pages" tested how much large-page memory the machine has, not whether the code works | After a restart (uptime 4 min, about 950 MiB free, 249 processes) Windows refused a 64 MiB large-page buffer twice (error 1450) while a 4 MiB pool worked, so a code check failed on an environment fact. That 64 MiB refusal is itself H8 evidence (H8's falsifier is "less than 64 MiB right after a fresh boot"); H8 is measured and reported in Batch 2, with this run kept as a data point | The check now asks for one verified 2 MiB page, as a single buffer and with the new `maxalloc --chunks` mode. `maxalloc` now starts at 2 MiB and doubles, and `--chunks` counts how many separate 2 MiB pages Windows can supply when they need not come in one request |
| B1-8 | `run_tests.sh` passed `$?` to `expect` after a `$(tail ...)` in the same command, so `$?` was tail's status (0), not the test's | A failing `test_win` or `test_chase` was printed as PASS (the summary still showed "20/21", and the failing sub-check printed its own FAIL line, so nothing was hidden in practice) | Exit status saved first (`rc=$?`). Caught on the laptop when `test_win` printed "PASS test_win (test_win: 20/21 passed)". A/B in bash: the old form reports 0 after `false`, the new form reports 1 |
| B1-9 | Environment limit, not a code bug: on this laptop Windows could not supply even one 2 MiB page 9 minutes after a restart (error 1450; about 1.5 GB free, 1.4 GB standby, 9.8 GB committed on 7.7 GB of RAM, search indexer busy) | No large-page experiment (M2, H3, the interaction) can run, and the large-page tests fail | `src/lp_holder.c` creates one committed large-page section at boot (Microsoft's guidance is to allocate large pages at startup) and holds it; `plat_alloc` maps it with `FILE_MAP_LARGE_PAGES` and carves slices, each re-checked with `QueryWorkingSetEx`; if the holder exists but its pool cannot be mapped, 2 MiB requests fail rather than switch source. Every run prints where its large pages came from. New checks: `lp_holder` with no arguments exits 2; an impossible 64 GiB pool exits 1 with a FAIL status line (D7) |
| B1-10 | `plat_large_source` wrote "unusable: " plus a 200-byte error into a 200-byte buffer | The message could be cut short (never an overflow: `snprintf` truncates). gcc 16.2 flags it with `-Werror=format-truncation`; gcc 13 here does not, even at level 2 | Buffer raised to 256 bytes. Caught by the laptop build; the build is the regression check |
| T-1 | A test expected the cycle check to report "repeat" (-2) for a 4-node loop-with-tail checked as n = 4; the check correctly stops after 4 steps and reports "no return" (-3) | The test was wrong, not the code: both codes are failures | Test now checks the same shape as n = 5 (-2) and as n = 4 (-3) |

#### Batch 2: measurement set-up (2026-12-11)

AI wrote: `plans/m1_smt.plan`, `plans/e2a_tlb.plan`, `plans/e2b_ws.plan`,
`plans/interaction.plan` (one line per comparison group, exactly the
points in HYPOTHESES.md), `scripts/run_batch2.sh` (pre-checks, then one
sweep per plan into a new `data/raw/b2_<time>/` with `meta.txt`) and
`scripts/run_vtune.sh` (counters, elevated).

Pre-checks on the laptop, before any measurement:

- Busy logger (rule 9). With the machine idle by Task Manager standards
  (4-8% total just before), two 12-repetition runs had every repetition
  flagged: the busiest other CPU averaged 20-50% during each 0.3 s
  repetition, never the victim's own core. An independent per-CPU counter
  read right after showed 7-32% per CPU (15-22% total) with nothing of ours
  running, so the logger reports real Windows background work, not an
  artefact. The values are quantized in 15.6 ms timer ticks (for example
  6/19 = 0.3158), which is a resolution limit, not an error. Consequence:
  rule 9's 10% threshold, fixed before this laptop's idle load was known,
  flags every row. Rule 9 is not changed. It already says flagged points are
  re-run only where the flag is shown to move the value, so Batch 3 tests,
  for every point, whether time per access depends on the recorded
  busy fraction across its repetitions. Repetition times in these runs
  varied by about 4% while the busy fraction ranged from 0.20 to 0.50.
- Smoke run of all four plans (1 repetition, 5 ms; not data): every plan
  runs, pools are 128, 130, 128 and 4 MiB (all inside the 256 MiB holder),
  no migration. 4 rows (H4 stream co-runs) had `overlap_ok=0`: at 5 ms the
  victim does only 2 passes, the co-runner's chunk rounds up to one whole
  64 MiB pass, so it cannot finish the 2 chunks the overlap check needs.
  The check failed safe (a co-run it cannot confirm is flagged, never
  passed). At the real 200 ms setting the same group did 64 passes and every
  row had `overlap_ok=1`. Limitation, written down: overlap can only be
  confirmed when the victim's work is at least 3 chunks.
- VTune 2026.6 (rule 10, H10). Non-elevated, hardware-event collection is
  refused ("Run the product as administrator"); the sampling driver
  (sepdrv5, sepdal) is loaded. Whether VBS also hides the counters can only
  be seen from an elevated run, which `run_vtune.sh` does; if it fails, the
  counter checks are reported as not testable (rule 11).

#### Batch 2: run and correction gate (2026-12-11)

Hector ran `run_batch2.sh` and `run_vtune.sh` elevated at commit 558a61d
(uptime 28 min, AC power, load check 5 5 3 %, holder OK, every sweep's
large pages from the shared pool). Raw data: `data/raw/b2_20261211T112129Z/`
and `data/raw/vt_20261211T112716Z/`.

Row checks (script over every row, not a sample):

- Row counts as planned: m1_smt 144, e2a_tlb 624, e2b_ws 72,
  interaction 216; every point has 12 repetitions, the first a warm-up.
- Every row: `migrated=0`, `co_migrated=0`, `min_time_ok=1`; every co-run
  row `overlap_ok=1` and `co_accesses>0`; every alone row `ccpu=-1`;
  `ns` equals `ticks` x 1e9 / `tick_hz` and `ns_per_access` equals
  `ns / accesses`. Placements are only (2,-1), (2,3) and (2,4): sibling 3,
  other-core 4, never CPU 0's core.
- Seeds are S+i per group as designed (1001-1004 m1, 1002-1027 e2a,
  1003-1005 e2b, 1004-1006 interaction).
- Busy flag (rule 9): 73/144, 131/624, 32/72, 33/216 rows. Not a gate
  failure; Batch 3 tests whether the flag moves the value.

VTune (18 of 18 collected). "PASS" from the script only meant a report
existed, so each counter was checked against a first-principles estimate
(rule 11). The counts come from event sampling, so they are multiples of
the sampling interval and a count of one interval (for example 600018) is
coarse.

- Frequency (rule 10): CPU_CLK_UNHALTED.THREAD / REF_TSC is 1.82-1.84 for
  every compute and TLB run, in all three placements, about 3.66 GHz if
  the TSC runs at the 2.0 GHz base clock (the 3.7 GHz single-core maximum
  is the ceiling). The 64 MiB chase runs at 1.74 in every placement and
  stream other-core at 1.80. So no placement changed the clock by more
  than about 1%; placement effects are not frequency effects.
- H10 counters: 4 KiB pages, walks per load 0.000 at N = 64, 512 and
  1024, 0.003 at N = 1536, 0.580 at N = 8192; STLB hits per load 0.004 at
  N = 64 (fits the 64-entry L1 DTLB) and 0.93-0.97 at N = 512-1536 (misses
  the L1 DTLB, hits the STLB). The packed 2 MiB control at N = 8192 has 0
  walks. These match the TLB sizes in env.txt. Verdicts are Batch 3.
- INST_RETIRED.ANY: fma_tp and fma_lat had the same IPC (0.511 and
  0.504). A 10-chain FMA loop should retire about 12 instructions per
  5 cycles (IPC about 2.4), a 1-chain loop much less. Equal IPC for both
  kernels led to B1-11 below; the counter itself agrees with the code that
  actually ran.

Bug found by this gate:

| # | Bug | Effect | Fix and check |
| --- | --- | --- | --- |
| B1-11 | `fma_tp` started its 10 accumulators at the same value. They then compute identical values, and gcc -O2 proved it and merged them: the compiled loop of `fma_tp` was byte-for-byte the loop of `fma_lat` (one FMA chain, unrolled twice). Shown by disassembling both functions (gcc 13 here); the laptop data match it | All 36 H1 rows in `b2_20261211T112129Z/m1_smt.csv` measured an FMA latency chain, not FMA throughput: sibling 1.10 ns per "10-FMA iteration" is about 4 cycles, below the 5-cycle floor of 10 FMAs on 2 FMA ports. Timing alone could not catch it, because 1 chain at 4-5 cycles and 10 chains at 5 cycles take nearly the same time alone. The R10_fma_tp VTune runs measured the same wrong code. H2-H4 and E2/interaction rows are not affected (other kernels) | Accumulators now start at distinct values in +/- pairs (sum stays 0, so the existing kernel tests are unchanged and pass 36/36). New check in `run_tests.sh`: counts the distinct FMA destination registers in the generated code of `fma_tp` (10 now); mutant `MUTANT_FMA_SAME_INIT` restores the old start and gives 1, so the check fails on it. Rerun of H1 only (`plans/m1_h1_rerun.plan`, same seed 1001) and R10_fma_tp only (`run_vtune.sh --only R10_fma_tp`). The old rows stay in the raw data and are excluded from analysis |

Observation for Batch 3, not a bug: with the true single chain, fma_lat
takes about 1.34 ns per FMA alone and on another core, but 1.10 ns with
the sibling busy (VTune: same clock in all three). That is about 5 versus
4 cycles per dependent FMA; H2's analysis has to explain it, not hide it.

#### Batch 2 reruns and Batch 3: analysis (2026-12-11)

Hector ran the H1 and R10_fma_tp reruns elevated (`b2_20261211T114509Z`,
`vt_20261211T114531Z`); every row passed the same gate. After the fix,
fma_tp alone takes 1.511 ns per 10 FMAs (5.4 cycles; the 2-port floor is
5) and VTune shows IPC 2.33, against 0.51 for the merged code: the fix
is confirmed by the counter that first hinted at the bug.

AI wrote `scripts/process.py` (raw -> processed CSVs and verdicts,
standard library, fixed formats), `scripts/plots.py`, `tests/test_process.sh`,
three extra plans, and the report (now `reports/REPORT.md`). A remote session on the
laptop (not elevated) ran the extra plans as `b2_20261211T115059Z`.
Hector was away; he had approved pushes and reruns in advance.

| # | Problem | Effect | Fix and check |
| --- | --- | --- | --- |
| B2-1 | Hector's chained command (`run_tests.sh --quick && run_batch2.sh ...`) stopped after "run_tests: 30/30 passed" with no message | Nothing measured, nothing written. Not reproduced: run_tests exits 0 after a full pass (here and on the laptop, `rc=0`), `run_batch2.sh --check` traced line by line passed, and the same command without the test step ran. The cause is unknown | `run_batch2.sh` now has an ERR trap that prints the line and command of any failure, so a stop can never be silent again |
| B3-1 | Plan gap: the 2 MiB E2a series ended at N = 64, one size after the expected knee (32,48], but rule 7 confirms a knee only if Delta stays up at the next two sizes | H7 could not be decided from the planned run (process.py reports it as inconclusive, not as a fake pass or fail) | Extension plan `e2a_2m_ext.plan`, N = 8 ... 96 in one run: knee (32,48]. The report says the extension decides H7 |
| B3-2 | Finding, not a bug: the 4 KiB E2a point at N = 1536 measured Delta 1.92 ns in the planned run but 5.59 in the interaction run | Would make the second H5 knee look solid when it is not | `e2a_repeat.plan`: four allocations in one run give 5.71-6.08 ns at N = 1536 and 32.4-48.8 at N = 6144. Reported as a negative result (report 3.3); H5 and H6 hold for the planned run only |
| B3-3 | `process.py` read every CSV in a raw folder as timing data; the new `h8_maxalloc.csv` has another header | Crash with `KeyError: 'kernel'` on the laptop; nothing written (failed safe) | Files are now checked by header: h8_maxalloc.csv is read by the H8 step, any other unknown header stops with an error. `tests/test_process.sh` checks both with a fixture, and that processed files reproduce byte for byte |
| B3-4 | `test_process.sh` compared the committed `data/processed/` folder with a fresh one by `diff -r`, which also compared the tracked `.gitkeep` placeholder that `process.py` does not make | On the laptop the check failed although all 13 processed CSVs matched their expected sha256 (a false alarm, never a false pass); found because the remote session stopped on it instead of committing | `diff -r -x .gitkeep`; in the container the same test (without a `.gitkeep`) had passed, which is why it was missed |

Rule 9 result. This laptop's 15-22% idle load flags many repetitions at the
10% threshold. The decision uses the median: a point with spread under 5%
cannot be moved by 5% by any subset (60 points); points with at least 3
unflagged repetitions moved under 5% (33 points); the 5 untestable or
moved points of the main and H1 runs were rerun with their partners, and 6
of 9 matched within 5% (the extension run's own 17 untestable points were
not rerun: closing audit A-1). The 3 that changed do not change any verdict
(IMPLEMENTATION.md, rule 9). The extra run started at 27/19/24% load (right after the test
runs) and has 98% of rows flagged; that is recorded, not hidden.

#### Where the AI was wrong

Moved to "AI errors caught and retracted" at the top of this note (W1-W4).

#### Large pages after the grant (first attempt, 2026-12-11)

The capture after the grant, the restart and closing apps had the privilege
enabled, but the one-page smoke test failed with
`ALLOC_FAILED (GetLastError=1450)` (insufficient system resources) while
about 0.9 GB of 8 GB was free (306 processes). This matches the expected M2
failure mode: Windows cannot find 2 MB of free, contiguous physical memory.
The file is kept as evidence in
`data/raw/archive/env_attempt1_largepage_alloc_failed.txt`, not deleted.

Second attempt, captured right after a restart (this is the committed
`env.txt`): `large_page_test: PASS (valid=1 large_page=1)`, privilege
enabled, not elevated, clean tree on 2b44520, and `check_env.sh --final`
passes. Value review: free memory was lower than in attempt 1
(FreePhysicalMemoryKB 324144, about 0.3 GB, with 257 processes, measured
just after boot while start-up apps were still loading). One large page
succeeding does not show how many are available. Batch 1 has to measure the
largest large-page buffer that can actually be allocated, and every run has
to record free memory at its start.

Not yet checked on the real machine: the changed power-plan, WSL,
VBS-registry and memory sections, and `grant_lock_pages`.

### Closing audit (2026-12-11)

Hector asked for an audit of the hypotheses, the tests and the analysis
("whether anything was missed or any bugs or errors in analysis"). Method:
every headline number was recomputed from the raw CSVs by a separate
script that does not use `process.py` (csv module and medians only).
That covers M1 S values and clock ratios, every E2a Delta and both knees,
the H7 extension, E2b B, the interaction table, VTune ratios and the rule 9
counts. Every number in the report prose was then compared with that
recomputation or with a processed CSV. The PDF requirements were mapped
to evidence, the raw-row gate was rerun on all 1644 timing rows (0
failures), and `tests/test_chase.c` (36/36) and `tests/test_process.sh`
(5/5, byte-identical) were rerun in the container.

| # | Finding | Fix |
| --- | --- | --- |
| A-1 | Report 1.2 and this log said every point that rule 9 could not test was rerun. In fact the extension run (H7 extension, allocation repeats, rule 9 reruns) has 17 of 39 points with fewer than 3 unflagged repetitions, and they were not rerun. | Report 1.2 (now IMPLEMENTATION.md, rule 9) states this and bounds it: the largest flag effect on any testable point is 7.5%, while the H7 knee is a 140% step and the 4.3 (now REPORT 3.3) discrepancy is 3x (also seen in a tested point). No verdict changes. |
| A-2 | "269 of 1056 in the main run" counted the warm-up rows and the excluded pre-fix H1 rows. The figure was not in any processed CSV. | Replaced by 217 of the 935 timed repetitions, the sum of `n_busy_flagged` in `rule9_busy.csv`. |
| A-3 | H1 other-core: "the small rest is the two-core turbo drop" overstated it. The clock drop explains about a third of the 3.6%, and the remaining 2% is under the rule 8 threshold. | Reworded with the numbers. |
| A-4 | Not an error: the cycle counts assumed a 2.0 GHz TSC. | The TSC rate measured against QPC on this laptop (1.997 GHz, A3 run log) is now cited, so the 3.59 GHz clock is a measured figure. |

Everything else checked matched to the printed precision: H1-H4 S and
clock ratios, bandwidth figures (20.5, 23.7, 18.7 GB/s), E2a Delta
plateaus and steps (1.91, 9.72, ratio 5.09), the L1d step of the control
(1.37 to 3.81 ns), the allocation repeats, the E2b B values, the
interaction Deltas (+12.2, +2.45, +46, +42 ns), H10 walks per load, and
the mutant and test counts.

Relevance (Hector: does the work answer what the PDF asks?): every A1
requirement and rubric item is quoted with its evidence in
`reports/REQUIREMENTS_AUDIT.md`. All are answered. Counters cover a
subset of runs (partial, stated). Nothing is off-target.

#### Follow-up: H13 counters (2026-12-11, during the A4 work)

Hector asked for one bundled elevated step for the counters still
missing. `scripts/run_vtune.sh --only H13` (called by
`tools/run_vtune_all.sh` together with A4's E7) collects, for the 4 KiB
chase at N = 6144 alone, with its sibling and with a co-runner on another
core: page walks completed, cycles with a walk active, L3 misses, loads
and the clock. The extra events are kept only if VTune accepts them, and
a per-thread report is written, because the victim and the co-runner are
threads of one process. Not yet run; the report's H13 paragraph stands
until it is.

H13 counters: run and processed (same day). Hector ran
`tools/run_vtune_all.sh` elevated; the A1 part collected 3 runs, 0 failed,
with WALK_ACTIVE and L3_MISS accepted (`data/raw/vt_20261211T191823Z/`).
The files were copied from the laptop as text with a SHA-256 check per
file (10 of 10 matched); the three `.vtune.log` files stayed on the
laptop, and their checksums are listed in A4's AI-USE (E7 section).
`process.py` now writes `h13_threads.csv` (victim thread and co-runner
threads per placement) and leaves H13 out of `vtune.csv`, whose process
totals would mix the two.

| # | Finding | Fix |
| --- | --- | --- |
| H13-1 | The counter run did not reproduce the main run's sibling slowdown: the victim's accesses took 20.2-39.6 ns with a sibling, faster than alone (45.0). That run had the least free memory (386 MiB) and every timed repetition busy-flagged. | H13's verdict stays on the main run. The report presents the counters as describing their own run, and draws only what holds within it: walk length is the same in every placement (42.9-45.2 cycles), and time per access follows L3 misses per load (0.178 alone, 0.273 other core, 0.005 sibling), not walks. |
| H13-2 | An interrupted first attempt (Ctrl-C) may have left a partial `vt_` folder on the laptop with no `result` line. | Not copied; only the complete run (`result: 3 collected, 0 failed`) is used. |

#### Final review pass (2026-12-11, after the counters)

Every decimal number in the report prose was traced to `data/processed/`
again, with a script that looks for each value, to its printed precision,
in the processed CSVs. Each was found, is plain arithmetic on them (stated
as such), or is a section number or tool version. No change was needed.
The requirements audit was reread against the PDF; its judgements stand.
