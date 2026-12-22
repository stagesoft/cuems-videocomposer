#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
"""Send every OSC command the router registers, over every clip format. It asserts nothing: it is here to execute
code paths. Display commands change the running configuration: restart the compositor afterwards."""
import os
import re
import time

import media

HERE = os.path.dirname(os.path.abspath(__file__))
ROUTER = os.path.join(HERE, "../../src/cuems_videocomposer/cpp/remote/RemoteCommandRouter.cpp")

LAYER = [
    ("position", (20, 30)), ("scale", (0.5, 0.5)), ("xscale", (0.6,)), ("yscale", (0.6,)), ("opacity", (0.5,)),
    ("zorder", (2,)), ("rotation", (10.0,)), ("crop", (0, 0, 200, 200)), ("crop/disable", ()),
    ("panorama", (1,)), ("pan", (10,)), ("brightness", (0.1,)), ("contrast", (1.1,)), ("saturation", (0.9,)),
    ("hue", (20.0,)), ("hue", (float("inf"),)), ("gamma", (1.2,)), ("color/reset", ()),
    ("corner_deform_enable", (1,)), ("corner_deform_hq", (1,)), ("corner1", (5.0, 5.0)), ("corner2", (-5.0, 5.0)),
    ("corner3", (5.0, -5.0)), ("corner4", (-5.0, -5.0)), ("corners", (0.0,) * 8),
    ("corner_deform", (0.0,) * 8), ("corner_deform_enable", (0,)), ("blendmode", (1,)), ("blendmode", (0,)),
    ("timescale", (2.0,)), ("timescale", (1.0,)), ("reverse", (1,)), ("reverse", (0,)), ("offset", (10,)),
    ("offset", ("00:00:01:00",)), ("seek", (50,)), ("pause", ()), ("play", ()), ("fit_output", ()),
    ("fit_output", ("native",)), ("loop/region", (10, 60)), ("loop/region/disable", ()),
    ("loop/period", (100, 25, 1)), ("visible_at", (1,)), ("visible_at", (0,)), ("autounload", (0,)),
]
APP = [
    ("master/opacity", (0.8,)), ("master/position", (10, 10)), ("master/scale", (0.9, 0.9)),
    ("master/xscale", (0.9,)), ("master/yscale", (0.9,)), ("master/rotation", (5.0,)), ("master/corners", (0.0,) * 8),
    ("master/corner1", (1.0, 1.0)), ("master/corner2", (1.0, 1.0)), ("master/corner3", (1.0, 1.0)),
    ("master/corner4", (1.0, 1.0)), ("master/brightness", (0.1,)), ("master/contrast", (1.1,)),
    ("master/saturation", (0.9,)), ("master/hue", (10.0,)), ("master/gamma", (1.2,)), ("master/color/reset", ()),
    ("master/reset", ()),
    ("osd/smpte", (50,)), ("osd/frame", (60,)), ("osd/text", ("coverage",)), ("osd/box", (1,)),
    ("osd/pos", (1, 40)), ("osd/font", ("/nonexistent.ttf",)), ("osd/smpte", (-1,)), ("osd/frame", (-1,)),
    ("art/timescale", (1.0,)), ("art/loop", (1,)), ("art/reverse", ()), ("art/reverse", ()), ("art/pan", (5,)),
    ("offset", (0,)), ("seek", (10,)), ("fps", (25.0,)), ("load", ("x",)), ("layer/add", ("x",)), ("layer/list", ()),
    ("output/list", ()), ("output/capture", ("enable", 640, 360)), ("output/capture", ("status",)),
    ("output/capture", ("disable",)), ("ndi/discover", (1,)), ("ndi/discover", (1, "127.0.0.1")),
    ("cmd", ("osd/smpte 89",)), ("no/such/command", (1,)),
]


def display_commands(out1, out2, work):
    conf = os.path.join(work, "snap", "sweep-display.conf")
    cmds = [("display/list", ()), ("display/modes", (out1,)), ("display/assign", ("x", out1)),
            ("display/region", (out1, 0, 0, 1920, 1080)), ("display/blend", (out1, 0.0, 200.0, 0.0, 0.0, 2.2))]
    for key, value in [("brightness", 0.05), ("contrast", 1.1), ("saturation", 0.9), ("hue", 10.0),
                       ("gamma", 1.2), ("lut", "missing.cube"), ("lut", "none")]:
        cmds.append(("display/color", (out1, key, value)))
    cmds += [("display/color", (out1, "dump")), ("display/color", ("dump",)), ("display/color", (out1, "reset")),
             ("display/blend", (out1, 0.0, 0.0, 0.0, 0.0, 2.2)), ("display/save", (conf,)),
             ("display/load", (conf,)), ("display/mode", (out2, 1280, 720, 60.0)),
             ("display/mode", (out2, 1920, 1080, 60.0)), ("display/resolution_mode", ()),
             ("display/resolution_mode", ("native",)), ("display/resolution_mode", ("1080p",))]
    return cmds


def run(send, media_dir, work, outputs, pause=0.15):
    """send(command, *args) reaches a running compositor; MTC should be rolling. Returns the commands sent."""
    sent = set()

    def s(command, *args):
        sent.add(re.sub(r"^layer/sw-[^/]*/", "layer/*/", command))
        send(command, *args)
        time.sleep(pause)

    clips = [n for n in media.CLIPS if os.path.exists(os.path.join(media_dir, n.replace("%05d", "00001")))]
    for name in clips:  # every format: load, show, follow, unload
        layer = "sw-" + re.sub(r"\W", "-", name)
        s("layer/load", os.path.join(media_dir, name), layer)
        time.sleep(1.0)
        s(f"layer/{layer}/loop", 1)
        s(f"layer/{layer}/visible", 1)
        s(f"layer/{layer}/mtcfollow", 1)
        time.sleep(2.0)
        s("layer/unload", layer)

    for n, name in enumerate(["a25.mp4", "fmt_hap.mov", "prores25.mov"]):  # every layer command, three decode paths
        layer = f"sw-{n}"
        s("layer/load", os.path.join(media_dir, name), layer)
        time.sleep(1.5)
        s(f"layer/{layer}/loop", 1)
        s(f"layer/{layer}/visible", 1)
        s(f"layer/{layer}/mtcfollow", 1)
        for command, args in LAYER:
            s(f"layer/{layer}/{command}", *args)
        s(f"layer/{layer}/file", os.path.join(media_dir, "red.mp4"))

    s("layer/load_shared", os.path.join(media_dir, "a25.mp4"), "sw-shared", "sw-0")
    time.sleep(1.0)
    s("layer/sw-shared/visible", 1)
    s("layer/duplicate", "sw-0")
    for action in ("top", "bottom", "up", "down", "front", "back", "2"):
        s("layer/reorder", "sw-0", action)
    for command, args in APP + display_commands(outputs[0], outputs[1], work):
        s(command, *args)
    s("layer/load", os.path.join(media_dir, "missing.mp4"), "sw-missing")
    s("layer/sw-unknown/visible", 1)
    s("layer/remove", "sw-shared")
    s("layer/unload", "sw-0")
    s("reset")
    time.sleep(1.0)
    return sent


def not_sent(sent):
    """Registered commands the sweep never sent (quit is sent by the stop step)."""
    text = open(ROUTER).read()
    app = set(re.findall(r'registerAppCommand\("([^"]+)"', text)) - {"quit"}
    layer = {"layer/*/" + c for c in re.findall(r'registerLayerCommand\("([^"]+)"', text)}
    return sorted((app | layer) - sent)
