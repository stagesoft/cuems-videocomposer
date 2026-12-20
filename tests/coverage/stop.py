#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
"""ExecStop of the coverage drop-in: ask the compositor to quit, so that it leaves through main() and writes its
coverage counters. SIGTERM kills it outright and they are lost. Usage: stop.py <pid>"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import osc  # noqa: E402


def alive(pid):
    try:
        with open(f"/proc/{pid}/status") as f:
            return "State:\tZ" not in f.read()
    except FileNotFoundError:
        return False


def main():
    pid = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 0
    if not pid or not alive(pid):
        return 0
    osc.Compositor(port=int(os.environ.get("COV_OSC_PORT", "7000"))).send("quit")
    for _ in range(300):
        if not alive(pid):
            return 0
        time.sleep(0.1)
    print(f"compositor {pid} did not quit in 30 s: its coverage counters are lost", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
