# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 60A (docs/commands/batch60_ai_reliability.md "60A 面和边的稳定名字"), live through MCP: a part modelled with faces
and edges given by name only, never listing indices again after an edit:
extrude a rectangle, push its east side, join a boss, push the boss's top, drill a hole, round an edge (select_parts by
name), chamfer an edge (send_input part= by name), move a face (MoveFace, part= by name); then list_faces names=[...] once
and every name is the face it should be (normal, area, where). Also: list rows give both names; a gone edge is refused
with the face that took its place; a SubD's faces go by face@<id>; a mesh's names are refused (indices only).
A test instance of its own (socket /tmp/sf60a.sock, scratch settings and Claude Desktop config); a watchdog stops it
above 1.5 GB, when one call takes more than 120 s or after 90 s without a call.

    python3 tests/mcp/test_names_60a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch]
"""
import json
import math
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

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn60a-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/sf60a.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 120, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    sys.stdout.flush()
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
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            now = time.time()
            over = self.call_started and now - self.call_started > LIMIT_S
            idle = not self.call_started and now - self.last > IDLE_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
                print("watchdog: killed (%.0f MB, over %s, idle %s)" % (mb, bool(over), idle))
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)
calls = []
took = []  # (tool, seconds) of each call


def call(tool, **args):
    calls.append(tool)
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        took.append((tool, args.get("command", ""), time.time() - dog.call_started))
        dog.call_started = None
        dog.last = time.time()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def run(line):
    t, e = call("run_command", command=line)
    return t, e


def ids():
    sc = evallib.ask(sock, {"cmd": "scene"})
    return [o["id"] for o in sc.get("objects", [])]


def newest():
    return max(ids())


def rows(text, key="faces"):
    """The rows of a list_faces / list_edges answer, one JSON object a line."""
    out = []
    on = False
    for line in text.splitlines():
        if line.startswith(key + " (one a line)"):
            on = True
            continue
        if on and line.startswith("{"):
            out.append(json.loads(line))
    return out


def boolean(cmd, target, tool):
    if cmd == "BooleanUnion":  # both selected first
        call("select", ids=[target, tool])
        return run(cmd)
    call("select", ids=[target])
    run(cmd)
    call("select", ids=[tool])
    return call("send_input", key="Enter")


try:
    run("SelAll")
    run("Delete")
    # ---- 1. a 60 x 40 rectangle extruded 20
    run("Polyline 0,0,0 60,0,0 60,40,0 0,40,0 C")
    crv = newest()
    call("select", ids=[crv])
    t, e = run("ExtrudeCrv Solid=Yes 20")
    part = newest()
    check(not e and part != crv, "ExtrudeCrv made the block", t[:400])
    t, e = call("list_faces", id=part)  # the one listing before the edits
    fr = rows(t)
    names = sorted(r.get("name", "") for r in fr)
    check(names == sorted(["top", "bottom", "side.south", "side.east", "side.north", "side.west"]), "the block's faces are named by where they face", names)
    south = [r for r in fr if r.get("name") == "side.south"]
    check(south and re.match(r"ExtrudeCrv#\d+/side:crv%d\.seg1$" % crv, south[0].get("long_name", "")), "long_name says the command, revision and curve segment", south[:1])
    check(t.find('"name"') < t.find('"type"') and "names survive" not in t.lower() or "last across edits" in t, "the note says names last across edits", t[-400:])

    # ---- 2. push the east side out 10, by name
    t, e = call("push_face", id=part, faces=["side.east"], distance=10, boolean="none")
    check(not e and "side.east" in t, "push_face faces=[\"side.east\"]: pushed, the answer names the face", t[:600])
    # ---- 3. a boss joined on top
    run("Box 40,10,20 55,30,20 10")
    t, e = boolean("BooleanUnion", part, newest())
    part = newest()
    check(not e, "BooleanUnion with the boss", t[:300])
    # ---- 4. the boss's top up 5 (its name clashed with the block's top: top.2)
    t, e = call("push_face", id=part, faces=["top.2"], distance=5, boolean="none")
    check(not e, "push_face top.2 (the boss's top)", t[:500])
    # ---- 5. a hole
    run("Cylinder 20,20,-5 5 30")
    t, e = boolean("BooleanDifference", part, newest())
    part = newest()
    check(not e, "BooleanDifference: the hole", t[:300])
    # ---- 6. a fillet on an edge picked by name
    t, e = call("select_parts", id=part, edges=["side.east|side.north"])
    check(not e and "side.east|side.north" in t, "select_parts edges by name; the answer names it", t[:400])
    t, e = run("FilletEdge Radius=3")
    check(not e, "FilletEdge Radius=3 on the picked edge", t[:400])
    part = newest() if part not in ids() else part
    t, e = call("select_parts", id=part, edges=["side.east|side.north"])
    check(e and "no longer exists" in t and "fillet1" in t, "the filleted edge's name is refused, naming the face that took its place", t)
    # ---- 7. a chamfer, the edge given to the waiting command by name
    run("ChamferEdge Distance=2")
    t, e = call("send_input", part={"id": part, "edge": "side.south|top"})
    check(not e and "side.south|top" in t, "send_input part={edge: \"side.south|top\"} gives the edge; the answer names it", t[:500])
    t, e = call("send_input", key="Enter")
    check(not e, "ChamferEdge done", t[:300])
    part = newest() if part not in ids() else part
    # ---- 8. the west side moved out 5 with MoveFace, the face by name
    t, e = run("MoveFace")
    t, e = call("send_input", part={"id": part, "face": "side.west"})
    check(not e and "side.west" in t, "MoveFace given side.west by name", t[:400])
    call("send_input", key="Enter")
    call("send_input", text="0,0,0")
    t, e = call("send_input", text="5")  # 5 along the face's outward normal: x = -5
    st = json.loads(call("get_state")[0])
    if st.get("command"):
        call("send_input", key="Escape")
    moved = not st.get("command")
    check(moved, "MoveFace finished", st)

    # ---- one listing at the end, by names only
    want = {"top": ("plane", [0, 0, 1], 2, 20), "bottom": ("plane", [0, 0, -1], 2, 0), "side.east": ("plane", [1, 0, 0], 0, 70),
            "side.north": ("plane", [0, 1, 0], 1, 40), "side.south": ("plane", [0, -1, 0], 1, 0), "top.2": ("plane", [0, 0, 1], 2, 35),
            "side.west": ("plane", [-1, 0, 0], 0, -5 if moved else 0), "hole1.wall": ("cylinder", 5, 20, 20), "fillet1": ("cylinder", 3, 67, 37),
            "chamfer1": ("plane", [0, -0.7071, 0.7071], 2, 19)}
    t, e = call("list_faces", id=part, names=list(want))
    got = {r.get("name"): r for r in rows(t)}
    check(not e and set(got) == set(want), "list_faces names=[...] lists exactly the faces named", (sorted(got), t[:600]))
    for n, w in want.items():
        r = got.get(n)
        if not r:
            continue
        if w[0] == "plane":
            nv, p = r.get("normal", [0, 0, 0]), r.get("point", [0, 0, 0])
            ok = r.get("type") == "plane" and sum(a * b for a, b in zip(nv, w[1])) > 0.999 and abs(p[w[2]] - w[3]) < 1e-3
        else:
            p = r.get("point", [0, 0, 0])  # its middle lies the radius off the axis
            ok = r.get("type") == "cylinder" and abs(r.get("radius", 0) - w[1]) < 1e-3 and abs(math.hypot(p[0] - w[2], p[1] - w[3]) - w[1]) < 1e-3
        check(ok and r.get("long_name"), "'%s' is still the face it was named for (and has a long_name)" % n, r)
    check(calls.count("list_faces") == 2 and "list_edges" not in calls, "the whole task listed faces only at the start and once at the end (no index re-reads)", calls)

    # ---- edges by name in list_edges, both names in each row
    t, e = call("list_edges", id=part, names=["fillet1|side.east", "hole1.wall|top"])
    er = rows(t, "edges")
    check(not e and len(er) == 2 and all(r.get("name") and r.get("long_name") for r in er), "list_edges names=[...]: rows with name and long_name", t[:600])

    # ---- a SubD by component id; a mesh refused
    run("SubDBox 200,0,0 210,10,0 10")
    sd = newest()
    t, e = call("list_faces", id=sd)
    sr = rows(t)
    first = sr[0].get("name", "") if sr else ""
    check(first.startswith("face@"), "a SubD's faces are named face@<id>", sr[:1])
    t, e = call("select_parts", id=sd, faces=[first])
    check(not e and "picked" in t.lower(), "select_parts a SubD face by its name", t[:300])
    call("select_parts", mode="none")
    run("Box 300,0,0 310,10,0 10")
    bx = newest()
    call("select", ids=[bx])
    run("Mesh")
    st = evallib.ask(sock, {"cmd": "scene"})
    mesh = [o["id"] for o in st.get("objects", []) if o.get("kind") == "Mesh"]
    if mesh:
        t, e = call("select_parts", id=mesh[-1], faces=["top"])
        check(e and "no lasting names" in t, "a mesh's faces by name are refused: indices only", t)
    pushes = [t for (n, c, t) in took if n == "push_face"]
    print("timing: push_face calls %s s" % ", ".join("%.3f" % t for t in pushes))
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
