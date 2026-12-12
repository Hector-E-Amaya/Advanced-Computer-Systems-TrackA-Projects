# A3 requirements audit: does the work answer what the PDF asks?

Closing audit, 2026-12-11 (Hector: check that the work relates to what
is asked, as well as its correctness). Each PDF requirement and rubric
item is quoted with the evidence and a judgement: **answered**,
**partial** (with the gap stated) or **missing**. Correctness findings
are in `AI-USE.md`, "Closing audit".

## Scope and learning goals

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Implement a blocked Bloom filter baseline plus two advanced filters chosen from: XOR ..., Cuckoo ..., Quotient ..." | Blocked Bloom, XOR (static), cuckoo (insert, lookup, delete) in `src/filters.c` | answered |
| "Quantify bits per entry vs. false positive rate." | E2, `e2_accuracy.csv`, `plots/e2_fpr_space.png` | answered |
| "Measure lookup, insert, and delete throughput where supported." | Lookup for all filters (E3); insert and delete for cuckoo vs load (E4); bulk insert (build) for all (E6) | answered |
| "Characterize p95/p99 lookup latency and negative-lookup-heavy workloads." | `e3_latency.csv` at 0/50/90% negatives; report 3.2 | answered. Before the audit, the report showed latency at 50% only. The negative-share trend and `plots/e3_latency_neg.png` were added. |
| "Explain static vs. dynamic tradeoffs, load factor effects, clusters/evictions, and cache behavior." | Report 2-6, the analysis table in section 7, and section 11 (XOR static vs cuckoo dynamic; evictions vs load; table bytes against L2 and L3) | answered. The branch-misprediction explanations are not measured with counters, and the report says so. |

## Experimental knobs

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Set size: e.g., 1M, 5M, 10M keys, scaled to available memory." | 0.996M, 3.98M, 7.97M (0.95 x 2^20, 2^22, 2^23, so that cuckoo is at 95% load) | answered. All three sizes are used for accuracy, lookups, latency and builds (REPORT 2-3.2, 6); the N2 lookup, latency and build points come from the extension run `mid.*` and are not used for verdicts. Thread scaling uses N3 only (stated in report 10). |
| "Target FPR: 5%, 1%, and 0.1% where practical." | Bloom at all three; XOR 8/16 and cuckoo 8/12/16 give their own FPRs | answered |
| "Negative lookup share: 0%, 50%, 90%." | All three, for throughput and latency | answered |
| "Load factor for dynamic filters: sweep from moderate to high occupancy." | Cuckoo 0-95% in 5% bands (E4) | answered |
| "Fingerprint width: 8, 12, 16 bits for fingerprint-based filters." | Cuckoo 8/12/16; XOR 8/16 (12-bit XOR was not built) | answered for cuckoo. Partial for XOR (2 of 3 widths). |
| "Threads: 1, 2, 4, 8, etc., if concurrency is implemented." | Read-only scaling at 1/2/4/8 (E5) | answered |

## Required experiments and plots

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Space vs. accuracy: measured bits per entry and achieved FPR on an independent negative set." | 10^7 disjoint negatives per configuration and size, with Wilson intervals; every model within R4 (24/24) | answered |
| "Lookup throughput and tail latency vs. negative-lookup share." | `plots/e3_lookup.png`, `plots/e3_latency_neg.png` (added in the audit), report 3.1 and 3.2 | answered (the latency part was partial before the audit) |
| "Insert/delete throughput for dynamic filters vs. load factor; record failure rates, evictions, or cluster statistics." | `plots/e4_insdel.png`; evictions per insert, failures per band; the cuckoo8 build failure (0.41%) | answered |
| "Thread scaling for read-only or read-mostly workloads if concurrency is implemented." | `plots/e5_threads.png`, report 5 | answered |
| "Describe a subtle correctness issue, false-positive validation pitfall, or measurement artifact discovered during implementation." | Report 8.1: the Bloom FPR bug (B3-1 to B3-3), the build-timing artifact (B3-6), the sizing error (B3-4) | answered |

## Common requirements

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| AI-use note | `reports/AI-USE.md` | answered |
| Hypotheses before results | `HYPOTHESES.md` (ef11fea) | answered |
| "Controlled methodology: ... frequency/governor ..." | Report 2. A frequency row was added in the audit: Balanced plan, turbo not controllable, not measured | answered. Frequency is documented, not measured. |
| Correctness and sanity checks | IMPLEMENTATION.md: 23 + 17 checks, 5 mutants, a false-negative stop before timing | answered |
| Reproducible repository | Scripts, raw data, processed data, README; `test_process.py` (processed CSVs and `RESULTS_TABLES.md`, byte for byte) | answered |
| "Negative/failure case: show where the chosen technique does not help, breaks down, or is misleading." | Report 8.2, catalog A (first added in the audit as section 6b, collecting cases already measured): SMT for XOR, cuckoo8 at 95%, Bloom's early exit, XOR single-query latency, cuckoo negatives | answered (before the audit the cases were present but not labelled) |

## Rubric (180 points)

| Category | Judgement |
| --- | --- |
| Implementation (60): "Blocked Bloom plus two advanced filters with correct API and validation." | answered |
| Experiment design (35): "FPR, load factor, negative-rate, and size sweeps with fair parameters." | answered. Three sizes for accuracy, throughput, latency and builds (N2 throughput from the extension run). |
| Performance results (40): "Throughput, tail latency, insert/delete behavior, and statistics." | answered: medians, spreads, Wilson intervals |
| Analysis and insight (30): "Connects BPE/FPR/throughput to internals and cache behavior." | answered: report section 7 ties each learning goal to the filter's internals and the caches, with the evidence in sections 2-6; no counters (stated) |
| Reproducibility and AI-use (15): "Scripts, raw data, AI-use note, and pitfall/bug discussion." | answered |

Nothing in A3 is off-target. The remaining partial items (no 12-bit XOR,
no counters, thread scaling at N3 only) are stated in the report's
limitations.

## Scripts and tests: what each one is for

Final review (Hector: every script and test must relate to the project
and the guidelines). Every source file, script and test is listed with
the PDF item it serves. None is unused: each is called by another script
or named in the README.

| File | What it does | PDF item it serves |
| --- | --- | --- |
| `src/filters.c`, `src/filters.h` | blocked Bloom, XOR (8/16), cuckoo (8/12/16, insert, lookup, delete) and their FPR models | "blocked Bloom filter baseline plus two advanced filters" |
| `src/keys.h` | seeded member and disjoint negative keys | "achieved FPR on an independent negative set" |
| `src/pool.c`, `src/plat_*.c`, `src/a3bench.c` | pinned threads, timer, busy logger, `rdtscp` latency, the plan-driven runner | throughput, p95/p99, thread scaling; common requirement 3 |
| `scripts/make_plans.py`, `scripts/run_batch2.sh`, `scripts/rerun_build.sh`, `scripts/run_mid.sh` | the plan, the run, the B3-6 build rerun, the middle-size (N2) extension | the size, FPR, negative-share, load and width knobs |
| `scripts/process.py`, `scripts/plots.py` | processed CSVs, Wilson intervals, verdicts; the seven figures | all four required plots |
| `tests/test_a3.c`, `tests/run_tests.sh` | 23 filter checks (no false negatives, FPR against the model, deletes), 17 suite checks, 5 mutants | common requirement 4; rubric "correct API and validation" |
| `tests/test_make_plans.py`, `tests/test_process.py` | the plans and replacement rules on known inputs; byte-for-byte reprocessing and RESULTS_TABLES | common requirement 5 |
