# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 37E (docs/commands/batch37_plan.md): the scoring round's remaining sticking points, live in a test instance of
DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A
watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

Architecture: find_objects kind=roof / window, read_building's door and facade rows with ids, a roof's type before ->
after and list_faces giving each slope once (a_chg_19's house), window room= with at=, space_windows, windows wwr=
widening the windows when the wall is full, set with keep_head and with width= beside id, split_room, a moved wall ending
in a window reported in the answer and in check building, a longer stair into a wall. Surfaces / SubD: check fairness
per section, envelope's rebuild note, subd_from_blocks fill, intent thicken on a creased box, where outline. Views and
docs: describe_tool intent op=, check continuity's short answer and seams=true, check plane= as symmetry=, an id that is
not there said first, a Perspective view in Wireframe shot shaded. select_parts before MoveEdge, SplitFace, RoundHole.

    python3 tests/mcp/test_batch37e_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn37e-")
sock = os.path.join(tempfile.gettempdir(), "dn37e-%d.sock" % os.getpid())  # short: a socket path has a length limit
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


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def run(line):
    return call("run_command", command=line)


def rows(text):
    return [json.loads(line) for line in text.splitlines() if line.startswith("{")]


def obj(i):
    t, _ = call("get_object", id=i)
    r = rows(t)
    return r[0] if r else {}


def new_id(text):
    for line in text.splitlines():
        if line.strip().startswith("new: id "):
            return int(line.split()[2])
    return None


def clear():
    ids = [o["id"] for o in evallib.ask(sock, {"cmd": "scene"}).get("objects", [])]
    if ids:
        call("select", ids=ids, mode="set")
        run("Delete")


def show(what, text):
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in text.splitlines()[:24])))


def house():
    """a_chg_19's setup: a 14 x 6 m house, three rooms in a row, doors, south and north windows, a gable roof."""
    clear()
    steps = [
        {"op": "levels", "count": 1, "storey_height": 3000},
        {"op": "walls", "corners": [[0, 0], [14000, 6000]], "thickness": 200, "location": "inside"},
        {"op": "walls", "points": [[5000, 200], [5000, 5800]], "thickness": 100},
        {"op": "walls", "points": [[10000, 200], [10000, 5800]], "thickness": 100},
        {"op": "room", "name": "Living", "use": "living", "at": [2500, 3000]},
        {"op": "room", "name": "Study", "use": "study", "at": [7500, 3000]},
        {"op": "room", "name": "Bedroom", "use": "bedroom", "at": [12000, 3000]},
        {"op": "door", "room": "Living", "side": "S", "width": 1000},
        {"op": "door", "between": ["Living", "Study"], "width": 900},
        {"op": "door", "between": ["Study", "Bedroom"], "width": 900},
        {"op": "windows", "side": "S", "wwr": 0.3, "height": 1500, "sill": 900},
        {"op": "windows", "side": "N", "wwr": 0.4, "height": 1500, "sill": 900},
        {"op": "roof", "type": "gable", "pitch": 30, "overhang": 500},
    ]
    for s in steps:
        t, err = call("intent", **s)
        if err:
            print("setup failed: %s\n%s" % (s, t))


