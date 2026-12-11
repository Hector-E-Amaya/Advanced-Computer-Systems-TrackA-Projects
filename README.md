# Advanced-Computer-Systems-TrackA-Projects

ECSE 4320/6320 Track A projects. Each project is self-contained in its own
folder, with its own README that maps every deliverable and rubric item to a
file.

| Project | Folder | Status |
| --- | --- | --- |
| A1 Advanced OS and CPU Feature Exploration | [A1-os-cpu-features](A1-os-cpu-features/) | Done: [report](A1-os-cpu-features/reports/A1_REPORT.md) |
| A2 Dense vs. Sparse Matrix Multiplication | [A2-dense-sparse-matmul](A2-dense-sparse-matmul/) | Done: [report](A2-dense-sparse-matmul/reports/A2_REPORT.md) |
| A3 Approximate Membership Filters | [A3-membership-filters](A3-membership-filters/) | Done: [report](A3-membership-filters/reports/A3_REPORT.md) |
| A4 Concurrent Data Structures and Memory Coherence | [A4-concurrent-data-structures](A4-concurrent-data-structures/) | Done: [report](A4-concurrent-data-structures/reports/A4_REPORT.md) (hardware counters pending one elevated VTune run) |

## Shared tools

- `tools/capture_env.sh <project-folder>` records hardware, OS and toolchain
  into `<project-folder>/env.txt` (never overwrites; a re-run uses a new name).
- `tools/check_env.sh <file>` verifies a capture before it is committed.
- `tools/test_capture_env.sh` runs the failure-path tests for both.
- `tools/grant_lock_pages.c` is a one-time setup for large pages (A1). Build
  and run it from Git Bash opened with "Run as administrator":

      gcc -std=c11 -O2 -Wall -Wextra -Werror -o tools/build/grant_lock_pages.exe tools/grant_lock_pages.c -ladvapi32
      tools/build/grant_lock_pages.exe --check
      tools/build/grant_lock_pages.exe --grant

  Then sign out of Windows and back in. `--revoke` undoes it. After that,
  `env_probe` reports `lock_memory_privilege_enabled: 1`; elevation is not
  needed for the benchmarks themselves.
- `tools/check_env.sh --final <file>` is the gate for a committed env.txt:
  clean tree, privilege enabled, large-page smoke test passed.

Requirements: Windows 11, Git Bash, gcc (MSYS2), PowerShell 5.1+, Python 3.
