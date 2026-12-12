# A4 requirements audit: does the work answer what the PDF asks?

Closing audit, 2026-12-11. Hector asked that every audit check that the
work relates to what is asked, not only that it is correct (A4 concern 1).
Each PDF requirement and rubric item is quoted with its evidence and a
judgement: **answered**, **partial** (with the gap stated) or
**missing**. Correctness findings are in `AI-USE.md`, "Caught by the AI's own testing and review". Section numbers refer to `REPORT.md`.

## Scope

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Choose one data structure: hash table, binary search tree, simplified B+ tree, or another approved indexed structure." | Separate-chaining hash table, `src/ht.c` | answered |
| "It must support a small common API such as insert, find, and erase for integer keys and fixed-size values." | `ht_insert`, `ht_find`, `ht_erase` on 64-bit keys and values (`src/ht.h`) | answered |

## Synchronization requirements

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Mandatory baseline: coarse-grained locking with one global mutex." | Strategy `coarse`: one SRWLOCK taken exclusively by every operation | answered. SRWLOCK is Windows' lightweight mutex; the same lock is used for every strategy. |
| "Second strategy: fine-grained locking, lock striping, reader-writer locks, atomic/CAS-based design, or another approved method." | Lock striping (1024 stripes), plus a reader-writer variant (E3) | answered (two of the listed methods) |
| "Document invariants, lock ordering, deadlock avoidance, and memory-safety assumptions." | `src/ht.c` header: invariants I1-I5, lock order (one stripe lock per operation; `size` in ascending order), why no cycle of waits can form, the no-free-until-destroy memory-safety argument; report section 2 | answered |

## Correctness and stress testing

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Run randomized stress tests with multiple threads and compare final state to a sequential reference where possible." | `tests/test_a4.c` T6 (overlapping keys, per-key insert/erase accounting), T7 (disjoint partitions compared exactly with a sequential replay), at 2, 4 and 8 threads for every strategy; T4 random sequential vs a reference set | answered |
| "Use ThreadSanitizer, Helgrind, or an equivalent race-detection tool when available; if unavailable, explain why and provide stronger stress tests." | ThreadSanitizer and Helgrind on the Linux build (`tests/run_tests.sh`), each with mutant controls. Neither tool exists for the Windows MinGW build, so on the laptop the stress tests and the per-repetition correctness gate are the checks (report section 3.1). | answered. Before the audit, Helgrind was planned in `OVERVIEW.md` but not run; it was added (AI-USE A4-1). |
| "Include at least one false-sharing experiment by comparing padded vs. unpadded counters, buckets, or metadata." | E4a (per-thread counters 8/64/128 bytes apart, plain and atomic, cores and SMT siblings), E4b (padded vs unpadded stripe metadata at 16 and 1024 stripes); report 3.2, 3.3 | answered (two experiments) |

## Workloads and evaluation

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Lookup-only, insert-only, erase-heavy or update-heavy, and mixed 70/30 read/write workloads." | All four (E2): lookup, insert, update (50/50 insert/erase), mixed 70/15/15 | answered |
| "Dataset sizes from about 10^4 to 10^6 keys." | 10^4, 10^5, 10^6 for E2 (E3 lookup too); E3 mixed and E6 use 10^4 and 10^6; E4b and E5 use 10^5 | answered |
| "Thread scaling: 1, 2, 4, 8, 16, or up to available cores." | 1, 2, 4, 8 (8 = every logical CPU; 16 is not possible on this machine) | answered |
| "Metrics: throughput, speedup, p95/p99 latency where feasible, LLC misses, cycles, cache/coherence-related counters when available." | Throughput and speedup (`e2_scaling.csv`), p50/p95/p99 (`e6_latency.csv`). LLC misses (MEM_LOAD_RETIRED.L3_MISS), cycles, instructions, the clock ratio, loads forwarded from another core (XSNP_FWD and XSNP_NO_FWD) and memory-ordering machine clears, per operation, for 9 configurations (E7; `e7_counters.csv`; report 5.2). | answered. The counters cover chosen configurations, not the whole sweep (report 8). |

## Required analysis

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Explain why the fine-grained/atomic design helps or hurts relative to coarse locking." | Report 4.1 (why coarse fails: lock handoff per operation), 4.2 (why striping helps; where it stops: writes to shared bucket and node lines; insert-only), 4.3 (where the reader-writer lock hurts) | answered |
| "Identify contention points and coherence hot spots." | The global lock word (4.1), the reader-writer lock word (4.3), packed stripes (3.3), the shared element count (5.1), bucket heads and nodes under striping (4.2), same-line counters (3.2); measured with counters in 5.2 (0.67 forwarded loads per update at 4 threads; 0.44 per same-line atomic increment) | answered |
| "Use Amdahl's Law and cache-coherence reasoning to interpret scalability limits." | Karp-Flatt e(2), e(4) for every point (`e2_scaling.csv`); report 4.1 (e > 1: a growing handoff cost Amdahl has no term for), 4.2 (e > 0 with no serial section), 5.2 (clock and halted time); H8 | answered |
| "Discuss one concurrency bug, race, deadlock risk, or false-sharing issue that AI-generated code could easily miss." | Report section 6.1: the volatile-counter false-sharing benchmark that shows nothing (B4-1, measured on the laptop), two race-free bugs invisible to race detectors (mutants), and the benchmark's own false sharing (B4-2) | answered |

