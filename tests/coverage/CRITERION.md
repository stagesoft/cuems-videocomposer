<!-- SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Coverage criterion for cuems-videocomposer 0.1.2-16, unit and end-to-end

**Status: APPROVED by the project lead on 2026-12-21** (written 2026-12-20). It takes effect only when the project lead approves it and the
approved text, with the scripts beside it, is committed before the first counted run.

## What it changes, and why that has to be said

The criterion written on 2026-12-18, before the first measurement, was: lines of `src/cuems_videocomposer/cpp/`
(without `test/`) executed by the **unit tests**, minimum 45 %. The result was 27.1 % (6 057 of 22 334): **not met.
That result stands.** This is a second criterion, added after the result was known, that also counts lines executed by
running the program. Reports must give both and say which is which.

**Results already seen.** The first three are from a container without a display card and without NDI, compositor on the
X11 backend. The last is the unit stage alone on an FP530, NDI enabled ([record](results/2026-12-21-fp530-unit/README.md)):

| When | What ran end to end | Unit | End-to-end | Combined |
|---|---|---|---|---|
| 2026-12-19 | short smoke run, before 45 % was proposed here | 27.7 % | 15.5 % | 37.7 % |
| 2026-12-20 | this folder's sweep (`e2e-local`), before approval | 27.7 % | 33.2 % | 47.1 % |
| 2026-12-21 | the same, with the extended unit tests added to the unit stage | 48.4 % | 33.2 % | 56.8 % |
| 2026-12-21 | unit stage on an FP530 (release's tests alone: 27.7 %, achievement 61.6 %) | 47.9 % (achievement 106.5 %) | not run | not run |

The extended unit tests (`cpp/test/unit/`) were written **after** the 27.1 % result was known. With them the unit figure
alone is above 45 %, in the container and on an FP530. They do not change the result of the original criterion, which was measured with
the release's own tests.
**The threshold is already exceeded** by the unit stage alone, in development and on an FP530. It is kept at 45 % as
material for the justification, and each figure is reported with its achievement against it. The end-to-end figure on
the bench is not known: it runs the DRM path and the cases, and does not run the X11 code.

## Measure

- Code: the program source of tag `v0.1.2-16` (`c8d3933`), unchanged; `coverage.sh check` enforces it.
- Lines of `src/cuems_videocomposer/cpp/` without `test/`, all build targets, NDI enabled, `-O0`. Nothing is excluded
  from the total.
- Four figures, always reported together: unit with the release's own tests (the one comparable with 27.1 %), unit with
  the extended tests added, end-to-end, combined. Functions and branches are reported too. "Combined" includes the
  extended tests.
- **Threshold: combined line coverage of at least 45 %.**
- **Achievement:** every line figure is also given as a percentage of the threshold, `line coverage / 45 × 100`:
  45 % is 100 %, 90 % is 200 %. It is given for all four figures, including those below 100 %.

## Conditions of the run

- Two monitors connected to the FP530 (cases C15 to C17 use two outputs), except as in "Split run" below.
- The unit stage is run by a user in the `render` and `audio` groups.
- C18 runs as its lock-file variant, which loads no project.
- No project loaded when the run starts.

## Split run

On 2026-12-21 only one monitor can be connected, so the end-to-end stage is run in two parts, on the same instrumented
binary:

- **Part A:** the sweep and every case except C15, C16 and C17, with one monitor. They are not run in part A, so it has
  no failures of theirs.
- **Part B:** C15, C16 and C17, with two monitors.

The end-to-end and combined figures are those of A and B added together. Until B has run, A's figures are reported on
their own, labelled "without C15–C17". Part B is not a repeat of the stage. The sweep is not run again in B, so its
commands that name the second output are refused in this run.

## What the end-to-end stage is

The critical cases C01, C02 and C04–C21 (`cases.py`; C18 may run as its lock-file variant, which is then stated) and
the command and format sweep (`sweep.py`), through the installed service on an FP530. Nothing else is counted.

## Counting

1. The first complete run of `unit` and `e2e` is the result.
2. A stage is repeated only as a whole, with the reason written down and the earlier results kept.
3. Counters lost by a crash stay lost; no single case is re-run to recover them.
4. Cases, sweep or unit tests changed after a counted run make a new version of this file; both results are reported.

## What the figure does not show

- A line that ran was not necessarily checked: the sweep asserts nothing.
- The binary is an unoptimised instrumented build, not the released package. Case outcomes from this run are not
  critical-test results and change no earlier figure.
