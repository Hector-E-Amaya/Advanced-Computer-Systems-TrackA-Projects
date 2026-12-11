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
