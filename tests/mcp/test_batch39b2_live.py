# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39B2 (docs/commands/batch39_plan.md §39B): the program and documentation problems AI clients hit in the
image-to-model scoring run, live in a test instance of DNURBS of its own (own socket, scratch settings, scratch Claude
Desktop config; the user's DNURBS is never touched). A watchdog stops the instance above 1.5 GB or when one call takes
more than 90 s.

The camera: a click on a face the view does not show turns the view for the click and back after it. SubD: list_faces
of SubDCylinder 6 around (sides at 30, 90 ... degrees; after Rotate -30 at 0, 60 ...); picked SubD parts cleared by
select_parts mode=none, faces=[], select mode=none and Escape. plan: "$name" inside its own step; "$N" after
ExtrudeCrv DeleteInput=Yes follows to the solid. ExtrudeCrv on a standing profile takes the typed distance along the
profile's normal. relations: a stem's top on a revolved shade's flat bottom, the contact its whole area.

    python3 tests/mcp/test_batch39b2_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import math
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39b2-")
sock = os.path.join(tempfile.gettempdir(), "dn39b2-%d.sock" % os.getpid())  # short: a socket path has a length limit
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
    out = []
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


def new_id(text):
    for line in text.splitlines():
        if line.startswith("new: id "):
            return int(line.split()[2].rstrip(","))
    return None


def show(what, text):
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in text.splitlines()[:30])))


def fresh():
    call("send_input", key="Escape")
    run("SelAll")
    run("Delete")


def picked_after_add(oid, face):
    """Adds one face to the picks; the answer lists every face picked now."""
    t, _ = call("select_parts", id=oid, faces=[face], mode="add")
    return t


