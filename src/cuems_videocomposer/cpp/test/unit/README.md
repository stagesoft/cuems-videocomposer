<!-- SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Extended unit tests

`cuems_videocomposer_unit`: every source of the compositor except `main()`, plus the tests in this folder. It is **off
by default**, because the package build and CI run whatever CTest registers, without a display.

```sh
cmake -S . -B build-unit -DBUILD_UNIT_EXTENDED=ON
cmake --build build-unit --target cuems_videocomposer_unit -j
LIBGL_ALWAYS_SOFTWARE=1 ./build-unit/cuems_videocomposer_unit              # all
LIBGL_ALWAYS_SOFTWARE=1 ./build-unit/cuems_videocomposer_unit router_      # names containing "router_"
```

The program sets `LP_NUM_THREADS=0` unless it is already set: with several threads Mesa 22.3's software renderer
sometimes loses the first draw after a clear.

Needs Mesa's EGL and software OpenGL (`libegl-mesa0`, `libgl1-mesa-dri`), and the `ffmpeg` tool for some clips. No X
server, display card or MIDI hardware.

| Folder | Prefix | Covers |
|---|---|---|
| `router/` | `router_` | OSC command router |
| `render/` | `render_` | layer drawing, shaders, texture buffers |
| `canvas/` | `canvas_` | virtual canvas, per-output drawing, edge blend, warp, output colour and LUT |
| `config/` | `config_` | `display.conf`, configuration file and command line |
| `common/` | | offscreen OpenGL helper and the worked example |

## Expected failures are known defects

A test declared with `UNIT_XFAIL(name, "what is wrong")` keeps the correct assertion and fails today. The program
prints each one as `EXPECTED FAILURE (reason)`; list them with `./cuems_videocomposer_unit | grep EXPECTED`. When a
defect is fixed the run fails with `UNEXPECTED PASS`: change `UNIT_XFAIL` to `UNIT_TEST`. Some entries are behaviour
where the code and the documentation disagree, and the decision may be to change the documentation.

## Adding tests

One file per topic, self-registering (see `UnitTest.h`); no list to edit. Assert behaviour, taking expected values
from the documentation rather than from what the code returns. Tests run in one process: a crash loses them all.

## Not covered

The DRM output code, which needs a display card or a stand-in `libdrm`. Run on an FP530 on 2026-12-21. Built with
the NDI SDK only for coverage, where the one test that would search the network skips itself.
