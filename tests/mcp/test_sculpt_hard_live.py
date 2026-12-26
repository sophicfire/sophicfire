# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card SCULPT-AI-H (docs/commands/sculpt_ai.md, section 10), live, in a headless test instance of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):

- sculpt op=stroke brush=Trim with a plane: the report says nothing under the brush is above the plane;
- brush=Planar, brush=Polish (normal given): the report's plane and sharpest_turn;
- brush=Line depth=-0.3 width=0.2 on a coarse sheet: the report's groove is 0.3 deep and 0.2 wide (10%), points were added;
- brush=Clay depth=0.5 with a brush smaller than a face: not reached without dynamic_topology (and the note says how),
  reached with it (5%), with the edge lengths before and after;
- SculptCut by a plane and by a closed curve: the answer's numbers against the forms' own; undo; what is refused;
- the guides: describe_command SculptCut and SculptStroke, get_guide topic=sculpt, describe_tool sculpt, find_commands.

    python3 tests/mcp/test_sculpt_hard_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import math
import os
import re
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnsculpthard-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dnsh-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2000].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def report_of(text):
    for line in text.splitlines():
        if line.startswith("report: "):
            return json.loads(line[len("report: "):])
    return None


def near(got, want, relative):
    return got is not None and abs(got - want) <= relative * abs(want)


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
mcp = None
try:
    mcp = evallib.Mcp(app, sock, scratch)
    call = mcp.call

    def run(line):
        return call("run_command", {"command": line})

    def stroke(**args):
        """sculpt op=stroke: (the report, the text, the error flag)."""
        args["op"] = "stroke"
        t, err = call("sculpt", args)
        return report_of(t) or {}, t, err

    def new_id(text):
        ids = [int(n) for n in re.findall(r'"id":\s*(\d+)', text)] + [int(n) for n in re.findall(r"\bid (\d+)\b", text)]
        return max(ids) if ids else None

    def last_id():
        t, _ = call("get_scene", {})
        return max(int(n) for n in re.findall(r'"id":\s*(\d+)', t))

    # ---- Trim and Planar on a ball
    run("MeshSphere VerticalFaces=48 AroundFaces=96 0,0,0 10")
    ball = last_id()
    r, t, err = stroke(id=ball, brush="Trim", radius=3, plane=[0, 0, 9, 0, 0, 1], points=[[0, 0, 10]])
    plane = r.get("plane", {})
    check(not err and plane and plane.get("highest", 1) <= 3e-6 and r.get("points_moved", 0) > 100, "Trim with a plane: nothing under the brush is above it", t[:900])
    turn = r.get("sharpest_turn", {})
    check(turn.get("degrees") == 0 and turn.get("flat") is True and "fillet_radius_at_most" not in turn, "Trim's report: under the brush the face is flat (a turn of 0, no fillet radius)", json.dumps(turn))
    r, t, err = stroke(id=ball, brush="Planar", radius=2, plane=[0, 0, -9.5, 0, 0, -1], points=[[0, 0, -10]])
    plane = r.get("plane", {})
    check(not err and plane and abs(plane.get("highest", 1)) <= 2e-6 and abs(plane.get("lowest", 1)) <= 2e-6, "Planar: the surface under the brush lies on the plane", t[:900])
    r, t, err = stroke(id=ball, brush="Polish", radius=3, normal=[1, 0, 0], points=[[10, 0, 0]])
    check(not err and r.get("plane") and r.get("sharpest_turn", {}).get("degrees", 99) < 1, "Polish with normal=: the report has the plane, and the face under the brush is flat", t[:900])
    # Two polished faces on a ridge meet at the angle between their directions: the report gives the edge.
    run("MeshPlane XFaces=40 YFaces=40 -85,-5,0 -75,5,0")
    roof = last_id()
    stroke(id=roof, brush="Clay", radius=2.5, depth=1.5, points=[[-80, -3, 0], [-80, 3, 0]])
    c, s = math.cos(math.radians(30)), math.sin(math.radians(30))
    stroke(id=roof, brush="Polish", radius=1.6, normal=[-s, 0, c], angle=60, points=[[-81.2, -1.5, 0.8], [-81.2, 1.5, 0.8]])
    r, t, err = stroke(id=roof, brush="Polish", radius=1.6, normal=[s, 0, c], angle=60, points=[[-78.8, -1.5, 0.8], [-78.8, 1.5, 0.8]])
    check(not err and r.get("plane") and "sharpest_turn" in r, "two Polish strokes on a ridge: the second's report has its plane and the sharpest turn under it", t[:1200])
    check(50 < r.get("sharpest_turn", {}).get("degrees", 0) < 70, "the edge between the two faces turns about 60 degrees: %s" % r.get("sharpest_turn", {}).get("degrees"),
          json.dumps(r.get("sharpest_turn")))
    r, t, err = stroke(id=ball, brush="Trim", radius=3, plane=[0, 0, 9, 0, 0, 1], depth=-1, points=[[0, 0, 10]])
    check(err and "Plane=" in t and "Nothing was changed" in t, "Trim with plane and depth both: refused with why", t[:500])

    # ---- Line on a coarse sheet
    run("MeshPlane XFaces=20 YFaces=20 -5,-5,0 5,5,0")
    sheet = last_id()
    r, t, err = stroke(id=sheet, brush="Line", depth=-0.3, width=0.2, points=[[-3, -1.234, 0], [3, 1.1, 0]])
    line = r.get("line", {})
    check(not err and near(line.get("depth"), 0.3, 0.1) and near(line.get("width"), 0.2, 0.1), "Line depth=-0.3 width=0.2: the groove as made is 0.3 deep and 0.2 wide", t[:1200])
    check(r.get("points_added", 0) > 20 and line.get("points_on_line", 0) > 5 and line.get("points_on_rims", 0) > 10, "Line added the points its groove needs", json.dumps(line))
    turn = r.get("sharpest_turn", {})
    check(turn and turn.get("degrees", 0) > 100, "Line's report: a sharp turn at the groove (over 100 degrees between its faces)", json.dumps(turn))
    r, t, err = stroke(id=sheet, brush="Line", width=0.2, points=[[-3, 3, 0], [3, 3, 0]])
    check(err and "Depth=" in t and "Nothing was changed" in t, "Line without depth: refused with why", t[:500])

    # ---- Clay with a brush smaller than a face
    run("MeshPlane XFaces=10 YFaces=10 20,-5,0 30,5,0")
    coarse = last_id()
    r, t, err = stroke(id=coarse, brush="Clay", radius=0.4, depth=0.5, points=[[25.3, 0.2, 0], [26.4, 0.9, 0]])
    middle = r.get("normal", {}).get("middle") if isinstance(r.get("normal"), dict) else None
    check("DynamicTopology=Yes" in t and "Coarse here" in t and not near(middle, 0.5, 0.05), "Clay on faces larger than the brush: not reached, and the note names dynamic topology", t[:1500])
    call("undo", {})
    r, t, err = stroke(id=coarse, brush="Clay", radius=0.4, depth=0.5, dynamic_topology=True, points=[[25.3, 0.2, 0], [26.4, 0.9, 0]])
    middle = r.get("normal", {}).get("middle") if isinstance(r.get("normal"), dict) else None
    topo = r.get("dynamic_topology", {})
    check(not err and near(middle, 0.5, 0.05), "Clay depth=0.5 with dynamic_topology=true: reached (5%%): %s" % middle, t[:1500])
    check(r.get("points_added", 0) > 50 and topo.get("edge_before", 0) > 0.9 and 0 < topo.get("edge_now", 9) < 0.2 and near(topo.get("detail"), 0.08, 1e-6),
          "its report: points added, the edge length before and now, the detail", json.dumps(topo))
    r, t, err = stroke(id=coarse, brush="Clay", radius=0.4, depth=0.5, dynamic_topology=True, detail=0.2, points=[[22.3, -3.2, 0], [23.4, -2.9, 0]])
    check(not err and near(r.get("dynamic_topology", {}).get("detail"), 0.2, 1e-6), "detail=0.2 is taken as the edge length", t[:600])

    # ---- SculptCut
    run("MeshSphere VerticalFaces=48 AroundFaces=96 40,0,0 10")
    ball2 = last_id()
    t, err = run("SculptCut Id=%d Plane=40,0,5;0,0,1" % ball2)
    m = re.search(r"volume ([0-9.e+-]+) -> ([0-9.e+-]+) \(([0-9.e+-]+)% cut off\)", t)
    cap_volume = math.pi * 25 * (30 - 5) / 3
    check(not err and "1 closed loop" in t and "closed with" in t and "the mesh is closed" in t and m is not None, "SculptCut by a plane: one loop, closed", t[:900])
    check(m is not None and near(float(m.group(1)) - float(m.group(2)), cap_volume, 0.01), "the volume cut off is the ball's cap (1%)", t[:900])
    t2, _ = call("get_object", {"id": ball2})
    check("5" in t2 and ball2 == last_id(), "the object keeps its id", t2[:400])
    call("undo", {})
    t, err = run("SculptCut Id=%d Plane=40,0,5;0,0,1 Keep=40,0,9 Cap=No" % ball2)
    check(not err and "left open (Cap=No)" in t and "the side of 40,0,9" in t and "it was closed before the cut" in t, "Keep= a point, Cap=No: the cap alone, left open", t[:900])
    call("undo", {})
    run("MeshBox XFaces=1 YFaces=1 ZFaces=1 60,-5,0 70,5,0 2")
    slab = last_id()
    run("Circle 65,0,0 3")
    circle = last_id()
    t, err = run("SculptCut Id=%d Curve=%d Keep=Inside" % (slab, circle))
    m = re.search(r"volume ([0-9.e+-]+) -> ([0-9.e+-]+) ", t)
    check(not err and "2 closed loops" in t and "the mesh is closed" in t and m is not None and near(float(m.group(2)), math.pi * 18, 0.01),
          "SculptCut by a circle, Keep=Inside: a closed cylinder of the circle's volume (1%)", t[:900])
    call("undo", {})
    t, err = run("SculptCut Id=%d Curve=%d" % (slab, circle))
    check("say which side is kept" in t and "Nothing was changed" in t, "a closed curve with no side said: refused with why", t[:500])
    t, err = run("SculptCut Id=%d Plane=65,0,50;0,0,1" % slab)
    check("the cut does not reach it" in t and "Nothing was changed" in t, "a plane that misses the object: refused with why", t[:500])
    t, err = run("SculptCut Id=%d Plane=65,0,1;0,0,1 Keep=Inside" % slab)
    check("with a plane, Keep= is Below" in t and "Nothing was changed" in t, "Keep=Inside with a plane: refused with why", t[:500])
    t, err = call("get_state", {})
    check("SculptCut" not in t.split("running")[-1][:80] if "running" in t else True, "no command left waiting", t[:300])

    # ---- the guides
    t, err = call("describe_command", {"name": "SculptCut"})
    check(not err and "Plane" in t and "Curve" in t and "Keep" in t and "Inside" in t and "Cap" in t, "describe_command SculptCut", t[:900])
    t, err = call("describe_command", {"name": "SculptStroke"})
    check(not err and "Trim" in t and "Polish" in t and "Line" in t and "Planar" in t and "Width" in t and "Plane" in t and "Normal" in t, "describe_command SculptStroke has the four brushes and their options", t[:900])
    t, err = call("get_guide", {"topic": "sculpt"})
    check(not err and "Hard surfaces" in t and "brush=Trim" in t and "SculptCut" in t and "sharpest_turn" in t, "get_guide topic=sculpt has the step on hard surfaces", t[:300])
    t, err = call("describe_tool", {"name": "sculpt"})
    check(not err and "brush=Trim" in t and "brush=Line" in t and "sharpest_turn" in t and "SculptCut" in t, "describe_tool sculpt names the hard-surface brushes", t[-1500:])
    t, err = call("find_commands", {"query": "cut a mesh with a plane"})
    check(not err and "SculptCut" in t, "find_commands finds SculptCut", t[:600])
finally:
    if mcp:
        mcp.close()
    inst.quit()
    inst.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
