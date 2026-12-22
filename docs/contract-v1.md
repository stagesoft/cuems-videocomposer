<!--
SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
SPDX-License-Identifier: GPL-3.0-or-later
SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
-->

# Videocomposer ↔ hardware-configuration manager — contract v1 (report-only)

This document is for the team building the CUEMS hardware-configuration manager. It describes what the
videocomposer (VC) offers on each node in **version 1**: a **read-only** view of the video hardware it
drives and of the configuration it runs. Writing configuration (outputs, modes, regions, blends, colour,
warp) is version 2 and comes later; nothing in v1 changes what is on screen.

`docs/api.md` (the whole VC surface) treats this as its management-plane chapter. Cue-time commands
(load, play, opacity, position, volume…) stay on the engine's OSC port and are not part of this contract.

## 1. Where and how

| | |
|---|---|
| Requests | NNG **Req/Rep**, `ipc:///tmp/cuems-videocomposer.ipc` — the VC listens, the manager dials |
| Events | NNG **Pub/Sub**, `ipc:///tmp/cuems-videocomposer-events.ipc` — the VC publishes, the manager subscribes |
| Payload | UTF-8 JSON, one document per message (events: a topic word, one space, then the JSON) |
| Scope | Local to the node. One manager per node; the controller's manager aggregates the others itself |
| Permissions | Socket files are created `0660`, owner `cuems`, group `cuems`. The manager must run as `root` or as a member of group `cuems` |
| Limits | Requests larger than 64 KiB are dropped. A reply not read within 1 s is dropped |
| Python | `pynng` (0.8.1 is already in `/usr/lib/cuems`). A reference client and a mock VC are in `tools/contract/` |

The VC serves the contract from the moment its display is up until it stops. If the socket cannot be
created (for example a second VC instance on the same node), the VC logs one WARNING and runs without the
contract; it never fails because of it.

**When there is no socket** (VC stopped, VC older than this contract, or contract disabled in its build) the
manager must fall back to what it knows from files (`/run/cuems/display.conf`) and retry later.

## 2. Requests and replies

Every request is a JSON object:

```json
{"v": 1, "id": "any JSON value you choose", "op": "get_hardware"}
```

Every reply echoes `id`:

```json
{"v": 1, "id": "…", "ok": true,  "result": { … }}
{"v": 1, "id": "…", "ok": false, "error": {"code": "…", "message": "…"}}
```

| `error.code` | When |
|---|---|
| `bad_request` | Not a JSON object, no string `op`, or no integer `v` (every op except `hello`) |
| `version_unsupported` | `v` is higher than the VC speaks; `error.max_v` says what it does speak |
| `unsupported_op` | Unknown `op` (for example a v2 op sent to a v1 VC) |

Versioning: `hello` ignores `v` and always answers in the v1 shape, so a client can always discover what the
VC speaks. New optional fields may appear in later VCs without a version change; clients must ignore
fields they do not know. Anything that changes meaning bumps `v`. Capabilities are listed by `get_caps`.

### 2.1 `hello`

```json
{"v": 1, "id": 1, "op": "hello"}
→ {"v":1,"id":1,"ok":true,"result":{"contract_versions":[1],"vc_version":"0.1.2-11","pid":20829,"hostname":"node01"}}
```

`pid` changes when the VC restarts: compare it with the `pid` in events to detect a restart.

### 2.2 `get_caps`

```json
→ {"result": {"caps": ["report_v1", "mode_timing", "interlace_flag", "gpu_pci", "output_color"]}}
```

| Token | Means |
|---|---|
| `report_v1` | The read-only requests and events of this document |
| `mode_timing` | `get_hardware` with `"detail": "full"` returns the raw DRM timings |
| `interlace_flag` | Modes carry `interlaced`, and interlaced ids end in `i` |
| `gpu_pci` | Every `get_hardware` output carries `gpu_pci` (§2.3). A VC without the token does not send the field |
| `output_color` | `get_state` reports per-output color (§2.4); see below |

`output_color` is listed **only when the VC runs its
virtual canvas and its color program linked** on this GPU; on a VC in legacy (single-output) mode, or where
the color program failed to compile or link, the token is absent, and so it is on a VC older than per-output
color. Without the token, ignore any `color` field: nothing on that VC can show a correction.

`hotplug` is **not** in v1's list yet: cable plug/unplug events will be announced by that token when they
exist. **Until then the VC does not see cable changes at all.** It reads the connectors once, when it
starts, and `get_hardware` keeps answering with what it saw then: re-reading it does **not** give fresh
connector state. A cable plugged or unplugged later, or a monitor swapped, shows only after a VC restart. For
live presence, read the kernel (`/sys/class/drm/card*-<connector>/status`).

### 2.3 `get_hardware`

