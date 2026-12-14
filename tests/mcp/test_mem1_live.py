# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card MEM1 (docs/commands/batch59_curved_architecture.md, MEM1 内存不释放): memory given back after large buildings are
deleted. Through MCP as an AI client does it: twisted towers (59A's mass, 59C's BuildingFromMass) built, all deleted,
the undo history cleared, several rounds; read after each step: the resident size, and through the control channel's
`memory` the footprint, malloc's bytes in use and what each cache holds. A leak grows round after round; a cache that
never shrinks stays at a high plateau. Checked on malloc's bytes in use: macOS leaves freed pages resident. A test
instance of its own (socket /tmp/sfmem1.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never
touched); a watchdog stops it above --limit MB resident (2500), when one call takes more than --call-limit s (240) or
after 90 s without a call.

    python3 tests/mcp/test_mem1_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [--rounds 3] [--towers 2]
                                        [--heap] [--vmmap] [--twelve] [--hold] [--limit 2500]
--heap / --vmmap: also macOS `heap` / `vmmap --summary` of the instance (its own pid) after each clear.
--twelve: then twelve buildings in one scene, the peak noted. --hold: DNURBS_MEM1_HOLD=1, the caches as before MEM1.
"""
import argparse
import json
import os
import re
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
ap.add_argument("--rounds", type=int, default=3)
ap.add_argument("--towers", type=int, default=2)
ap.add_argument("--heap", action="store_true")
ap.add_argument("--vmmap", action="store_true", help="macOS vmmap --summary of the instance after each clear (saved in scratch)")
ap.add_argument("--twelve", action="store_true")
ap.add_argument("--limit", type=int, default=2500)
ap.add_argument("--call-limit", type=int, default=240, help="seconds one call may take (a tower takes ~30 s on a quiet Mac)")
ap.add_argument("--no-check", action="store_true", help="measure only")
ap.add_argument("--scratch", default=None)
ap.add_argument("--hold", action="store_true", help="measuring only: DNURBS_MEM1_HOLD=1, the caches kept as before card MEM1")
args = ap.parse_args()
app = args.app or evallib.default_app()
scratch = args.scratch or tempfile.mkdtemp(prefix="sfmem1-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/sfmem1.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = args.limit, args.call_limit, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after IDLE_S without a call."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        self.last = time.time()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            mb = rss()
            self.peak = max(self.peak, mb)
            now = time.time()
            over = self.call_started and now - self.call_started > LIMIT_S
            idle = not self.call_started and now - self.last > IDLE_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
                print("watchdog: stopping the instance (%.0f MB, over=%s, idle=%s)" % (mb, bool(over), bool(idle)))
                self.inst.proc.kill()
            time.sleep(0.25)


if args.hold:
    os.environ["DNURBS_MEM1_HOLD"] = "1"
inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()


def rss():
    try:
        return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(inst.proc.pid)]).strip() or 0) / 1024.0
    except (subprocess.CalledProcessError, ValueError, AttributeError):
        return 0.0


def vmmap_rows(tag):
    """Physical footprint, the malloc zones' allocated / dirty bytes and the GPU regions from `vmmap --summary`."""
    try:
        out = subprocess.run(["vmmap", "--summary", str(inst.proc.pid)], capture_output=True, text=True, timeout=180).stdout
    except (subprocess.TimeoutExpired, OSError):
        return ""
    with open(os.path.join(scratch, "vmmap_%s.txt" % tag.replace(" ", "_").replace(":", "")), "w") as f:
        f.write(out)
    keep = []
    for line in out.splitlines():
        if line.startswith(("Physical footprint:", "IOAccelerator", "IOSurface", "MALLOC_LARGE ", "MALLOC_SMALL ", "MALLOC_TINY ",
                            "MALLOC_NANO ", "MALLOC_MEDIUM ", "DefaultMallocZone", "TOTAL, minus", "VM_ALLOCATE ", "Memory Tag")):
            keep.append("       " + line.rstrip())
    return "\n".join(keep)


def heap_mb():
    """The bytes the app's malloc zones hold in live blocks (macOS `heap`, on this test's own pid)."""
    try:
        out = subprocess.run(["heap", "-s", str(inst.proc.pid)], capture_output=True, text=True, timeout=120).stdout
    except (subprocess.TimeoutExpired, OSError):
        return None
    tot = re.search(r"All zones:.*?(\d+) bytes", out)
    if tot:
        return int(tot.group(1)) / 1048576.0
    return None


dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **a):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": a}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    res = r.get("result", {})
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]


def run(line):
    return call("run_command", command=line)


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def caches():
    r = evallib.ask(sock, {"cmd": "memory"}, timeout=60)
    dog.last = time.time()
    return r if r.get("ok") else {}


