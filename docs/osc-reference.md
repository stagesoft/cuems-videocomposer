<!-- SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- SPDX-FileContributor: Ion Reguera <ion@stagelab.coop> -->

# cuems-videocomposer — OSC protocol reference

**Version:** package `0.1.2-16`, branch `debian/bookworm`, commit `c8d3933` (2026-11-23).

**How this was produced:** written from the source code. Message dispatch and argument conversion were
tested by compiling the real `OSCRemoteControl.cpp` against a stub command router (liblo 0.32).
The effect of each command on screen **was not tested** on a running compositor; the Status column
comes from reading the code.

## 1. Transport

| Item | Behaviour |
|---|---|
| Protocol | OSC over **UDP**. No TCP. |
| Port | 7000 by default; `--osc PORT` or `-O PORT`. Values outside 101–59999 fall back to 7000. |
| Interface | All network interfaces |
| Security | None: no authentication, no source filtering. Any host that can reach the port has full control, including `quit`. Restrict it with a firewall. |
| Replies | **None.** Outcomes appear only in the log (journal). See §6. |
| Processing | Once per render-loop iteration, up to 50 messages or 2 ms each time. UDP can drop messages without notice. |

## 2. Arguments

The server converts every argument to text, and each command then parses that text.

- **Accepted type tags:** `i`, `f`, `s`, `d`, `h`, `t`. The listed type is what you should send, but it is
  **not enforced**.
- **`T`, `F`, `N` and other tags are dropped.** Send booleans as `i` 0 or 1.
- **`f` and `d` keep 6 significant digits.** A large number sent as a float is corrupted: `1000000.0`
  arrives as `1e+06`, which an integer command reads as `1`. **Send frame numbers as `i` or `h`.**
- A string that is not a number reads as `0` for most numeric commands (`hue` and `display/color` refuse it).
- Extra arguments are ignored. With too few, the command does nothing, usually without a log line.
- A rejected message may be processed two or three times, so warnings can repeat, sometimes naming the
  address with a literal `*`.

## 3. Addresses and layers

All addresses start with `/videocomposer/`, omitted in the tables below.

`layer/<id>/…` addresses one layer. `<id>` is the string given to `layer/load` (CUEMS uses
`<cue-uuid>_<n>`), and must not contain `/`. A number of up to 9 digits also works as the internal layer
number; those restart after `reset`, so use it only by hand. **Wildcards are not supported.** An unknown
id is ignored and logged on the 1st, 10th, 100th… miss.

A newly loaded layer is **hidden** and **does not follow timecode**. To play it, send
`mtcfollow` and `visible`, with MIDI timecode (MTC) running. Video layers move only with MTC.

## 4. Commands

**Status:** ✔ implemented · ◐ implemented with a restriction · ✖ no effect on the DRM backend (the
production default) · ○ accepted but does nothing useful.

### 4.1 Application

| Address | Args | Effect | Status |
|---|---|---|---|
| `reset` | — | Removes all layers, cancels pending loads, resets master. Display settings are kept. | ✔ |
| `quit` | — | Stops the compositor | ✔ |
| `cmd` | `s` | Runs a command given as text, e.g. `"osd/smpte 89"`. Split on spaces, so arguments cannot contain spaces. | ✔ |
| `offset` | `i` | Sets the time offset (content frames) on every layer. Integer only: a timecode string is misread. | ✔ |
| `seek` | `i` | Same as `layer/<id>/seek`, on the first layer | ○ |
| `fps` | `f` | Stored, not applied | ○ |
| `load` | `s` | Not implemented; use `layer/load` | ○ |

### 4.2 Layer lifecycle

