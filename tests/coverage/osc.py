# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
"""Minimal OSC 1.0 encoder and UDP sender (standard library only)."""
import socket
import struct


def _pad(b):
    return b + b"\0" * (4 - len(b) % 4)


def message(address, *args):
    tags, data = ",", b""
    for a in args:
        if isinstance(a, bool):
            a = int(a)
        if isinstance(a, int):
            tags += "i"
            data += struct.pack(">i", a)
        elif isinstance(a, float):
            tags += "f"
            data += struct.pack(">f", a)
        else:
            tags += "s"
            data += _pad(str(a).encode())
    return _pad(address.encode()) + _pad(tags.encode()) + data


class Compositor:
    """Sends /videocomposer/... commands. There are no replies: UDP can drop without notice."""

    def __init__(self, host="127.0.0.1", port=7000, dry_run=False):
        self.addr, self.dry_run, self.sent = (host, port), dry_run, []
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    def send(self, command, *args):
        self.sent.append([command, list(args)])
        if self.dry_run:
            print("OSC", command, *args)
        else:
            self.sock.sendto(message("/videocomposer/" + command, *args), self.addr)