Ask for it **when you connect, after a `state_changed` event and after a `pid` change** — not in a polling
loop (the hardware only changes with the configuration). **Keep any work on a video node light during
playback**: on test2 node01 (N97, 2×4K@50 + 1080p50, GPU at its PL4 power limit) a sustained 10 Hz JSON job on
the node produced a rare ~0.3 s presentation hitch even with no contract traffic at all; the show layout
(2×4K@30) kept full cadence under the same load (2026-10-21). If you need to poll, poll `get_state`.

One entry per connector of the GPU, connected or not (example values):

```json
{"outputs": [
  {"connector": "HDMI-A-1",
   "connection": "connected",
   "gpu_pci": "0000:00:02.0",
   "edid": {"make": "GSM", "model": "LG ULTRAFINE", "serial": "EXAMPLE0001"},
   "current": "3840x2160@29.97p",
   "preferred": "3840x2160@60.00p",
   "modes": [
     {"id": "3840x2160@60.00p", "width": 3840, "height": 2160, "hz": 60.0,  "interlaced": false},
     {"id": "3840x2160@29.97p", "width": 3840, "height": 2160, "hz": 29.97, "interlaced": false},
     {"id": "1920x1080@60.00i", "width": 1920, "height": 1080, "hz": 60.0,  "interlaced": true}
   ]},
  {"connector": "HDMI-A-3", "connection": "disconnected", "gpu_pci": "0000:00:02.0",
   "edid": {"make": "", "model": "", "serial": ""},
   "current": null, "preferred": null, "modes": []}
]}
```

- **`id`** is the key: `"<width>x<height>@<hz with 2 decimals><p|i>"`, unique per connector and stable while the
  monitor is the same. `current` and `preferred` refer to it. In version 2 you will hand an `id` back to
  choose a mode; the VC resolves it to the exact timing itself. Use the typed fields (`width`, `height`, `hz`,
  `interlaced`) for sorting and filtering; never parse the `id`.
- **`hz`** is the rate people and tools quote: for an interlaced mode it is the **field** rate (1080i at 60
  fields per second → `60.0`, `"…@60.00i"`), the number `modetest` prints and the one a `display.conf`
  `refresh=60i` asks for. Interlaced modes are listed but the VC never selects one unless asked explicitly.
- Modes that differ only in timing details (CEA and CVT variants, EDID duplicates) collapse onto one `id`.
- `connection`: `connected`, `disconnected` or `unknown` (the kernel could not tell; do not treat it as
  disconnected). It is the state **when the VC started** (§2.2), and so are `edid` and `modes`.
- `gpu_pci` (with the `gpu_pci` cap): the PCI address of the GPU that owns the connector, in the kernel's
  form `<domain>:<bus>:<device>.<function>`, lower-case hex (`0000:00:02.0`, `0000:c1:00.0`); `null` when the
  GPU is not a PCI device. Connector names repeat across GPUs, so join on the pair (`gpu_pci`, `connector`).
  One VC drives one GPU: every output of a reply has the same value.
- `current` is the mode the VC **drives** on that connector, or `null` when it drives nothing there:
  disconnected; `enabled=false` in `display.conf`; connected but without an `[output:…]` section under
  `canvas_layout=custom` (the VC switches such an output off, unless no listed, enabled output is
  connected); or plugged after the VC started (the VC builds its outputs only at start).
- EDID serial numbers are personal-ish data; the socket permissions keep them to `cuems`.

**Diagnostics view.** `{"v": 1, "id": …, "op": "get_hardware", "detail": "full"}` returns every mode as reported
by the kernel, without collapsing: the same `id`, plus `mode_id` (unique even across timing variants),
`refresh_hz` (frame rate), `field_rate_hz`, `preferred`, `physical_mm`, and `timing` (`clock_khz`, the h/v
display/sync/total values, DRM `flags` and `type`). Configuration tools do not need it.

**Naming an output for people.** Three names, each with one use:

| Name | Example | Use |
|---|---|---|
| Internal key: (`gpu_pci`, `connector`) | `0000:00:02.0`, `HDMI-A-1` | Joins and stored references. **Never show `gpu_pci` to the operator** |
| Canonical name: `connector` | `HDMI-A-1` | What the operator sees while the output has no alias, and beside the alias where the socket matters. Fixed |
| Alias | `Left projector` | Chosen by the operator, free to change; shown instead of the canonical name |

- The VC knows only the first two: an alias never appears in this contract, and renaming an output changes nothing
  in the VC. CUEMS already keeps this pair in its mappings files: `<name>` is the alias and `<mapped_to>` the
  canonical name. Use that `<name>`; do not add a second alias.
- If a node ever has two GPUs with the same connector name, tell them apart in words (`HDMI-A-1 (GPU 2)`), not with
  the PCI address.
- A PCI address can change when a card is moved to another slot, and at times with a BIOS change or a new card. If
  a stored address no longer exists and the node has one GPU, match by `connector`, so that the alias is kept.

### 2.4 `get_state`