try:
    # ---- architecture --------------------------------------------------------------------------------------------
    house()
    t, err = call("find_objects", kind="roof")
    roofs = rows(t)
    check(not err and len(roofs) == 1 and roofs[0].get("arch") == "roof", "find_objects kind=roof finds the roof object", t)
    roof = roofs[0]["id"] if roofs else None
    t, _ = call("find_objects", kind="windows")
    check(len(rows(t)) >= 2, "find_objects kind=windows (plural) finds the windows", t)
    t, err = call("intent", op="set", id=roof, params={"type": "hip"})
    check(not err and "type: gable -> hip" in t, "set a roof's type: before -> after in the answer", t)
    t, _ = call("list_faces", id=roof)
    check(len(rows(t)) == obj(roof).get("faces"), "list_faces lists each hip slope once (as many rows as get_object's faces)", t)
    t, err = call("read_building", include=["circulation", "facades"])
    check(not err and re.search(r'"opening":\d+,"id":\d+', t.replace(" ", "")) is not None or '"id"' in t,
          "read_building: door rows and facade openings carry the objects' ids", t[:600])

    # window room= at=: two windows in the Bedroom's north wall where asked
    t1, e1 = call("intent", op="window", room="Bedroom", side="E", width=900, at=[14000, 1500])
    t2, e2 = call("intent", op="window", room="Bedroom", side="E", width=900, at=[14000, 4500])
    w1, w2 = new_id(t1), new_id(t2)
    y1 = obj(w1).get("box", {}).get("min", [0, 0])[1] if w1 else None
    y2 = obj(w2).get("box", {}).get("min", [0, 0])[1] if w2 else None
    check(not e1 and not e2 and y1 is not None and y2 is not None and y1 < 1500 < y1 + 1000 and y2 < 4500 < y2 + 1000,
          "window room= side= at=: each where asked (not both in the middle)", t1 + "\n" + t2)

    # space_windows: the south side evenly
    t, err = call("intent", op="space_windows", side="S", per="room")
    show("space_windows", t)
    check(not err and "spaced evenly" in t and "clear gaps" in t, "space_windows side=S per=room: one call, equal gaps said", t)

    # windows wwr= when the wall is full: widened
    t, err = call("intent", op="windows", room="Study", side="N", wwr=0.6)
    show("windows wwr widen", t)
    check(not err and "widened" in t, "windows wwr= above the facade's with no free wall: the windows there are widened", t)

    # set: sizes beside id=, keep_head
    t, err = call("intent", op="set", id=w1, width=1000)
    check(not err and "width: 900 -> 1000" in t, "set takes width= beside id= (the shape window takes)", t)
    t, err = call("intent", op="set", kind="window", params={"sill": 600}, keep_head=True)
    check(not err and "head kept at 2400" in t, "set sill 600 keep_head=true: the heads stay at 2400", t)

    # a wall moved into a window: the answer and check building say so
    t, err = call("intent", op="move", between=["Living", "Study"], by=[-1500, 0])
    show("move into window?", t)
    t2, _ = call("check", checks=["building"], building={"clashes": True})
    clash_in_answer = "clash:" in t
    clash_in_check = "no clashes" in t2
    check(not err and clash_in_check and (clash_in_answer == ("FAIL" in t2.split("\n")[0])),
          "a moved wall: a clash it makes is in the answer, and check building has the no-clashes row", t + "\n" + t2)

    # split_room
    t, err = call("intent", op="split_room", room="Bedroom", x=12000, name="Bedroom B", door_to="Bedroom")
    show("split_room", t)
    check(not err and "Room Bedroom B area m2" in t and "door" in t, "split_room: a wall across, a new room and a door", t)

    # a longer stair into a wall
    clear()
    call("intent", op="levels", count=2, storey_height=3000)
    call("intent", op="walls", corners=[[0, 0], [6000, 4000]], thickness=200, location="inside")
    t, err = call("intent", op="stair", at=[1000, 300], direction="N", width=900)
    check(not err and "clash: " in t and "runs into" in t, "a stair longer than its room: the answer says it runs into a wall", t)

    # ---- surfaces / SubD -----------------------------------------------------------------------------------------
    clear()
    t, err = call("intent", op="subd_from_blocks", blocks=[{"min": [0, 0, 0], "max": [12000, 8000, 5000]}], segments=1, fill=True)
    sid = new_id(t) or (rows(call("find_objects", kind="SubD")[0]) or [{}])[0].get("id")
    size = obj(sid).get("box", {}).get("size", [0, 0, 0]) if sid else [0, 0, 0]
    check(not err and abs(size[0] - 12000) < 20 and abs(size[2] - 5000) < 20, "subd_from_blocks fill=true: the smooth surface spans the block", t)
    clear()
    t, _ = run("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 4000,4000,0 3000")
    box = new_id(t)
    t, err = call("list_edges", id=box, where={"z": 0, "outline": True})
    check(not err and len(rows(t)) == 8, "where {z: 0, outline: true}: the footprint's 8 rim edges, not the cross inside", t[:400])
    clear()
    t, _ = run("SubDCylinder 0,0,0 3000 5000")
    cyl = new_id(t)
    t, err = call("intent", op="thicken", id=cyl, thickness=300)
    show("thicken cylinder", t)
    m_ = re.search(r"thinnest ([\d.]+)", t)
    check(not err and m_ and float(m_.group(1)) > 250, "thicken a SubDCylinder (creased cap rims) 300: the wall keeps its thickness at the rims", t)

    # a_fluid_10: four rotated ellipses, envelope style=loose: one side face (it split in two); check fairness per section
    clear()
    import math
    secs = []
    for k in range(4):
        a, z = math.radians(20 * k), 12000 * k
        t, _ = run("Ellipse 0,0,%g %g,%g,%g %g,%g,%g" % (z, 15000 * math.cos(a), 15000 * math.sin(a), z, -9000 * math.sin(a), 9000 * math.cos(a), z))
        secs.append(new_id(t))
    for style in ("normal", "loose"):
        t, err = call("intent", op="envelope", sections=secs, style=style)
        show("envelope " + style, t)
        shell = next((int(x) for x in re.findall(r"shell: id (\d+)", t)), None)
        check(not err and "the side is one cubic surface" in t and ", 3 face(s)" in t, "envelope style=%s of four rotated ellipses: one side face (and two caps)" % style, t)
        if style == "normal" and shell:
            t2, _ = call("check", ids=[shell], checks=["fairness"], max_inflections=1)
            t3, _ = call("check", ids=[shell], checks=["fairness"], max_inflections_total=1)
            show("fairness", t2 + "\n" + t3)
            check(t2.startswith("PASS") and "at most 1 in one section" in t2 or "most_in_one_section\":1" in t2.replace(" ", ""),
                  "check fairness max_inflections=1 is per section (passes with one in each)", t2[:400])
            check(t3.startswith("FAIL") and "in all" in t3, "max_inflections_total=1 counts them all (fails)", t3[:400])
        if shell:
            call("select", ids=[shell])
            run("Delete")

    # a_fluid_15: sections that are chains (rectangles with rounded corners) are rebuilt; the answer says how far they moved
    clear()
    secs = []
    for z in (0, 15000, 30000):
        t, _ = run("Rectangle -10000,-6000,%d 10000,6000,%d" % (z, z))
        r_ = new_id(t)
        call("select", ids=[r_])
        run("FilletCorners Continuity=Arc 3000")
        secs.append(r_)
    t, err = call("intent", op="envelope", sections=secs)
    show("envelope rebuilt", t)
    check(not err and ("note: the sections were rebuilt within" in t or "note: the rebuilt sections move up to" in t),
          "envelope of chained sections: a note says how far the rebuilt sections moved (default 0.01 % of the longest)", t)

    # ---- views and docs ------------------------------------------------------------------------------------------
    t, err = call("describe_tool", name="intent", op="window")
    full, _ = call("describe_tool", name="intent", full=True)
    check(not err and '"op": "window"' in t and '"arguments_described"' in t and len(t) * 5 < len(full),
          "describe_tool intent op=window: that op only (%d characters, %d for all)" % (len(t), len(full)), t[:300])
    t, err = call("describe_tool", name="intent", op="nope")
    check(err and "has no op nope" in t, "describe_tool intent op= an unknown op lists the ops", t[:200])
    clear()
    t, _ = run("Box 0,0,0 40,30,0 10")
    b = new_id(t)
    call("select", ids=[b])
    run("FilletEdge Radius=2 SelAll Enter") if False else None
    t, err = call("check", ids=[b], checks=["continuity"])
    t2, _ = call("check", ids=[b], checks=["continuity"], seams=True)
    check(not err and len(t) < len(t2) and "seams=true lists every seam" in t, "check continuity: short answer first, seams=true lists every seam", t)
    t, err = call("check", ids=[b], checks=["symmetry"], plane="x")
    check(not err and "symmetry" in t, "check symmetry with plane= (taken as symmetry=)", t[:300])
    t, err = call("intent", op="unroll", id=99, dry_run=True)
    check(err and "there is no object 99" in t, "a dry run with an id that is not there says so first", t)
    t0 = ""
    t1, _ = run("SetallviewportstoWireframedisplaymode")
    t, err = call("screenshot", view="Perspective")
    t2, err2 = call("screenshot", view="Perspective", display="as_is")
    show("screenshot", t0 + "\n" + t1 + "\n" + t + "\n" + t2)
    check(not err and "Drawn Shaded" in t and "Drawn Shaded" not in t2, "a Perspective view in Wireframe is shot shaded (said); display=as_is as it is", t[:300])

    # ---- select_parts before the commands -------------------------------------------------------------------------
    clear()
    t, _ = run("Box 0,0,0 10,10,0 10")
    b = new_id(t)
    faces = rows(call("list_faces", id=b)[0])
    top = max(faces, key=lambda f: f.get("point", [0, 0, 0])[2])["index"]
    call("select_parts", id=b, faces=[top])
    t, err = run("SplitFace 0,5,10 10,5,10")
    check(not err and obj(b).get("faces") == 7, "select_parts face then SplitFace: the face is taken, split in two", t)
    clear()
    t, _ = run("Box 0,0,0 10,10,0 10")
    b = new_id(t)
    faces = rows(call("list_faces", id=b)[0])
    top = max(faces, key=lambda f: f.get("point", [0, 0, 0])[2])["index"]
    call("select_parts", id=b, faces=[top])
    run("RoundHole Diameter=2 Depth=Through")
    t, err = call("send_input", key="Enter")
    check(not err and obj(b).get("faces") == 7, "select_parts face then RoundHole, Enter: a hole in its middle", t)
    edges = rows(call("list_edges", id=b)[0])
    top_edge = next((e["index"] for e in edges if e.get("type") == "line" and all(abs(p[2] - 10) < 1e-6 for p in (e.get("start", [0, 0, 0]), e.get("end", [0, 0, 0])))), None)
    call("select_parts", id=b, edges=[top_edge])
    run("MoveEdge")
    t, err = call("send_input", key="Enter")
    check(not err and "Point to move from" in t, "select_parts edge then MoveEdge: the edge is taken (Enter asks for the points)", t[:300])
    call("send_input", key="Escape")
finally:
    dog.stop_flag = True
    try:
        m.close()
    except Exception:
        pass
    inst.stop()
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))

print("%d failed" % failed)
sys.exit(1 if failed else 0)