try:
    # ---- the camera: a click on a face the view does not show turns the view and back
    t, _ = run("Box 0,0,0 100,100,0 100")
    box = new_id(t)
    call("set_camera", view="Perspective", eye=[400, -300, 350], target=[50, 50, 50], lens=50)
    before, _ = call("get_camera", view="Perspective")
    run("ExtractSrf")
    t, err = call("send_input", click=[50, 50, 0])  # the bottom face, turned away from a camera above it
    show("click on the hidden bottom", t)
    after, _ = call("get_camera", view="Perspective")
    call("send_input", key="Escape")
    check(not err and "turned back" in t, "a click on the hidden bottom face says the view was turned for it and back", t)
    def cam(text):
        try:
            d = json.loads(text)
        except ValueError:
            return text
        return {k: d.get(k) for k in ("eye", "target", "direction", "up", "lens", "distance", "roll")}
    check(cam(before) == cam(after), "the camera is as it was after the click", before + "\n----\n" + after)

    # ---- SubD: SubDCylinder 6 around, side faces at 30, 90 ... degrees; after Rotate -30 at 0, 60 ...
    fresh()
    t, _ = run("SubDCylinder AroundFaces=6 VerticalFaces=2 Caps=Yes 0,0,0 30 60")
    cyl = new_id(t)
    t, _ = call("list_faces", id=cyl)

    def side_angles(text):
        out = []
        for r in rows(text):
            n = r.get("normal")
            if isinstance(n, list) and len(n) == 3 and abs(n[2]) < 0.2:
                out.append(round(math.degrees(math.atan2(n[1], n[0])) % 360, 1))
        return sorted(set(out))

    a = side_angles(t)
    check(a == [30.0, 90.0, 150.0, 210.0, 270.0, 330.0], "SubDCylinder 6 around: side faces at 30, 90 ... 330 degrees", str(a) + "\n" + t[:1500])
    call("select", ids=[cyl])
    run("Rotate 0,0,0 -30")
    t, _ = call("list_faces", id=cyl)
    a = side_angles(t)
    check(a == [0.0, 60.0, 120.0, 180.0, 240.0, 300.0], "after Rotate -30: side faces at 0, 60 ... 300 (a face looks along +X)", str(a) + "\n" + t[:1500])

    # ---- SubD picks cleared four ways
    t, _ = run("SubDBox XFaces=2 YFaces=2 ZFaces=2 200,0,0 240,40,0 40")
    sb = new_id(t)
    for how in ["mode=none", "faces=[]", "select none", "Escape"]:
        call("select_parts", id=sb, faces=[0, 1])
        if how == "mode=none":
            t, err = call("select_parts", mode="none")
        elif how == "faces=[]":
            t, err = call("select_parts", id=sb, faces=[])
        elif how == "select none":
            t, err = call("select", mode="none")
        else:
            t, err = call("send_input", key="Escape")
        t2 = picked_after_add(sb, 5)
        check(not err and "%d:5" % sb in t2 and "%d:0" % sb not in t2 and "%d:1" % sb not in t2,
              "picked SubD faces cleared by %s" % how, t + "\n----\n" + t2)
    call("select_parts", mode="none")

    # ---- plan: "$name" inside its own step, "$N" after DeleteInput
    fresh()
    t, err = call("plan", mode="run", steps=[
        {"level": "structure", "kind": "hub with a spoke", "symmetry": "y", "strategy": {"approach": "solid cutting", "why": "one cylinder", "steps": ["the spoke", "moved out", "nothing more"]}, "parts": [{"name": "spoke", "seen": True}]},  # card 39X
        {"level": "relations", "what": "a hub and one spoke", "calls": []},
        {"level": "masses", "name": "spoke", "what": "a spoke, then moved", "calls": [
            {"tool": "run_command", "command": "Cylinder 0,0,0 5 50"},
            {"tool": "select", "ids": ["$spoke"]},
            {"tool": "run_command", "command": "Move 0,0,0 100,0,0"}]},
        {"level": "details", "what": "none"},
        {"level": "commands", "what": "none"}])
    show("plan $spoke in its own step", t)
    t2, _ = call("find_objects", name="spoke")
    check(not err and '"spoke"' in t2 or (not err and "spoke" in t2), "plan: \"$spoke\" inside the step that names spoke runs", t + "\n" + t2)
    s, _ = call("get_scene")
    check("[95,-5,0]" in s, "the spoke was moved by the step's own Move", s[:800])

    fresh()
    t, err = call("plan", mode="run", calls=[
        {"tool": "run_command", "command": "Polyline 0,0,0 0,4000,0 0,2000,1500 Close"},
        {"tool": "select", "ids": ["$1"]},
        {"tool": "run_command", "command": "ExtrudeCrv Solid=Yes DeleteInput=Yes 6000"},
        {"tool": "name_object", "id": "$1", "name": "roof"}])
    show("plan $1 after DeleteInput", t)
    check(not err and '"$1"' in t and "->" in t, "plan: after DeleteInput the answer says \"$1\" now points at the solid", t)
    t2, _ = call("find_objects", name="roof")
    r = rows(t2)
    check(not err and "Polysurface" in t2 or "closed" in t2 or "roof" in t2, "name_object \"$1\" named the extruded solid", t2)

    # ---- ExtrudeCrv on a standing profile: the typed distance along the profile's normal
    fresh()
    t, _ = run("Polyline 0,0,0 0,4000,0 0,2000,1500 Close")
    pl = new_id(t)
    call("select", ids=[pl])
    t, err = run("ExtrudeCrv Solid=Yes 6000")
    show("ExtrudeCrv standing", t)
    sid = new_id(t)
    o = rows(call("get_object", id=sid)[0])[0] if sid else {}
    size = o.get("size") or (o.get("box") or {}).get("size")
    check(not err and sid and o.get("closed") and size and abs(size[0] - 6000) < 1e-6,
          "ExtrudeCrv Solid=Yes 6000 on a YZ section: a closed solid 6000 along X", t + "\n" + json.dumps(o)[:600])

    # ---- relations: a lamp's stem top on the revolved shade's flat bottom
    fresh()
    t, _ = run("Cylinder 0,0,0 7 100")
    stem = new_id(t)
    t, _ = run("Polyline 0,0,100 60,0,100 30,0,180 0,0,180 Close")
    prof = new_id(t)
    call("select", ids=[prof])
    t, _ = run("Revolve 0,0,0 0,0,1 360")
    shade = new_id(t)
    t, err = call("relations", ids=[stem, shade])
    show("relations stem / shade", t)
    areas = [float(x) for x in __import__("re").findall(r'"area":\s*([0-9.]+)', t)]
    check(not err and areas and abs(max(areas) - math.pi * 49) < 0.03 * math.pi * 49,
          "relations: the stem's whole top (153.9) is the contact area", t)
finally:
    dog.stop_flag = True
    try:
        m.close()
    except Exception:  # noqa: BLE001
        pass
    inst.stop()
    if dog.killed:
        print("FAIL the watchdog stopped the instance: %s" % dog.killed)
        failed += 1
    print("peak %.0f MB" % dog.peak)
    print("%s (%d failed)" % ("FAILED" if failed else "passed", failed))
    sys.exit(1 if failed else 0)
