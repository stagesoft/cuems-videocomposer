<!-- SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Unit-test coverage of 0.1.2-16 on an FP530, 2026-12-21

**Not a counted run.** [`CRITERION.md`](../../CRITERION.md) was still a draft when this ran, and only the unit stage was
run: there is no end-to-end or combined figure.

## Figures

Lines of `src/cuems_videocomposer/cpp/` without `test/`, all build targets, NDI enabled, `-O0`.

| Tests | Run on | GPU access | Lines | Achievement | Functions | Branches | Report |
|---|---|---|---|---|---|---|---|
| release's own | FP530 | yes | 27.7 % (6 198 / 22 373) | 61.6 % | 37.4 % | 15.4 % | `unit-original.*` |
| with the extended tests | FP530 | yes (see below) | **47.9 % (10 725 / 22 373)** | **106.5 %** | 62.3 % | 27.4 % | `unit.*` |
| release's own | build container | none | 27.1 % (6 056 / 22 373) | 60.2 % | 36.7 % | 15.1 % | `nogpu-unit-original.*` |
| with the extended tests | build container | none | 47.3 % (10 580 / 22 373) | 105.1 % | 61.6 % | 27.1 % | `nogpu-unit.*` |

Achievement is line coverage as a percentage of the 45 % threshold (45 % is 100 %). The recorded 27.1 % is 60.3 %.

`*.summary` holds the totals, `*.csv` the figures per file, `*.txt` also the line numbers not run. The two logs are
those of the FP530 run, with the build path written as `<src>`.

## Against the recorded 27.1 %

The recorded result is 27.1 % (6 057 of 22 334), measured on an FP530 on 2026-12-18 with the release's own tests and no
access to the GPU. **It stands.** This run agrees with it:

- Without a GPU the same tests cover 6 056 lines, one fewer.
- The total is 39 lines higher (22 373). All are in headers: inline functions that are compiled in because the extended
  test program is now one of the build targets. The `.cpp` totals are the same.
- With GPU access 141 more lines run, all in the hardware decode path: `AsyncDecodeQueue` (+96), `HardwareDecoder`
  (+38), `ExportedSurface` (+6), `VideoFileInput` (+1).

## What must be said with the figure

- **The extended tests were written after the 27.1 % result was known.** They do not change it. The original criterion
  (45 % with the release's unit tests) was not met.
- Both extended figures are above 45 %, with or without the GPU.
- The extended run on 0.1.2-16 is 312 passed, 41 expected failures, 1 skipped. An expected failure is an assertion that
  fails because of a defect these tests found in the release (41 tests, 39 defects); the lines it runs still count. The
  defects are fixed on `fix/unit-test-defects`, which is not released and not what was measured.
- Skipped tests: on the FP530, two release tests that need the MIDI sequencer; without a GPU, also the hardware decode
  test. The release's test program counts its skips as passed. The extended run skips the NDI network search.
- The extended tests ran on software OpenGL, so their GPU access only matters for hardware video decoding.
- A line that ran was not necessarily checked. The DRM output code is largely not covered. `utils/MIDIBridge.cpp` is in
  no build target.

## How it was produced

1. In a Debian 12 container, from `test/coverage-0.1.2-16` at `8252741` with the pinned submodules:
   `NDI_SDK_DIR=<sdk> tests/coverage/coverage.sh build` (which first checks that the program source is that of the
   tag), in the same directory path the programs would later run from.
2. The two test programs and the fixtures were copied to an FP530 at that path. The box has no gcovr, so the steps of
   `coverage.sh unit` were run by hand, as a user in the `render` group, with the video services running:

   ```sh
   cd build-cov && find . -name '*.gcda' -delete
   ./cuems_videocomposer_test                                   # then save the counters: unit-original
   LIBGL_ALWAYS_SOFTWARE=1 ./cuems_videocomposer_unit           # then save the counters: unit
   ```

   with `LD_LIBRARY_PATH=/usr/lib/cuems-videocomposer` and `nice -n 19`.
3. The counters were copied back and reported with the `collect` filters of `coverage.sh` and gcovr 8.9.
4. The `nogpu-` figures repeat steps 2 and 3 inside the build container, which has no GPU.

See `meta.txt` for the versions.
