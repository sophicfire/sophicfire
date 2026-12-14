# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 50B (docs/commands/components.md section 7): placing components live, through MCP as an AI client does it.
A round tower made by ExtrudeCrv with history: windows placed on its curved facade (flat and following it), the
placements read back (get_object's "placement", ComponentPlacement Json=Yes), the tower's circle made an ellipse (its
history makes the tower again: the windows are measured again on the new section and cut again, at the same S and Z);
a box with a door and windows and a 35A wall with a window by S and Z; refusals with the nearest that fits; a window
that no longer fits after the host shrinks (not cut, said); undo. Pictures of each. A test instance of its own (socket
/tmp/sf50b.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops
it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_placement_50b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn50b-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf50b.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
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
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]
    return text, bool(res.get("isError"))


def run(line):
    return call("run_command", command=line)[0]


def shot(name):
    dog.call_started = time.time()
    try:
        r = evallib.ask(sock, {"cmd": "screenshot"}, timeout=60)
    finally:
        dog.call_started = None
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def placement(oid):
    t, e = call("get_object", id=oid)
    try:
        return json.loads(t).get("placement", {})
    except ValueError:
        i = t.find("{")
        try:
            return json.loads(t[i:]).get("placement", {}) if i >= 0 else {}
        except ValueError:
            return {}


def view(eye, target, lens=35):
    run("SelNone")
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    time.sleep(1.2)


try:
    run("SetDisplayMode Shaded")
    run("MaxViewport")
    # ---- a round tower with history: radius 8 m, 15 m high
    run("History Record=Yes")
    run("Circle 0,0,0 8000")
    circle = objects()[-1]["id"]
    call("select", ids=[circle])
    t = run("ExtrudeCrv Solid=Yes 15000")
    tower = objects()[-1]["id"]
    check("closed" in t.lower() or "solid" in t.lower() or tower != circle, "a round tower with history", t)
    run("SelNone")
    placed = []
    for s, z, panel, w in ((3000, 1200, "Follow", 2400), (6500, 1200, "Flat", 1500), (3000, 5200, "Follow", 2400), (6500, 5200, "Flat", 1500),
                           (3000, 9200, "Follow", 2400), (6500, 9200, "Flat", 1500)):
        t = run("PlaceComponent Type=facade-punched Host=%d Mode=Facade S=%d Z=%d Width=%d Height=2200 Panel=%s" % (tower, s, z, w, panel))
        check("placed on" in t, "tower window S=%d Z=%d %s" % (s, z, panel), t)
        placed.append(objects()[-1]["id"])
    p = placement(placed[0])
    check(p.get("mode") == "facade" and abs(p.get("s", 0) - 3000) < 1e-6 and abs(p.get("z", 0) - 1200) < 1e-6 and p.get("state") == "cut" and p.get("panel") == "follow",
          "get_object reads the placement (s, z, piece, state)", p)
    run("SelNone")  # (with a selection it lists only the selected ones)
    t = run("ComponentPlacement Json=Yes")
    try:
        lst = json.loads(t[t.find("[{"):t.rfind("}]") + 2])
    except ValueError:
        lst = []
    check(len(lst) == 6 and all(x.get("state") == "cut" for x in lst), "ComponentPlacement Json=Yes: six cut", t[:600])
    # A flat panel too wide for the curve: refused, with what fits.
    t = run("PlaceComponent Type=facade-punched Host=%d S=12000 Z=1200 Width=3600 Height=2200 Panel=Flat" % tower)
    check("refused" in t and "too curved for a flat panel" in t and "Nearest that fits: Width=" in t, "a flat panel too wide for the curve is refused", t)
    box0 = [o for o in objects() if o["id"] == tower][0]
    view([-6000, -30000, 9000], [-4000, 0, 6500], 40)
    check(shot("50b_tower_before"), "tower: before the form changes")
    # The circle becomes an ellipse (its history makes the tower again): the windows stay at their S and Z.
    call("select", ids=[circle])
    t = run("ScaleNU 0,0,0 1.4,0.8,1")
    run("SelNone")
    time.sleep(0.5)
    to, e = call("get_object", id=tower)
    check('"openings_placed":6' in to.replace(" ", ""), "the tower knows its six components", to[:400])
    box1 = [o for o in objects() if o["id"] == tower][0]
    check(json.dumps(box1.get("size", box1.get("box", ""))) != json.dumps(box0.get("size", box0.get("box", ""))), "its history made the tower an ellipse", [box0, box1])
    p2 = placement(placed[0])
    check(abs(p2.get("s", 0) - 3000) < 1e-6 and abs(p2.get("z", 0) - 1200) < 1e-6 and p2.get("state") == "cut", "after the ellipse: S and Z kept, cut", p2)
    bm = [placement(i).get("bottom_middle") for i in placed]
    check(all(b for b in bm) and abs((bm[0] or [0])[0]) > 1, "the windows moved with the facade", bm)
    t = run("ComponentPlacement")
    check(t.count("; cut") >= 5, "ComponentPlacement after the change", t[:900])
    view([-6000, -30000, 9000], [-4000, 0, 6500], 40)
    check(shot("50b_tower_after_ellipse"), "tower: after the ellipse")
    # ---- a box: a door and windows
    run("Box 30000,-2000,0 42000,-1700,0 6000")
    box = objects()[-1]["id"]
    for line in ("PlaceComponent Type=arch-door Host=%d S=6000 Z=0 Width=1200 Height=2400" % box,
                 "PlaceComponent Type=arch-window Host=%d S=2400 Z=900 Width=1500 Height=1600" % box,
                 "PlaceComponent Type=arch-window Host=%d S=9600 Z=900 Width=1500 Height=1600" % box,
                 "PlaceComponent Type=facade-ribbon Host=%d S=6000 Z=3600 Width=9000 Height=1200" % box):
        t = run(line)
        check("placed on" in t, line.split(" Host")[0] + " on the box", t)
    # Refusals: past the edge, over the door, at the corner.
    t = run("PlaceComponent Type=arch-window Host=%d S=11800 Z=900 Width=1500 Height=1600" % box)
    check("refused" in t and "past the host's edge" in t and "Nearest that fits: S=" in t, "past the edge: refused", t)
    t = run("PlaceComponent Type=arch-window Host=%d S=6300 Z=900 Width=1500 Height=1600" % box)
    check("refused" in t and "overlaps" in t and "Nearest that fits" in t, "over the door: refused", t)
    t = run("PlaceComponent Type=arch-window Host=%d S=500 Z=900 Width=600 Height=1600" % box)
    check("refused" in t and "from a corner" in t and "Nearest that fits: S=600" in t, "at the corner: refused", t)
    view([36000, -16000, 5500], [36000, -1800, 2800], 35)
    check(shot("50b_box_door_windows"), "box: door and windows")
    # The box shrinks to 8 m long: the window at S=9600 no longer fits (not cut, said).
    call("select", ids=[box])
    t = run("Scale1D 30000,-2000,0 0.6667 31000,-2000,0")
    run("SelNone")
    st = [placement(i) for i in [o["id"] for o in objects()]]
    notcut = [x for x in st if x.get("state") == "not cut"]
    check(len(notcut) >= 1 and "past the host's edge" in notcut[0].get("why", ""), "box shrunk: the far window is not cut, and says why", t + "\n" + json.dumps(notcut)[:600])
    check("does not fit any more" in t, "the step said so", t)
    check(shot("50b_box_shrunk_refused"), "box shrunk: a window that no longer fits")
    t, e = call("undo")
    st = [placement(o["id"]) for o in objects()]
    check(not [x for x in st if x.get("state") == "not cut"], "undo: every window fits again", t)
    # ---- a 35A wall: a window by S and Z is its along and sill
    t = run("ArchWall Thickness=250 0,30000 10000,30000 Enter")
    wall = [o["id"] for o in objects() if "wall" in str(o.get("arch", "")).lower() or "wall" in str(o.get("kind", "")).lower()]
    wall = wall[-1] if wall else objects()[-1]["id"]
    t = run("PlaceComponent Type=arch-window Host=%d S=3000 Z=900" % wall)
    check("placed in" in t, "35A wall: window by S and Z", t)
    win = objects()[-1]["id"]
    to, e = call("get_object", id=win)
    check('"along":3000' in to.replace(" ", "") and '"placement"' in to, "35A window: along = S, and its placement read", to[:800])
    call("select", ids=[win])
    t = run("MoveComponent S=20000")
    check("refused" in t and "past the wall's end" in t, "35A window moved past the end: refused", t)
    # ---- host deleted: its components go too
    call("select", ids=[box])
    t = run("Delete")
    check("went with their host" in t, "the box deleted: its components went with it, said", t)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
