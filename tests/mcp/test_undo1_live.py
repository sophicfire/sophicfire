# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card UNDO1 (docs/commands/batch59_curved_architecture.md, UNDO1 撤销内存上限): the undo history's memory cap, live.
A test instance of its own (socket /tmp/sfundo1.sock, scratch settings with Settings > General's undo memory limit set
small, scratch Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB resident
or after 90 s without a call. Rounds of dense mesh spheres made and deleted: once undo would keep more than the cap, the
delete's answer says the oldest steps were dropped; `memory` and get_state report the cap and the history's bytes, and
malloc's bytes in use stop growing with the rounds.

    python3 tests/mcp/test_undo1_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [--cap 40] [--rounds 6]
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("app", nargs="?", default=None)
ap.add_argument("--cap", type=int, default=25, help="the undo memory limit set in the settings, MB")
ap.add_argument("--rounds", type=int, default=6)
ap.add_argument("--count", type=int, default=2, help="mesh spheres made each round")
ap.add_argument("--faces", type=int, default=150, help="each mesh sphere's faces up and down (twice as many around)")
ap.add_argument("--scratch", default=None)
args = ap.parse_args()
app = args.app or evallib.default_app()
scratch = args.scratch or tempfile.mkdtemp(prefix="sfundo1-")
sock = "/tmp/sfundo1.sock"
failed = 0
LIMIT_MB, IDLE_S = 1500, 90

# Settings > General's limit, written before the start (the tier is added by evallib).
ini = os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini")
os.makedirs(os.path.dirname(ini), exist_ok=True)
with open(ini, "w", encoding="utf-8") as f:
    f.write("[%%General]\nUndoMemoryMB=%d\n" % args.cap)  # QSettings keeps General/... under [%General]


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()


def rss():
    try:
        return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(inst.proc.pid)]).strip() or 0) / 1024.0
    except (subprocess.CalledProcessError, ValueError, AttributeError):
        return 0.0


class Watchdog:
    def __init__(self):
        self.peak, self.last, self.busy, self.stop_flag = 0.0, time.time(), False, False
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            mb = rss()
            self.peak = max(self.peak, mb)
            idle = not self.busy and time.time() - self.last > IDLE_S
            if (mb > LIMIT_MB or idle) and inst.proc and inst.proc.poll() is None:
                print("watchdog: stopping the instance (%.0f MB, idle=%s)" % (mb, idle))
                inst.proc.kill()
            time.sleep(0.25)


dog = Watchdog()
m = evallib.Mcp(app, sock, scratch)


def call(tool, **a):
    dog.busy = True
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": a}, timeout=240)
    finally:
        dog.busy, dog.last = False, time.time()
    res = r.get("result", {})
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]


def run(line):
    return call("run_command", command=line)


def memory():
    r = evallib.ask(sock, {"cmd": "memory", "release": True}, timeout=60)
    dog.last = time.time()
    return r if r.get("ok") else {}


rows = []
try:
    state = json.loads(call("get_state"))
    check(state.get("undo", {}).get("cap_mb") == args.cap, "get_state reports the cap from the settings (%s)" % state.get("undo"), state)
    start = memory()
    print("     start: malloc in use %.0f MB, rss %.0f MB" % (start.get("malloc_in_use_mb", 0), rss()))
    dropped_said = []
    n = args.count
    for r in range(args.rounds):
        for k in range(n):
            t = run("MeshSphere VerticalFaces=%d AroundFaces=%d %d,0,0 400" % (args.faces, 2 * args.faces, k * 1000))
        made = len(evallib.ask(sock, {"cmd": "scene"}).get("objects", []))
        run("SelAll")
        t = run("Delete")
        said = [l for l in t.splitlines() if "oldest step" in l or "最早" in l]
        dropped_said += said
        time.sleep(1.6)  # MEM1's sweep a moment after the change
        mem = memory()
        u = mem.get("undo", {})
        row = {"round": r + 1, "objects": made, "undo_mb": u.get("mb", 0), "undo_steps": u.get("steps"), "dropped": u.get("dropped_steps"),
               "malloc": mem.get("malloc_in_use_mb", 0), "rss": rss(), "said": said}
        rows.append(row)
        print("     round %d: %d objects deleted; undo %.1f MB in %s steps (%s dropped so far); malloc %.0f MB; rss %.0f MB%s"
              % (r + 1, made, row["undo_mb"], row["undo_steps"], row["dropped"], row["malloc"], row["rss"],
                 ("; said: " + said[0]) if said else ""))
        if r == 0:
            check(made == n, "round 1: the block made (%d objects)" % made, t)
    last = rows[-1]
    check(bool(dropped_said), "a delete's answer says the oldest steps were dropped", json.dumps(rows)[:1500])
    check(last["dropped"] and last["dropped"] > 0, "memory reports steps dropped (%s)" % last["dropped"])
    check(last["undo_mb"] <= args.cap + 0.5, "undo keeps no more than the cap (%.1f MB <= %d MB)" % (last["undo_mb"], args.cap))
    check(max(rw["undo_mb"] for rw in rows) <= args.cap + 0.5, "never over the cap after a step")
    grow = (rows[-1]["malloc"] - rows[1]["malloc"]) / max(1, len(rows) - 2)
    check(grow < 10, "malloc in use stops growing with the rounds (%.1f MB a round after round 2)" % grow)
    # The kept steps still undo: the last delete taken back brings the block again.
    t = call("undo")
    back = len(evallib.ask(sock, {"cmd": "scene"}).get("objects", []))
    check(back == last["objects"], "undo after dropping brings the last block back (%d objects)" % back, t)
    state = json.loads(call("get_state"))
    print("     get_state undo: %s" % state.get("undo"))
    with open(os.path.join(scratch, "undo1_rows.json"), "w") as f:
        json.dump(rows, f, indent=1)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB resident" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
