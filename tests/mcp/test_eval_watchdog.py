#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 75D: the scoring harness's watchdog (tools/eval/comp_tasks.py, used by the form, style, live, cloth, music and
curved task runners) leaves alone an instance a harness still holds: handed in (--hold) or being judged (check() sets
"judging"); an instance nobody holds is still stopped when idle. Before, 49F lost a task to the idle stop between the
AI's last call and the judge. A `sleep` stands in for the instance; nothing is started but it and the watchdog, both
stopped by PID."""
import json
import os
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import comp_tasks as ct  # noqa: E402
import batch71_tasks  # noqa: E402,F401  (patches ct.WATCHDOG: its one-call limit must still apply on top)

failed = 0


def check(cond, what):
    global failed
    print(("PASS " if cond else "FAIL ") + what)
    failed += 0 if cond else 1


def alive(proc):
    return proc.poll() is None


def run_case(state, idle_s, watch_s, watchdog_src):
    """Starts a stand-in instance and the watchdog; returns whether the stand-in still lives after watch_s seconds."""
    scratch = tempfile.mkdtemp(prefix="sf75d-wd-")
    path, log = os.path.join(scratch, "state.json"), os.path.join(scratch, "watchdog.log")
    victim = subprocess.Popen(["sleep", "60"])
    with open(path, "w") as f:
        json.dump(state, f)
    wd = subprocess.Popen([sys.executable, "-c", watchdog_src, str(victim.pid), "100000", "600", str(idle_s), path, log],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(int(watch_s * 10)):  # a bounded wait
            if not alive(victim):
                break
            time.sleep(0.1)
        return alive(victim)
    finally:
        for p in (victim, wd):
            try:
                os.kill(p.pid, signal.SIGKILL)
            except OSError:
                pass
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                pass


def main():
    old = time.time() - 300  # the last call 5 minutes ago: idle by any measure
    src = ct.WATCHDOG
    check('st.get("hold") or st.get("judging")' in src, "the watchdog knows held and judged instances")
    check("one call over" in src, "batch71's one-call limit is still patched in")
    check(not run_case({"started": old, "calls": []}, 2, 4, src), "an idle instance nobody holds is stopped")
    check(run_case({"started": old, "calls": [], "hold": True}, 2, 4, src), "a held instance is not stopped for idling")
    check(run_case({"started": old, "calls": [], "judging": time.time()}, 2, 4, src), "an instance being judged is not stopped")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
