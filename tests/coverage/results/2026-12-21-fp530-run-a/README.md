<!-- SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Counted run for 0.1.2-16, part A, 2026-12-21

The run of [`CRITERION.md`](../../CRITERION.md) (approved 2026-12-21) on an FP530. **The end-to-end stage is split:**
C15, C16 and C17 need a second monitor and are not in it yet, so the end-to-end and combined figures are
**without C15–C17**. The unit stage is complete.

**Part B has since run:** the complete figures are in [its record](../2026-12-22-fp530-run-b/README.md).

## Figures

Lines of `src/cuems_videocomposer/cpp/` without `test/`, all build targets, NDI enabled, `-O0`. Achievement is line
coverage as a percentage of the 45 % threshold (45 % is 100 %).

| Figure | Lines | Achievement | Functions | Branches | Report |
|---|---|---|---|---|---|
| unit, release's own tests | 27.9 % (6 234 / 22 373) | 61.9 % | 37.5 % | 15.5 % | `unit-original.*` |
| unit, with the extended tests | 48.1 % (10 761 / 22 373) | 106.9 % | 62.4 % | 27.4 % | `unit.*` |
| end-to-end, without C15–C17 | 52.8 % (11 811 / 22 366) | 117.4 % | 63.7 % | 27.3 % | `e2e.*` |
| **combined, without C15–C17** | **66.6 % (14 897 / 22 373)** | **148.0 %** | 77.4 % | 38.1 % | `combined.*` |

**Threshold (combined, at least 45 %): met by part A.** Part B adds its counters to these, so it cannot lower them.

Supplementary, not one of the criterion's four figures: the release's own unit tests plus the end-to-end stage, with
none of the extended tests, give 59.8 % (13 379 / 22 373), achievement 132.9 %.

The end-to-end total is 7 lines lower because `VideoFileInput.cpp` has code that only the test programs compile.

## Cases

16 of 17 passed; the sweep sent all 98 commands. See `cases.json` and `e2e.log`.

- **C07 failed:** a layer rotated 30° is drawn with its corners up to 149 px from where they should be. This is a
  defect of 0.1.2-16; position and scale were right.
- **C18** ran as its lock-file variant: no project was loaded.
- The build is unoptimised and instrumented: case outcomes here are not critical-test results.

## What must be said with the figures

- The original criterion (45 % with the release's unit tests alone) **was not met**: 27.1 % then, 27.9 % in this run.
- The extended unit tests, the end-to-end harness and this criterion were all written after that result was known.
- A line that ran was not necessarily checked: the sweep asserts nothing.

## How it was run, and what differs from the written procedure

1. Built with `coverage.sh build` in a Debian 12 container from `4a997d0`, at `/var/lib/cuems-coverage/src`, the path
   it ran from. The box has no gcovr, so the steps of `coverage.sh unit` and `e2e` were run without the script and the
   counters were reported in the container.
2. Unit stage: as in the [preview record](../2026-12-21-fp530-unit/README.md), by a user in `render` and `audio`. All
   387 release tests ran, none skipped. The extended run: 312 passed, 41 expected failures, 1 skipped (NDI search).
3. End-to-end: `sudo bash run-e2e.sh a`, the wrapper kept in this folder. It calls `run_e2e.py`, which was committed
   before the run; **the wrapper itself was not.** It chooses the cases of the part, clears the counters first and
   restarts the node engine afterwards.
4. Before it, `run-e2e.sh try` ran C02 alone as a rehearsal, to see that the harness worked on a real box. It passed.
   Its counters were cleared and are not in these figures.

The two monitors condition is met only when part B has run.

## Part B

`sudo bash run-e2e.sh b` with a second monitor, **on the same build** (rebuilding would not match these counters).
