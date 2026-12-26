# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 34D (docs/commands/ai_freeform.md, 硬表面): MCP's intent tool, the hard-surface ops, in a test instance of DNURBS
of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s.

Acceptance row 6 (a parting line on a surface: the groove's width and depth right, its lips rounded), the parting line
round a rounded block over 8 faces, recess (drafted, rim chamfered), boolean with fillet= (union and difference, G2
blend), fillet_chain round a face and a variable radius, mirror_feature (a boss with its hole, check symmetry),
round_corners G2; the 33E gaps again (BlendEdge on a ring of edges round a face, three at a corner, OffsetSrf
Solid=Yes on a free-form surface); dry_run, one undo step, a failure takes everything back, unknown arguments refused,
and every op's example from describe_tool intent (as dry runs on a model made for them).

    python3 tests/mcp/test_intent_hard.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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
scratch = tempfile.mkdtemp(prefix="dn34d-")
sock = os.path.join(tempfile.gettempdir(), "dn34d-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
HARD = {"groove", "recess", "boolean", "fillet_chain", "mirror_feature", "round_corners"}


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


def number_after(text, label):
    mt = re.search(re.escape(label) + r"\s*([-+0-9.eE]+)", text)
    return float(mt.group(1)) if mt else None


def face_facing(i, n, z=None):
    t, _ = call("list_faces", id=i)
    for f in rows(t):
        nn = f.get("normal")
        if nn and all(abs(a - b) < 1e-6 for a, b in zip(nn, n)) and f.get("type") == "plane":
            c = f.get("center") or f.get("centre") or f.get("where")
            if z is None or (c and abs(c[2] - z) < 1e-6):
                return f["index"]
    return None


def top_edges(i, z):
    t, _ = call("list_edges", id=i)
    out = []
    for e in rows(t):
        a, b = e.get("start"), e.get("end")
        if a and b and abs(a[2] - z) < 1e-6 and abs(b[2] - z) < 1e-6:
            out.append(e["index"])
    return out


def box(x0, y0, z0, x1, y1, h):
    return run("Box %g,%g,%g %g,%g,%g %g" % (x0, y0, z0, x1, y1, z0, h))[0]


try:
    # ---- the tool lists the ops, with words and instructions
    t, err = call("describe_tool", name="intent", full=True)
    d = json.loads(t) if not err else {}
    ops = {o["op"]: o for o in d.get("ops", [])}
    check(set(ops) >= HARD, "describe_tool intent lists the six hard-surface ops", ", ".join(sorted(ops)))
    check("op=groove" in m.instructions and "op=fillet_chain" in m.instructions, "the instructions tell about the hard-surface ops")

    # ---- row 6: a parting line on a surface: the groove's width and depth, its lips rounded
    b1 = box(0, 0, 0, 20, 10, 10)
    l1 = run("Line 4,5,10 16,5,10")[0]
    snap = scene()
    t, err, took = mcall("intent", {"op": "groove", "id": b1, "curve": l1, "width": 2, "depth": 1, "finish": "fillet", "finish_size": 0.3,
                                    "floor_radius": 0.2, "dry_run": True})
    check(not err and t.startswith("dry run") and scene() == snap, "groove dry run: the model unchanged", t)
    v0 = obj(b1).get("volume", 0)
    t, err, took = mcall("intent", {"op": "groove", "id": b1, "curve": l1, "width": 2, "depth": 1, "finish": "fillet", "finish_size": 0.3,
                                    "floor_radius": 0.2})
    show("groove (row 6)", t)
    o = obj(b1)
    check(not err and o.get("closed") and "width 2" in t and "depth 1" in t, "row 6: groove width 2, depth 1 measured, closed (%.1f s)" % took, t)
    check("Lips: 4 edges filleted 0.3" in t and "smallest radius 0.2" in t and " G1" in t and "OCCT" in t,
          "row 6: the lips rounded by OCCT, the smallest radius and the seams' G1 reported", t)
    check("intent groove done" in t and "one undo step" in t, "groove: one undo step", t)
    call("undo")
    check(abs(obj(b1).get("volume", 0) - v0) < 1e-6, "groove: one undo takes it all back")

    # ---- the parting line round a rounded block: one closed groove over 8 faces
    rect = run("Rectangle 30,0,0 50,20,0")[0]
    call("select", ids=[rect])
    run("FilletCorners Continuity=Arc 2")
    call("select", ids=[rect])
    blk = run("ExtrudeCrv Solid=Yes DeleteInput=Yes 10")[0]
    ring = run("Rectangle 30,0,5 50,20,5")[0]
    call("select", ids=[ring])
    run("FilletCorners Continuity=Arc 2")
    t, err, took = mcall("intent", {"op": "groove", "id": blk, "curve": ring, "width": 1, "depth": 0.5, "finish": "fillet", "finish_size": 0.15})
    show("groove round the block", t)
    check(not err and "over 8 faces" in t and "width 1" in t and obj(blk).get("closed"), "parting line: one groove round 8 faces, width 1 (%.1f s)" % took, t)
    r015 = number_after(t, "smallest radius")  # batch 35: the flat-ring groove's lips read 0.1499 .. 0.15
    check(r015 is not None and abs(r015 - 0.15) < 0.001, "parting line: its lips rounded 0.15 (measured %s)" % r015, t)

    # ---- recess: pressed in, drafted, the rim chamfered
    b2 = box(0, 30, 0, 20, 40, 10)
    top = face_facing(b2, [0, 0, 1])
    t, err, took = mcall("intent", {"op": "recess", "id": b2, "face": top, "depth": 2, "margin": 3, "draft": 5, "finish": "chamfer", "finish_size": 0.5})
    show("recess", t)
    check(not err and "depth measured 2" in t and obj(b2).get("closed"), "recess: depth 2 measured, closed", t)
    check("Rim: 4 edges chamfered 0.5" in t, "recess: the rim chamfered", t)
    # a pad raised inside a circle
    b2b = box(0, 50, 0, 20, 60, 10)
    circ = run("Circle 10,55,10 3")[0]
    top = face_facing(b2b, [0, 0, 1])
    t, err, _ = mcall("intent", {"op": "recess", "id": b2b, "face": top, "curve": circ, "depth": -1.5})
    check(not err and "Pad raised 1.5" in t and "depth measured -1.5" in t, "recess depth<0: a round pad raised 1.5", t)

    # ---- boolean with fillet: union (a box boss on a plate), difference (a round pocket, blended G2)
    p1, bb = box(0, 80, 0, 30, 100, 4), box(10, 85, 2, 20, 95, 8)
    t, err, took = mcall("intent", {"op": "boolean", "kind": "union", "ids": [p1, bb], "fillet": 1})
    show("boolean union fillet=1", t)
    check(not err and "Seams: 4 edges filleted 1" in t and "smallest radius 1" in t, "boolean union: the 4 seams filleted 1 in the same step", t)
    p2 = box(40, 80, 0, 70, 100, 4)
    cy = run("Cylinder 55,90,2 4 8")[0]
    t, err, took = mcall("intent", {"op": "boolean", "kind": "difference", "ids": [p2], "cutters": [cy], "fillet": 0.5, "finish": "blend"})
    show("boolean difference blend", t)
    check(not err and "blended 0.5" in t and " 0 G2," not in t, "boolean difference: the pocket's rim blended G2", t)
    p3, b3 = box(0, 120, 0, 30, 140, 4), box(10, 125, 2, 20, 135, 8)
    snap = scene()
    t, err, _ = mcall("intent", {"op": "boolean", "kind": "union", "ids": [p3, b3], "fillet": 50})
    check(err and "Nothing was changed" in t and scene() == snap, "boolean with too big a fillet: refused, the model as it was", t)

    # ---- fillet_chain: the edges round a face; a radius running along an edge
    b4 = box(0, 160, 0, 20, 170, 10)
    top = face_facing(b4, [0, 0, 1])
    t, err, _ = mcall("intent", {"op": "fillet_chain", "id": b4, "face": top, "radius": 1})
    show("fillet_chain face", t)
    check(not err and "4 edges (the edges round face" in t and "60 long" in t and "smallest radius 1" in t, "fillet_chain: 4 edges round the top, 60 long, radius 1", t)
    b5 = box(30, 160, 0, 50, 170, 10)
    e = top_edges(b5, 10)
    t, err, _ = mcall("intent", {"op": "fillet_chain", "id": b5, "edge": e[0], "radius": 1, "end_radius": 3})
    show("fillet_chain variable", t)
    check(not err and "from 1 to 3" in t and "Kernel: OCCT" in t, "fillet_chain: a radius from 1 to 3 along the edge (OCCT)", t)

    # ---- mirror_feature: a boss with the hole through it, across the plate's middle
    plate, boss = box(0, 200, 0, 40, 220, 4), box(5, 207, 4, 11, 213, 6)
    call("select", ids=[plate, boss])
    part = run("BooleanUnion")[0]
    drill = run("Cylinder 8,210,-1 1 12")[0]
    call("select", ids=[part])
    call("run_command", command="BooleanDifference")
    call("select", ids=[drill])
    t, _ = call("send_input", key="Enter")
    part = [i for i in new_ids(t)][0] if new_ids(t) else part
    t, _ = call("list_features", id=part)
    feats = rows(t)
    boss_i = [f["index"] for f in feats if f.get("type") == "boss"]
    hole_i = [f["index"] for f in feats if f.get("type") == "hole"]
    check(boss_i and hole_i, "the part has a boss and a hole (list_features)", t[:600])
    v0 = obj(part).get("volume", 0)
    t, err, took = mcall("intent", {"op": "mirror_feature", "id": part, "feature": boss_i[:1] + hole_i[:1], "plane": "x"})
    show("mirror_feature", t)
    v1 = obj(part).get("volume", 0)
    want = v0 + (6 * 6 * 6 - 3.14159265 * 6) - 3.14159265 * 4
    check(not err and abs(v1 - want) < 0.3, "mirror_feature: the boss and its hole put again across x (volume %.3f -> %.3f, wanted %.3f)" % (v0, v1, want), t)
    check("check symmetry: PASS" in t, "mirror_feature: check symmetry passes across x", t)
    t, _ = call("list_features", id=part)
    check(len([f for f in rows(t) if f.get("type") == "boss"]) == 2 and len([f for f in rows(t) if f.get("type") == "hole"]) == 2,
          "mirror_feature: two bosses and two holes now", t[:800])

    # ---- round_corners G2 (33E gap 10)
    r = run("Rectangle 100,0,0 140,20,0")[0]
    t, err, _ = mcall("intent", {"op": "round_corners", "id": r, "radius": 4})
    show("round_corners", t)
    check(not err and "Curvature-continuous (G2)" in t and "tightest bend" in t, "round_corners: G2 corners, the tightest bend said", t)

    # ---- 33E gap 3: BlendEdge on a ring of edges round a face; a failing BlendEdge ends
    b6 = box(0, 250, 0, 20, 260, 10)
    ring_e = top_edges(b6, 10)
    call("select_parts", id=b6, edges=ring_e)
    t, err = call("run_command", command="BlendEdge Distance=1.5")
    t2, _ = call("send_input", key="Enter")
    t3, _ = call("send_input", key="Enter")
    o = obj(b6)
    check(o.get("closed") and o.get("faces", 0) == 10 and "4 edges blended" in t + t2 and "1 object blended" in t2 + t3, "gap 3: BlendEdge on the 4 edges round the top: done, closed, 10 faces", t2 + "\n" + t3)
    b7 = box(30, 250, 0, 50, 260, 10)
    t, _ = call("list_edges", id=b7)
    corner = [e["index"] for e in rows(t) if any(abs(p[0] - 50) < 1e-6 and abs(p[1] - 250) < 1e-6 and abs(p[2] - 10) < 1e-6 for p in (e["start"], e["end"]))]
    call("select_parts", id=b7, edges=corner)
    call("run_command", command="BlendEdge Distance=1")
    t, _ = call("send_input", key="Enter")
    t2, _ = call("send_input", key="Enter")
    o7 = obj(b7)
    check(len(corner) == 3 and "1 object blended" in t + t2 and o7.get("closed") and o7.get("faces", 0) == 10,
          "gap 3 / card 39C1: three blended edges at a corner: a corner patch, closed, 10 faces", t + "\n" + t2)
    # (A failing BlendEdge ending the command is checked in the core test hard_8 since card 39C1: the three edges at a
    # corner used here were its failing case and are now blended.)

    # ---- 33E gap 6: OffsetSrf Solid=Yes on a free-form surface (a lofted canopy, 18 m in mm)
    c1 = run("InterpCrv 0,300000,4000 6000,301500,4600 12000,300000,4200 18000,298500,4800 Enter")[0]
    c2 = run("InterpCrv 0,303500,4600 6000,305000,5400 12000,303500,4900 18000,302000,5600 Enter")[0]
    c3 = run("InterpCrv 0,307000,4000 6000,308500,4600 12000,307000,4200 18000,305500,4800 Enter")[0]
    call("select", ids=[c1, c2, c3])
    call("run_command", command="Loft")
    t, _ = call("send_input", key="Enter")
    canopy = new_ids(t)[0]
    call("select", ids=[canopy])
    t, err, took = mcall("run_command", {"command": "OffsetSrf Solid=Yes DeleteInput=No 250"})
    made = new_ids(t)
    check(not err and made and obj(made[0]).get("closed"), "gap 6: OffsetSrf Solid=Yes 250 on the free-form canopy: a closed solid (%.1f s)" % took, t)

    # ---- failures and arguments
    snap = scene()
    t, err, _ = mcall("intent", {"op": "groove", "id": b2, "curve": l1, "width": 2, "depth": 1})
    check(err and scene() == snap, "groove with a curve off the solid: fails, the model as it was", t)
    t, err, _ = mcall("intent", {"op": "recess", "id": b2, "face": 0, "depth": 1, "bogus": 1})
    check(err and "does not know" in t, "an argument the op does not know is refused", t)

    # ---- every op's example from describe_tool intent (dry runs), on a model made for them
    m.close()
    inst.stop()
    dog.stop_flag = True
    shutil.rmtree(scratch, ignore_errors=True)
    scratch = tempfile.mkdtemp(prefix="dn34d-")
    inst = evallib.Instance(app, sock, scratch).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, scratch)
    model = [
        "Box 0,0,0 20,10,0 10",                 # 1 a box (its top is face 1)
        "Line 4,5,10 16,5,10",                  # 2 a curve on its top
        "Rectangle 30,0,0 70,20,0",             # 3 a curve with corners
        "Box 5,2,8 15,8,8 6",                   # 4 a box overlapping 1
    ]
    for line in model:
        run(line)
    check(face_facing(1, [0, 0, 1]) == 1, "examples model: the box top is face 1")
    # 5: a plate with a boss and the hole through it (features 0 and 1)
    plate, boss = box(0, 50, 0, 40, 70, 4), box(5, 57, 4, 11, 63, 6)
    call("select", ids=[plate, boss])
    part = run("BooleanUnion")[0]
    drill = run("Cylinder 8,60,-1 1 12")[0]
    call("select", ids=[part])
    call("run_command", command="BooleanDifference")
    call("select", ids=[drill])
    t, _ = call("send_input", key="Enter")
    t, _ = call("list_features", id=new_ids(t)[0] if new_ids(t) else part)
    kinds = sorted(f.get("type") for f in rows(t))[:2]
    for name in sorted(HARD):
        args = dict(ops[name]["example"]["arguments"])
        if name == "mirror_feature":
            args["id"] = max(scene())
        args["dry_run"] = True
        snap = scene()
        t, err, took = mcall("intent", args)
        check(not err and t.startswith("dry run") and scene() == snap, "example of %s runs (dry run, the model unchanged, %.1f s)" % (name, took), t)
finally:
    print("peak memory %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
