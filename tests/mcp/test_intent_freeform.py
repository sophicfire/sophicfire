# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 34B (docs/commands/ai_freeform.md): MCP's intent tool, the free-form building ops, in a test instance of
DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched).
A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

Acceptance rows 3 (envelope: three sections and a path -> a closed shell) and 4 (panelize a double-curved surface:
panels within the range, the warp reported), the 33E failures again (sections chained from pieces lofted and capped,
floors from a mass, a cylinder on a two-point axis), blend / match / rebuild / fair / unroll, dry_run, one undo step,
find_commands, and every op's example from describe_tool intent (as dry runs on a model made for them).

    python3 tests/mcp/test_intent_freeform.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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
scratch = tempfile.mkdtemp(prefix="dn34b-")
sock = os.path.join(tempfile.gettempdir(), "dn34b-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills the instance above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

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


def scene():
    t, _ = call("get_scene")
    rows = {}
    for line in t.splitlines():
        if line.startswith("{"):
            o = json.loads(line)
            rows[o["id"]] = o
    return rows


def obj(i):
    t, _ = call("get_object", id=i)
    for line in t.splitlines():
        if line.startswith("{"):
            return json.loads(line)
    return {}


def edges(i):
    t, _ = call("list_edges", id=i)
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def show(what, text):
    # The answer, shortened (many new objects are cut out), for the card's examples.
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


def edge_at_x(i, x):
    for e in edges(i):
        a, b = e.get("start"), e.get("end")
        if a and b and abs(a[0] - x) < 1e-3 and abs(b[0] - x) < 1e-3:
            return e["index"]
    return None


try:
    # ---- the tool lists the ops, with words and instructions
    t, err = call("describe_tool", name="intent", full=True)
    d = json.loads(t) if not err else {}
    ops = {o["op"]: o for o in d.get("ops", [])}
    mine = {"envelope", "floors", "panelize", "unroll", "blend", "match", "rebuild", "fair"}
    check(set(ops) >= mine, "describe_tool intent lists the eight free-form ops", ", ".join(ops))
    check("op=envelope" in m.instructions and "op=panelize" in m.instructions, "the instructions tell about the free-form ops")
    for q, op in [("loft a shell", "envelope"), ("cut floors from the tower", "floors"), ("panelize the facade", "panelize")]:
        t, _ = call("find_commands", query=q)
        check(("intent op=%s" % op) in t.split("Commands:")[0], "find_commands '%s' points to intent op=%s" % (q, op), t[:400])

    # ---- row 3: three sections and a path -> a closed shell, the side one smooth surface
    s1 = run("Ellipse Deformable=Yes 0,0,0 9000,0,0 0,6000,0")[0]
    s2 = run("Ellipse Deformable=Yes 1000,500,20000 9000,500,20000 1000,7500,20000")[0]
    s3 = run("Ellipse Deformable=Yes 2000,1000,40000 8000,1000,40000 2000,7500,40000")[0]
    path = run("InterpCrv 0,0,0 1000,500,20000 2000,1000,40000 Enter")[0]
    snap = scene()
    t, err, took = mcall("intent", {"op": "envelope", "sections": [s1, s2, s3], "path": path, "dry_run": True})
    check(not err and t.startswith("dry run") and scene() == snap, "row 3: dry run answers, the model unchanged", t)
    t, err, took = mcall("intent", {"op": "envelope", "sections": [s1, s2, s3], "path": path})
    shell = [i for i in new_ids(t) if scene().get(i, {}).get("kind") == "Brep"]
    o = obj(shell[0]) if shell else {}
    check(not err and o.get("closed") and o.get("faces") == 3, "row 3: envelope sections + path -> one closed shell of 3 faces (%.1f s)" % took, t)
    show("envelope sections + path", t)
    check("Loft" in t and "Cap" in t and "G2 inside" in t, "row 3: the answer lists Loft and Cap and says the side is G2", t)
    check("check continuity:" in t and " G2" in t, "batch 35: envelope answers check continuity's measured seams", t)
    check(abs(scene()[shell[0]]["min"][2]) < 1 and abs(scene()[shell[0]]["max"][2] - 40000) < 1 if shell else False, "row 3: from z 0 to 40000")
    call("undo")
    check(shell and shell[0] not in scene(), "row 3: one undo takes the shell back")
    call("redo")

    # ---- 33E gap 4: sections chained from pieces (rectangles with filleted corners), lofted and capped
    secs = []
    for z, w, dd, r in [(0, 30000, 15000, 4000), (34000, 27000, 13500, 3600), (38000, 21000, 10500, 2800), (40000, 12000, 6000, 1600)]:
        rect = run("Rectangle %g,%g,%g %g,%g,%g" % (-w / 2, -dd / 2 + 50000, z, w / 2, dd / 2 + 50000, z))[0]
        call("select", ids=[rect])
        run("FilletCorners %g" % r)
        secs.append(rect)
    t, err, took = mcall("intent", {"op": "envelope", "sections": secs})
    tower = [i for i in new_ids(t) if scene().get(i, {}).get("kind") == "Brep"]
    o = obj(tower[0]) if tower else {}
    check(not err and o.get("closed") and took < 60, "gap 4: four chained sections -> a closed shell in %.1f s (was over 10 min)" % took, t)
    check("rebuilt as cubic curves" in t, "gap 4: the chained sections were rebuilt to single curves", t)
    show("envelope of four chained sections", t)

    # ---- 33E gap 5: floors from the mass, the mass kept, seconds
    mass = shell[0] if shell else None
    t, err, took = mcall("intent", {"op": "floors", "id": mass, "height": 4000, "thickness": 300})
    show("floors", t)
    floors = re.findall(r"floor \d+: top at z ([0-9.]+), area ([0-9.]+)", t)
    check(not err and len(floors) == 9 and mass in scene() and took < 30, "floors: 9 floors, the mass kept, %.1f s" % took, t)
    check(all(float(a) > 1e8 for _, a in floors) and "total floor area" in t, "floors: each floor's area", t)

    # ---- gap 14: a cylinder on a two-point axis (a barrel vault lying along X)
    cyl = run("Cylinder DirectionConstraint=None 0,-30000,3000 3000 20000,-30000,3000")
    row = scene().get(cyl[0], {}) if cyl else {}
    check(row and abs(row["min"][0]) < 1e-3 and abs(row["max"][0] - 20000) < 1e-3 and abs(row["max"][2] - 6000) < 1e-3,
          "Cylinder DirectionConstraint=None: along X from 0 to 20000, z 0 to 6000", json.dumps(row))

    # ---- row 4: panelize a double-curved roof: sides within the range, warp reported
    c1 = run("InterpCrv 0,-80000,0 15000,-80000,3000 30000,-80000,0 Enter")[0]
    c2 = run("InterpCrv 0,-70000,2000 12000,-70000,5000 30000,-70000,3000 Enter")[0]
    c3 = run("InterpCrv 0,-60000,0 18000,-60000,2500 30000,-60000,1000 Enter")[0]
    call("select", ids=[c1, c2, c3])
    call("run_command", command="Loft")
    t, _ = call("send_input", key="Enter")
    roof = [i for i in new_ids(t)][0]
    t, err, took = mcall("intent", {"op": "panelize", "id": roof, "mode": "planar_quad", "size_range": [1200, 1800], "gap": 20})
    show("panelize", t)
    sides = re.search(r"sides: ([0-9.]+) to ([0-9.]+)", t)
    warp = number_after(t, "warp: max")
    count = re.search(r"panels: (\d+) quads", t)
    check(not err and sides and float(sides.group(1)) >= 1199 and float(sides.group(2)) <= 1801,
          "row 4: panel sides within 1200-1800 (%s)" % (sides.group(0) if sides else "?"), t)
    check(warp is not None and warp > 0 and "types:" in t and count and int(count.group(1)) > 100,
          "row 4: max warp %s reported, types counted, %s panels (%.1f s)" % (warp, count.group(1) if count else "?", took), t)
    panels = sorted(i for i in new_ids(t))
    t, err, _ = mcall("intent", {"op": "unroll", "ids": panels[:3]})
    check(not err and "Cut sizes" in t, "unroll three panels: their cut sizes", t)
    show("unroll", t)

    # ---- blend, match, rebuild, fair
    a = run("SrfPt 0,-120000,0 10000,-120000,0 10000,-110000,0 0,-110000,0")[0]
    b = run("SrfPt 15000,-120000,3000 25000,-120000,3000 25000,-110000,3000 15000,-110000,3000")[0]
    ea, eb = edge_at_x(a, 10000), edge_at_x(b, 15000)
    t, err, _ = mcall("intent", {"op": "blend", "from": {"id": a, "edge": ea}, "to": {"id": b, "edge": eb}, "continuity": "G2"})
    check(not err and "blend surface: id" in t and "BlendSrf" in t, "blend: a G2 surface between the two edges", t)
    show("blend", t)
    check("check continuity: between" in t, "batch 35: blend answers the measured continuity against the two surfaces", t)
    t, err, _ = mcall("intent", {"op": "blend", "from": {"id": a, "edge": ea}, "to": {"id": b, "edge": eb}, "continuity": "G3"})
    check(err and "G3" in t, "blend: G3 is refused with the reason", t)
    eb = edge_at_x(b, 15000)
    t, err, _ = mcall("intent", {"op": "match", "edge": {"id": b, "edge": eb}, "to": {"id": a, "edge": ea}, "continuity": "G2"})
    check(not err and "MatchSrf" in t and "curvature continuity" in t and "rebuilt first" in t,
          "match: surface b (a plain 2 x 2 SrfPt) rebuilt first, its edge made G2 to a's", t)
    show("match", t)
    check("check continuity: between" in t, "batch 35: match answers the measured continuity along the edges", t)
    t, err, _ = mcall("intent", {"op": "rebuild", "id": roof, "max_deviation": 5})
    check(not err and "rebuilt" in t and "Maximum deviation" in t, "rebuild roof within 5: the fewest points", t)
    show("rebuild", t)
    wig = run("Curve 0,-150000,0 3000,-146000,0 6000,-151000,0 9000,-145000,0 12000,-150000,0 15000,-147000,0 Enter")[0]
    t, err, _ = mcall("intent", {"op": "fair", "id": wig, "tolerance": 500})
    check(not err and "Fair" in t, "fair a wiggly curve within 500", t)
    show("fair", t)
    check("before: check fairness" in t and "after: check fairness" in t and "inflections" in t,
          "batch 35: fair answers check fairness before and after", t)

    # ---- a failing op takes everything back
    snap = scene()
    t, err, _ = mcall("intent", {"op": "floors", "id": wig, "height": 4000})
    check(err and scene() == snap, "floors on a curve fails and leaves the model as it was", t)
    t, err, _ = mcall("intent", {"op": "panelize", "id": roof, "bogus": 1})
    check(err and "does not know" in t, "an argument the op does not know is refused", t)

    # ---- every op's example from describe_tool intent (dry runs), on a model made for them
    m.close()
    inst.stop()
    dog.stop_flag = True
    shutil.rmtree(scratch, ignore_errors=True)
    scratch = tempfile.mkdtemp(prefix="dn34b-")
    inst = evallib.Instance(app, sock, scratch).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, scratch)
    model = [
        "Ellipse Deformable=Yes 0,0,0 9000,0,0 0,6000,0",                       # 1-3 sections
        "Ellipse Deformable=Yes 0,0,20000 8000,0,20000 0,7000,20000",
        "Ellipse Deformable=Yes 0,0,40000 6000,0,40000 0,6500,40000",
        "Line 0,0,0 0,0,40000",                                                  # 4 path
        "SrfPt 0,30000,0 30000,30000,4000 30000,50000,0 0,50000,4000",           # 5 a warped roof
        "Cylinder 60000,0,0 8000 30000",                                         # 6 a mass
        "SrfPt 0,-30000,0 10000,-30000,0 10000,-20000,0 0,-20000,0",             # 7, 8 surfaces to blend / match
        "SrfPt 15000,-30000,3000 25000,-30000,3000 25000,-20000,3000 15000,-20000,3000",
        "Curve 0,-50000,0 3000,-46000,0 6000,-51000,0 9000,-45000,0 12000,-50000,0 15000,-46000,0 18000,-49000,0 Enter",  # 9 a wiggly curve
    ]
    for line in model:
        run(line)
    want_edges = (edge_at_x(7, 10000), edge_at_x(8, 15000))
    check(sorted(scene()) == list(range(1, 10)) and want_edges == (1, 3), "examples' model: objects 1-9, edges 7:1 and 8:3", repr(want_edges))
    for name in sorted(mine):
        args = dict(ops[name]["example"]["arguments"])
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
