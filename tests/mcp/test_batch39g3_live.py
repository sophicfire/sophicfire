# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39G3 (docs/commands/batch39_plan.md §39G): plan, part selection and a twisting array, live in a test instance of
DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A
watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

- select_parts where= on a SubD, inside a plan and on its own (the same answer): {"z": 300} takes faces lying in the
  plane, so a SubD cylinder's side faces round that height are not taken; the answer names the nearest faces and how to
  pick by centre; {"centre": {"z": ...}} picks them, and the plan runs;
- an option no prompt offered (Cylinder Direction=X) inside a layered plan: a warning at the head of the answer with the
  options the command does take; the step's name goes to the body the step made first, not to the cylinder made after
  it, and "$name" inside the step is the body too;
- a twisting tower in one step: ArrayLinear Twist=4.5 Scale=0.98, 20 plates, one undo step; the number of calls.

    python3 tests/mcp/test_batch39g3_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39g3-")
sock = os.path.join(tempfile.gettempdir(), "dn39g3-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
calls_made = 0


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
    global calls_made
    calls_made += 1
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


def new_id(text):
    for line in text.splitlines():
        if line.startswith("new: id "):
            return int(line.split()[2].rstrip(","))
    return None


def fresh():
    call("send_input", key="Escape")
    run("SelAll")
    run("Delete")


def objects():
    t, _ = call("get_scene")
    out = []
    for line in t.splitlines():
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


try:
    # ---- 1. select_parts where= on a SubD, in a plan and on its own
    fresh()
    t, err = run("SubDCylinder AroundFaces=6 VerticalFaces=2 Caps=Yes 0,0,0 200 600")
    sd = new_id(t)
    check(sd is not None, "a SubD cylinder 600 high, two faces up", t)
    lf, _ = call("list_faces", id=sd)
    print("  list_faces: " + " | ".join(lf.splitlines()[:4]))
    alone, err_alone = call("select_parts", id=sd, where={"z": 300})
    check(err_alone and "Nearest faces:" in alone, "on its own, where={\"z\": 300}: nothing lies in the plane; the nearest faces are named", alone)
    t, err = call("plan", mode="dry_run", calls=[
        {"tool": "run_command", "command": "SubDCylinder AroundFaces=6 VerticalFaces=2 Caps=Yes 1000,0,0 200 600"},
        {"tool": "select_parts", "id": "$1", "where": {"z": 300}}])
    check("call 2 of 2 fails" in t and "Nearest faces:" in t, "in a plan, the same condition fails the same way and names the nearest faces", t)
    lone = alone[alone.find("Nearest faces:"):].split(" centre (")[0]
    check(lone.split(":")[0] in t, "in a plan and on its own the answer is the same kind", lone)
    alone150, err150 = call("select_parts", id=sd, where={"z": 150})
    check(err150 and 'where={"centre": {"z": 150}}' in alone150,
          "where={\"z\": 150} (the side faces' centres): told that 6 faces have their centre there and how to pick them", alone150)
    t, err = call("plan", mode="run", calls=[
        {"tool": "run_command", "command": "SubDCylinder AroundFaces=6 VerticalFaces=2 Caps=Yes 1000,0,0 200 600"},
        {"tool": "select_parts", "id": "$1", "where": {"centre": {"z": 450}}},
        {"tool": "run_command", "command": "ExtrudeSubD 100"}])
    check(not err and "plan done" in t and "6 faces met the condition" in t, "in a plan, where={\"centre\": {\"z\": 450}} picks the upper ring and ExtrudeSubD runs", t)
    t2, err2 = call("select_parts", id=sd, where={"centre": {"z": 150}, "side": "+x"})
    check(not err2 and "faces met the condition" in t2, "on its own, centre with side: the lower ring's +x half", t2)
    call("select_parts", mode="none")

    # ---- 2. an option not used inside a layered plan: a warning; the name stays on the body
    fresh()
    t, err = call("plan", mode="run", steps=[
        {"level": "structure", "kind": "bracket", "symmetry": "y", "strategy": {"approach": "solid cutting", "why": "a plate and a pin", "steps": ["the plate", "the pin", "nothing more"]}, "parts": [{"name": "bracket", "seen": True}]},  # card 39X
        {"level": "relations", "what": "a plate with a cross pin", "calls": []},
        {"level": "masses", "name": "bracket", "what": "the plate, then a pin across it", "calls": [
            {"tool": "run_command", "command": "Box 0,0,0 100,40,0 6"},
            {"tool": "run_command", "command": "Cylinder Direction=X 50,20,-10 5 30"},
            {"tool": "select", "ids": ["$bracket"]}]},
        {"level": "details", "what": "none"},
        {"level": "commands", "what": "none"}])
    print("  plan answer head: " + " | ".join(t.splitlines()[:3]))
    check(not err and "warning: call 2: Cylinder: option Direction=X was not used (its options:" in t and "Axis" in t,
          "the unused option is a warning at the head, with the options Cylinder takes (Axis)", t)
    objs = objects()
    named = [o for o in objs if o.get("name") == "bracket"]
    box_ok = len(named) == 1 and abs(named[0].get("size", [0, 0, 0])[2] - 6) < 1e-6
    check(box_ok, "only the plate is named 'bracket' (the cylinder made after it is not)", json.dumps(objs)[:900])
    check("not named (made by a call with an option not used" in t, "the answer says the cylinder was not named and why", t)
    check("inside its step is #" in t and "the first object the step made" in t, "\"$bracket\" inside the step is the plate (the answer says which)", t)
    plate_id = named[0]["id"] if named else -1
    sel = [o["id"] for o in objs if o.get("selected")]
    check(sel == [plate_id], "select $bracket selected the plate", json.dumps(objs)[:600])

    # a step that only changes an object names nothing
    t, err = call("plan", mode="run", steps=[
        {"level": "structure", "kind": "bracket", "symmetry": "y", "strategy": {"approach": "solid cutting", "why": "a plate and a pin", "steps": ["the plate", "the pin", "nothing more"]}, "parts": [{"name": "bracket", "seen": True}]},  # card 39X
        {"level": "relations", "what": "move the plate", "calls": []},
        {"level": "masses", "name": "moved", "what": "the plate moved up", "calls": [
            {"tool": "select", "ids": [plate_id]},
            {"tool": "run_command", "command": "Move 0,0,0 0,0,100"}]},
        {"level": "details", "what": "none"},
        {"level": "commands", "what": "none"}])
    objs = objects()
    check(not err and "made nothing new, so nothing is named 'moved'" in t and not [o for o in objs if o.get("name") == "moved"]
          and [o for o in objs if o.get("name") == "bracket"], "a step that only changed the plate names nothing (it keeps 'bracket')", t)

    # ---- 3. a twisting tower in one step, one undo
    fresh()
    before = calls_made
    t, err = call("plan", mode="run", calls=[
        {"tool": "run_command", "command": "Box -1000,-500,0 1000,500,0 200"},
        {"tool": "run_command", "command": "ArrayLinear Twist=4.5 Scale=0.98 20 0,0,0 0,0,300", "expect": {"new": 19}}])
    tower_calls = calls_made - before
    check(not err and "plan done" in t and "19 copies made" in t, "twisting tower: 20 plates in one plan of two calls", t)
    objs = objects()
    check(len(objs) == 20, "20 plates", str(len(objs)))
    top = max(objs, key=lambda o: o.get("min", [0, 0, 0])[2]) if objs else {}
    k, ang = 0.98 ** 19, math.radians(85.5)
    w = k * (2000 * abs(math.cos(ang)) + 1000 * abs(math.sin(ang)))
    d = k * (2000 * abs(math.sin(ang)) + 1000 * abs(math.cos(ang)))
    sz = top.get("size", [0, 0, 0])
    check(abs(sz[0] - w) < 1 and abs(sz[1] - d) < 1 and abs(sz[2] - 200) < 1e-6 and abs(top.get("min", [0, 0, 0])[2] - 5700) < 1e-6,
          "the top plate: turned 85.5 degrees, 0.98^19 across, 200 thick, at 5700", "%s want %.1f x %.1f x 200" % (json.dumps(top), w, d))
    t, err = call("undo")
    check(not err and len(objects()) == 0, "one undo takes the whole tower back", t)
    print("calls for the twisting tower: %d (one plan; the 39F scoring run took 58)" % tower_calls)
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
