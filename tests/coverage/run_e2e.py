#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
"""End-to-end stage of the coverage run.

  on the bench (root):   run_e2e.py --yes --binary <instrumented> --results <dir> [--only c05 c07] [--no-sweep]
  development (no root): run_e2e.py --local --binary <instrumented> --results <dir>   (needs an X server)

On the bench it points cuems-videocomposer.service at the instrumented binary, restarts it before every case so that a
crash loses one case's counters and no more, runs the sweep, and restores the service whatever happens.
Local mode starts the binary on the X11 backend and runs the sweep only; its figures are never counted.
"""
import argparse
import glob
import json
import os
import signal
import subprocess as sp
import sys
import time

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import bench  # noqa: E402
import media  # noqa: E402
import sweep  # noqa: E402

SAFETY = "cuems-coverage-restore"


def counters_newer_than(build_dir, stamp):
    return sum(os.path.getmtime(f) >= stamp for f in glob.glob(build_dir + "/**/*.gcda", recursive=True))


def local(a):
    os.environ["COV_AS"] = ""
    import cases
    log = open(os.path.join(a.results, "compositor-local.log"), "w")
    vc = sp.Popen([a.binary, "--display-backend=x11", "--osc", "7000", "--midi", "-1", "-v"], stdout=log,
                  stderr=sp.STDOUT)
    try:
        for _ in range(120):  # decoder probing can take more than 10 s before MIDI is up
            time.sleep(0.5)
            if vc.poll() is not None or "'cuems-videocomposer'" in cases.sh("aconnect -l"):
                break
        if vc.poll() is not None:
            raise RuntimeError("compositor did not start, see compositor-local.log")
        time.sleep(1)
        mtc = cases.MTC()
        mtc.play()
        sent = sweep.run(cases.send, cases.M, cases.B, ("HDMI-A-1", "HDMI-A-2"))
        mtc.stop()
        cases.send("quit")
        rc = vc.wait(timeout=30)
    finally:
        if vc.poll() is None:
            vc.kill()
    print(f"local sweep: {len(sent)} distinct commands, never sent: {sweep.not_sent(sent)}, compositor exit {rc}")
    return 0 if rc == 0 else 1


def on_bench(a):
    if os.geteuid() != 0 or not a.yes:
        sys.exit("needs root and --yes: it restarts the compositor and rewrites /etc/cuems/display.conf")
    if os.path.exists("/tmp/cuems.show.lock"):
        sys.exit("a project is loaded (/tmp/cuems.show.lock): not running")
    build_dir = os.path.dirname(a.binary)
    if build_dir.startswith(("/home/", "/root/", "/usr/", "/etc/")):
        sys.exit("the service cannot write counters there (ProtectHome/ProtectSystem): build under /var/lib")
    import cases
    for sig in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, lambda *_: (_ for _ in ()).throw(KeyboardInterrupt()))
    selected = a.only or cases.CASES
    if set(selected) - set(cases.CASES):
        sys.exit(f"unknown case; available: {cases.CASES}")
    results, started = [], False
    sp.run(["systemd-run", f"--unit={SAFETY}", "--on-active=3h", f"--setenv=COV_WORK={bench.WORK}",
            "/usr/bin/python3", os.path.join(HERE, "bench.py"), "restore"], check=True)
    try:
        bench.setup(a.binary)
        started = True
        stamp = time.time()
        cases.restart(cases.conf())
        exe = os.readlink(f"/proc/{cases.pid()}/exe")
        if exe != os.path.realpath(a.binary):
            raise RuntimeError(f"the service runs {exe}, not the instrumented binary")
        cases.restart()
        if not counters_newer_than(build_dir, stamp):
            raise RuntimeError("no coverage counters after a restart: check stop.py and the folder permissions")
        for name in selected:
            t = time.time()
            try:
                cases.restart(cases.conf())
                ok, detail = getattr(cases, name)()
                verdict = "pass" if ok else "fail"
            except Exception as e:  # a failed case still counts for coverage; keep going
                verdict, detail = "error", repr(e)
            results.append(dict(case=name, result=verdict, s=round(time.time() - t, 1), detail=detail))
            print(json.dumps(results[-1], default=str), flush=True)
        if not a.no_sweep:
            try:
                cases.restart(cases.conf())
                mtc = cases.MTC()
                mtc.play()
                sent = sweep.run(cases.send, cases.M, cases.B, (cases.O1, cases.O2))
                mtc.stop()
                print(f"sweep: {len(sent)} distinct commands, never sent: {sweep.not_sent(sent)}")
            except Exception as e:  # keep what the cases already wrote
                results.append(dict(case="sweep", result="error", detail=repr(e)))
                print(json.dumps(results[-1]), flush=True)
        sp.run(["systemctl", "stop", bench.UNIT], check=True)  # last flush
    finally:
        with open(os.path.join(a.results, "cases.json"), "w") as f:
            json.dump(results, f, indent=1, default=str)
        if started:
            bench.restore()
        sp.run(["systemctl", "stop", f"{SAFETY}.timer"], check=False)
    bad = [r["case"] for r in results if r["result"] != "pass"]
    print(f"cases run: {len(results)}; not passing (information only, instrumented build): {bad}")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--binary", required=True)
    ap.add_argument("--results", required=True)
    ap.add_argument("--local", action="store_true")
    ap.add_argument("--yes", action="store_true")
    ap.add_argument("--only", nargs="*", help="case names, e.g. c02 c05")
    ap.add_argument("--no-sweep", action="store_true")
    a = ap.parse_args()
    a.binary = os.path.abspath(a.binary)
    os.makedirs(a.results, exist_ok=True)
    media.generate(os.path.join(bench.WORK, "media"))
    os.makedirs(os.path.join(bench.WORK, "snap"), exist_ok=True)
    return local(a) if a.local else on_bench(a)


if __name__ == "__main__":
    sys.exit(main())
