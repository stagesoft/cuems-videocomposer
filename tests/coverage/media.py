#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the clips the cases and the sweep load.  Usage: media.py <out-dir> [--verify]

Barcode clips carry their frame number top-left, in cells of width // 48, origin (cell, cell):
[white][black][20 bits, MSB first][even parity], read back by cases.code().
These are not the clips of the 2026-12-19 run: that run's generator was not recorded.
"""
import concurrent.futures
import os
import subprocess
import sys

BITS = 20


def barcode(width):
    c = width // 48

    def box(i, colour, enable=None):
        return (f"drawbox=x={c * (i + 1)}:y={c}:w={c}:h={c}:color={colour}:t=fill"
                + (f":enable='{enable}'" if enable else ""))

    out = [f"drawbox=x={c // 2}:y={c // 2}:w={c * (BITS + 4)}:h={c * 2}:color=black:t=fill", box(0, "white")]
    for k in range(BITS):
        out.append(box(2 + BITS - 1 - k, "white", f"mod(floor(n/{1 << k}),2)"))
    parity = "+".join(f"floor(n/{1 << k})" for k in range(BITS))
    out.append(box(2 + BITS, "white", f"mod({parity},2)"))
    return ",".join(out)


def src(size="640x360", rate="25", seconds=5):
    return ["-f", "lavfi", "-i", f"testsrc2=s={size}:r={rate}:d={seconds}"]


def coded(rate, seconds):
    return src("1920x1080", rate, seconds) + ["-vf", barcode(1920)]


def flat(colour):
    return ["-f", "lavfi", "-i", f"color={colour}:s=1920x1080:r=25", "-t", "60"]


H264 = ["-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p"]
CLIPS = {
    # used by the cases
    "a25.mp4": coded("25", 120) + H264 + ["-g", "25"],
    "a60.mp4": coded("60", 20) + H264 + ["-g", "60"],
    "hevc25.mp4": coded("25", 40) + ["-c:v", "libx265", "-preset", "veryfast", "-pix_fmt", "yuv420p"],
    "prores25.mov": coded("25", 40) + ["-c:v", "prores_ks", "-profile:v", "2", "-pix_fmt", "yuv422p10le"],
    "seq/f%05d.png": coded("25", 35) + ["-pix_fmt", "rgb24"],
    "still.png": coded("25", 1) + ["-frames:v", "1", "-pix_fmt", "rgb24"],
    "white.mp4": flat("white") + H264,
    "red.mp4": flat("red") + H264,
    "gray.mp4": flat("gray") + H264,
    # format matrix of the sweep
    "fmt_h264_10bit.mp4": src() + ["-c:v", "libx264", "-pix_fmt", "yuv420p10le"],
    "fmt_h264_422.mp4": src() + ["-c:v", "libx264", "-pix_fmt", "yuv422p"],
    "fmt_h264_4k30.mp4": src("3840x2160", "30") + H264,
    "fmt_h264_2997.mp4": src(rate="30000/1001") + H264,
    "fmt_h264_50.mp4": src(rate="50") + H264,
    "fmt_h264_aac.mp4": src() + ["-f", "lavfi", "-i", "sine=frequency=440:duration=5"] + H264 + ["-c:a", "aac", "-shortest"],
    "fmt_h264.mov": src() + H264,
    "fmt_h264.avi": src() + H264,
    "fmt_h264.mkv": src() + H264,
    "fmt_hevc_10bit.mkv": src() + ["-c:v", "libx265", "-pix_fmt", "yuv420p10le"],
    "fmt_av1.mp4": src(seconds=2) + ["-c:v", "libaom-av1", "-cpu-used", "8", "-pix_fmt", "yuv420p"],
    "fmt_vp9.webm": src() + ["-c:v", "libvpx-vp9", "-deadline", "realtime", "-cpu-used", "8"],
    "fmt_mpeg2.ts": src() + ["-c:v", "mpeg2video", "-pix_fmt", "yuv420p"],
    "fmt_mpeg4.avi": src() + ["-c:v", "mpeg4"],
    "fmt_mjpeg.avi": src() + ["-c:v", "mjpeg", "-pix_fmt", "yuvj420p"],
    "fmt_prores4444.mov": src() + ["-c:v", "prores_ks", "-profile:v", "4", "-pix_fmt", "yuva444p10le"],
    "fmt_dnxhd.mov": src("1920x1080") + ["-c:v", "dnxhd", "-b:v", "120M", "-pix_fmt", "yuv422p"],
    "fmt_hap.mov": src() + ["-c:v", "hap"],
    "fmt_hap_q.mov": src() + ["-c:v", "hap", "-format", "hap_q"],
    "fmt_hap_alpha.mov": src() + ["-c:v", "hap", "-format", "hap_alpha"],
    "fmt_still.jpg": src(seconds=1) + ["-frames:v", "1"],
}


def build(out, name, args):
    top = name.split("/")[0]  # the file, or the folder of an image sequence
    if os.path.exists(os.path.join(out, top)):
        return name, None
    tmp = os.path.join(out, ".partial", name)  # moved into place only when complete
    os.makedirs(os.path.dirname(tmp), exist_ok=True)
    try:
        r = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin", "-y", *args, tmp],
                           capture_output=True, text=True, timeout=900)
    except subprocess.TimeoutExpired:
        return name, "timed out"
    if r.returncode:
        return name, r.stderr.strip().splitlines()[-1:]
    os.replace(os.path.join(out, ".partial", top), os.path.join(out, top))
    return name, None


def generate(out):
    """Build what is missing. A case clip that fails is fatal; a format clip that fails is reported."""
    os.makedirs(out, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(2, (os.cpu_count() or 4) // 2)) as pool:
        failed = {n: e for n, e in pool.map(lambda kv: build(out, *kv), CLIPS.items()) if e is not None}
    for name, err in failed.items():
        print(f"media: could not build {name}: {err}", file=sys.stderr)
        if not name.startswith("fmt_"):
            raise RuntimeError(f"clip needed by the cases is missing: {name}")
    return failed


def verify(out):
    """Read the barcode back with the runner's own reader."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import cases
    ok = True
    for name, frame in [("a25.mp4", 1000), ("a60.mp4", 599), ("hevc25.mp4", 500), ("prores25.mov", 500),
                        ("seq/f%05d.png", 500)]:
        cmd = ["ffmpeg", "-v", "error"]
        if "%" in name:
            cmd += ["-i", os.path.join(out, name % (frame + 1))]
        else:
            cmd += ["-i", os.path.join(out, name), "-vf", f"select=eq(n\\,{frame})", "-frames:v", "1"]
        raw = subprocess.run(cmd + ["-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True).stdout
        got = cases.code((1920, 1080, raw)) if len(raw) == 1920 * 1080 * 3 else None
        print(f"{name}: frame {frame} reads {got}")
        ok &= got == frame
    return ok


if __name__ == "__main__":
    generate(sys.argv[1])
    if "--verify" in sys.argv and not verify(sys.argv[1]):
        sys.exit("barcode check failed")
