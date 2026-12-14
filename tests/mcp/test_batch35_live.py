# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 35 (docs/commands/ai_freeform.md §6 "第 35 批修补"): the 34F program issues, live in a test instance of DNURBS of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s.

intent thicken with a group grows outward by default (and evenly on a coarse cage), symmetry= and select_parts
mirror="x" about the object's middle, get_object's and the SubD intents' NURBS-form continuity, a groove round a
sharp-cornered box (small and at 40000 mm), check wall on a thin offset shell.

    python3 tests/mcp/test_batch35_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn35-")
sock = os.path.join(tempfile.gettempdir(), "dn35-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started = inst, 0.0, "", None
        self.stop_flag = False
        threading.Thread(target=self.loop, daemon=True).start()

    def rss(self):
        try:
            return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
        except (subprocess.CalledProcessError, ValueError):
            return 0.0

    def loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def mcall(tool, args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        took = time.time() - dog.call_started
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r, took


def call(tool, **args):
    t, err, _ = mcall(tool, args)
    return t, err


def rows(text):
    return [json.loads(line) for line in text.splitlines() if line.startswith("{")]


def scene():
    t, _ = call("get_scene")
    return {o["id"]: o for o in rows(t)}


def obj(i):
    t, _ = call("get_object", id=i)
    r = rows(t)
    return r[0] if r else {}


def show(what, text):
    lines = [l for l in text.splitlines() if not l.strip().startswith("new: id")]
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in lines[:40])))


def new_ids(text):
    return [int(x) for x in re.findall(r"^\s*new: id (\d+)", text, re.M)]


def run(cmd):
    t, err = call("run_command", command=cmd)
    if err:
        print("setup failed:", cmd, t)
    return new_ids(t)


try:
    # ---- 34F issue 4: a group thickened grows outward by default; the layer even on a coarse cage's roof
    sd = run("SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 12000,9000,0 6000")[0]
    t, _ = call("list_faces", id=sd, where={"z": 6000})
    roof = [r["index"] for r in rows(t) if "index" in r]
    check(len(roof) == 9, "the cage's top: 9 faces", t[:300])
    call("name_object", id=sd, faces=roof, name="roof")
    t, err, took = mcall("intent", {"op": "thicken", "id": sd, "group": "roof", "thickness": 400, "symmetry": "x"})
    show("thicken group roof 400 (no side given)", t)
    top = scene().get(sd, {}).get("max", [0, 0, 0])[2]
    check(not err and "outward" in t and 6300 <= top <= 6500, "thicken group: outward by default, the top now at %.0f (%.1f s)" % (top, took), t)
    lay = re.search(r"lies ([0-9.]+) to ([0-9.]+), mean ([0-9.]+)", t)
    check(lay and float(lay.group(1)) >= 300 and float(lay.group(2)) <= 500, "thicken group: the layer %s (was 38 to 582)" % (lay.group(0) if lay else "?"), t)
    check("check continuity (its NURBS form, ToNURBS):" in t, "thicken answers the NURBS form's seams", t)
    check("symmetry across the plane X = 6000" in t and "symmetric" in t, "symmetry=x is about the SubD's own middle, x = 6000", t)
    call("undo")
    t, err, _ = mcall("intent", {"op": "thicken", "id": sd, "group": "roof", "thickness": 400, "side": "in"})
    check(not err and "inward" in t and 5500 < scene()[sd]["max"][2] < 5750, "thicken group side=in presses the roof in (the top now %.0f)" % scene()[sd]["max"][2], t)
    call("undo")

    # ---- 34F issue 6: select_parts mirror="x" about the object's middle
    t, err = call("select_parts", id=sd, kind="faces", where={"normal": [1, 0, 0], "box": {"min": [11000, 3000, 3000], "max": [13000, 6000, 6000]}},
                  mirror="x")
    print("---- select_parts mirror=x\n   | " + t.replace("\n", "\n   | ")[:600])
    check(not err and "1 mirror partners added" in t and "X = 6000" in t and "had none" not in t,
          "select_parts mirror=x: the east face's partner on the west side, across x = 6000 (said)", t)

    # ---- 34A's numbers: get_object's SubD report, crease and subd_from_blocks answers
    o = obj(sd)
    nc = o.get("nurbs_continuity", {})
    check(nc.get("G0") == 0 and nc.get("seams", 0) > 0 and nc.get("worst_angle_degrees", 99) < 2,
          "get_object: nurbs_continuity, no G0 seam (34F: 24 of 84 G0, 7.2 deg)", json.dumps(nc))
    t, err, _ = mcall("intent", {"op": "crease", "id": sd, "where": {"z": 0, "boundary": False}})
    check(not err and "check continuity (its NURBS form, ToNURBS):" in t, "crease answers the NURBS form's seams", t)
    t, err, _ = mcall("intent", {"op": "subd_from_blocks", "blocks": [{"min": [0, 20000, 0], "max": [16000, 26000, 5000]},
                                                                      {"min": [0, 26000, 0], "max": [6000, 34000, 5000]}]})
    show("subd_from_blocks", t)
    check(not err and "check continuity (its NURBS form, ToNURBS):" in t, "subd_from_blocks answers the NURBS form's seams", t)

    # ---- 34F issue 2: a groove round a sharp-cornered box, small and at architecture scale
    for k, w, dpt in [(1, 2, 1), (1000, 300, 150)]:
        bx = run("Box %g,%g,0 %g,%g,0 %g" % (0, 60000 * (k > 1) + 100, 40 * k, 60000 * (k > 1) + 100 + 24 * k, 12 * k))[0]
        y0 = 60000 * (k > 1) + 100
        ring = run("Rectangle 0,%g,%g %g,%g,%g" % (y0, 6 * k, 40 * k, y0 + 24 * k, 6 * k))[0]
        t, err, took = mcall("intent", {"op": "groove", "id": bx, "curve": ring, "width": w, "depth": dpt})
        show("groove round a sharp box x%g" % k, t)
        check(not err and obj(bx).get("closed") and ("width %g" % w) in t and ("depth %g" % dpt) in t and took < 30,
              "groove round a sharp box x%g: closed, width %g, depth %g, %.1f s (was not joined / over 90 s)" % (k, w, dpt, took), t)

    # ---- 34F issue 5: check wall on a thin offset shell
    srf = run("SrfPt 0,-40000,3000 24000,-40000,9000 24000,-16000,3000 0,-16000,9000")[0]
    call("select", ids=[srf])
    shell = run("OffsetSrf Solid=Yes 250")
    shell = [i for i in shell if scene().get(i, {}).get("kind") == "Brep" and i != srf]
    t, err = call("check", ids=shell[:1], checks=["wall"])
    print("---- check wall\n   | " + t[:600])
    wall = re.search(r"thinnest wall ([0-9.]+)", t)
    thick = re.search(r"thickest ([0-9.]+)", t)
    check(not err and wall and thick and 230 <= float(wall.group(1)) <= 251 and float(thick.group(1)) <= 275,
          "check wall on the 250 offset shell: %s, %s (was 160 / 24099)" % (wall.group(0) if wall else "?", thick.group(0) if thick else "?"), t)
finally:
    print("peak memory %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
