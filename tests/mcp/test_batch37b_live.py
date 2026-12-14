# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 37B (docs/commands/batch37_plan.md): direct editing and solid sticking points, live in a test instance of DNURBS
of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s.

Groove chamfer on a rounded pod: flat lips where the sides are flat, the answer measures them (a_hard_15). A tower's
groove boxes grazing its bevels, all five cutters at once (a_hard_05). intent fillet_chain on a tower's four corners in
one call, G2, and select_parts + FilletChain (a_hard_12). ExtrudeCrvTapered's long DraftAngle without "Unknown input"
(a_hard_14). Sweep1 asks for the rail when the curve still selected is the one just made and turned (a_fluid_07). The
batch 25 direct editing commands through MCP: push_face (and joining), OffsetFace / DraftFace / MoveFace / RemoveFeature
with faces picked by select_parts, Thicken, FilletEdge Variable, ChamferEdge TwoDistances, BooleanUnion Fillet=.

    python3 tests/mcp/test_batch37b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn37b-")
sock = os.path.join(tempfile.gettempdir(), "dn37b-%d.sock" % os.getpid())  # short: a socket path has a length limit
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
        if line.startswith("new: id "):
            return int(line.split()[2])
    return None


def show(what, text):
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in text.splitlines()[:30])))


try:
    # ---- a_hard_15: reveals round a rounded pod, lips chamfered 3: flat where the sides are flat, measured
    for line in ["Rectangle 0,0,0 4000,2400,0"]:
        run(line)
    call("select", ids=[1])
    run("FilletCorners Continuity=Arc 400")
    call("select", ids=[1])
    run("ExtrudeCrv Solid=Yes DeleteInput=Yes 3600")
    t, _ = run("Rectangle 0,0,900 4000,2400,900")
    ring = new_id(t)
    call("select", ids=[ring])
    run("FilletCorners Continuity=Arc 400")
    t, err = call("intent", op="groove", id=2, curve=ring, width=20, depth=10, finish="chamfer", finish_size=3)
    show("groove chamfer", t)
    pod = obj(2)
    check(not err and pod.get("closed") and "8 flat (4.243 wide, 45 deg to the faces either side)" in t and "8 curved" in t
          and "chamfered by Sophicfire" in t, "groove finish=chamfer: 8 flat 45-degree lips 4.243 wide (DNURBS), the 8 round the corners curved, said", t)

    # ---- a_hard_05: groove boxes running past the bevels, all five cutters at once
    t, _ = run("Polyline 21500,0,0 36500,0,0 38000,1500,0 38000,10500,0 36500,12000,0 21500,12000,0 20000,10500,0 20000,1500,0 Close")
    pl = new_id(t)
    call("select", ids=[pl])
    t, _ = run("ExtrudeCrv Solid=Yes DeleteInput=Yes Direction 0,0,0 0,0,1 30000")
    tower = new_id(t)
    cutters = []
    for line in ["Box 26000,-10,9000 32000,1500,9000 12000", "Box 19900,-10,2980 38100,25,2980 40", "Box 19900,-10,5980 38100,25,5980 40",
                 "Box 19900,-10,23980 38100,25,23980 40", "Box 19900,-10,26980 38100,25,26980 40"]:
        t, _ = run(line)
        cutters.append(new_id(t))
    call("select", ids=[tower])
    run("BooleanDifference")
    call("select", ids=cutters)
    t, err = call("send_input", key="Enter")
    made = new_id(t)
    o = obj(made) if made else {}
    check(not err and o.get("closed") and abs(o.get("volume", 0) - 6.23694e12) < 0.003 * 6.23694e12,
          "BooleanDifference: five cutters grazing the bevels at once, one closed solid of the right volume", t)

    # ---- a_hard_12: a tower's four upright corners blended G2 in one call; select_parts + FilletChain
    t, _ = run("Box 50000,0,0 80000,20000,0 40000")
    box1 = new_id(t)
    t, _ = call("list_edges", id=box1)
    ups = [e["index"] for e in rows(t) if abs(e["start"][2] - e["end"][2]) > 1]
    t, err = call("intent", op="fillet_chain", id=box1, edge=ups, radius=5000, finish="blend")
    show("fillet_chain four corners", t)
    check(not err and len(ups) == 4 and "4 separate chains" in t and obj(box1).get("closed"),
          "intent fillet_chain edge=[4 corners] finish=blend: one call, the solid closed", t)
    t, _ = run("Box 90000,0,0 120000,20000,0 40000")
    box2 = new_id(t)
    t, _ = call("list_edges", id=box2)
    ups = [e["index"] for e in rows(t) if abs(e["start"][2] - e["end"][2]) > 1]
    call("select_parts", id=box2, edges=ups[:3])
    t, err = run("FilletChain Radius=4000 Type=Fillet")
    check(not err and "running: (none)" in t and "3 separate chains" in t and obj(box2).get("faces") == 9,
          "select_parts 3 edges + FilletChain: runs on the picked edges", t)

    # ---- a_hard_14: ExtrudeCrvTapered with all the angle's digits
    t, _ = run("Rectangle 0,50000,0 10000,58000,0")
    rect = new_id(t)
    call("select", ids=[rect])
    t, err = run("ExtrudeCrvTapered DraftAngle=4.289153328819018 Solid=Yes 40000")
    made = new_id(t)
    check(not err and made and "Unknown input" not in t and abs(obj(made).get("box", {}).get("size", [0])[0] - 10000) < 1,
          "ExtrudeCrvTapered DraftAngle=4.289153328819018: no Unknown input", t)

    # ---- a_fluid_07: the section just made and turned is still selected: Sweep1 asks for the rail
    t, _ = run("Line 0,80000,0 0,90000,0")
    path = new_id(t)
    t, _ = run("Arc 3Point -3000,80000,0 0,80000,200 3000,80000,0")
    arc = new_id(t)
    call("select", ids=[arc])
    run("Move 0,0,0 0,0,1")
    t, err = run("Sweep1 Frame=Roadlike")
    show("Sweep1 with the arc left selected", t)
    check("still selected from the last command" in t and "Select the rail" in t, "Sweep1 asks for the rail, the arc kept as a section", t)
    t, _ = call("send_input", object={"id": path})
    check("Rail: curve %d" % path in t, "the rail picked is named", t)
    call("send_input", key="Enter")
    t, err = call("send_input", key="Enter")
    srf = new_id(t)
    check(not err and srf and abs(obj(srf).get("box", {}).get("size", [0, 0])[1] - 10000) < 1, "the sweep runs along the path", t)
    call("select", ids=[path])
    t, _ = run("Sweep1")
    check("Rail: curve %d (selected before Sweep1)" % path in t, "a curve selected on purpose is the rail, and it says so", t)
    call("send_input", key="Escape")

    # ---- batch 25 direct editing through MCP
    t, _ = run("Box 0,-30000,0 10,-29990,0 5")
    b = new_id(t)
    t, err = call("push_face", id=b, faces=[1], distance=3)
    check(not err and abs(obj(b).get("volume", 0) - 800) < 1e-6, "push_face: top pushed 3", t)
    call("select_parts", id=b, faces=[2])
    run("OffsetFace")
    call("send_input", text="2")
    t, err = call("send_input", key="Enter")
    check(not err and "1 face offset by 2.00" in t and abs(obj(b).get("volume", 0) - 960) < 1e-6, "OffsetFace on a face picked by select_parts", t)
    t, _ = run("Box 20,-30000,0 30,-29990,0 5")
    b = new_id(t)
    call("select_parts", id=b, faces=[2, 3])
    run("DraftFace")
    call("send_input", key="Enter")
    call("send_input", part={"id": b, "face": 0})
    call("send_input", text="5")
    t, err = call("send_input", key="Enter")
    check(not err and "2 faces drafted 5.0" in t and obj(b).get("closed"), "DraftFace on two faces picked by select_parts", t)
    t, _ = run("Box 40,-30000,0 50,-29990,0 5")
    b = new_id(t)
    call("select_parts", id=b, edges=[4])
    run("FilletEdge Radius=2")
    call("send_input", key="Enter")
    t, _ = call("list_faces", id=b)
    fil = [f["index"] for f in rows(t) if f.get("fillet")]
    call("select_parts", id=b, faces=fil[:1])
    run("RemoveFeature")
    t, err = call("send_input", key="Enter")
    check(not err and len(fil) == 1 and obj(b).get("faces") == 6 and abs(obj(b).get("volume", 0) - 500) < 1e-3,
          "RemoveFeature on the fillet face picked by select_parts: back to the box", t)
    t, _ = run("Box 60,-30000,0 70,-29990,0 5")
    b = new_id(t)
    call("select_parts", id=b, faces=[1])
    run("MoveFace")
    call("send_input", key="Enter")
    call("send_input", text="0,0,0")
    t, err = call("send_input", text="0,0,2")
    check(not err and abs(obj(b).get("volume", 0) - 700) < 1e-6, "MoveFace on a face picked by select_parts", t)
    t, _ = run("Plane 0,-29970,0 10,-29960,0")
    b = new_id(t)
    call("select", ids=[b])
    run("Thicken 2")
    t, err = call("send_input", key="Enter")
    check(not err and obj(b).get("closed") and abs(obj(b).get("volume", 0) - 200) < 1e-3, "Thicken 2: a closed solid", t)
    t, _ = run("Box 80,-30000,0 90,-29990,0 5")
    b = new_id(t)
    call("select_parts", id=b, edges=[4])
    run("FilletEdge Variable=Yes Radius=1 StartRadius=1 EndRadius=2")
    t, err = call("send_input", key="Enter")
    check(not err and "filleted" in t and obj(b).get("closed"), "FilletEdge Variable 1 to 2", t)
    t, _ = run("Box 100,-30000,0 110,-29990,0 5")
    b = new_id(t)
    call("select_parts", id=b, edges=[4])
    run("ChamferEdge Style=TwoDistances Distance=1 Distance2=2")
    t, err = call("send_input", key="Enter")
    check(not err and "chamfered" in t and abs(obj(b).get("volume", 0) - (500 - 10)) < 1e-3, "ChamferEdge two distances 1 and 2", t)
    t, _ = run("Box 120,-30000,0 130,-29990,0 5")
    a = new_id(t)
    t, _ = run("Box 125,-29995,0 135,-29985,0 8")
    c = new_id(t)
    call("select", ids=[a, c])
    t, err = run("BooleanUnion Fillet=1")
    check(not err and "Seams: 4 edges filleted 1" in t, "BooleanUnion Fillet=1 rounds the seams", t)
    t, _ = run("Box 140,-30000,0 150,-29990,0 5")
    a = new_id(t)
    run("Box 140,-30000,8 150,-29990,8 3")
    t, err = call("push_face", id=a, faces=[1], distance=4)
    check(not err and "joined: 1" in t and abs(obj(a).get("box", {}).get("size", [0, 0, 0])[2] - 11) < 1e-6, "push_face into another box joins it", t)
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