| Address | Args | Effect | Status |
|---|---|---|---|
| `layer/load` | `s s` source, id | Creates the layer and loads the source in the background. An existing id is reloaded. | ✔ |
| `layer/load_shared` | `s s s` source, id, driver id | Layer that shares the driver layer's decoder. Waits if the driver is still loading. Not for `ndi://`. | ✔ |
| `layer/unload` | `s` id | Removes the layer. String id only, not the layer number. | ✔ |
| `layer/remove` | `s` or `i` id | Removes the layer | ✔ |
| `layer/<id>/file` | `s` source | Replaces the source. Debugging only; refused on shared layers. | ✔ |
| `layer/<id>/autounload` | `i` | Unload at end of media. While following MTC the last frame is held, so this does not trigger. | ◐ |
| `layer/add` | `s` | Not implemented | ○ |
| `layer/duplicate` | `s` id | Creates a layer with copied properties but **no media** | ○ |
| `layer/list` | — | Produces no output | ○ |

**Sources:** a file path; `ndi://<name>`; `/dev/videoN`; an `rtsp://`, `http://`, `https://`, `udp://` or
`tcp://` URL. Layer commands may be sent right after `layer/load`, before loading finishes.

### 4.3 Timecode, playback and loops

| Address (`layer/<id>/` +) | Args | Effect | Status |
|---|---|---|---|
| `mtcfollow` | `i` or `s` | `0` or empty stops following; anything else follows MTC. With `--hang-guard=on` it may be refused. | ✔ |
| `offset` | `i` | Offset in 25 fps MTC frames within the engine's MTC day, converted to the media rate. Frame shown = MTC position + offset, so to start the file at time T send −T. | ✔ |
| `offset` | `s` `HH:MM:SS:FF` | Offset as timecode, converted at the media rate (`;` marks drop-frame). Send after the load completes, or 25 fps is assumed. | ✔ |
| `timescale` | `f [i]` rate, offset | Playback rate multiplier, with optional offset | ✔ |
| `reverse` | — | Inverts the rate | ✔ |
| `loop` | `i [i]` enable, passes | Enables looping over the file. `0` disables and clears the period. Passes apply only with `loop/period`; none or ≤0 means forever. | ✔ |
| `loop/period` | `i i [i]` num, den, frames | Loop period of num/den frames; `frames` is the media's real frame count. `0 0` clears. Needs `loop 1`. Safe to repeat. | ✔ |
| `loop/region` | `i i [i]` start, end, count | Stored, but only checked at end of media, which MTC following never reaches | ○ |
| `loop/region/disable` | — | Clears the region | ○ |
| `play`, `pause` | — | Set an internal flag that does not affect the picture. **There is no working pause.** | ○ |
| `seek` | `i` frame | Moves the decoder position. It loads no frame, and MTC following overrides it. | ○ |

### 4.4 Visibility, stacking and compositing

| Address (`layer/<id>/` +) | Args | Effect | Status |
|---|---|---|---|
| `visible` | `i` | `1` shows once a fresh frame is ready; `0` hides | ✔ |
| `visible_at` | `i` | `1` reveals on the first frame with content time ≥ 0; `0` cancels, hiding the layer if it was already revealed this way | ✔ |
| `opacity` | `f` 0–1 | Opacity (clamped) | ✔ |
| `zorder` | `i` | Stacking value. All layers start at 0. **In this version a lower value is drawn on top** (from the source code; not checked on screen). | ◐ |
| `blendmode` | `i` | 0 normal, 1 multiply, 2 screen, 3 additive ("overlay") | ✔ |

`layer/reorder` (`s s` id, action) takes `top`, `bottom`, `up`, `down`, `front`, `back` or a number. It changes
`zorder`, so the stacking note applies (`top` draws underneath). ◐

### 4.5 Geometry

| Address (`layer/<id>/` +) | Args | Effect | Status |
|---|---|---|---|
| `position` | `i i` or `f f` x, y | Canvas pixels from the centred position, +x right, +y down. Fractions are truncated. | ✔ |
| `scale` | `f f` | 1 = media fitted inside the whole canvas, keeping aspect | ✔ |
| `xscale`, `yscale` | `f` | One axis | ✔ |
| `rotation` | `f` degrees | Rotation | ✔ |
| `fit_output` | `[s] [s]` output, `fill`\|`native` | Places the layer on one output (default: leftmost, `fill`). A later `position` or `scale` overrides it. | ✔ |
| `corners` | 8×`f` | Sets four corner offsets and enables warping | ✔ |
| `corner1` … `corner4` | `f f` | Sets one corner offset and enables warping | ✔ |
| `corner_deform` | 8×`f` | Sets the offsets without enabling | ✔ |
| `corner_deform_enable` | `i` | Enables or disables warping | ✔ |
| `corner_deform_hq` | `i` | Anisotropic filtering for strong warps | ✔ |
| `crop` | `i i i i` x, y, w, h | Crop in media pixels. No arguments toggles. | ◐ |
| `crop/disable` | — | Removes the crop | ◐ |
| `panorama` | `[i]` | Half-width window. No argument toggles. | ◐ |
| `pan` | `i` x | Moves the window and enables panorama | ◐ |

