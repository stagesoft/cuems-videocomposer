<!--
SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
SPDX-License-Identifier: GPL-3.0-or-later
SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
-->
# cuems-videocomposer

Part of the **CUEMS** ecosystem — see the [`cuems-RELATIONS`](https://github.com/stagesoft/cuems-RELATIONS) repo for the system index, architecture diagram, and protocol/port map.

## Role

Multi-layer video compositor for live production: hardware-decoded video rendering via **DRM/KMS**, OSC-controlled, MTC-synced. C++17. systemd service `cuems-videocomposer.service` (node-side). Features: multi-layer composition/blend, MTC/LTC sync, NDI input, hardware decode (VAAPI/CUDA/QSV), HAP direct GPU texture upload, startup splash, on-screen timecode/OSD.

**DRM/KMS is THE path** — it is what every deployed node runs and the only backend kept current. `X11Display` and `WaylandDisplay` are **legacy, left in the tree but outdated**: they still compile and can come up on a dev desktop, but they are not maintained and must not be treated as reference behaviour. When the backends disagree, DRM is right and the other two are stale — never "fix" DRM to match them, and never rely on something X11/Wayland happen to do (see the hardware-decoder probe gotcha below for a bug that hid exactly there). `HeadlessDisplay` is a last-resort fallback when DRM fails, not a selectable mode.

**The backend is chosen by a flag, never by the environment (1amfwm7hjze).** The VC starts on DRM whatever `DISPLAY` or `WAYLAND_DISPLAY` say; before this, either variable leaking into the service (a desktop session on the box, a hand start, an env file) silently put it on X11/Wayland with one INFO line as the trace. A desktop backend runs only with **`--display-backend=x11`** or **`--display-backend=wayland`** (also `=drm`; case-insensitive), and logs `WARNING display backend <x>: not maintained, not for production`. There is **no `auto`**: `auto`, an unknown value or a missing one stops the start (stderr names the flag and `drm, x11, wayland`, exit 1). An explicitly chosen desktop backend that fails is **one ERROR and exit 1**, no fallback to the other desktop backend (the old Wayland → X11 step is gone) nor to DRM; under the unit, `Restart=on-failure` makes that a loud restart loop on purpose. DRM → Headless is unchanged. Write the flag **only in the `=` form**: an older VC treats `--display-backend x11` as the flag (an unrecognized-option WARNING) plus a movie file called `x11`, while `--display-backend=x11` is only WARNed about and the old env-based choice applies. It is not advertised in cuems-common's `videocomposer-flags.env.example`: the desktop backends are for development, and their removal is ClickUp 1amfwm7hjzf. Code: `display/DisplayBackendChoice.*`, `ConfigurationManager::parseCommandLine`, `VideoComposerApplication::initializeDisplay`.

Vendored git submodules: `mtcreceiver`, `oscreceiver` (+ others). Run `git submodule update --init` after cloning.

## Build

```bash
mkdir -p build && cd build && cmake .. -DCMAKE_BUILD_TYPE=Release && make -j$(nproc)
```

Deploy binaries with the **stop → cp → start** discipline (the player is a systemd service; `cp` over a running executable fails with `Text file busy`, and `mv`+`cp` without a restart keeps the old inode running). Verify via `readlink /proc/$(systemctl show -p MainPID --value cuems-videocomposer)/exe`.

## Video cue lifecycle (VideoComposer side)

The engine→VC protocol is documented once in the cuems-RELATIONS CLAUDE.md ("Video Cue Lifecycle"). VC's half: receive `/videocomposer/layer/load <file> <cueId>` on arm; on run, honor `/offset`, `/visible`, `/loop`, `/mtcfollow`; lock playback to MTC; auto-unload the layer on end (if enabled); `/videocomposer/reset` clears all state between projects. Default OSC port **7000**.

`LayerPlayback` clamps an overshooting media frame to `totalFrames-1` while `wraparound_` is false, and wraps (`% totalFrames`) once it's true. `wraparound_` is enabled by the engine's `/loop=1` — for infinite loops the engine now sends `/loop` **before** `/mtcfollow` (see field notes).

### `visible_at`: the self-gated reveal (869feynrj, caps token `visible_at`)

Plan `cuems-RELATIONS/Plans/2026-11-03-audio-first-pass-head-869feynrj.md` §4.6. `/videocomposer/layer/<id>/visible_at 1` keeps the layer invisible and makes it visible **in the `update()` whose poll gives a raw content frame ≥ 0** (offset applied, *before* the loop period and the clamp: after them a pre-start position is frame 0 or the file's tail) **with that frame's pixels in the buffer**. The flip and frame 0 thus go in one submission and land on the vblank the cadence engine picked for content time 0 (tgt of the two-deep loop); there is no second clock read. A decode miss on that poll defers the reveal to the poll that delivers its frame (never the tail, never a stale frame): the gate checks `InputSource::deliveredFrame()`, because the hardware async queue (`VideoFileInput::readFrameToTexture`) and the async HAP decoder report success while *holding* the previous texture on a queue miss. Covered: VideoFileInput hardware path (`lastTransferredFrame_`, set only on a real transfer, to the number `AsyncDecodeQueue::getFrame` reports for the frame it returned: on a miss it falls back to the closest *earlier* queued frame, and before 1amfwm7hk6j the requested number was recorded instead, so the gate could trust a stale frame), HAPVideoInput (its `currentFrame_`, moved only by a decode/upload, and by `seek`), shared secondaries (the shared input's delivered frame **and** the driver cache's frame number). Software VideoFileInput and other inputs: a successful read delivered the frame (default). Not covered: a `seek()` followed by a read of the same frame, which on VideoFileInput (software) and HAP returns the old buffer through the "same frame" early return (pre-existing; only after a failed load or a full-frame SYSEX). A held miss is not a load (1amfwm7jme2): after every successful `loadFrame()`, `LayerPlayback::update()` checks `deliveredFrame()`; a held one counts as a miss (`signals::frameMissed()`) and leaves `currentFrame_` / `lastSyncFrame_` on what is on screen, so the next vsync asks for that frame again. The retry only looks: 0 ms on the render thread (`input/AsyncWaitPolicy.h`; the first request waits 5 ms with a texture, a cold start 20 ms VAAPI / 200 ms HAP). A kept hardware layer restarted at frame 0 therefore reveals frame 0; before the fix it recorded the held frame as loaded, never asked again and revealed frame 1 (test3, 10/10 warm restarts). It never goes through `awaitingFrame` (that waits for a frame *change* and would show frame 1 on a layer parked at 0).

- `visible_at 0`: drops a pending reveal, or hides a layer the gate already revealed (the engine's cancel is final, D5). Nothing pending or gate-revealed: ignored, logged.
- `/visible 1` while the gate is pending is covered by it (no early flip, no `awaitingFrame`) **as long as the layer has an MTC position** (`LayerPlayback::hasContentFrame()`: following, an MTC frame, the offset placed). Without one the gate cannot fire, so the 1 is the engine's healer: the gate is dropped and the layer shown at once as before visible_at (`awaitingFrame`), INFO `… visible_at pending without an MTC position: visible 1 shows it now`. After a reveal `/visible 1` changes nothing. `/visible 0` drops a pending gate. Without `visible_at`, `/visible` is unchanged.
- A gate still pending after **6 s** (`VideoLayer::kVisibleAtPendingWarnMs`) logs one WARNING per gate, `… visible_at pending for <ms> ms without a frame at content time >= 0 (following <0|1>, MTC position <0|1>)`. The engine arms the gate at start − F (~0.1 s) and sets a video layer up at most ~5 s before its start, so past 6 s the start is not coming (lost `/mtcfollow`, MTC stopped, offset never placed).
- Code: `VideoLayer::setVisibleAt` / `setVisible` and the gate in `VideoLayer::update()`; `LayerPlayback` only exposes `contentStarted()` / `contentFrame()`.
- **Journal lines are a contract** (`remote/JournalContract.h`; the engine's rig rows grep them): `layer <id> visible at content <ms> ms` per reveal (0 = frame 0), `layer <id> visible_at cancelled after <ms> ms visible` (WARNING), `… visible_at cancelled before the reveal`, `… visible_at 0 ignored: no reveal pending or done`, `… visible_at dropped by visible 0`, plus the healer and pending lines above.
- Limits: coupled pacing, one gate per layer (not per output). In the drop regime (content faster than the output) the cadence may never present frame 0; the reveal then shows frame 1 and logs its content time.
- **CPU-uploaded content** (software-decoded codecs, NDI; not hardware h264/HEVC, not HAP, which arrive as GPU textures) reaches the texture **on the tick its frame is chosen** (1amfwm7hg3u): `OpenGLRenderer::uploadCpuFrame` binds the layer's single PBO, orphans it (`glBufferData(NULL)`), maps, copies this tick's prepared frame, unmaps and `glTexSubImage2D`s from offset 0, all in the same `renderLayer` call. Before it, a double PBO uploaded the *previous* call's buffer: every CPU frame was one refresh late and the first draw after a hidden period or a texture recreation could be uninitialised or stale (visible_at and `/visible 1` alike). The upload happens once per frame identity (`display/CpuUploadPolicy.h`: source generation, frame-load generation, prepared-pixel generation, texture generation), so a held frame or a second surface in the same tick reuses the texture, and a panorama pan on a held frame still re-uploads. A NULL map or a GL_FALSE unmap uploads that frame straight from the CPU buffer, is not recorded (the next draw retries the PBO) and logs `CPU upload: layer <id> staging buffer map failed|unmap returned GL_FALSE; …` at most once per layer per 10 s. With `VIDEOCOMPOSER_CADENCE_STATS=1` also, per CPU-uploaded layer every 60 s (and a `final` one when the layer goes): `CpuUploadStats: layer=<id> size=WxH n=… mean=…ms p95=…ms max=…ms direct=<n>`, the CPU-side cost from the PBO bind to the return of `glTexSubImage2D` over the window, `direct` = uploads that bypassed the PBO. The RECTANGLE fixed-function fallback (no shaders) always uploaded directly in the same call and is unchanged.
- Tests: `test/TestVisibleAt.cpp` replays the model fixtures (`test/fixtures/cadence/`, plus 25/30 Hz outputs in `test/fixtures/visible_at/`, made by its `gen_fixtures.py` from the same model; `va_res_*` = the five 30 fps offset residues of 1amfwm7h924's phase, with the model run on the phase-shifted clock).

## NDI input and the montaje preview (from deb 0.1.2-7)

ClickUp 869ekxuez / 869few41p; plan `cuems-RELATIONS/Plans/2026-10-08-ndi-preview-montajes.md`. The operator tool lives on the controller (power-bridge `cuems-ndi-preview`, `/ndi/*`); the VC only provides these:

- **`ndi://<name>` works on the OSC load path** (`/videocomposer/layer/load "ndi://LAPTOP (OBS)" <id>`). Before -8 only the startup CLI argument could open NDI: `AsyncVideoLoader` knew HAP and files only, so the OSC load failed with `Async load failed`. **V4L2 (`/dev/video*`) and `rtsp://` are still not routed** on the async path (`http://`/`rtsp://` reach FFmpeg as files). NDI names are `HOSTNAME (source)`; an **exact name wins for the whole discovery window** (5 s on this path), a substring is accepted only in a final pass, an empty name is refused.
- **Live layers ignore MTC.** A live source shows its newest frame as soon as it arrives, with or without a sync source or `/mtcfollow`; `/mtcfollow` is a no-op for it. Before -8 a live layer only pulled frames while following a *moving* MTC, so outside a show it stayed black (measured: 493 captured / **0 delivered** in 20 s). The pull is non-blocking and hands the frame over by swap (no 33 MB copy per 4K frame).
- **`load_shared` on a live source is refused** (both the immediate and the deferred path): the swap would leave the secondary's cache pointer dangling.
- **Auto-unload needs `totalFrames > 0`.** A source of unknown length (NDI reports 0) is never auto-unloaded; before -8 an engine-armed live layer (`autounload 1`) vanished after its first frame.
- **`/videocomposer/layer/<id>/fit_output [connector] [fill|native]`** places a layer on one of *this* VC's outputs (no connector = leftmost region). `fill` (default) = as large as the region allows, letterboxed; `native` = the engine's cue formula (media pixels 1:1, clamped to the region). The placement is redone whenever the source's dimensions change or stop being provisional; every application logs `fit_output: <id> -> <region> <mode> pos x,y scale s,s (<basis>)`. An explicit `position`/`scale`/`xscale`/`yscale` clears it. The engine never sends it.
- **`/videocomposer/ndi/discover [s]`** (1–10, default 3, one at a time) lists sources to the log: `NDI discover: <name> @ <ip:port>` … `NDI discover: done (<n>)`. `--discover-ndi` (CLI, exits before display init) is unchanged.
- **`/videocomposer/ndi/discover [s] [ips]`** (rev 12.2 §3.10, from the next deb after 0.1.2-7): `ips` = comma-separated dotted IPv4 (≤ 8; checked by `input/NdiExtraIps.h`, else the terminal line `NDI discover: bad ips '<arg>': <why>` and nothing searched). After the normal pass, a second finder with `p_extra_ips` and `show_local_sources=false` asks those hosts directly (≤ 3 s, so a black-holed IP cannot hold `busy_`); what pass 1 did not list is logged `NDI discover: <name> @ <ip:port> (ip)`; one `done (<n>)` for both. Every run's `started (<s> s) ips=<n>` line is the capability signal the bridge checks (a VC without ` ips=` cannot search by IP). The receiver (`NDIVideoInput`) has its OWN finder without extra IPs: load such a source by address (`ndi://@ip:port`), never by name.
- `output/list` also logs `region <name> x,y,w,h` per output; startup logs `cuems-videocomposer <deb version> starting` (passed by `debian/rules` as `-DCUEMS_DEB_VERSION=…`; a plain build says `unknown`).
- **These log lines are a contract**: the bridge reads them back from the journal (there is no OSC reply channel). They are built in `remote/JournalContract.h` and pinned by `TestNdiPreview`'s `JournalContract` test — change both sides together. Parsers anchor on `NDI discover:`, never on a bare `NDI:` (`output/list` prints `NDI: Not configured`).
- Fixed in -8 as well: `NDIVideoInput::open()` took the first non-video event after connecting (a status change, ~0.2 ms later) as "no video" and **always invented 1920x1080**; it now waits for real video. It also requested audio/metadata frames and never freed them (a leak with any source that sends audio, e.g. OBS); it now asks for video only. The format is updated from captured frames (`NDI: Source format updated … (was invented)` / `… changed …`).
- **Relay support (rev 9):** `ndi://@<ipv4>:<port>` opens a source by address, no discovery (what a node loads when the controller's bridge relays a source the node cannot reach). NDI receive is forced to the **base TCP** connection by `/usr/share/cuems-videocomposer/ndi/ndi-config.v1.json`; `main()` sets `NDI_CONFIG_DIR` to it first thing unless already set, and startup logs `NDI receive transport: base TCP (...)` or `... NOT base TCP (...) - relay unavailable` (the bridge reads it). Base TCP applies to **every** NDI receive of the process (per-receiver transport needs the Advanced SDK). A bad address logs `NDI: bad source address ...`; an unreachable one cannot be detected here (receiver creation always succeeds) — the relay checks its upstream.
- Logging: a VC started by hand still logs to the **journal** (`SYSLOG_IDENTIFIER=Cuems:videocomposer`), not to stdout — read it with `journalctl _PID=<pid>`. The OSD is not rendered on DRM. The CLI has no `--layer`/`--file`; only a non-dash argument is the movie file and unknown `--flags` are ignored.

## Frame pacing (0.1.2-10): coupled by default, per-surface opt-in

- **Default = coupled**: every output presents on the slowest CRTC's vblank, one atomic commit for all.
  This is the model the legacy cadence smoother in `FramerateConverterSyncSource` was written against
  ("pollFrame is called once per vsync") and the one the vblank-tick engine below needs (it reads the
  pacing CRTC's vblank, so it does not depend on the poll cadence).
- **Per-surface pacing** (PR #8, 869emcrwa: each refresh-rate class flips on its own vblank) is
  **opt-in**: `VIDEOCOMPOSER_PER_SURFACE_PACING=1` in the service environment
  (`/etc/cuems/videocomposer-flags.env`). It shipped as the default in 0.1.2-9 and regressed playback:
  the loop wakes once per CRTC flip, so (a) the MTC rate estimator sampled 10 ms head steps across
  1–5 ms sibling wakes and the smooth clock was hard-snapped back 11 ms several times a second
  (journal `MIDISync: anti-drift SNAP errorMs=-11`), and (b) the smoother counted calls as vsyncs and
  lost its minimum hold on every content. Full analysis, measurements and the per-output cadence design
  that must land before it becomes the default again:
  `cuems-RELATIONS/Plans/2026-10-20-vc-per-surface-pacing-stutter-review.md`. Use it only on a canvas
  that mixes refresh rates (the FP530 case) and watch the snap line.
- **MTC rate estimator** (`MIDISyncSource::getTimeMs`): since 0.1.2-10 the rate is sampled over
  ≥ 500 ms windows and clamped to ±5 % (`kRateWindowUs`, `kRateClamp`), so it is independent of the
  poll cadence. This also removes the rare +11…+19 ms snaps 0.1.2-6 logged at 2×4K30. Regression test:
  `Integration_MIDISyncSource_RateWindowImmuneToPollCadence`.
- **Same-rate content goes through the smoother too** (0.1.2-11): `FramerateConverterSyncSource` used to
  bypass the time-based path when the content rate equalled the MTC rate (25 fps), so 25 fps followed the
  raw quarter-frame-quantised MTC head and showed ~1 single-vsync frame per second on 60 Hz under load.
  Every rate now takes the smooth clock + cadence smoother. Test:
  `Integration_FramerateConverter_SameRateFollowsTimeNotRawFrame`.
- `anti-drift SNAP` in the journal is the health signal for this whole area: after GO settle it must be
  zero. `VIDEOCOMPOSER_COUPLED_PACING=1` is still honoured and forces coupled; `=0` no longer selects
  per-surface (it did on 0.1.2-9), the startup line `frame pacing = …` always states the model in force.

- **CadenceStats** (opt-in, `VIDEOCOMPOSER_CADENCE_STATS=1` in the service environment; plan R9 step S1):
  one INFO line per output and layer every 60 s, and a `final` line when the layer leaves or the VC stops:
  `CadenceStats: output=HDMI-A-1 layer=1 fps=29.970 hz=30.000 presents=… changes=… holds{1:…,2:…}
  outsideA=0 minority=… expected=… skipped=0 back=0 wraps=0 disc=0`. A *hold* is how many vsyncs a frame
  stayed on screen, counted from the msc of the flip events; `outsideA` counts holds outside
  {floor(r), ceil(r)}, r = hz / fps (the "3 then 1" irregular pairs); `minority` vs `expected` is the
  inherent drift the rate predicts (29.97 on 30 Hz: one 2-hold per ~1000 frames). Coupled path only;
  in coupled mode every visible layer is counted on every output (one shared composite). Read the
  journal as root (`sudo journalctl -u cuems-videocomposer | grep CadenceStats`): cuems-admin is not
  in `systemd-journal` and sees nothing. First rig reading, test2 node01 Panera 2×4K30 2026-10-21:
  `holds{1:7186,2:7} outsideA=0 minority=7 expected=7.2` per output after 4 min.

### The vblank-tick cadence engine (1amfwm7gpz7; coupled path)

Replaces the time-based smoother of `FramerateConverterSyncSource::pollFrame` whenever the DRM backend publishes a
vblank tick; the legacy smoother is kept verbatim behind "no tick". Design, model and measurements:
`cuems-RELATIONS/Plans/2026-11-04-vc-cadence-exact-ratio-min-hold-1amfwm7gpz7.md`, executable reference model and
fixtures in `cuems-RELATIONS/baselines/test3-saltitos-20261104/model/` (the C++ tests replay those fixtures:
`test/fixtures/cadence/*.txt`, `TestFramerateConverter.cpp`).

- **The tick** (`sync/PresentTick.h`): the last completed flip (msc, ust, period) of the pacing CRTC, published in
  `DRMBackend::render()` right after the wait for pending flips. The pacing CRTC is the enabled output with the longest
  vsync period; on a tie, the one whose flip completes last most often over the first 120 renders, then **frozen
  until a mode change** (the CRTCs' sequence counters have unrelated bases: a per-frame choice mixes them).
- **The current vblank** (`currentVblank()`, sampled once per `updateLayers()`): `drmCrtcGetSequence` on the pacing
  CRTC (amdgpu and i915 both answer) and `prevLanding`, the vblank the previous submit lands on. The frame chosen now
  is shown at `tgt = max(prevLanding, now) + 1` (two-deep loop: normally tick + 2). `prevLanding` = the sequence read
  right after the commit + 1, + 1 more when the commit was issued past the driver's **flip deadline**, learnt in flight
  from each submit's real depth (64 bins of the period, misclassification minimum; test3 amdgpu: made the next vblank
  up to 6 ms into the 16.7 ms period, missed it from 9.4 ms). Without that term every decode stall (loop wrap) showed
  3,2,1 instead of 3,1.
- **The engine**: r = content period / vsync period; |r − round r| ≤ 0.02 snaps to an integer hold N (30p/60, 25p/50,
  29.97p/60), else a Bresenham pattern (25p/60 = 2,3,2,3,2), r < 0.98 the drop regime. The frame for `tgt` follows a
  grid anchored once on the smooth MTC clock (`getTimeMsAt(ust of tgt)`, advanced once per tick for every layer).
  The phase against the clock is low-passed over 16 vblanks; outside ±0.60 of a hold one **correction** shortens
  (`corr-`) or lengthens (`corr+`) a single hold by one vsync, at least 30 vsyncs apart. A panel off nominal needs
  them (test3: 79 ppm, one every ~215 s at 30p/60): that is the physical pulldown, not jitter. A stall is caught up at
  once (one 3,1 event, `stall`); a jump ≥ 2 frames re-anchors.
- **Logs.** INFO at start per layer: `cadence: path=tick now=ioctl` and `cadence: layer=c<id> fps 30, vsync 16.6667 ms,
  r 2 -> hold 2 (exact) H=0.6 filter=16`. With `VIDEOCOMPOSER_CADENCE_STATS=1` also `cadence-event layer=c<id>
  kind=corr-|corr+|skip|stall|reanchor …` (≤ 20/s) and once a minute `cadence-lag layer=c<id> … corrections(-/+)=a/b
  skips= drops= stalls= reanchors= phiMax= eps=` (cumulative; `eps` = clock drift against the grid over the last
  60 s). `VIDEOCOMPOSER_CADENCE_TRACE=1` adds a `cadence-poll` and a `cadence-flip … late= depth=` line per frame
  (debug only: ~4 lines per vsync). Healthy, 30p on 60 Hz with a looping clip: `holds{1}` = `corr-` + stalls,
  `holds{3}` = `corr+` + stalls, stalls = loop wraps, `reanchors=0`, no `anti-drift SNAP` after the GO.
  `cuems-RELATIONS/baselines/test3-saltitos-20261104/model/cadence_parse.py <journal>` judges a run against the
  model's prediction. The rule-1 line carries `cue=<id>` after `layer=c<id>` (1amfwm7gq3y), so it joins the
  layer-load advice line of the "Refresh rule" section below.
- **Kill switch**: `VIDEOCOMPOSER_CADENCE_LEGACY=1` in `/etc/cuems/videocomposer-flags.env`, then restart the VC with no
  project loaded (and restart `cuems-node-engine`: it does not notice a VC restart, 869f8jn34). One INFO line says so;
  every layer runs the legacy smoother. Per-surface pacing, `renderLegacy`, X11 and headless publish no tick and run
  the legacy smoother too.
- **Measured** (test3 FP530, 4 × 1080p 30p on 60 Hz): the mid-clip 1/3 pairs of the released smoother (42–62 per
  minute per output) are gone; what is left is one 3,1 per loop wrap (the decode stall, 1amfwm7gq3x) and the
  panel's correction every ~2 min.

## Resolution control

Precedence (after the DRMBackend patch on `main`/`rc_1`): **`--resolution` CLI flag > `resolution_policy` in `/run/cuems/display.conf` (general) > built-in 1080p default**, with **per-output `resolution=WxH` lines always overriding on top**. So this works:

```
resolution_policy=native
canvas_layout=custom
[output:HDMI-A-1]
canvas_region=0,0,1920,1080
resolution=1920x1080
```

Here `resolution=1920x1080` is the per-output exception: it pins a 4K panel to 1080p while the others run native.

**`display.conf` syntax as the VC parser reads it** (`DisplayConfigurationManager::loadFromFile`): the key is everything before the first `=`, **untrimmed**, and the value is everything after it. So:
- **keys start at column 0.** An indented or spaced key (`  canvas_region=…`, `canvas_region = …`) is a different, unknown key, and unknown keys are ignored silently. The engine reads the same file with `configparser`, which strips keys, so it honours a line the VC ignores and the two then disagree on the canvas;
- **no inline comments.** `#` starts a comment only in column 0. `resolution_policy=native  # x` is an unknown policy, and `color_gamma=1.05 # warm` is an unparsable value;
- `[output:<connector>]` headers start at column 0, and global keys (`resolution_policy`, `canvas_layout`, `canvas_size`) go before the first section: every key after a header belongs to that output.

An earlier version of this example had indented keys and an inline comment. The VC ignored both of those keys.

The patch lives in `cpp/display/drm/DRMBackend.cpp` (`openWindow`/`initializeVirtualCanvas`): load display.conf before the global modeset (unless `-r` was explicit); the per-output override block applies unconditionally. **Deploy gotcha:** `cuems-generate-display-conf` does NOT emit `resolution_policy=`, so a fresh node with no operator override falls back to the 1080p default.

**Interlaced modes (R11, ClickUp 1amfwm7evfj).** The VC's rate of a mode is the FRAME rate (`clock/(htotal·vtotal)`),
so 1080i60 reads 30 Hz; every monitor on the rigs offers 1080 at 25/29.97/30 only as interlaced. Since this fix a
`refresh=` never selects an interlaced mode unless asked for: a progressive mode within 0.5 Hz wins; if the rate does
not exist in progressive the native progressive mode of that size is used with an ERROR naming both
(`… 1920x1080@30 does not exist as a progressive mode on this monitor; using the native progressive …`); an
interlaced mode is taken only with `refresh=<field rate>i` (e.g. `refresh=60i`, matched against the field rate that
`modetest` shows) or when the size has no progressive mode at all (WARNING). Auto-selection and refresh
harmonization skip interlaced modes too. `/videocomposer/display/mode` follows the same rule in its pre-check: a rate
that exists only interlaced at a size with progressive modes is refused (`=== MODE NOT AVAILABLE ===`, the list marks
the interlaced modes). At equal distance the first mode listed wins. The `i` of `refresh=60i` is found past a trailing
space or the carriage return of a CRLF file.

### Refresh rule: content fps against output Hz (1amfwm7gq3y)

Smooth playback needs the output refresh to be a whole multiple of the content fps: each frame is then held the same
number of vsyncs. Plan: `cuems-RELATIONS/Plans/2026-11-06-refresh-rule-and-warning-1amfwm7gq3y.md` (§4.1, rig rows in
§5.1); sink lists from the manuals in `Plans/2026-11-04-vc-stutter-free-playback-research.md` §D.10.

| content fps | exact | a regular pattern (visible judder) | near miss: one single-vsync step every … |
|---|---|---|---|
| 23.976 | 47.95 (rare on sinks) | 59.94 / 60 (2,3) | 24.000: ~42 s |
| 24 | 48 (rare) | 60 / 59.94 / 59.95 (2,3) | — |
| 25 | **50** | 60 / 59.94 / 59.95 (2,3,2,3,2) | — |
| 29.97 | **59.94** (the 148.352 MHz CEA mode: exact) | 50 (1,2) | 60.000: ~17 s · 59.95: ~99 s |
| 30 | **60.000** | 50 (1,2) | **59.94: ~17 s** (many TVs) · **59.95: ~20 s** (every 1920x1200 "60", CVT-RB) · 59.79 (the Acer V193HQV 1366x768): ~4.8 s |
| 50 | 50 | 60 (1,2) | — |
| 60 | 60.000 | 50 (drop regime: 1 frame in 6 never shown) | 59.94 / 59.95: a skipped frame every ~17–20 s |

- **Every output of a node at the same rate.** Coupled pacing paces every output at the slowest CRTC, so a 59.94 output
  next to 60.000 ones makes the 60 Hz ones repeat a vsync every ~17 s (DRMBackend says so at start, below). Until a
  per-output engine exists this holds for the whole node, not only for overlapping outputs.
- **The traps are the near misses**, because nothing announces them: "60" is 59.95 on every 1920x1200 CVT-RB mode
  (Epson EB-L690: 1920x1200 **only** at 59.95; no 1080p25 on the EB-L690 / EB-815E) and 59.94 on many TVs.
- **Pinning a rate**: `refresh=` per `[output:…]` in `/etc/cuems/display.conf` (the generator never writes it; see
  cuems-common "display.conf authoring"), then restart the VC **and** `cuems-node-engine` with nothing loaded
  (869f8jn34). `findMode` takes a progressive mode within 0.5 Hz of the pin, else the native progressive mode of that
  size with an ERROR (the interlaced rules above), so a pin is a request, not a guarantee: read the journal.
- **How visible a near miss is** (and so whether the layer-load line below is a WARNING or an INFO): **decided
  from the 1amfwm7gpz7 eye test (Ion, 2026-11-10): `cadence::kNearIntegerWarnIntervalS = 60` s.** On panels a
  single-vsync correction was seen every 4.8 s (Acer 59.79 Hz) and every 16.2 s (LG at 59.94 Hz, 30p); at 60.000 Hz
  (one every few minutes) it was not. A projector at 59.95 Hz hid it because it re-times the signal, so the
  59.94/59.95 class (the 1920x1200 "60" trap) is a WARNING. Record: cuems-RELATIONS
  `baselines/test3-saltitos-20261104/RESULTS.md`, "D2 of 1amfwm7gq3y, measured".

Journal lines (grep `cadence: cue=`, `not available at`, `near-equal refresh`):

```
cadence: cue=<id> file=<name> 30 fps on 60.000 Hz: ratio 2.0000 -> hold 2 (exact) [tick]                       INFO
cadence: cue=<id> file=<name> 25 fps on 60.000 Hz: non-integer ratio 2.4000 -> 2,3 pulldown (a regular judder
  by construction); exact would be 50.000 Hz [tick]                                                           WARNING
cadence: cue=<id> file=<name> 29.97 fps on 60.000 Hz: near-integer ratio 2.0020 (the output runs 60.000 Hz, not
  59.940): hold 2 with one single-vsync correction every ~17 s; use a 59.940 Hz mode or content at 30 fps (exact)
                                                         WARNING below kNearIntegerWarnIntervalS, INFO above
display: [output:HDMI-A-1] refresh=75.000 not available at 1920x1080: using 1920x1080@60.000 Hz; the sink offers
  23.976, 24.000, 29.970, 30.000, 50.000, 59.934, 59.940, 60.000 Hz at that resolution (display.conf)       WARNING
DRMBackend: near-equal refresh rates on enabled outputs (openWindow): HDMI-A-1=59.940Hz, HDMI-A-2=60.000Hz, …
  -- one atomic commit paces them all at the slowest (59.940 Hz), so the faster outputs repeat one vsync every
  ~17 s; give every output the same mode (same refresh= in display.conf)                                    WARNING
```

- **The layer-load line** (`cadence::advise`, `sync/CadenceAdvice.{h,cpp}`, a pure function; hooked in
  `VideoComposerApplication::setupLayerWithInputSource` on every load path) is logged once per load, **before the
  GO**, from the tick's period (`[tick]`) or, before the first render, the slowest enabled output's mode (`[output
  mode]`). Live inputs (NDI) are skipped; an unknown fps logs `fps unknown: no cadence advice`. It changes nothing: the
  cadence engine decides on its own at reveal. Exact = within 10 ppm (below the clocks' own drift). A standard content
  rate is suggested only when it brings the corrections under the threshold (none helps on 59.79 Hz).
- **`refresh= … not available`**: a pinned rate that differs from the chosen mode by more than 0.005 Hz (so `refresh=60`
  on a 59.95-only sink is caught), from `setMode` and from `/videocomposer/output/mode`. It lists **progressive rates
  only**: an interlaced mode's frame rate (1080i60 = 30) is not on offer to a bare `refresh=`. An interlaced mode that
  was chosen (asked for with `refresh=60i`, or the only kind at that size) has its own line and never this one;
  `refresh=60i` that ended on a progressive mode logs `refresh=60.000i not available … the sink offers … Hz
  progressive` (`refreshPinNotHonoured`, `offeredRefreshRates` in `display/ModeSelect.h`).
- **`harmonizeRefreshRates()`** (outputs without a pin) gives each output its matched mode's own rate and lists the
  rates in its summary; it returns early when the free outputs already agree within 0.5 Hz, so with identical sinks
  it logs nothing at INFO.

## Per-output color (phase 3)

Per-output trims and a 3D LUT, applied in the output blit pass on the DRM virtual canvas. The use is matching projectors and calibrating a device. Branch `feat/output-color`, not in a released deb yet. The contract part (`get_state.outputs[].color`, the `output_color` cap) is on `feat/output-color-contract`; see `docs/contract-v1.md` there. Plan `cuems-RELATIONS/Plans/2026-10-22-vc-output-colour-phase3.md`; ClickUp 1amfwm7eyq5. Code: `display/OutputColor.h`, `OutputColorConfig.h`, `CubeLut.*`, `OutputLutTexture.*`, `OutputBlitGlsl.h`, `ShowLock.h`, `remote/OutputColorCommands.*`, `DRMBackend::applyOutputColorFromConfig`.

### `display.conf` keys

There are six optional keys per `[output:<connector>]`, in any subset. Keys start at column 0 and there are no inline comments (see "Resolution control" above). Example:

```
[output:HDMI-A-2]
canvas_region=3840,0,3840,2160
color_brightness=0.02
color_contrast=1.08
color_hue=-3
color_gamma=1.05
color_lut=p2-christie.cube
```

| Key | Range | Identity | Meaning |
|---|---|---|---|
| `color_brightness` | −1 … 1 | 0 | added to R, G and B |
| `color_contrast` | 0 … 2 | 1 | scaled around 0.5 |
| `color_saturation` | 0 … 2 | 1 | 0 = grey (Rec.601 luma) |
| `color_hue` | degrees | 0 | **folded** into −180 … 180 (540 → 180), never clamped |
| `color_gamma` | 0.1 … 3 | 1 | `pow(x, 1/g)`: **g > 1 brightens** the mid-tones. A projector's "gamma 2.4" uses the opposite sign convention |
| `color_lut` | path | none | 3D `.cube`, see below |

- These are the same ranges and the same maths as the per-layer color trims. The order is brightness → contrast → saturation → hue → gamma, and `OutputColor::apply()` is the CPU reference.
- **How the shaders compute them (rev 4).** Brightness, contrast, saturation and hue are affine with no clamp between them, so the CPU composes them into one matrix per draw: `rgb' = M · rgb + off` (`display/ColorMatrix.h`, `composeColorMatrix`). The shader then applies gamma (`pow`, skipped when `invGamma == 1`) and the clamp (`applyColorMatrix` in `ColorCorrectionGlsl.h`). Layers, the master and program B all use it: uniforms `uColorMatrix` (column-major `mat3`), `uColorOffset` and `uInvGamma`, with names shared by GLSL and C++. Against the old per-pixel chain, the linear part agrees within 1e-5 and the 8-bit output within one level. That level can appear near black with a strong gamma. The matrix costs much less GPU (K1c, 2026-10-27, N97 2×1080p60, GPU work vs no color): trims only ×1.64 → ×1.22, trims + 65³ LUT ×1.95 → ×1.45.
- **HAP Q / HAP Q Alpha layers** (`HapShaders.h`) take the same color uniforms as the other layer shaders. Their opacity is applied once, like every other layer's; up to 0.1.2-16 it was applied twice (50 % showed as 25 %), so their fades look brighter midway than before.
- **NV12 / YUV420P layers** (hardware decode, `VideoShaders.h`) expand video range (16-235) to 0-255 and leave full range as it is; the range is the decoded frame's `color_range`, else the container's (`FrameInfo::fullRange`). Up to 0.1.2-16 video range was not expanded, so white showed as 219: clips look brighter and with more contrast than before.
- **Software decode and live FFmpeg inputs** (`input/SwsColor.h`): swscale gets the clip's YUV matrix and range; a clip without a matrix tag is BT.709, as in the shaders. Up to 0.1.2-16 every clip was converted as BT.601, so BT.709 red showed as 232,0,1 (1amfwm7pwet). The shaders still use BT.709 for every clip, BT.601 ones included.
- Values: surrounding whitespace and the `\r` of a CRLF file are stripped, one leading `+` is allowed, and numbers are read with `std::from_chars`, so the locale plays no part and `1,08` is refused.
- **Out of range → clamped, with a WARNING**: `OutputColor: HDMI-A-2 color_contrast=2.5 in /run/cuems/display.conf: out of range (0 to 2) — using 2`.
- **Unparsable or non-finite (`abc`, `nan`, `inf`, empty) → ERROR**, and the field keeps its default: `OutputColor: HDMI-A-2 color_gamma=1.05 # warm in /run/cuems/display.conf: not a finite number — ignored, color_gamma stays 1`. In both cases the rest of the file still loads. A typo never takes the canvas down.
- Color is applied once at start, after the output regions are final, under **every** `canvas_layout`. `blend=`, by contrast, only reaches a region under `custom`. Each output with color logs one INFO line in `display.conf` syntax: `OutputColor: HDMI-A-2 color_contrast=1.08 color_gamma=1.05 color_lut=p2-christie.cube (ok, 33^3, parsed in 12 ms)`.
- **Connector mismatch**: a section with color keys whose output is not connected gets nothing and says so (WARNING): `OutputColor: [output:HDMI-A-3] has color_* keys but no such output is connected — not applied (connected: HDMI-A-1)`. This bit on the first try on .111, where a monitor had moved from HDMI-A-3 to HDMI-A-1. `enabled=false` sections are skipped silently.
- The VC reads **`/run/cuems/display.conf`**, the file `cuems-generate-display-conf` writes at every VC start. The log lines name that path, not `/etc`.

### LUT files

- **Format**: `.cube`, **3D only**, `LUT_3D_SIZE` 2–65 (33 is the recommended size).
  - Optional header lines: `TITLE`, `DOMAIN_MIN r g b` / `DOMAIN_MAX r g b`, and `LUT_3D_INPUT_RANGE lo hi`. `LUT_3D_INPUT_RANGE` is Resolve's way of writing a uniform domain; if it contradicts `DOMAIN_*` the file is refused as an ambiguous domain.
  - Also accepted: a UTF-8 BOM, CRLF, tabs, `#` comment lines and scientific notation.
  - The data is exactly N³ lines of three numbers, red varying fastest.
- **Refused**, with nothing applied and a reason that names the line:
  - `LUT_1D_SIZE`, and any other keyword. For example `LUT_IN_VIDEO_RANGE` is refused, because a LUT must never be applied with a domain we do not implement;
  - `DOMAIN_MAX ≤ DOMAIN_MIN`;
  - a line with the wrong number of values, or a non-numeric or non-finite value;
  - too few or too many data lines, or data before `LUT_3D_SIZE`.
- Data values outside [0, 1] (HDR-authored LUTs) are clamped and counted, with one WARNING per file: `… data value(s) outside [0, 1] clamped (an HDR-authored LUT? the outputs are SDR)`.
- **File safety**: the file is opened `O_NONBLOCK|O_CLOEXEC|O_NOCTTY`, then `fstat` is run on the descriptor.
  - It must be a regular file. A FIFO, device or socket is refused before a byte is read.
  - The size cap is 16 MiB; a 65³ file is about 6–10 MB.
  - The table is uploaded as an `RGBA16F` 3D texture on texture unit 2, sampled on texel centres.
- **Paths in `display.conf`** (`color_lut=`):
  - a relative path resolves under **`/etc/cuems/luts/`**, so `p2.cube` and `site/p2.cube` both work;
  - any `..` component is refused;
  - an absolute path is used as written.
- **Paths over OSC**: **bare names only**. No `/`, no `..` anywhere, and the name must end in `.cube`; it resolves to `/etc/cuems/luts/<name>`. The OSC port is unauthenticated UDP, so it never takes a path. A LUT in a subdirectory can therefore only be set from `display.conf`.
- Files are mode 0644 and readable by `cuems`. The VC never writes there. They are site data: keep them with the site's `display.conf` in cuems-fleet.
- **Failure**: an ERROR, and the output runs with its trims only: `OutputColor: HDMI-A-2 color_lut=p2.cube NOT APPLIED: /etc/cuems/luts/p2.cube: cannot open: No such file or directory — output runs with trims only`. `lut_status` is then `missing` or `invalid`.
- Parse time: a 65³ file takes 80 ms on an N97, on the render thread, once per load.

### Creating the override: copy first, then add keys

A file with **only** color keys is wrong:
- with no `canvas_region`, the engine's `read_display_conf()` raises `DisplayConfNotFoundError` and the node engine's project load fails;
- the VC loses `canvas_layout=custom`.

The VC warns about that shape: `OutputColor: [output:X] in … has color_* keys but no canvas_region — a color-only override breaks the engine's canvas and the custom layout. Copy /run/cuems/display.conf to /etc/cuems/display.conf while the videocomposer is running, then add the color_* keys to that copy`. The procedure:

1. **While the VC is running**, run `cp /run/cuems/display.conf /etc/cuems/display.conf`. `/run/cuems` is the VC unit's `RuntimeDirectory=cuems`, and systemd removes it when the service stops, so a stopped VC leaves nothing to copy.
2. Add the `color_*` lines under the right `[output:…]` sections.
3. With **no project loaded**, restart the VC (`systemctl restart cuems-videocomposer`).
4. Grep the journal for `OutputColor:`.
5. Reload the project. The engine does not notice a VC restart (869f8jn34).

**The freeze cost.** Once `/etc/cuems/display.conf` exists, `cuems-generate-display-conf` copies it verbatim and **no longer reads `default_mappings.xml`**. Any output added or remapped later (in the XML or with `cuems-display-setup --update-mappings`) is ignored until the override is edited or removed. Record the override in cuems-fleet.

### Where it sits: trims → LUT → blend ramp

- The blit pass computes canvas color → the five trims → the LUT → the edge-blend ramp. The ramp is `smoothstep` + `pow(alpha, 1/gamma)`, gamma being the projector's (2.2), so that the light of an overlap adds up to full; `top` and `bottom` are the edges of the picture as seen (`canvas_region` y, in contrast, counts from the bottom).
- The trims come before the LUT: the LUT is the device characterisation, and the trims are the on-site adjustment on top of it.
- The ramp multiplies the **corrected** color, so an overlap of outputs A and B shows `T_A(c)·w_A + T_B(c)·w_B`.
- **Offsets double in the overlap.** Anything a transform adds to black (`color_brightness > 0`, or a LUT that lifts black) is multiplied by both ramps and summed, so black in the overlap is lifted twice. This is inherent to edge blending. There is no black-level compensation of the non-overlap zone yet.
- **The canvas is 8-bit** (`VirtualCanvas` is `GL_RGBA8`). Layer trims run on the decoded texture, and output trims run on the already-quantised canvas. The same numbers give the same picture **up to 8-bit rounding**, but a strong contrast or gamma on an output amplifies banding that the same trim on a layer would not. Use output color for matching devices, and layer color for grading.

### Two blit programs and the one-shot draw check

- **Program A** is the original blit. Its text is byte-identical to `rc_1`, pinned by `OutputBlitShader_ProgramATextUnchanged`. It draws every output **without** color, so an output with no color runs exactly the code it ran before.
- **Program B** is A plus the layer's color GLSL (`ColorCorrectionGlsl.h`, shared with `VideoShaders.h`: the matrix uniforms and `applyColorMatrix`) and a `sampler3D` LUT. When no LUT is loaded, a 1×1×1 placeholder texture is bound. B is used for an output with active trims or a loaded LUT.
- If B fails to compile or link, init logs an ERROR: `OutputBlitShader: color program unavailable (<reason>) — every output runs without color`. Each configured output then logs `OutputColor: <conn> color configured but the color program is unavailable — running without color`. The outputs run on A and the canvas layout is kept. After linking, every uniform B uses must have a location. A missing one would be a silent no-op (a zero matrix gives a black output), so B is then not used: `OutputBlitShader: color program unavailable (uniform not found: uColorMatrix) — every output runs without color`. On success: `OutputBlitShader: Color program compiled and linked`.
- **One-shot draw check.** The first B draw on each output after each color change is bracketed by `glGetError()`. A program can link and still fail every draw: two sampler types on one texture unit, for example, would give a black output. On an error the line is `OutputColor: <conn> color program draw failed (GL 0x0502) — this output runs without color`, and that output goes back to A until its next color change. It reports `applied=no`.
- Build check: `tools/dump_blit_glsl` writes the A/B text, plus the four layer fragments, the layer vertex shader and the master shaders (which share B's color text since rev 4). `glslangValidator` validates them all as part of `ALL` when it is installed. If it is not installed you get a CMake WARNING; `-DVC_REQUIRE_GLSLANG=ON` makes that fatal.
- B's first real compile was on i915, on .111 on 2026-10-22. Mesa on i915 prints an informational `FINISHME … CCS for 3D textures` line, which is harmless.

### OSC: `/videocomposer/display/color`

```
/videocomposer/display/color <connector> brightness|contrast|saturation|hue|gamma <value>
/videocomposer/display/color <connector> lut <name.cube>
/videocomposer/display/color <connector> lut none
/videocomposer/display/color <connector> reset
/videocomposer/display/color <connector> dump
/videocomposer/display/color dump
```

`lut none` clears only the LUT and keeps the trims. `reset` sets the five trims to identity and clears the LUT. Both `dump` forms are read-only; the one without a connector covers every output.

e.g. `oscsend localhost 7000 /videocomposer/display/color ssf HDMI-A-1 brightness 0.25`

- Values follow the `display.conf` rules.
  - Out of range: WARNING, applied clamped: `display/color: HDMI-A-1 contrast=5 out of range (0 to 2) — using 2`.
  - Non-finite: WARNING, nothing changed: `display/color: HDMI-A-1 gamma 'abc' is not a finite number — nothing changed`.
  - Unknown connector: WARNING `display/color: Unknown output 'HDMI-A-3' (outputs: HDMI-A-1)`.
  - Backend without the virtual canvas (legacy X11/Wayland, headless, DRM legacy mode): ERROR `display/color: per-output color is not supported by this display backend`.
- **OSC changes are volatile.** The VC runs as `cuems` under `ProtectSystem=full` and cannot write `/etc/cuems`. Every change therefore logs the output's **paste-ready** line: `OutputColor: HDMI-A-1 color_brightness=0.25 (applied live — volatile: paste into /etc/cuems/display.conf to keep it)`. Persisting means pasting those keys into the override, at column 0. After a `reset` the line says `identity, no color_* keys (… remove this output's color_* keys …)`.
- `lut`:
  - on success: `OutputColor: HDMI-A-1 color_lut=p2.cube loaded (ok, 33^3, parsed in 12 ms)`, then the paste-ready line;
  - **a failed change keeps the previous LUT** (ERROR): `OutputColor: HDMI-A-1 color_lut=p3.cube NOT APPLIED: /etc/cuems/luts/p3.cube: <reason> — previous LUT p2.cube kept`;
  - a name with a path (WARNING): `display/color: HDMI-A-1 lut '../x.cube' REFUSED: LUT name must be a bare file name ending in .cube (no '/', no '..'), under /etc/cuems/luts — nothing changed`.
- `dump` logs one line per output: `OutputColor: HDMI-A-1 color_lut=smoke-red.cube (dump: lut_status=ok applied=yes)`. It repeats the `NOT APPLIED` ERROR for a LUT that is `missing`/`invalid`, and the `color configured but not on screen` ERROR when `applied=no`.
- Applied hot, on the render thread between frames, with no FBO reallocation, so sliding a value at 10 Hz is cheap. A LUT change parses on the render thread (up to 80 ms once, for 65³). That is acceptable only because the show lock (below) already restricts it to "no project loaded".
- **Per-output color survives `/videocomposer/reset`.** `resetAll()` clears the layers and the master properties (master color included) but never touches the output regions. So per-output color survives a project load/unload/STOP, and master color does not.
- It also survives `display/blend`, `display/region` and `display/mode`. `DRMBackend::outputRegions_` is the single owner of color, and every renderer rebuild copies it wholesale. This was checked on .111: a color set over OSC, then a `display/blend`, kept its color.
- `display/save` writes `~/.config/cuems-videocomposer/display.conf` (XDG), which nothing reads. It carries the color loaded at start, not OSC changes. `display/load` re-applies only the resolution policy, never color, regions or blend.
- Wire strings (connector, parameter, LUT name) are sanitised before logging: printable ASCII only, anything else becomes `?`.
- There is no reply on the wire; the journal is the answer. The engine's ossia tree does not mirror `display/color`.

### Show lock: display commands refused while a project is loaded

Until the VC has an edit mode, these handlers refuse while **`/tmp/cuems.show.lock`** exists. The check is in the handler (`display/ShowLock.h`), before any backend call, so a refusal is never logged as `Unknown output`. The gated commands:
- `display/color` (every form except `dump`);
- `display/blend`, `display/region`, `display/mode`;
- `display/resolution_mode` (its no-argument help form still answers);
- `display/load`.

Anything at that path counts, including a dangling symlink. A stat error other than "does not exist" also refuses. Nothing changes on screen. The refusal is a WARNING:

```
display/blend REFUSED: /tmp/cuems.show.lock exists — a project is loaded, or the lock was left by an engine older than cuems-engine 0.1.0rc6-6 or by a crashed engine; unload the project (engine ≥ rc6-6) or stop the engines, then retry; color is also applied from display.conf at the next start
```

- **Not gated**: `display/color … dump`, `output/list`, `display/list`, `display/modes`, `display/save`, and `display/assign` (a log-only no-op).
- **Behaviour change**: `display/blend`, `region`, `mode`, `resolution_mode` and `load` were not gated before this branch.
- **Prerequisite: cuems-engine ≥ 0.1.0rc6-6 on every box of the cluster.** On ≤ rc6-5 an unload does not remove the lock; only stopping the engines does. Every gated command is then refused from the first load until the engines stop.
- On a controller the lock is the union of both engines: either engine writes it on load, and both remove it on unload.
- A crashed engine leaves a stale lock, which reads as loaded.
- An OSC command sent while the VC is still starting is buffered and applied when the main loop starts.

### `output/list` and the journal

- `output/list` adds one line per output, **after** the `region` lines (which are unchanged, because the power-bridge NDI preview parses them): `output_color HDMI-A-1 color_lut=smoke-red.cube lut_status=ok applied=yes`.
  - `lut_status` is `none|ok|missing|invalid`.
  - `applied=no` means the color program is unavailable or this output's first draw failed.
  - The line never starts with `region`; `OutputList_ColorLineNeverMatchesRegionRegex` pins that.
  - It is informational, not a journal contract.
- Grep: `journalctl -u cuems-videocomposer | grep -E 'OutputColor|OutputBlitShader|REFUSED'`.
  - At start, per configured output: `OutputColor: <conn> <keys> (ok, N^3, parsed in M ms)`.
  - The ERRORs and WARNINGs quoted above.
  - DRM in legacy mode: `OutputColor: <conn> color configured but this display backend has no per-output color (DRM legacy mode, no virtual canvas) — running without color`.
  - DRM failed to open (headless fallback): `… color configured but the DRM backend failed to open (the headless fallback has no per-output color) — running without color`.
- An older VC ignores the color keys silently (unknown keys). On such a VC there are no `OutputColor:` lines.

## Branch layout (after 2026-07-02 cleanup)

- **`rc_1`** = production truth (the deployed 24h binary). Carries async HAP decoder, shared-decoder, forward-jump safety-net + post-seek catch-up, gputexture sub-upload, videoindexer AUTO hwdec, 24h `mtcreceiver`. `main` trails rc_1.
- **`rc_1-instrumented`** = rc_1 + render-side instrumentation cherry-picks (`OFFSET-APPLIED` log, LayerPlayback wrap/sync tracing, DRMBackend/RemoteCommandRouter tracing → `/tmp/.claude/debug.log`). Build this when an investigation needs render-side visibility.
- **`fix/hap-loop-wrap-race-instrumented`** (commit `5eb4238`, "do NOT merge") adds per-second `[RENDER]`/`[RENDER-FINE]` timers (avg render/composite/atomic-commit µs, gated by CMake `CUEMS_FINE_TIMERS`) — the tool for diagnosing render-bound frame drops.
- `archive/debug-2026-07` (tag) = the old `debug` branch (experimental `fix/mtc-bias-compensation` anti-drift smoother, intentionally not adopted).

**Methodology note:** to decide if a commit is really absent from rc_1, compare file **CONTENT** (`diff <(git show A:path) <(git show B:path)`), NOT commit-hash ancestry (cherry-picks get new hashes) and not a path-assumed grep.

## Field notes / gotchas

- **Each video keeps 3 s of compressed video read ahead from the disk (1amfwm7q13a, `input/PacketReserve.h`).** An SSD can make a read wait for hundreds of milliseconds after writes (217 ms seen on test3, up to 2.7 s measured on test2), and the decoders hold only 8 frames (133 ms at 60 fps). `AsyncDecodeQueue` and `AsyncHapDecoder` open the file, then hand it to a `PacketReserve`, whose own thread (`disk-reserve`) is from then on **the only one that may touch that `AVFormatContext`**; the decode thread calls `readPacket()` / `seek()`, which behave as `av_read_frame()` / `av_seek_frame()`. A seek whose target is in hand does not touch the disk, and with loop mode on the start of the next pass is read before the clip ends, so a wrap does not wait either: a decoder must not throw packets of the next pass away and seek back to them. Limits: 128 MB for each file, 1/16 of the RAM for all, in equal parts, so the parts get smaller as more videos are loaded. `close()` calls `abort()` before it joins the decode thread, and never waits for the disk; the reserve's thread closes the file and frees the packets. Not covered: the first read after a load, and a jump to a place that is not in hand.
  - Flag `--disk-reserve=SEC` (0 to 10, default 3) through `OPERATOR_FLAGS`; 0 means no thread and plain FFmpeg calls. The default lives in `VideoComposerApplication`, not in the class, so `cuems-videoindexer` has none.
  - **Software-decoded video (ProRes, any codec without VAAPI) is read on the render thread**, so there a wait for the disk stops every output. `VideoFileInput::openReserve()` opens the file a second time at the end of `open()`, on the loader's thread, and gives that one to the reserve; `mediaReader_` stays open and goes on answering about the stream. Playback must read and seek only through `VideoFileInput::readPacket()` / `seekPackets()`; the index passes stay on `mediaReader_`. If the second open fails: WARNING `disk reserve: none, …` and it plays from `mediaReader_`, as with `--disk-reserve=0`. A skip forward to another keyframe no longer seeks when the decoder already has that keyframe (`newestKeyframeSent_`; the decoder is some packets ahead of what it has shown): it decodes on, with or without a reserve. Tests: `test/TestSoftwareReserve.cpp`.
  - Journal, all with `disk reserve:`: at start the setting; for each file `3.0 s, 5.6 MB` once it is full; `the disk paused, 1.2 of 3.0 s left` (at most one every 10 s); WARNING `used up, the decoder waited 812 ms for the disk`, the case that can be seen on screen; WARNING `none, its thread could not be created: …`, once for each file: it plays as with `--disk-reserve=0`.
  - HAP in a loop used to seek back at every wrap: the first frames of the next pass were trimmed as stale (not seen on screen on test3 at 1080p60: under 1 ms late, and the render thread waits up to 5). They now wait in `AsyncHapDecoder::nextPass_`.
  - After a stop longer than the reserve, `AsyncDecodeQueue` jumps forward only when that gains: more than 15 frames behind **and** the last keyframe before the target more than 15 frames ahead of the place reached; if not it goes on decoding (`input/KeyframeIndex.h`; journal `behind (target=…, lastDecoded=…), no keyframe to gain by - decoding on`). Before, it could jump back, several times in a row (test3 2026-12-23: 0.4 s became 1.4 s). The positions are copied from the container's index at open; for an MKV through a second, short open of the file (500 ms at most), because it reads its index only at the first seek. MPEG-TS has no index and jumps as before.
  - Tests: `TestPacketReserve.cpp`, `TestDiskReserve.cpp` (the disk is stopped by the test), `TestDecodeJump.cpp`. `VC_TEST_DISK_RESERVE=3 cuems_videocomposer_test` runs the whole suite with the reserve on. Plan `cuems-RELATIONS/Plans/2026-12-28-vc-disk-reserve-1amfwm7q13a.md`.
- **A software-decoded layer is primed at load (1amfwm7hk6j).** Software decodes (ProRes, any codec without VAAPI) have no background decoder, so the first follow poll used to seek, fill FFmpeg's frame-thread pipeline, set up the scaler and convert on the **render thread** (test3, 1080p ProRes: a 373 ms stall, reveal at content 367 ms, every layer of the node frozen meanwhile). `AsyncVideoLoader::createInputSourceAsync` now calls `VideoFileInput::primeSoftwareDecode()` after a successful `open()`: `readFrame(0)` once on the loader worker, keeping the decoded frame (`frame_`, ~8 MB at 1080p 4:2:2 10-bit, ~33 MB at 4K, per loaded software layer, D2), so the first poll takes the same-frame early return (one `sws_scale`) and frames 1, 2, … are sequential. Journal: `AsyncVideoLoader: primed frame 0 of '<file>' in <ms> ms`; the existing `Loaded … in <ms>ms` includes it. A failed prime logs one WARNING `priming frame 0 failed for <file>` and resets `currentFrame_`, `lastDecodedPTS_`/`lastDecodedFrameNo_` and flushes the codec (`seek()` had already set `currentFrame_`, which would make the next `readFrame(0)` skip its seek); the load still succeeds and the first poll decodes as before. Not primed: hardware (async queue), index-only opens, HAP, NDI. A cue that starts elsewhere than frame 0 pays one wasted decode at load. Frames after 0 still decode on the render thread (out of scope; options 2/3 of the plan). Tests: `test/TestPrimeDecode.cpp` (prores_ks via ffmpeg; `demuxSeekCount()` counts demuxer seeks; `failNextPrimeForTesting()` exists only in the test build, `CUEMS_VC_TESTING`). Plan `cuems-RELATIONS/Plans/2026-11-11-vc-prime-software-decode-at-load.md`.
- **A video of variable rate is shown by time (1amfwm7qc44; phones, screen recorders).** The layer counts in the file's nominal rate (`r_frame_rate`), so number `n` is the moment `n / r`, and the picture for it is the last one whose time has come.
  - **Hardware path** (`AsyncDecodeQueue`): each queued picture knows the numbers it answers for, `from`..`until`. `until` is only known when the next picture of the file arrives with no seek in between (`previous_`); before that, only its own number is sure. In a constant file `from == until == frameNumber`, and nothing changes. The queue must use the nominal rate too, never the average.
  - **A seek can land too late**: MP4 looks for the keyframe by decode time, and before a hole that keyframe can be shown long after the number asked for. `landedLate()` then goes one keyframe back. In a constant file the reordering alone explains a few numbers, and there it is not done (it would cost a whole group of pictures).
  - **Software path** (`VideoFileInput::mapIndexToMoments`): the index gets one entry for each number, pointing at the picture of that moment. The `.idx` on disk keeps one entry for each packet. ProRes, DNxHD and MJPEG take the times from the container's list (MP4, MOV); in an MKV they are not known at open, and pictures are missing there.
  - Journal, once for each file: `variable frame rate: shown by time`. **HAP is not covered** (`variable frame rate: not supported in HAP, it will run ahead`). A file whose first picture is not at 0 s (MPEG-TS) is still late: 1amfwm7qdjf.
  - Do not test for it with average ≠ nominal: an MKV gives the same number for both.
- **A layer can claim hardware decode and run on the CPU — defect 6(b) (FIXED, `feat/g8-truth-in-reporting` `5e3b753`).** `AsyncDecodeQueue::isHardwareDecoding()` answers from `useHardware_`, which `open()` sets from *"a VAAPI device attached and the codec is whitelisted"* — a statement of **intent**, decided before any frame exists. A **4:2:2 8-bit** clip satisfies every one of those conditions and FFmpeg then decodes it on the CPU regardless, so the layer reported `Health::ok` **and hardware** while the GPU's decode engine sat at zero. Pre-existing, not an F2 regression.
  The truthful signal was already being computed and thrown away: the decode thread compares `decodeFrame_->format == AV_PIX_FMT_VAAPI` at two sites and simply took the other branch when they disagreed. `noteDecodedFormat()` now latches that on the **first decoded frame of each `open()`** (so a recovery reopen re-arms it — a reopen can land on a different path), logs it once at **ERROR** naming the real pixel format, and `VideoFileInput::getHealth()` **derives** `sw_fallback` from it.
  Three things to know before touching this:
  1. **`getHealth()`/`getHealthReason()` `try_lock` `queueAccessMutex_` and must NEVER block on it.** That mutex is the recovery gate — `close()` and the tier-3 path `reset()` the queue's `unique_ptr`, so reading it unguarded is a use-after-free waiting for a second thread; but `recoveryWorkerFunc` **holds the same mutex across its whole `{1000,2000,4000}` ms backoff**, so a blocking lock would stall the caller for seconds. Failing the try_lock returns the un-refined `health_`, which is correct: a busy gate means recovery owns the queue, i.e. the layer is already in a fault `health_` reports.
  2. **`sw_fallback` is not a failure state.** The layer plays. It now has two routes in: refused at `open()` (ladder tier 3) or accepted and gone soft (derived). Only `declared_failed`/`load_failed` mean broken, and the derivation is guarded on `h == Health::ok` so it can never mask them.
  3. **It is journal-only today.** Nothing outside `VideoFileInput` calls `getHealth()`, and the OSC surface has no reply channel, so the ERROR line is the entire observable. Making it queryable is **F9** (the post-project-load health ping), deferred to its own phase. Scope limit worth knowing: the first-frame latch does not cover a mid-stream hwaccel renegotiation inside one `open()` — accepted, since 6(b) is wrong from frame 1 and CUEMS media is single-file constant-format.
  Drill: `cuems-RELATIONS/baselines/fp530-capacity/g8-truth-drill.py`. Plan: `Plans/2026-08-28-g8-truth-in-reporting-and-f9-ping.md`. ClickUp 869en65tm.
- **Looping-video first-loop freeze (FIXED engine-side).** A `loop=-1` cue played one loop, froze ~one loop on the last frame, then looped forever. Root cause was engine OSC ordering: `/mtcfollow=1` was sent at GO but `/loop=1` only after the postwait, so during that gap the layer followed MTC with `wraparound_` OFF → overshoot → clamp to last frame. Fixed in cuems-engine `rc_1` `41ab6bc` (`run_videoCue` sends `/loop` before `/mtcfollow` for infinite loops). It was **NOT** the HAP decoder's per-wrap buffer clears (benign, ~25ms recovery) and **NOT** a 30fps-MTC bug (MTC is 25fps; VC correctly translates 25fps MTC *time* to 30fps media *frame* numbers). Latent since engine `4efc1e7` (2026-03); only visible when postwait > clip length.
- **2s synchronized skip on ALL outputs (FIXED in mtcreceiver).** All outputs across both nodes + audio skipped in lockstep every ~2s. Cause: `libmtcmaster` (jitter_improvement build) emits a full-frame MTC SysEx resync every 50 frames (2s @25fps); mtcreceiver's QF-assembled `mtcHead` lags wire-MTC by a constant ~3 frames (Phase-2 commit `021b689` removed the `+2` compensation), so storing the FF into `mtcHead` unconditionally snapped +80–120ms every 2s → VC MIDISyncSource anti-drift hard-snapped. Fixed in mtcreceiver `rc_1` `aa44894` (hold the QF timebase on RESYNC, only reposition on genuine SEEK). VC side shipped on `main` `118e06d` (submodule bump + MIDISyncSource snap log + `resetWrapOffset()` in `resetAll()` + classifier tolerance 2→5); **VC deb 0.1.2-2** (also fixed `Depends: librtmidi1`→`librtmidi6`). See the mtcreceiver CLAUDE.md.
- **The canvas follows display.conf, connected or not (1amfwm7hrv0, since the release after 0.1.2-14).** The engine places and sizes every layer relative to ITS canvas: the bounding box of every enabled `[output:*]` section with a valid `canvas_region`, connected or not (`cuems-engine tools/display_conf.py`). Up to 0.1.2-14 the videocomposer sized its canvas from the *connected* outputs only, so an output listed but unplugged on the right or bottom edge moved or blacked out the picture on the working outputs (test3 2026-11-12: engine 7680, VC 1920, black; .111 2026-11-17: "gear on the half left"). Now, under `canvas_layout=custom`, the canvas is the bounding box of every enabled section written in the **plain form** (as `cuems-generate-display-conf` and `cuems-display-setup` write it: first column, `key=value` without spaces, no repeated key or section, four integers, no CR), driven or not, never smaller than the driven regions — one rule in `display/CanvasSize.h` used by `MultiOutputRenderer::reconfigureCanvas`, `DRMBackend::setOutputMode` and `getCanvasSize`. A section outside the plain form counts only if driven (today's behaviour). A declared canvas past the GPU's limit (read at init) or refused by it falls back to the driven regions with an ERROR. **A connected output the file does not list gets no surface and is switched off** (D4/D6), like `enabled=false`; only when no listed output is connected are the unlisted ones driven as before, with an ERROR. **No surface is not dark by itself:** a connector keeps what the kernel shows (the fbcon text console), so at start the CRTC of every connected output without a surface is switched off (`switchOffOutputsWithoutSurface`). Where the two canvases can still differ, the journal says so once at start: W1 listed but not driven, W2 not in the plain form, W3 a driven region of width/height ≤ 0, W4 a `canvas_size` line (the engine uses it, this videocomposer does not: ticket 1amfwm7j9xv, with the engine's scale rule for canvases narrower than the media), W5 regions without `canvas_layout=custom`, W6 a connected output not listed. Grep `display.conf:` in the journal. Plan and rig record: `cuems-RELATIONS/Plans/2026-11-16-vc-declared-canvas-1amfwm7hrv0.md`. Also: `canvas_region` (logical) ≠ scanout mode; e.g. an Acer V193HQV via HDMI→VGA runs native 1366×768 while its adapter-mangled EDID falsely advertises 1080p — don't force 1080p through such adapters.
- **Heap corruption when several video layers load at once (FIXED, `rc_1` `d5f08ff`).** Arming ≥3 video cues aborted the process (`double free or corruption`, alternating SIGABRT/SIGSEGV; 5× in 40 min on the FP530). **Two independent defects** — the obvious one is not the one that kills:
  1. `HardwareDecoder::detectAvailable()` gated on a plain `bool`, so all 4 `AsyncVideoLoader` workers passed the cold-cache gate together and `clear()`/`push_back()`ed the same `std::vector`.
  2. **`av_log_set_callback()` installs the callback PROCESS-WIDE.** Once any thread armed it, a thread merely running `avformat_open_input()` read *another* thread's `is_probing_hardware` and appended to the same shared vector. **Fatal on its own** — an instrumented run aborted with a single prober and zero concurrent probes, purely from non-probing threads writing the capture buffer. This is the reported backtrace (`avformat_open_input → av_log → callback → __libc_free`), and **serialising the probe does NOT fix it**. General rule: *never back an FFmpeg log callback with non-`thread_local` state.*
  Fix = `thread_local` capture state + `std::atomic` gate with double-checked `probe_mutex` + warm the cache in `AsyncVideoLoader::initialize()` before spawning workers. **Why it only ever bit in production:** `X11Display`/`WaylandDisplay` happen to probe during display init, but there was **no `detectAvailable` anywhere in `display/drm/`** — so DRM, the only path that matters, was the only one reaching the workers cold. That incidental X11 warm-up is exactly the kind of legacy-backend behaviour you must not rely on.
- **Reproducing that class of race: test2 CANNOT prove it — use the AMD FP530.** The reliable recipe is loading the **same file 4×** on a freshly started VC (with *different* files the workers reach the probe seconds apart and never collide; the "load 3-4 layers" wording in the ticket is unreliable). On Intel (test2/N100) the race fires ~9/10 but almost never aborts — its probe window is only ~4.4 ms — so a green run there means nothing. Measured A/B on the FP530, 4 concurrent OSC loads of one 4K clip per trial: **before 6/10 raced, 2/10 aborted; after 0/20, 0/20**. A second unprivileged VC instance is enough to test: its modeset is denied under libseat, so it never disturbs the running service.
- **Per-flip DRM framebuffer churn (FIXED, `rc_1` `83b1489` + `c2b74e8`) — and what its commit message overclaims.** `createFramebuffer()` filled `modifiers[]` unconditionally from `gbm_bo_get_modifier()`; when the BO carries no explicit modifier that returns `DRM_FORMAT_MOD_INVALID` (`0x00ffffffffffffff` — **not zero**) while `DRM_MODE_FB_MODIFIERS` is deliberately left unset, and the kernel rejects ADDFB2 with `-EINVAL` whenever a `modifiers[]` entry is non-zero and that flag is clear. Separately, the "rebuild if the BO changed" test missed on ~100% of flips because GBM rotates a small BO pool, so every frame of every output also paid a `drmModeRmFB` + `drmModeAddFB2` pair. Fix = fill `modifiers[]` only when the flag will actually be set (and skip the call the kernel is guaranteed to refuse), plus attach the fb id to the BO via `gbm_bo_set_user_data()` so `destroyFramebuffer()` must **no longer** `RmFB` — ownership moved to the BO, released by the destroy callback at `gbm_surface_destroy()`, which runs while the DRM fd is still open.
  **Measured effect (twin-binary ABBA A/B, 2026-08-14 — 6 s of `strace` per arm):**

  | box | arm | ADDFB2 | RMFB | atomic commits |
  |---|---|---|---|---|
  | AMD FP530 | before | **2154** | 1077 | 359 |
  | AMD FP530 | after | **0** | **0** | 360 |
  | Intel N97 | before | **1074** | 1074 | 358 |
  | Intel N97 | after | **0** | **0** | 360 |

  AMD is **2:1** — the rejected `AddFB2WithModifiers` *plus* the working fallback — so **`83b1489` is AMD-only**. Intel is **1:1**: the `WithModifiers` call succeeds first time on i915, so **`83b1489` is inert there** (byte-identical ioctl before and after). **`c2b74e8` helps both**, zeroing the per-flip pair: ~539 ioctls/s on AMD, ~716/s on Intel at 3×1080p60. Cost: CPU −9% (1×4K60) / −11% (2×4K60) on AMD, −14% (3×1080p60) on Intel, at identical `gfx` and 0 dropped frames across 12 rungs. Live fb count is flat (higher after — one per BO — but bounded by the pool, **not a leak**).
  ⚠️ **`83b1489`'s commit message says "stock FAIL 58 drops → fixed PASS 0". That does NOT reproduce and should not be cited.** It compared the packaged Debian binary against a local build — an A/B of two *builds*, not of the patch. With both arms built from one tree (BASE rebuild = only `DRMSurface.cpp` + link), **the pre-fix binary also passes 2×4K60 with 0 drops**. The CPU/ioctl win is real; **there is no capacity rescue**. General rule: *an A/B is only valid if both binaries are built the same way* — and stamp the binary's md5 into the result, or an arm label is an assertion rather than a measurement. Raw data: `cuems-RELATIONS/baselines/fp530-capacity/` (`AB-light-*`, `AB-heavy-*`, `AB-intel-*`), doc page 69maa-11632, ClickUp 869efh2f5.
- **The compositor silently drops OSC layer loads for ~10 s after it starts.** `AsyncVideoLoader`'s worker threads are not running until the display backend has finished its 4-output modeset, and a `/videocomposer/layer/load` that arrives before then is accepted by the OSC socket and goes nowhere — no error, no layer, nothing in the journal to say a load was lost. Any script that restarts the service and immediately loads will produce an empty canvas and blame the media. Wait for `AsyncVideoLoader: Worker thread running` in the journal before the first load (60 s is a safe bound); a long-running compositor logged it long ago and is obviously ready. Cost one INVALID rung to learn, 2026-08-31.
- **The hang guard can refuse a layer — but only with `--hang-guard=on` (G12).** On `fp530-picasso` — autodetected from PCI `1002:15d8` **alone** — the profile carries a **cap of 4 concurrent 4K-class decode sessions**, measured as the `vcn_dec` ring-hang boundary. ⚠️ **Since 2026-10-09 the refusal is OFF by default** (startup: `HangGuard: refusal off by default ... enforced only with --hang-guard=on`, then `monitor-only ... hang_guard=off (source=default)`). Reason: on the FP530 that hang turned out to need the GPU's **ATS off** (`pci=nommconf` / `pci=noats`, 869en65tm, drm/amd#5918); on the stock kernel line 5+ 4K sessions drop frames (6–18 Hz) but did not hang in 14 runs, so refusing a cue is a show policy, not a safety net. Counts, the load advisory and the saturation monitor run either way. Arm it with `--hang-guard=on` in `OPERATOR_FLAGS` on a box that cannot have ATS on. When armed, everything you need to know when a layer mysteriously does not play:
  - The refusal is at **reveal** (`/mtcfollow`), not at load. A refused layer stays loaded and holding its frame; the project keeps running. Grep `HangGuard: REFUSED` — it names the cue and the count.
  - It counts **actively decoding** sessions, not armed ones, so an ordinary chained show that arms its whole cue chain is never refused. Loading over an existing layer is **net-zero** and can never be refused (that would put the previous cue's media on a live output).
  - **Shared layers are one session, not N**: only the decode driver reserves, and driver promotion transfers the slot.
  - `HangGuard: ADVISORY armed4k=N cap=4` at load means *more is armed than can decode at once* — exposure, not an error, and normal on a chained show.
  - ⚠️ **The profile does NOT key on RAM, and must never go back to doing so** (changed 2026-09-04). It used to: a 12 GiB `MemTotal` ceiling split Picasso into an armed `fp530-8gb` and a monitor-only `fp530-16gb` — so **fitting more RAM silently disarmed the guard**, shipping the roomier box *less* protected, with nothing failing and only a startup line to say so. It was not even a stable reading of the hardware: `MemTotal` is installed RAM minus the **UMA carve-out**, a BIOS setting, so a 16 GB board with a ≥4 GiB carve-out fell back under the ceiling and re-armed under a name describing neither. The hang is the **VCN 1.0 single decode ring** — same signature across a GPU firmware upgrade, and G12 retired VRAM as the anchor (12 sessions held 96 % of VRAM without hanging; a run that hung held less). `fp530-8gb` and `fp530-16gb` are still accepted by `--vc-profile` as **deprecated aliases**, both meaning `fp530-picasso`; note this *arms* `fp530-16gb`, which was previously monitor-only by accident. The supported way to disarm is `--hang-guard=off`.
  - Every other machine is **monitor-only** and refuses nothing. The startup line says which you have, and names the source of each setting (`compiled` vs `flag`).
  - Escape hatch for capacity measurement: `--hang-guard=off` via `OPERATOR_FLAGS` in `/etc/cuems/videocomposer-flags.env`. Read once at startup, so it costs a restart — **pre-show only**. `--saturation-monitor=off` exists too, purely so the monitor's own cost can be A/B'd against the same binary.
  - Known bypasses, by design and stated at startup: a second videocomposer, the separate `cuems-videoindexer` process, and HAP layers (which decode on the CPU and open no VCN session). The ledger is per-process; the hang is per-GPU.
  Plan + drill data: `cuems-RELATIONS/Plans/2026-08-31-vc-saturation-warn-and-hang-guard.md`, `baselines/fp530-capacity/results/g12-drills-20260901/`. ClickUp 869en65tm.
- **N97 display ceiling** (source/measurement, 2026-06): sustains 2×4K@30 or 1×4K@60 with 0 drops but **hard-fails 3×4K@30** (render/EU-saturation, perf-limit reason `OTHER`, ~69°C — NOT thermal, NOT pl4). i3-1215U tops out at the same 2×4K@30 but for a thermal reason. HAP shifts every verdict down. Real lever: distribute outputs across nodes (1×4K@60/node proven, MTC-synced, 0 drops). `PresentationTiming` counts drops from DRM page-flip MSC deltas → `journalctl -u cuems-videocomposer | grep Dropped` is the accurate signal.
- **A layer is named by its cue id; integer ids are for manual use only (869f8j1ja).**
  - The engine addresses every layer as `<cue-uuid>_<n>`.
  - Integer layer ids exist, but they restart at **1 on every `/reset`** (STOP, project load), so a show always has live layers 1, 2, 3….
  - Every OSC handler that names a layer must resolve the name with **`LayerManager::resolveLayerAddress`**. It takes a live cue id first, then an **all-digit** integer id (`layer/LayerPathId.h`), and otherwise returns 0, which is never a layer id.
  - **Never `std::atoi` a layer name.** `atoi("2ac1fe93-…")` is 2. Before this fix, `/layer/remove`, `/duplicate`, `/reorder` and `/display/assign` did exactly that.
  - On test2 (`cuems-RELATIONS/baselines/869f8j1ja/`), `/layer/remove 2dead000-…_0` for a cue that was never loaded **silently deleted the live layer 2** mid-play.
  - An unresolved name is now ignored and reported through `RemoteCommandRouter::reportUnknownLayer`, at WARNING on miss 1, 10, 100… and VERBOSE otherwise. A successful `/layer/remove` logs at INFO.
  - What still produces stale cue ids in practice is a videocomposer restart mid-show, which the engine does not detect (869f8jn34).
- **An integer layer `/offset` is an engine time and is day-aligned (1amfwm7fbqy).** `/videocomposer/layer/<id>/offset <int>` is read as −start in 25 fps MTC frames of the *engine's* 24h-extended MTC day and converted into this process's day (`sync/DayAlign.h`, nearest whole day, 12 h rule) before use; it waits, not shown, until the mtcreceiver head is authoritative. A test tool that hand-sends small absolute frame numbers past 12 h of head gets them realigned by a day: send hand-made offsets as an SMPTE string (`"hh:mm:ss:ff"`), which is not day-aligned. Journal: `MTC day-align: on|off …` at start, `MTC day realign k=…` once per k.
