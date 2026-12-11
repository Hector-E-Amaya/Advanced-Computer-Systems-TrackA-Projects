# A1 requirements audit: does the work answer what the PDF asks?

Closing audit, 2026-12-11. Hector asked whether the work actually relates
to what is asked, and whether it is correct. Each PDF requirement and
rubric item is quoted below with the evidence that answers it and a
judgement: **answered**, **partial** (answered with a stated gap) or
**missing**. Correctness findings are in `AI-USE.md`, "Closing audit".

## A1 requirements

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "Choose two mechanisms, then study one interaction between them." | SMT interference (menu: microarchitectural) and large pages (menu: memory management), and their interaction on the shared STLB (report 2, 3.7) | answered. These are two different menu items, and the interaction is one the PDF names: "huge pages x TLB misses", combined with SMT. |
| "Identify OS/CPU mechanisms that affect performance or isolation." | M1 shows that SMT cost depends on the bottleneck (0.82x to 2.2x); M2 shows translation cost at each TLB level | answered |
| "Design controlled microbenchmarks that reveal behavior and tradeoffs." | Kernels with one bottleneck each (FMA throughput and latency, DRAM chase, stream); E2a with a packed control that cancels the cache effect | answered |
| "Use system tools such as perf, taskset, numactl, cgroups, or OS-specific equivalents." | Windows equivalents: thread affinity with read-back (taskset), QueryWorkingSetEx per page, the lock-pages privilege, VTune event sampling (perf) | answered. numactl and cgroups do not apply to a one-node Windows laptop, and HYPOTHESES "What is not predicted" says so. |
| "Explain results using architecture and OS principles rather than only reporting numbers." | Report 3.1-3.7: FMA ports, fill buffers, TLB levels, two-level walks under VBS, L1d overflow | answered |
| "For each chosen mechanism: define the question, hypothesis, microbenchmark design, controlled variables, measured metrics, and expected failure mode." | `HYPOTHESES.md`: Question, Microbenchmark, rules 1-11 (controlled variables), definitions (metrics), "Expected failure mode" for M1, M2 and the interaction | answered |
| "For the interaction: show how one mechanism changes the effect of the other" | At N = 1536 a sibling adds 12.2 ns of translation per access, and the 2 MiB control removes it (S_ctrl 1.001); at 512 and 6144 it does not, and the report explains why | answered |
| "Include perf counters or OS statistics when available." | VTune: cycles/REF_TSC per placement, IPC, walks and STLB hits per load (`vtune.csv`); per-thread walks, walk cycles and L3 misses for the H13 victim in each placement (`h13_threads.csv`, report 3.7) | answered. Counters cover the H10, rule 10 and H13 runs, not every point (report 6). |
| "Include one AI-resilience checkpoint: identify one plausible but flawed benchmark design and explain how you corrected it." | Report 4.1: B1-11, the FMA "throughput" kernel that gcc merged into one chain; found by the gate, fixed, regression check and mutant added, H1 rerun | answered |

## Common requirements

| PDF text | Evidence | Judgement |
| --- | --- | --- |
| "AI-use note: describe what AI helped with and what was independently tested or modified." | `reports/AI-USE.md`: every AI bug, every concern of Hector's with its verdict, the "where the AI was wrong" table | answered |
| "Hypothesis-driven experiments: ... state the expected trend before presenting results." | `HYPOTHESES.md` committed before measuring (5e3927b) and not edited | answered |
| "Controlled methodology: document hardware, OS, compiler/tool versions, flags, SMT, pinning, frequency/governor, and repetitions." | Report 1 and `env.txt`; frequency measured as clock ratios by VTune (rule 10) | answered |
| "Correctness and sanity checks" | 36 chase/kernel checks, 30 runner checks, 7 mutants, a per-row gate (rerun in the audit: 0 of 1644 rows fail) | answered |
| "Reproducible GitHub repository: code, build/run scripts, plotting scripts, raw data, processed data, and README." | All present; `test_process.sh` reproduces the processed CSVs byte for byte (rerun in the audit: 5/5) | answered |
| "Negative/failure case" | Report 3.6: large pages barely help when DRAM latency dominates (B about 1.1); 3.3: the STLB knee depends on the allocation | answered |

## Rubric (100 points)

| Category | Where | Judgement |
| --- | --- | --- |
| Technical depth (25): "Two mechanisms plus one interaction studied with meaningful scope." | 13 hypotheses over M1, M2 and the interaction | answered |
| Experimental rigor (25): "Controlled, reproducible measurements and documented environment." | Rules 1-11, interleaving, the row gate, rule 9 (with the audit's caveat for the extension run, A-1) | answered |
| Analysis and insight (30): "Results tied to OS/CPU principles, counters, and failure modes." | Report 3; four falsified hypotheses explained, not hidden | answered. Two causes were not isolated (H2 speed-up, H13 cross-core), and both are stated; for H13 the counters narrow it (walk length ruled out; L3 misses a lead). |
| AI-use/reproducibility (10) | AI-USE, scripts, raw data, the corrected pitfall | answered |
| Clarity and presentation (10) | Five plots embedded in the report, tables with the source CSV named, generated `RESULTS_TABLES.md`, README rubric map | answered |

Nothing in A1 is off-target: every experiment feeds a hypothesis that
answers a PDF item.