**Corner offsets** are x,y pairs added to the vertices (−1,−1), (+1,−1), (+1,+1), (−1,+1), in that order,
where −1…+1 spans the unscaled quad. Which vertex appears top-left on screen was not verified.

**◐ crop and panorama** act only on software-decoded and live sources. HAP and hardware-decoded video are
drawn uncropped.

### 4.6 Layer colour

| Address (`layer/<id>/` +) | Args | Range (neutral) | Status |
|---|---|---|---|
| `brightness` | `f` | −1 … 1 (0) | ✔ |
| `contrast` | `f` | 0 … 2 (1) | ✔ |
| `saturation` | `f` | 0 … 2 (1) | ✔ |
| `hue` | `f` | degrees, folded to ±180 (0) | ✔ |
| `gamma` | `f` | 0.1 … 3 (1) | ✔ |
| `color/reset` | — | All neutral | ✔ |

Out-of-range values are clamped.

### 4.7 Master (the whole composite)

| Address (`master/` +) | Args | Status |
|---|---|---|
| `brightness`, `contrast`, `saturation`, `hue`, `gamma` | `f`, ranges as §4.6 | ✔ |
| `color/reset` | — | ✔ |
| `reset` | — | ✔ |
| `opacity` | `f` | ✖ |
| `position`, `scale` | `f f` | ✖ |
| `xscale`, `yscale`, `rotation` | `f` | ✖ |
| `corners` | 8×`f` | ✖ |
| `corner1` … `corner4` | `f f` | ✖ |

**✖** On DRM only master colour is applied; the compositor logs a warning. The X11 and Wayland backends
are not maintained for production.

### 4.8 Display

For the DRM backend. 🔒 = refused while a project is loaded (`/tmp/cuems.show.lock` exists).

| Address (`display/` +) | Args | Effect | Status |
|---|---|---|---|
| `list` | — | Logs connected displays | ✔ |
| `modes` | `s` output | Logs the output's video modes | ✔ |
| `mode` 🔒 | `s i i [f]` output, width, height, refresh | Changes video mode | ✔ |
| `resolution_mode` 🔒 | `[s]` `native`, `maximum`, `1080p`, `720p`, `4k` | Sets the resolution policy. No argument logs the options. | ✔ |
| `region` 🔒 | `s i i [i i]` output, x, y, width, height | Which part of the canvas the output shows | ✔ |
| `blend` 🔒 | `s f f f f [f]` output, left, right, top, bottom, gamma | Edge-blend widths in output pixels, `top`/`bottom` as seen on screen; gamma is the display's (2.2) and the ramp compensates for it | ✔ |
| `color` 🔒 | `s s [s\|f]` output, parameter, value | Per-output colour, below | ✔ |
| `save` | `[s]` path | Saves the display configuration | ✔ |
| `load` 🔒 | `[s]` path | Loads a display configuration | ✔ |
| `assign` | `s s` layer, output | Only logs. Use layer position or `fit_output`. | ○ |

`save` and `load` default to `$XDG_CONFIG_HOME` or `~/.config`, under `cuems-videocomposer/display.conf`.
At startup the compositor reads `/run/cuems/display.conf`, so **a default `save` is not reapplied at restart**.

**`display/color` forms** (`output` is the connector name, e.g. `HDMI-A-1`):

