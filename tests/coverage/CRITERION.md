<!-- SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Coverage criterion for cuems-videocomposer 0.1.2-16, unit and end-to-end

**Status: DRAFT, written 2026-12-20. Not approved.** It takes effect only when the project lead approves it and the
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
| 2026-12-21 | unit stage on an FP530 (release's tests alone: 27.7 %) | 47.9 % | not run | not run |

The extended unit tests (`cpp/test/unit/`) were written **after** the 27.1 % result was known. With them the unit figure
alone is above 45 %, in the container and on an FP530. They do not change the result of the original criterion, which was measured with
the release's own tests.
**So the proposed threshold is already exceeded in development, and passing it on the bench would show little by
itself.** The end-to-end figure on the bench is not known: it runs the DRM path and the cases, and does not run the X11 code. Whoever
approves this file chooses: keep 45 %, set a higher value, or report the figures with no threshold.

## Measure

- Code: the program source of tag `v0.1.2-16` (`c8d3933`), unchanged; `coverage.sh check` enforces it.
- Lines of `src/cuems_videocomposer/cpp/` without `test/`, all build targets, NDI enabled, `-O0`. Nothing is excluded
  from the total.
- Four figures, always reported together: unit with the release's own tests (the one comparable with 27.1 %), unit with
  the extended tests added, end-to-end, combined. Functions and branches are reported too. "Combined" includes the
  extended tests.
- **Proposed threshold: combined line coverage of at least 45 %.**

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