## Common requirements

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "AI-use note: describe what AI helped with and what was independently tested or modified." | `reports/AI-USE.md` (tools, what the AI generated, the student's decisions and concerns, every AI bug, test bug, gate, audit and review finding, the independent checks) | answered |
| "Hypothesis-driven experiments: for each major experiment, state the expected trend before presenting results." | `reports/HYPOTHESES.md` (H1-H10, committed in 578a4f0 before the sweep) | answered |
| "Controlled methodology: document hardware, OS, compiler/tool versions, flags, SMT, pinning, frequency/governor, and repetitions." | Report section 1; `env.txt` | answered. The frequency is documented and not fixed; the counter runs measure it (report 5.2). |
| "Correctness and sanity checks: include reference outputs, randomized tests, invariants, or tool-based checks as appropriate." | Report sections 2 and 3.1; `IMPLEMENTATION.md` (every check) | answered |
| "Reproducible GitHub repository: code, build/run scripts, plotting scripts, raw data, processed data, and README." | `scripts/` (build, plans, run, process, plots), `data/raw/`, `data/processed/`, `README.md`; `tests/test_process.py` and `tests/test_process_vtune.py` reproduce the processed files byte for byte, and `reports/RESULTS_TABLES.md` is checked against them | answered |
| "Negative/failure case: show where the chosen technique does not help, breaks down, or is misleading." | Report section 6.2 (catalog: reader-writer lock, padding at 1024 stripes, insert-only, SMT for a locked table, Amdahl's e, throughput hiding the tail; and ten naive or AI setups that would mislead) | answered |

## Rubric (130 points)

| Category | Judgement |
| --- | --- |
| Correctness and implementation (25): "Operations correct under concurrency; invariants documented." | answered (report section 2) |
| Synchronization comparison (25): "Coarse baseline plus second strategy with clear design reasoning." | answered (report section 4) |
| Stress/race/false-sharing tests (20): "Randomized stress, race detection where available, and false-sharing experiment." | answered (report section 3) |
| Experimental rigor (20): "Controlled thread scaling, counters, repetitions, and reproducible scripts." | answered: thread scaling, repetitions, scripts, and hardware counters (E7, report 5.2). |
| Analysis and insight (25): "Contention, coherence, and Amdahl explanations." | answered. The coherence explanations are measured with counters (5.2); one, why lock lines show no forwarded loads, is stated as open. |
| Report and AI-use quality (15): "Clear plots, concise writing, organized repo, and honest AI-use note." | answered (report section 6, `AI-USE.md`; the repository follows the layout of the student's earlier class submission) |

No item is partial or missing. The hardware counters (E7) were added
after the elevated VTune run on 2026-12-11; H10 is falsified on three
bounds (report 5.2).

## Scripts and tests: what each one is for

Final review (Hector: every script and test must relate to the project
and the guidelines). Every source file, script and test is listed with
the PDF item it serves. None is unused: each is called by another script
or named in the README.

| File | What it does | PDF item it serves |
| --- | --- | --- |
| `src/ht.c`, `src/ht.h` | the hash table under a global lock, lock striping, reader-writer and unpadded variants, with invariants and lock order | "Mandatory baseline: coarse-grained locking with one global mutex"; "Second strategy: ... lock striping, reader-writer locks"; "Document invariants, lock ordering" |
| `src/pool.c`, `src/plat_*.c`, `src/a4bench.c` | pinned threads, the workloads, throughput and p95/p99, the invariant gate after every repetition, and the padded vs. unpadded counter experiment (E4a) | the required workloads, thread counts and metrics; "at least one false-sharing experiment" |
| `scripts/make_plans.py`, `scripts/run_batch2.sh`, `scripts/run_vtune.sh`, `tools/run_vtune_all.sh` | the plan, the run, and the E7 counter run | the workloads, sizes and thread scaling; "LLC misses, cycles, cache/coherence-related counters" |
| `scripts/process.py`, `scripts/process_vtune.py`, `scripts/plots.py` | processed CSVs, Karp-Flatt, verdicts, per-operation counters; the seven figures | Required Analysis: contention points, coherence hot spots, Amdahl's Law |
| `tests/test_a4.c`, `tests/run_tests.sh` | 59 checks (sequential reference, randomized stress), 5 mutants, ThreadSanitizer and Helgrind on Linux | "Run randomized stress tests ... compare final state to a sequential reference"; "Use ThreadSanitizer, Helgrind"; common requirement 4 |
| `tests/test_process.py`, `tests/test_process_vtune.py` | rules on known inputs; byte-for-byte reprocessing and RESULTS_TABLES | common requirement 5 |