```
display/color <output> brightness|contrast|saturation|hue|gamma <value>
display/color <output> lut <name.cube> | none      (file in /etc/cuems/luts/, name only)
display/color <output> reset
display/color <output> dump                        (allowed during a show)
display/color dump                                 (allowed during a show)
```

Ranges are those of §4.6. Changes are not persistent: the log prints the line to paste into
`/etc/cuems/display.conf`. `reset` of layers does not clear output colour.

### 4.9 Outputs and NDI

| Address | Args | Effect | Status |
|---|---|---|---|
| `output/list` | — | Logs outputs, their canvas regions and output colour | ✔ |
| `output/capture` | `s [i i]` `enable`\|`disable`\|`status`, width, height | Frame capture for virtual outputs. Without a size, the canvas size; with one, the whole canvas is stretched to it | ✔ |
| `ndi/discover` | `[i] [s]` seconds (1–10, default 3), IPv4 list | Logs NDI sources. The comma-separated IPs are also queried directly. | ✔ |

### 4.10 On-screen display

**✖ None of these shows anything on the DRM backend**, which does not draw the on-screen display.

| Address (`osd/` +) | Args | Effect on X11/Wayland |
|---|---|---|
| `smpte`, `frame` | `[i]` | Timecode or frame number at vertical position 0–100 %; −1 hides; no argument toggles |
| `text` | `[s …]` | Sets the text; with no argument toggles it |
| `box` | `[i]` | Background box |
| `font` | `s` path | Font file |
| `pos` | `i i` align (0 left, 1 centre, 2 right), 0–100 | Text position |

### 4.11 Legacy, first layer only

`art/timescale` (`f [i]`), `art/loop` (`i`), `art/reverse`, `art/pan` (`i`): as the layer commands. ✔
(`art/pan` ◐)

### 4.12 Not implemented

These are accepted by the server but have **no handler**: `layer/<id>/remove` (use `layer/remove` or
`layer/unload`), `midi/connect`, `midi/disconnect`, `osd/timecode` (use `osd/smpte`).

`cuems-engine`'s endpoint table also lists `check` and `display/warp`, which the compositor does not handle.

## 5. Capability file

At startup the compositor writes `/run/cuems/videocomposer.caps` (override: `CUEMS_VC_CAPS_FILE`):
`pid=<n>`, then one capability per line. This version lists `loop_period` and `visible_at`. A client should
check it before using those commands against other versions.

## 6. Knowing what happened

With no reply channel, read the journal (`journalctl -u cuems-videocomposer`). The lines defined in
`remote/JournalContract.h` are kept stable for other programs to parse, for example:

| Line | Meaning |
|---|---|
| `Async load complete: <path> (cue ID: <id>)` | Load succeeded |
| `Async load failed for: <path> (cue ID: <id>)` | Load failed |
| `region <output> x,y,w,h` | Answer to `output/list` |
| `NDI discover: <name> @ <address>` … `done (<n>)` | NDI discovery results |
| `layer <id> visible at content <ms> ms` | `visible_at` reveal happened |

## 7. Example: two layers side by side ("hello layers")

Python standard library only. Assumes a 1920×1080 canvas, the default port and MTC running. Not run
against a compositor.

```python
import socket, struct, sys

def pad(b): return b + b"\0" * (4 - len(b) % 4)

def send(address, *args, host="127.0.0.1", port=7000):
    tags, data = ",", b""
    for a in args:
        if isinstance(a, int):     tags += "i"; data += struct.pack(">i", a)
        elif isinstance(a, float): tags += "f"; data += struct.pack(">f", a)
        else:                      tags += "s"; data += pad(a.encode())
    msg = pad(("/videocomposer/" + address).encode()) + pad(tags.encode()) + data
    socket.socket(socket.AF_INET, socket.SOCK_DGRAM).sendto(msg, (host, port))

send("reset")
for name, path, x in (("left", sys.argv[1], -480), ("right", sys.argv[2], 480)):
    send("layer/load", path, name)
    send(f"layer/{name}/position", x, 0)
    send(f"layer/{name}/scale", 0.5, 0.5)
    send(f"layer/{name}/mtcfollow", 1)
    send(f"layer/{name}/visible", 1)
```
