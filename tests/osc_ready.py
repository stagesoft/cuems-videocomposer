#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>

"""Wait until the videocomposer listens for OSC.

OSC runs over UDP: a message sent before the port is open is lost without any
error, and how long the videocomposer takes to start depends on the machine.
"""

import time


def udp_port_open(port):
    """True if some process on this machine has the UDP port open."""
    for table in ("/proc/net/udp", "/proc/net/udp6"):
        try:
            with open(table) as f:
                next(f)  # header
                for line in f:
                    if int(line.split()[1].rsplit(":", 1)[1], 16) == port:
                        return True
        except (OSError, StopIteration):
            pass
    return False


def wait_for_osc(process, port, timeout=60):
    """Wait for `process` to open the OSC port. False if it exits or on timeout."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        if process.poll() is not None:
            print(f"ERROR: videocomposer exited with code {process.returncode}")
            return False
        if udp_port_open(port):
            return True
        time.sleep(0.2)
    print(f"ERROR: videocomposer did not open OSC port {port} in {timeout} s")
    return False
