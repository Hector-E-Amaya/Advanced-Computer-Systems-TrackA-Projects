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
| D1 | 2026-12-11 | All four Track A projects are required. Start with A1. |
| D2 | 2026-12-11 | New repo, `Advanced-Computer-Systems-TrackA-Projects`, one folder per project. |
| D3 | 2026-12-11 | Same process as ECSE 4320: overview before code, environment capture (Step 1), hypotheses before measuring (Step 2), approved batches behind a correction gate, "there can't be a single error." |
| D4 | 2026-12-11 | Step 1 (environment tools) approved before the full A1 plan. The A1 plan needs separate approval before Step 2. |
| D5 | 2026-12-11 | Layout approved: this repo holds all four projects, one subfolder each, A1 first. The due date is set aside. Priority is correctness of scripts and tests and strict adherence to the PDF; report and submission structure come later. |
| D6 | 2026-12-11 | Hector will grant "Lock pages in memory" (needed for large pages) using `tools/grant_lock_pages.c`, and will close unneeded apps before the final capture and all measurements. |
| D7 | 2026-12-11 | Large pages come from a boot-time holder: `lp_holder`, started at every boot by the scheduled task "A1LargePagePool" (installed once with `scripts/install_lp_holder.ps1`, removable with `-Remove`), holds 256 MiB of 2 MiB pages, and `a1bench` takes its pages from that pool. Chosen over trimming startup apps, because 9 minutes after a restart Windows could not supply even one 2 MiB page. |
| D8 | 2026-12-11 | Standing approval to push after a passing gate and to rerun; proceed through A1, then A2-A4, without waiting for input, with any manual steps batched. |
| D9 | 2026-12-11 | Format the final submission like the student's earlier class project: README cover page, REPORT in rubric order, generated RESULTS_TABLES, this note. |

### Concerns raised by the student