def tower(x, y=0):
    run("Rectangle %d,%d,0 %d,%d,0" % (x, y, x + 26000, y + 26000))
    fp = objects()[-1]["id"]
    call("select", ids=[fp])
    run("MassForm Ops=round=3000;twist=90;taper=0.8 Height=60000 StoreyHeight=3750 DeleteInput=Yes")
    mid = objects()[-1]["id"]
    call("select", ids=[mid])
    t0 = time.time()
    t = run("BuildingFromMass Structure=None Floors=No")
    print("     tower at %d,%d: %.0f s" % (x, y, time.time() - t0))
    return "storeys" in t, t


rows = []


def delete_all(say=False):
    """Everything (the towers are built with Floors=No: 51A's floors go on a layer that is off, which SelAll leaves)."""
    run("Show")
    run("SelAll")
    run("Delete")
    left = len(objects())
    if say:
        c = caches()
        print("       %-22s rss %5.0f  footprint %5.0f  malloc %5.0f MB  objects %d" % (
            "deleted", rss(), c.get("footprint_mb", 0), c.get("malloc_in_use_mb", 0), left))
    if left:
        print("     %d objects left after deleting" % left)
    return left


def note(what):
    time.sleep(1.5)  # a frame or two drawn, the live rebuild timer quiet
    c = caches()
    row = {"step": what, "rss": rss(), "objects": len(objects())}
    if args.heap and what.startswith(("cleared", "start")):
        row["heap"] = heap_mb()
    if c:
        row["caches"] = c.get("caches", {})
        row["footprint"] = c.get("footprint_mb", 0)
        row["malloc"] = c.get("malloc_in_use_mb", 0)
        row["undo"] = c.get("undo", {})
    if args.vmmap and what.startswith(("cleared", "start", "twelve")):
        print(vmmap_rows(what))
    rows.append(row)
    extra = ("  heap %.0f MB" % row["heap"]) if row.get("heap") else ""
    held = sum(v.get("bytes", 0) for v in row.get("caches", {}).values() if isinstance(v, dict)) / 1048576.0
    print("     %-24s rss %5.0f  footprint %5.0f  malloc in use %5.0f MB  objects %5d  caches %6.1f MB%s"
          % (what, row["rss"], row.get("footprint", 0), row.get("malloc", 0), row["objects"], held, extra))
    return row


try:
    run("Shaded")
    run("MaxViewport")
    start = note("start")
    after = []
    for r in range(args.rounds):
        for k in range(args.towers):
            ok, t = tower(k * 40000)
            if r == 0:
                check(ok, "round 1: tower %d built" % (k + 1), t)
        run("ZoomExtents")
        note("round %d: built" % (r + 1))
        delete_all()
        note("round %d: deleted" % (r + 1))
        t = run("ClearUndo Yes")
        if r == 0:
            check("cleared" in t, "ClearUndo Yes clears the history at once", t)
        after.append(note("cleared %d" % (r + 1)))
    if args.rounds >= 2:
        # The resident size (ps rss) hardly says: macOS leaves freed pages resident, marked reusable, until it needs them.
        # The malloc bytes in use (what the program holds) and the physical footprint (Activity Monitor's Memory) do.
        for key in ("malloc", "footprint", "rss"):
            if key not in after[-1]:
                continue
            grow = (after[-1][key] - after[0][key]) / max(1, len(after) - 1)
            print("     %s: growth per round after clearing %.0f MB; above the start %.0f MB" % (key, grow, after[-1][key] - start[key]))
        if not args.no_check and "malloc" in after[-1]:
            grow = (after[-1]["malloc"] - after[0]["malloc"]) / max(1, len(after) - 1)
            plateau = after[-1]["malloc"] - start["malloc"]
            # Generous: two towers hold ~150 MB while they are in the scene.
            check(grow < 20, "no growth round after round (%.0f MB of malloc a round)" % grow)
            check(plateau < 60, "memory given back after delete + ClearUndo (%.0f MB of malloc above the start)" % plateau)
            held = sum(v.get("bytes", 0) for v in after[-1].get("caches", {}).values() if isinstance(v, dict))
            check(held < 8 << 20, "the caches hold nothing of the deleted buildings (%.1f MB)" % (held / 1048576.0),
                  json.dumps(after[-1].get("caches", {}))[:1500])
    if args.twelve:
        dog.peak = 0
        for k in range(12):
            ok, t = tower((k % 4) * 40000, (k // 4) * 40000)
            if not ok:
                print("     twelve: tower %d: %s" % (k + 1, t[:200]))
        run("ZoomExtents")
        note("twelve built")
        print("     twelve buildings: peak %.0f MB resident" % dog.peak)
        delete_all(say=True)
        run("ClearUndo Yes")
        note("twelve cleared")
    with open(os.path.join(scratch, "mem1_rows.json"), "w") as f:
        json.dump(rows, f, indent=1)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
