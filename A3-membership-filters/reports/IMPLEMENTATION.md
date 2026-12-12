# Project A3: Implementation and correctness

This file holds the implementation detail behind the report
([REPORT.md](REPORT.md)): what each filter does internally, how keys and
sizes are generated, and every correctness check. The report itself starts
from the experiments.

## Filters, keys and sizes

| Filter | Design | Configurations |
| --- | --- | --- |
| Blocked Bloom | 512-bit (one cache line) blocks; k bits per key inside one block; bits per key and k chosen from an exact in-block FPR model | target FPR 5% (6.35 bits/key, k = 4), 1% (9.95, k = 6), 0.1% (15.55, k = 9) |
| XOR (static) | 3-way XOR filter, capacity 1.23 n + 32, built by peeling; a failed peel retries with a new seed (counted) | 8- and 16-bit fingerprints |
| Cuckoo (dynamic) | 4-slot buckets, partial-key cuckoo hashing, at most 500 evictions, one-victim stash; insert, lookup and delete | 8-, 12- (packed) and 16-bit fingerprints, 95% load |

Keys are 64-bit values from a seeded generator; members and negatives
differ in the top bit, so the negative set is disjoint by construction
(tested). Sizes are N1 = 996,147, N2 = 3,984,588 and N3 = 7,969,177 keys
(floor(0.95 x 2^20, 2^22, 2^23)), so the power-of-two cuckoo table is at
95% load at every size (R6; see B3-4 in REPORT section 8.1).

## Correctness checks (PDF common requirement 4)


- `tests/test_a3.c` (23 checks): disjoint key sets; no false negative
  for any filter after build, after inserts and after deletes; FPR
  against each model on independent negatives; bits per entry; XOR edge
  cases (a duplicate key fails cleanly); cuckoo fill to full without
  losing a member, and deletes; the delete hazard: deleting a key that
  was never inserted but matches as a false positive removes a member's
  fingerprint, which the test shows and `filters.h` documents.
- `tests/run_tests.sh` (17 checks; 16/16 on the laptop before `test_process.py` was added to it): -Werror build,
  runner failure paths, CSV invariants and the spread rule, the
  false-negative stop (exit 3, no timed row), the plan, the 95% cuckoo
  load at every planned size (B3-4), the Bloom build timing (B3-6).
- 5 mutants, each caught: a Bloom filter that sets one bit k times, an
  XOR assignment that skips a neighbour slot, a wrong cuckoo alternate bucket, a lost fingerprint bit,
  and the Bloom parameter search inside the timed build.
- `tests/test_process.py` reprocesses the raw data and compares the
  bytes with the committed `data/processed/`.
