<!--
SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
SPDX-License-Identifier: GPL-3.0-or-later
SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
-->

# CUEMS Video Composer – User guide

## Starting the application

By default the application shows a startup logo (splash) on all outputs for a few seconds, then enters the main display. To skip the splash (e.g. for scripting or headless use), run with:

```bash
cuems-videocomposer --no-splash
```

Use `--fullscreen` to start in fullscreen and `--ontop` to keep the window above others.

## Loading videos and layers

- **Single file at startup:** pass the path as a positional argument, e.g. `cuems-videocomposer video.mp4`.
- **Via OSC:** send `/videocomposer/layer/load` with a file path and a layer id (two strings). A new layer is hidden and does not follow timecode: send `/videocomposer/layer/<id>/mtcfollow 1` and `/videocomposer/layer/<id>/visible 1` to play it.
- **Multiple layers:** use OSC layer commands to add, load, and manage layers. Add a layer with `/videocomposer/layer/load` (filepath, cueId); replace its file with `/videocomposer/layer/<id>/file` (path). Reorder with `/videocomposer/layer/reorder`, set opacity and visibility per layer.
- **What `<id>` is:** the layer's cue id, the `cueId` given to `/videocomposer/layer/load` (CUEMS uses `<cue-uuid>_<n>`). `/layer/remove`, `/layer/duplicate`, `/layer/reorder` and `/display/assign` take the same id as their first argument. A plain number such as `2` also works, as the layer's integer id, but integer ids restart at 1 after every `/videocomposer/reset`, so use them only by hand. An id that matches no layer is ignored and logged as `Layer not found for command …`.

For the full list of layer and application OSC paths, see the [OSC reference](osc-reference.md).

## Timecode sync

- **MTC (MIDI Time Code):** The app can lock playback to MTC. By default it tries to connect to the “Midi Through” ALSA port. Use `--midi PORT` to set a specific ALSA sequencer port (or `-1` for autodetect). Use `aconnect -l` to list ports.
- **LTC:** LTC sync is supported when built with libltc; connect the LTC source to the configured input.

## Remote control

Enable OSC with `--osc PORT` (default 7000). Main use cases:

- Layer management: `/videocomposer/layer/load`, `/videocomposer/layer/unload`, `/videocomposer/layer/<id>/offset`, `/videocomposer/layer/<id>/opacity`, etc.
- OSD: `/videocomposer/osd/smpte`, `/videocomposer/osd/text` (X11 and Wayland only; the DRM/KMS backend draws no OSD)
- Quit: `/videocomposer/quit`

See the [OSC reference](osc-reference.md) for the complete API.

## Display and resolution

- **Resolution mode:** `--resolution MODE` with `native`, `maximum`, `1080p`, `720p`, or `4k`. Default is `1080p`.
- **Backends:** On Linux the app can use DRM/KMS (direct, no X/Wayland), X11, or Wayland. It picks an available backend; DRM is typically used for dedicated display outputs.
- **Fullscreen:** `--fullscreen` starts fullscreen; ontop with `--ontop`.

## Hardware decoding

Use `--hw-decode MODE` to choose the decoder:

- `auto` (default) – use GPU when available (VAAPI, CUDA, QSV).
- `vaapi` – Intel/AMD GPUs on Linux.
- `cuda` – NVIDIA GPUs.
- `software` – CPU only (slower, maximum compatibility).

Switch to `software` if you see decode errors or need a codec not supported by the GPU.

## NDI

NDI input is supported when the application is built with the NDI SDK. You can discover and use NDI sources as inputs; the NDI SDK is bundled in the Debian package. For setup and testing, see `tests/NDI_QUICK_START.md` and `tests/README_NDI.md` in the repository.

## HAP

HAP (and HAP Q, HAP Q Alpha) is supported for low-latency, GPU-friendly playback. Use HAP-encoded files for best performance in multi-layer setups. For creating and testing HAP files, see `HAP_TESTING_GUIDE.md` and `tests/README_CODEC_TESTS.md` in the repository.

## Command-line options (summary)

Common options:

| Option | Description |
|--------|-------------|
| `-h`, `--help` | Show help and exit |
| `-V`, `--version` | Print version |
| `-O`, `--osc PORT` | OSC port (default 7000) |
| `-m`, `--midi PORT` | MIDI port for MTC (-1 = autodetect) |
| `-f`, `--fps FPS` | Playback framerate |
| `-o`, `--offset N` | Time offset in frames |
| `-s`, `--fullscreen` | Start fullscreen |
| `-a`, `--ontop` | Window on top |
| `--hw-decode MODE` | `auto`, `vaapi`, `cuda`, `software` |
| `-r`, `--resolution MODE` | `1080p`, `720p`, `4k`, `native`, `maximum` |
| `--disk-reserve=SEC` | Seconds of video read ahead from the disk for each file, 0 to 10 (default 3; 0 turns it off) |
| `--no-splash` | Disable startup logo |
| `-q`, `--quiet` | Less output |
| `-v`, `--verbose` | More output |

Run `cuems-videocomposer --help` for the full list and MIDI/remote-control notes.
