#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
"""Point the installed cuems-videocomposer.service at an instrumented binary, and put it back.

The drop-in lives in /run (gone after a reboot); /etc/cuems/display.conf is backed up and restored; the installed
package is not touched.  Usage as root: bench.py restore
"""
import os
import shutil
import subprocess as sp
import sys
import time

WORK = os.environ.get("COV_WORK", "/var/lib/cuems-coverage")
HERE = os.path.dirname(os.path.abspath(__file__))
UNIT = "cuems-videocomposer"
INSTALLED = "/usr/bin/cuems-videocomposer"
DROPDIR = f"/run/systemd/system/{UNIT}.service.d"
DROPIN = f"{DROPDIR}/zz-coverage.conf"
DISPLAY_CONF = "/etc/cuems/display.conf"
BACKUP = f"{WORK}/backup/display.conf"


def run(*cmd, check=True):
    return sp.run(cmd, check=check, capture_output=True, text=True).stdout


def exec_start():
    """The unit's effective ExecStart line, so that operator and latency flags are kept."""
    lines = [l.strip()[len("ExecStart="):] for l in run("systemctl", "cat", UNIT).splitlines()
             if l.strip().startswith("ExecStart=")]
    lines = [l for l in lines if l]
    if not lines or INSTALLED not in lines[-1]:
        raise RuntimeError(f"unexpected ExecStart, not touching the service: {lines}")
    return lines[-1]


def setup(binary):
    if os.path.exists(DROPIN) or os.path.exists(BACKUP):
        raise RuntimeError("an earlier run was not restored: run 'bench.py restore' first")
    start = exec_start().replace(INSTALLED, binary)
    os.makedirs(os.path.dirname(BACKUP), exist_ok=True)
    shutil.copy2(DISPLAY_CONF, BACKUP)
    snap = f"{WORK}/snap"
    os.makedirs(snap, exist_ok=True)
    shutil.chown(snap, "cuems", "cuems")
    os.makedirs(DROPDIR, exist_ok=True)
    with open(DROPIN, "w") as f:
        f.write("[Unit]\nStartLimitIntervalSec=0\n\n"  # one restart per case
                "[Service]\n"
                "ExecStart=\n"
                f"ExecStart={start}\n"
                f"ExecStop=/usr/bin/python3 {HERE}/stop.py $MAINPID\n"
                "TimeoutStopSec=60\n"
                "Environment=LD_LIBRARY_PATH=/usr/lib/cuems-videocomposer\n"
                f"Environment=VIDEOCOMPOSER_SNAPSHOT_DIR={snap}\n"
                "Environment=VIDEOCOMPOSER_CADENCE_STATS=1\n"
                f"ReadWritePaths={os.path.dirname(binary)} {WORK}\n")
    run("systemctl", "daemon-reload")


def restore():
    if not os.path.exists(DROPIN) and not os.path.exists(BACKUP):
        print("nothing to restore")
        return
    if os.path.exists(DROPIN):
        run("systemctl", "stop", UNIT, check=False)  # through ExecStop, so the last counters are written
        os.remove(DROPIN)
    run("systemctl", "daemon-reload")
    if os.path.exists(BACKUP):
        shutil.copy2(BACKUP, DISPLAY_CONF)
        os.replace(BACKUP, f"{BACKUP}.restored-{int(time.time())}")
    run("systemctl", "restart", UNIT)
    print(f"restored: {UNIT} {run('systemctl', 'is-active', UNIT, check=False).strip()}, ExecStart={exec_start()}")


if __name__ == "__main__":
    if sys.argv[1:] != ["restore"] or os.geteuid() != 0:
        sys.exit("usage (as root): bench.py restore")
    restore()