```json
{"mode": "show",
 "pacing": "coupled",
 "canvas": {"width": 7680, "height": 2160},
 "config_source": "/run/cuems/display.conf",
 "show_loaded": true,
 "outputs": [
   {"connector": "HDMI-A-1", "enabled": true, "region": [0, 0, 3840, 2160],
    "blend": {"left": 0, "right": 0, "top": 0, "bottom": 0, "gamma": 2.2},
    "current": "3840x2160@30.00p",
    "color": {"brightness": 0.02, "contrast": 1.08, "saturation": 1.0, "hue": -3.0, "gamma": 1.05,
              "lut": "/etc/cuems/luts/p2-christie.cube", "lut_status": "ok", "applied": true}}
 ]}
```

- `mode` is always `"show"` in v1. A future preview/edit mode (switched by the engine when the editor
  enters a preview) will show here.
- `pacing`: `coupled` (all outputs present together, paced by the slowest; the default) or `per_surface`.
- `config_source`: the file the VC started from, or `drm_defaults` when there was none.
- `show_loaded`: the engine's lock file `/tmp/cuems.show.lock` exists. The engines create it when a
  project loads; after an engine crash it can be stale. In v2 configuration writes
  will be refused while it is present.
- `canvas` is the bounding box of every enabled `[output:…]` section of `display.conf` under
  `canvas_layout=custom`, **driven or not**: the same canvas the engine places layers on. A section whose
  output is not connected still widens it.
- `outputs` lists the outputs the VC **drives**, only those: a section that widens `canvas` but has no
  connected output is not listed. Example from a node with four sections of 1920x1080 side by side and two
  monitors: `canvas` 7680x1080, `outputs` HDMI-A-1 and HDMI-A-2. `region` is `[x, y, width, height]` in canvas
  pixels; `current` is the `id` of the mode driven there (as in `get_hardware`).
- `blend`: the edge-blend widths in output pixels. `left`, `right`, `top` and `bottom` are the edges of the picture
  **as seen on screen**; `gamma` is the display's, and the ramp compensates for it. The `y` of `region`, in
  contrast, counts from the bottom of the canvas.
- `color` (with the `output_color` cap, §2.2): the output's color correction (applied to the output's
  picture before its edge-blend ramp) — the five trims as `display.conf`'s `color_*` keys take them
  (`brightness` −1…1, `contrast` 0…2, `saturation` 0…2, `hue` −180…180 degrees, `gamma` 0.1…3), and
  `lut`, the **resolved path** of the configured 3D LUT, or `null` when none is configured.
  - **Every output carries `color`, with identity values (0, 1, 1, 0, 1, `null`) when nothing is
    configured.** Do not infer "configured" from the field being present: compare with the identity values,
    or look at `lut_status`.
  - `lut_status`: `none` (no LUT configured, or configured but not loaded because the color program is
    unavailable), `ok` (loaded), `missing` (file not found) or `invalid` (unreadable, malformed, wrong size,
    or the GPU upload failed). With `missing`/`invalid` the output runs with its trims only.
  - `applied`: `true` when the VC's color program is linked and this output's color draw has not failed —
    what the screen shows matches the values above. `false` means the values are what is *configured*, but
    the output is drawn without color (the program failed on this GPU, its first draw on this output raised
    a GL error, or the VC is in legacy mode). On an output with identity values `applied: true` simply means
    there is nothing to apply.
  - Color is set today by `display.conf` (at VC start) and by the VC's own OSC `display/color` command (no
    project loaded); each change publishes `state_changed`. **Writing color through the contract is v2**,
    like every other write.

## 3. Events

Subscribe to all topics (empty prefix) or to the topic words you want. Each message is
`"<topic> <json>"`:

```
state_changed {"v":1,"seq":12,"pid":20829,"event":"state_changed"}
mode_warning  {"v":1,"seq":13,"pid":20829,"event":"mode_warning","kind":"mixed_refresh",
               "detail":"setResolutionMode: HDMI-A-1=60.00Hz, HDMI-A-2=59.94Hz"}
```

| Topic | Meaning |
|---|---|
| `state_changed` | The configuration changed (an operator tool or OSC command changed a region, blend or mode). Call `get_state` (and `get_hardware` if modes matter). |
| `mode_warning` | `kind: "mixed_refresh"` — the outputs run at different rates (see the VC's guarantee: stutter-free per output, no frame lock across a seam of unequal rates). More kinds may appear. |

Pub/Sub delivers nothing to a subscriber that is not connected yet and may drop messages for a slow one.
So the client must:
1. subscribe, then call `get_hardware` and `get_state` (never rely on events for the initial state);
2. watch `seq` (per VC process, from 1, no gaps unless messages were lost) and `pid` (a new `pid` means the VC
   restarted: re-read everything);
3. on any gap, re-read.

## 4. What is not in v1

Writing anything; edit mode; cable hotplug events (`hotplug` cap); node identity in `hello` (the manager
knows its own node). Each arrives behind a `caps` token or a `v` bump.