| # | Concern | Verdict | Outcome |
| --- | --- | --- | --- |
| 1 | How do we know the overview follows what the PDF requires, for correctness and the guidelines? Which two mechanisms and which interaction, exactly? | Valid. The first overview described a design but did not quote the PDF's A1 requirements or show where each one is met. | The overview now quotes every A1 requirement from the PDF and maps each to a section and file, and the A1 section follows the PDF's Required Structure. |
| 2 (Hector's 1) | The TLB benchmark does not isolate TLB misses: a random chase from 4 KB to 1 GB changes TLB occupancy, cache occupancy, DRAM traffic, latency and locality at once. | Valid, with a caveat. The draft did compare 4 KiB and 2 MiB pages at the same working set, which holds cache footprint and DRAM traffic equal. That still leaves page-walk loads, and the scattered physical placement of 4 KiB frames (L2/L3 set mapping, DRAM row locality), differing from contiguous 2 MiB pages. The overview's design also read a knee off one curve. The AI's design did not isolate translation. | New experiment E2a: one line per page, data kept inside L2 (at most 512 KiB), with a packed control that has the same lines in one 2 MiB page. Delta = test - control is the translation cost. The working-set sweep (E2b) stays only as the realistic case, cut to 3 sizes. Hector then clarified that the goal is to cover what the PDF asks, not perfect isolation. E2a is kept because it reuses the same chase code with a different layout, and it is what makes the knees in concern 3 defensible (analysis, 30 points). |
| 3 (Hector's 2) | The knee rule (first working set above 1.5x the L2-resident time) is unreliable: a cache boundary can trigger it, and there are several TLB levels. | Valid. That rule would fire at the L2 boundary (1.25 MiB), long before the 4 KiB STLB reach. The 4 KiB STLB reach (8 MiB) also equals the L3 size, so the AI's rule could not tell them apart. There are four reaches: 256 KiB and 8 MiB for 4 KiB pages, 64 MiB and 2 GiB for 2 MiB pages. The first HYPOTHESES draft had dropped the rule but given no knee definition. The AI was wrong here. | Knee defined on Delta(N) (rule 7), reported as an interval, with one prediction per testable level (H5 and H7). The 2 MiB STLB level (2 GiB) cannot be reached with 8 GB of RAM and is stated as untested. |
| 4 (Hector's 7) | Using minima and medians is contradictory. | Valid, with a caveat. It is not a logical contradiction, because the two were meant for different purposes. But it left a choice of statistic for each comparison, which allows picking the one that supports a claim. | Rule 2: the median is the only statistic for every hypothesis test and table, all compared points are measured interleaved in the same run, and minima appear only in the re-run audit, labelled as such. |
| 5 (Hector's 11) | Relax unrealistic validation: exact VTune counts, guaranteed absence of cache conflicts, and byte-identical plots are not achievable. | Agreed for VTune counts, cache conflicts and plots. The overview did ask for VTune counts to "match a hand count" and for a fixed bound on lines per set. Not agreed for processed data: byte-identical CSVs come from deterministic code, are cheap, and were achieved in all three ECSE 4320 projects. | Rule 11: counters are checked against an estimate within a band, or reported as not testable if VTune fails under VBS. Cache effects are measured by the packed control, not claimed to be absent. CSVs stay byte-identical; plots only have to regenerate. |
| 6 (Hector's 12) | Manage scope: less time on infrastructure and approval gates. Depth, rigor and analysis are 80% of the grade. | Agreed. Technical depth 25 + experimental rigor 25 + analysis 30 = 80 of 100 points. | A1 now has 3 batches instead of 5. The correction gate is proportionate: failure-path tests only for the sweep runner, and an A/B only for bugs found after data exists. The realistic-working-set interaction grid is cut, and the interaction uses E2a. Approval is asked only at batch boundaries. |
| 7 | Asked to restart and close apps before rerunning: "but i have no extra apps open". Restarting before every run will not scale to the measurement sweeps. | **Valid, and the AI was wrong twice.** The ~300 processes are Windows and HP services, not Hector's apps, so "close apps" did nothing (W2). And the runner started a new process for every test group, each allocating and freeing its own large pages, so every group could hit error 1450 on its own. After about an hour of use even two adjacent 2 MiB pages (a 4 MiB request) failed. | `a1bench sweep` runs all groups of a plan in one process. It allocates one large-page pool at start-up, sized for the largest group (256 MiB covers E2b's two 128 MiB buffers), verifies it, and reuses it for every group. Large-page checks run first in `run_tests.sh`. One restart per sweep, not per test (B1-6). |
| 8 | "am i going to have to rerun all the tests?? we need to improve effeciency on progress being made" | Valid. Rerunning unchanged code costs Hector a wait and proves nothing new. | `run_tests.sh --quick` reruns only what depends on the runner and on large pages. Laptop runs are batched so each one needs at most one action from Hector, and push approval is asked in advance ("push if it all passes"). |
| 9 | "but that will never happen, wdym go quiet": the run script waited for CPU load under 15%, which this laptop may never reach. | Partly valid. Measured: idle total load is 15-22% (per CPU 7-32%) from Windows services, the Claude app and its remote session; it did dip under 15% twice (4/4/8% and 25/11/4%), so the wait was not endless, and it already stopped with an error after 10 minutes. But "quiet" was the wrong word and 15% was set without measuring the idle baseline: on this machine it would often have waited 10 minutes and then failed. | The gate now only excludes start-up bursts (search indexing measured at 40-90%): 3 samples under 30%, at most 10 minutes, then a loud error. Background load during the run is recorded per repetition and analysed under rule 9, not used to block. The measurement run is started by Hector in his own elevated Git Bash with the remote session stopped, so Claude's session adds no load. |
| 10 | Every audit must check that the work "actually relates to what is being asked for", not only that it is correct. | Valid. | [REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md) quotes every A1 requirement and rubric item with its evidence and a judgement. |
| 11 | "for the report you had a section of implementation and correctness. where in the previous project the report md file was formatted like an actual report with the graphs and points following what the guidelines wanted" (raised after formatting all four projects) | Valid. The report opened with configuration, correctness and rule-9 process detail, and put the PDF's per-mechanism structure in one table, apart from the results. | REPORT reorganized by the PDF's Required Structure: section 2 is mechanism 1 (question, hypotheses, design, then results), section 3 mechanism 2, section 4 the interaction, section 5 the AI-resilience checkpoint. Correctness checks and the rule-9 treatment moved to [IMPLEMENTATION.md](IMPLEMENTATION.md), with a summary in REPORT section 1. No measured number changed. |
| 12 | "can you check if vbs is running": he asked for evidence instead of accepting the capture's reading | Valid. VBS changes every TLB miss, so it needed direct evidence. | Five read-only checks (Win32_DeviceGuard, the DeviceGuard and HVCI registry keys, `systeminfo`, HypervisorPresent) confirmed that VBS runs with Memory Integrity (HVCI) on and a hypervisor present. This also explained why CPUID gave no TLB sizes. VBS stays on, and the report gives it as a caveat: every TLB miss is a two-level walk. |
| 13 | "redo ram check as i will close unessary apps" | Valid | The recheck still found only about 1 GB free, with 312 processes. That fits the large-page failures that followed (B1-9; concern 7 showed that closing apps was not the fix). The committed `env.txt` was captured again after the grant. |
| 14 | "we can keep everything on main no need for branches": the AI had committed Step 1 to a separate branch | Valid | main was fast-forwarded to that commit, and all later work was committed on main. |
| 15 | "what does that even mean, only write documents in its own project folders but nothing on the laptop aint that contradicting", then "isnt writing the same as runing programs" (about a parallel planning thread) | **Valid: the AI's description was wrong.** Writing into the laptop's repo folder is activity on the laptop, and even a save is not zero load. | The AI corrected it: nothing else writes to or runs on the laptop while a measurement runs. The measurement runs were later started with the AI's own session stopped (concern 9). |
| 16 | "does it follow similar formatting in terms of submission to the other repo" (asked after the first formatting pass) | **The AI answered yes, and was wrong.** The README, AI-USE and RESULTS_TABLES matched the template, but the report body still opened with implementation, correctness and process sections instead of reading like the template's reports. Hector pointed this out the next day. | The reports were restructured under concern 11. |
| 17 | "do the same for the ai use md file cause i made more review and validation than that" | **Valid.** This note listed his overview concerns but left out most of his review and validation: the steps he ran and checked on the laptop, and the reviews and audits he ordered. | This section was rewritten to record all of it, and the development log moved to its own file, as in the template. |

Concerns 2-6 were raised on the overview and changed the design before
any measurement: E2a with its packed control (concern 2), knees on
Delta(N) (concern 3), the median as the only test statistic (concern 4),
counter checks within a band (concern 5). Concerns 7-9 changed how the
laptop runs work.

### Steps the student ran and checked on the laptop

| Stage | What Hector ran or checked | Result, and what it caught |
| --- | --- | --- |
| Step 1 | Granted "Lock pages in memory" (`grant_lock_pages.exe --grant`, as administrator), signed out and in, closed apps, and ran the environment capture. When its large-page test failed, he restarted and ran the capture again, then pasted the output for checking. | The first capture failed with error 1450 (no contiguous 2 MiB page). It is archived as evidence and became the M2 failure mode. The second passed (`large_page_test: PASS`) and is the committed `env.txt`. |
| Batch 1 | Restarted when asked, installed the boot-time large-page holder from an administrator PowerShell (`install_lp_holder.ps1`), and restarted again. Asked "is batch 1 all good and correct" before approving the push. | The holder had its 256 MiB 18 s after boot, and Batch 1 passed 34/34 on the laptop. The answer to his question gave the evidence (all 6 planted bugs caught; B1-1 to B1-8 fixed, each with a test) and two caveats: the busy-CPU logger was not yet confirmed, and passing tests are not proof of no bugs. The logger was checked first in Batch 2, which led to concern 9. |
| Batch 2 | Ran the measurement run and the VTune collection in an administrator Git Bash (`run_batch2.sh && run_vtune.sh`) and pasted the output. | 1,056 timed rows and 18 VTune collections. The gate on this data found B1-11, the AI-resilience checkpoint. |
| Batch 2 rerun | After the B1-11 fix, ran the quick suite, the H1 rerun and the R10 VTune rerun. Reported "thats all it said" when the chained command stopped with no message. | **The AI first blamed the test script and then corrected itself: the rerun script had quit silently** (B2-1, now an ERR trap). He reran the two steps: 36 H1 rows and 3 VTune runs. |
| Counters | Ran `tools/run_vtune_all.sh` elevated, for A4's E7 and A1's H13. He reported that the expected H13 lines had not printed and that he had pressed Ctrl-C, then reran `run_vtune.sh --only H13`. | 3 collected, 0 failed. The interrupted attempt was not used (H13-2). |

### Reviews and audits the student ordered

| Request (Hector's words) | What was done | What it found or changed |
| --- | --- | --- |
| "do analysis on the hypotheses and the testing done whether anything was missed or any bugs or errors in analysis" | Closing audit. A separate script recomputed every headline number from the raw CSVs, and the raw-row gate was rerun on 1,644 rows. | 4 findings (A-1 to A-4), each corrected or bounded. No verdict changed. |
| "analyze if the work being done actually relates to what is being asked for" (concern 10) | Requirement-by-requirement audit against the PDF ([REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md)) | Every requirement is answered. The counters covered only some runs, so that item was marked partial. |
| "those final partial items, could they be taken care of or are they unimportant" | Closed the counter gap with the H13 counter run (he ran it) | `h13_threads.csv`, REPORT 4.2: a walk takes the same time in every placement, and time per access follows L3 misses. |
| "do another passover over everything while checking what you deem to be important to review" | Final review pass: every decimal in the report traced to `data/processed/` again, and the requirements audit reread | No change was needed. |
| "review all the scripts and test and ensure it relates to the project/guidelines ... no errors" | Every A1 script and test mapped to the PDF requirement it serves (REQUIREMENTS_AUDIT, "Scripts and tests") | Nothing is off-target, and no A1 bug was found. |
| Format the submission like his earlier repo (D9), then "the report md file was formatted like an actual report with the graphs and points following what the guidelines wanted" (concern 11) | Reformatted, then restructured by the PDF's Required Structure | REPORT sections 2-5. The implementation detail moved to IMPLEMENTATION.md. |

## Caught by the AI's own testing and review

Each row is detailed, with its regression check, in [DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md).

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
| W5 | A parallel planning thread "would only write documents in its own project folders and run nothing on your laptop" | Hector pointed out that this contradicts itself: those folders are on the laptop, and writing is activity there (concern 15) | Reworded: nothing writes to or runs on the laptop while a measurement runs |
| W6 | The chained Batch 2 rerun stopped because "the test script reported 30/30 but still exited with an error code" | The AI's own next message corrected this: the rerun script had quit silently (B2-1) | ERR trap added; Hector reran the two steps |
| W7 | "Yes, it follows your earlier submission's layout" (answer to concern 16) | The report body still had implementation, correctness and process sections (concern 11) | Reports restructured |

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

## Development log

The chronological record of the work, batch by batch with every check, is
in [DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md).
