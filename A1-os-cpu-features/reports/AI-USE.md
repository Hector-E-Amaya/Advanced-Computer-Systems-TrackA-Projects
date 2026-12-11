# A1 AI-use log

A running log, updated in every step and batch, of what the AI (Claude)
did, what was independently tested or changed, the decisions Hector made,
and every concern Hector raised with its verdict. The entries where the AI
was wrong stay in the log.

## Decisions (Hector)

| # | Date | Decision |
| --- | --- | --- |
| D1 | 2026-12-11 | All four Track A projects are required. Start with A1. |
| D2 | 2026-12-11 | New repo, `Advanced-Computer-Systems-TrackA-Projects`, one folder per project. |
| D3 | 2026-12-11 | Same process as ECSE 4320: overview before code, environment capture (Step 1), hypotheses before measuring (Step 2), approved batches behind a correction gate, "there can't be a single error." |
| D4 | 2026-12-11 | Step 1 (environment tools) approved before the full A1 plan. The A1 plan needs separate approval before Step 2. |
| D5 | 2026-12-11 | Layout approved: this repo holds all four projects, one subfolder each, A1 first. The due date is set aside. Priority is correctness of scripts and tests and strict adherence to the PDF; report and submission structure come later. |
| D6 | 2026-12-11 | Hector will grant "Lock pages in memory" (needed for large pages) using `tools/grant_lock_pages.c`, and will close unneeded apps before the final capture and all measurements. |

## Concerns (Hector)

| # | Concern | Verdict | Outcome |
| --- | --- | --- | --- |
| 1 | How do we know the overview follows what the PDF requires, for correctness and the guidelines? Which two mechanisms and which interaction, exactly? | Valid. The first overview described a design but did not quote the PDF's A1 requirements or show where each one is met. | The overview now quotes every A1 requirement from the PDF and maps each to a section and file, and the A1 section follows the PDF's Required Structure. |
| 2 (Hector's 1) | The TLB benchmark does not isolate TLB misses: a random chase from 4 KB to 1 GB changes TLB occupancy, cache occupancy, DRAM traffic, latency and locality at once. | Valid, with a caveat. The draft did compare 4 KiB and 2 MiB pages at the same working set, which holds cache footprint and DRAM traffic equal. That still leaves page-walk loads, and the scattered physical placement of 4 KiB frames (L2/L3 set mapping, DRAM row locality), differing from contiguous 2 MiB pages. The overview's design also read a knee off one curve. The AI's design did not isolate translation. | New experiment E2a: one line per page, data kept inside L2 (at most 512 KiB), with a packed control that has the same lines in one 2 MiB page. Delta = test - control is the translation cost. The working-set sweep (E2b) stays only as the realistic case, cut to 3 sizes. Hector then clarified that the goal is to cover what the PDF asks, not perfect isolation. E2a is kept because it reuses the same chase code with a different layout, and it is what makes the knees in concern 3 defensible (analysis, 30 points). |
| 3 (Hector's 2) | The knee rule (first working set above 1.5x the L2-resident time) is unreliable: a cache boundary can trigger it, and there are several TLB levels. | Valid. That rule would fire at the L2 boundary (1.25 MiB), long before the 4 KiB STLB reach. The 4 KiB STLB reach (8 MiB) also equals the L3 size, so the AI's rule could not tell them apart. There are four reaches: 256 KiB and 8 MiB for 4 KiB pages, 64 MiB and 2 GiB for 2 MiB pages. The first HYPOTHESES draft had dropped the rule but given no knee definition. The AI was wrong here. | Knee defined on Delta(N) (rule 7), reported as an interval, with one prediction per testable level (H5 and H7). The 2 MiB STLB level (2 GiB) cannot be reached with 8 GB of RAM and is stated as untested. |
| 4 (Hector's 7) | Using minima and medians is contradictory. | Valid, with a caveat. It is not a logical contradiction, because the two were meant for different purposes. But it left a choice of statistic for each comparison, which allows picking the one that supports a claim. | Rule 2: the median is the only statistic for every hypothesis test and table, all compared points are measured interleaved in the same run, and minima appear only in the re-run audit, labelled as such. |
| 5 (Hector's 11) | Relax unrealistic validation: exact VTune counts, guaranteed absence of cache conflicts, and byte-identical plots are not achievable. | Agreed for VTune counts, cache conflicts and plots. The overview did ask for VTune counts to "match a hand count" and for a fixed bound on lines per set. Not agreed for processed data: byte-identical CSVs come from deterministic code, are cheap, and were achieved in all three ECSE 4320 projects. | Rule 11: counters are checked against an estimate within a band, or reported as not testable if VTune fails under VBS. Cache effects are measured by the packed control, not claimed to be absent. CSVs stay byte-identical; plots only have to regenerate. |
| 6 (Hector's 12) | Manage scope: less time on infrastructure and approval gates. Depth, rigor and analysis are 80% of the grade. | Agreed. Technical depth 25 + experimental rigor 25 + analysis 30 = 80 of 100 points. | A1 now has 3 batches instead of 5. The correction gate is proportionate: failure-path tests only for the sweep runner, and an A/B only for bugs found after data exists. The realistic-working-set interaction grid is cut, and the interaction uses E2a. Approval is asked only at batch boundaries. |

## What the AI did, and how it was checked

### Step 1: environment capture (2026-12-11)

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

### Where the AI was wrong

| # | Claim | What the evidence showed | Correction |
| --- | --- | --- | --- |
| W1 | Large-page benchmarks "most likely" must run as administrator, because UAC strips "Lock pages in memory" from the non-elevated token (overview, README, `grant_lock_pages.c`) | After the grant and a sign-in, a non-elevated capture showed `lock_memory_privilege_in_token: 1` and `lock_memory_privilege_enabled: 1` | Claim removed from the tool comment, README and overview. Elevation is not required. |

### Large pages after the grant (first attempt, 2026-12-11)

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
