# Project A4: Implementation and correctness checks

This file holds the test detail behind the report ([REPORT.md](REPORT.md)).
The design itself (the two strategies, the invariants, the lock order and
deadlock avoidance) is in REPORT section 2, because the PDF asks for it
to be documented; the full invariant list and the memory-safety argument
are in the header of `src/ht.c`.

## Correctness checks (PDF common requirement 4)

The stress and race-detection tests and their results are in REPORT section 3.1.

- `tests/test_a4.c` (59 checks), for every strategy: bad configurations,
  the stripe layout, every key taking its bucket's stripe lock, a
  **randomized sequential test** of 200,000 random operations against a
  reference set, values checked for the right key, the structural check
  (I1-I5), and `size` while writers run.
- **5 mutants, each caught by a failing check**:
  - lock chosen from the key instead of the bucket;
  - find without the lock;
  - check-then-act insert;
  - shared count updated by a separate read and write;
  - erase that forgets the count.

  Two of them (check-then-act and the split read-write count) have **no
  data race** (every access is locked or atomic), so only the invariant
  checks catch them (REPORT sections 3.1 and 6.1). Their bug is a short window
  between two correct steps; on the laptop the unwidened window was too
  short to hit reliably (one was not caught in a suite run), so the two
  mutant builds, and only they, add a fixed delay inside the window
  (`MUTANT_WINDOW` in `ht.c`; the normal build's object file is
  unchanged). With it, each was caught in 3 of 3 extra runs on the laptop
  and in the cloud (AI-USE T4-4).
- **The runner's gate** passed after all 1,848 timed repetitions
  (`checks.csv`: `size_identity_failures` 0; any failure stops the run).
- `tests/run_tests.sh`: 23/23 in the cloud, including 3 ThreadSanitizer
  and 3 Helgrind checks. The laptop runs the other 17 (neither tool runs
  on Windows): 17/17 in 77 s at commit ededa18. The checks: build with -Werror, runner argument and failure
  paths, CSV invariants and the spread rule, the runner's correctness
  gate, both plans, the 5 mutants, `test_process.py`;
  `tests/test_process_vtune.py` checks the E7 processing.
