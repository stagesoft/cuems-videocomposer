<!-- SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Counted run for 0.1.2-16, part B, and the complete figures, 2026-12-22

C15, C16 and C17 with two monitors, on the same instrumented build as
[part A](../2026-12-21-fp530-run-a/README.md). With it the split run of [`CRITERION.md`](../../CRITERION.md) is
complete. These figures replace part A's "without C15–C17" ones.

## Figures

Lines of `src/cuems_videocomposer/cpp/` without `test/`, all build targets, NDI enabled, `-O0`. Achievement is line
coverage as a percentage of the 45 % threshold (45 % is 100 %).

| Figure | Lines | Achievement | Functions | Branches | Report |
|---|---|---|---|---|---|
| unit, release's own tests | 27.9 % (6 234 / 22 373) | 61.9 % | 37.5 % | 15.5 % | part A `unit-original.*` |
| unit, with the extended tests | 48.1 % (10 761 / 22 373) | 106.9 % | 62.4 % | 27.4 % | part A `unit.*` |
| end-to-end, A and B | 53.6 % (11 995 / 22 366) | 119.2 % | 64.6 % | 27.8 % | `e2e.*` |
| **combined** | **67.2 % (15 035 / 22 373)** | **149.3 %** | 78.1 % | 38.6 % | `combined.*` |

**Threshold (combined, at least 45 %): met.**

Part B alone reaches 35.4 % (`e2e-b.*`) and adds 138 lines to part A's combined figure.

Supplementary, not one of the criterion's four figures: the release's own unit tests plus the end-to-end stage, with
none of the extended tests, give 60.4 % (13 521 / 22 373).

## Cases

C15, C16 and C17 passed (`cases.json`, `e2e.log`). Over both parts 19 of 20 cases passed; C07 failed in part A (a
rotation defect of 0.1.2-16, described there). The sweep was run in part A only, so its commands that name the second
output were refused in this run.

## What must be said with the figures

- The original criterion (45 % with the release's unit tests alone) **was not met**: 27.1 % then, 27.9 % in this run.
- The extended unit tests, the end-to-end harness and this criterion were all written after that result was known.
- A line that ran was not necessarily checked: the sweep asserts nothing.
- The run was split: part A on 2026-12-21 with one monitor, part B on 2026-12-22 with two.

## How it was run

`sudo bash run-e2e.sh b`, the wrapper kept in the part A folder (not committed before the run). The second monitor, on
HDMI-A-1, showed as disconnected until the port was re-detected (`echo detect` to its `status` file in sysfs). The
counters were reported with gcovr 8.9 and added to part A's tracefiles. The build's checksum is in `meta.txt`. The
compositor, node engine and controller engine were active afterwards.
