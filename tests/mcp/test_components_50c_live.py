# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 50C (docs/commands/batch50_components.md "50C", docs/commands/components.md section 8): the three places on the
one set of components, live through MCP as an AI client does it. A Sketch wall with a window and a door made by
SketchWindow / SketchDoor (attached to the wall: get_object reads their placement), the wall's front pushed out with
SketchPushPull (they go with it), a window's type changed with ArchSet, then ArchRelease; a box with ArchWindow by
type and Place= (a curtain window on the facade, a skylight in plan, a 49B Gothic window by its alias); Building Rules
on a mass picked from the model with a window type by name and Windows As components, baked (each window a component
on the mass) and one changed with ArchSet; the node Place Components on a box. Pictures of each. A test instance of its
own (socket /tmp/sf50c.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a
watchdog stops it above 1.5 GB, when one call takes more than 90 s, or after 90 s with no call.

    python3 tests/mcp/test_components_50c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn50c-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf50c.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    sys.stdout.flush()
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    when no call came for IDLE_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag, self.last = inst, 0.0, None, False, time.time()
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
                print("watchdog: stopping the instance (%.0f MB, %s)" % (mb, "call too long" if over else "idle" if idle else "memory"))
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
        dog.last = time.time()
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
        dog.last = time.time()
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def objects():
    dog.last = time.time()
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def obj(oid):
    t, e = call("get_object", id=oid)
    i = t.find("{")
    try:
        return json.loads(t[i:]) if i >= 0 else {}
    except ValueError:
        return {}


def placement(oid):
    return obj(oid).get("placement", {})


def view(eye, target, lens=35):
    run("SelNone")
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    time.sleep(1.2)


try:
    run("SetDisplayMode Shaded")
    run("MaxViewport")
    # ---- Sketch: a wall 8 m long, 250 thick, 3 m high (a Sketch solid), a window and a door made by the Sketch tools
    run("SketchRectangle Pull=Yes 0,0,0 8000,250 3000")
    wall = objects()[-1]["id"]
    t = run("SketchWindow Type=sketch-window Width=1500 Height=1500 Left=1000 Sill=900 Frame=Yes Attach=Yes")
    t2, e = call("send_input", click=[2000, 0, 1500])
    t3, e = call("send_input", key="Enter")
    win = objects()[-1]["id"]
    p = placement(win)
    check(p.get("type") == "sketch-window" and p.get("mode") == "facade" and p.get("state") == "cut" and abs(p.get("z", 0) - 900) < 1e-6,
          "SketchWindow: attached to the wall (its placement read)", t3 + "\n" + json.dumps(p)[:600])
    check("Attached to the wall" in t3, "the command said it is attached", t3)
    run("SketchDoor Type=sketch-door Width=1000 Height=2200 Left=5000 Frame=Yes Attach=Yes")
    call("send_input", click=[5500, 0, 1000])
    t, e = call("send_input", key="Enter")
    door = objects()[-1]["id"]
    check(placement(door).get("state") == "cut", "SketchDoor: attached too", t)
    run("SketchWindow Type=sketch-window Width=1200 Height=1200 Left=6500 Sill=1000 Frame=Yes Attach=Yes")
    call("send_input", click=[7000, 0, 1600])
    call("send_input", key="Enter")
    win2 = objects()[-1]["id"]
    view([9000, -9000, 4200], [4000, 0, 1300], 35)
    check(shot("50c_sketch_wall_attached"), "picture: a Sketch wall with its window and door")
    # Push the wall's front out 600: the window and the door go with it.
    t = run("SketchPushPull")
    call("send_input", click=[3800, 0, 2600])
    call("send_input", text="600")
    t, e = call("send_input", key="Enter")
    p2 = placement(win)
    bm = p2.get("bottom_middle") or [0, 0, 0]
    check(p2.get("state") == "cut" and abs(bm[1] + 600) < 1 and abs(p2.get("z", 0) - 900) < 1e-6, "pushed out 600: the window went with it", t + "\n" + json.dumps(p2)[:700])
    pd = placement(door)
    check(pd.get("state") == "cut" and abs((pd.get("bottom_middle") or [0, 0, 0])[1] + 600) < 1, "and the door", json.dumps(pd)[:600])
    view([9000, -9500, 4200], [4000, 0, 1300], 35)
    check(shot("50c_sketch_wall_pushed"), "picture: the wall pushed out, the window and door with it")
    # ArchSet: another type of the same recipe (a document's copy with a heavier frame).
    run("ComponentType Duplicate=sketch-window As=heavy-window")
    t = run("ComponentType Edit=heavy-window FrameWidth=140 FrameDepth=200 Style=Step")
    call("select", ids=[win])
    t = run("ArchSet Type=heavy-window Enter")
    check("heavy-window" in t and placement(win).get("type") == "heavy-window", "ArchSet Type= on the Sketch window", t)
    view([4500, -4000, 2000], [1800, 0, 1600], 35)
    check(shot("50c_sketch_window_heavy"), "picture: the window with the heavier Step frame")
    call("select", ids=[win2])
    t = run("MoveComponent DS=-400")
    check("moved" in t, "MoveComponent on a Sketch window", t)
    call("select", ids=[door])
    t = run("ArchRelease")
    check("plain" in t and not placement(door) and not placement(win), "ArchRelease: the wall and its windows are plain geometry", t)

    # ---- a box: ArchWindow by type and Place=
    run("Box 0,6000,0 12000,14000,0 6000")
    box = objects()[-1]["id"]
    call("select", ids=[box])
    t = run("ArchWindow Type=facade-curtain Place=Facade Width=3000 Height=2400 Sill=600 3000,6000,1800")
    check("facade-curtain" in t, "ArchWindow: a curtain window on the box's facade", t)
    call("select", ids=[box])
    t = run("ArchWindow Type=gothic-window Place=Facade 8500,6000,2500")
    check("pointed-window-gothic" in t, "ArchWindow: a Gothic window by its alias", t)
    call("select", ids=[box])
    t = run("ArchWindow Type=sketch-opening Place=Plan Width=1500 Height=1500 6000,10000,6000")
    check("plan X=6000 Y=10000" in t, "ArchWindow: a skylight in plan", t)
    call("select", ids=[box])
    run("ArchWindow Type=Default Place=Facade Escape")
    view([16000, -4000, 9000], [6000, 8000, 2500], 35)
    check(shot("50c_box_archwindow_types"), "picture: curtain, Gothic and skylight on a box")

    # ---- Building Rules on a mass from the model: a window type by name, windows as components, baked
    run("Box 30000,0,0 46000,10000,0 6600")
    mass = objects()[-1]["id"]
    run("ComponentType Duplicate=facade-punched As=deep-punched")
    run("ComponentType Edit=deep-punched FrameWidth=150 Mullion=120")
    g = {"nodes": [{"name": "m", "kind": "model.pick", "refs": {"object_ids": [mass]}},
                   {"name": "b", "kind": "arch.building", "set": {"Function": "residential", "Window": "deep-punched", "Windows As": "components"}}],
         "links": ["m.Geometry -> b.Masses"]}
    t, e = call("nodes", op="build", nodes=g["nodes"], links=g["links"], clear=True)
    print("     " + t[:1500].replace("\n", "\n     "))
    check(not e and "error" not in t.lower()[:200], "nodes: Building Rules with windows as components", t[:800])
    before = len(objects())
    t, e = call("nodes", op="bake", ids=[2])
    obs = objects()
    placedWins = [o["id"] for o in obs[before:] if placement(o["id"]).get("state") == "cut"] if len(obs) - before < 200 else []
    check(len(placedWins) > 5, "baked: the windows are components placed on the mass", t[:600] + " / %d placed" % len(placedWins))
    pw = placement(placedWins[0]) if placedWins else {}
    pm = obj(mass)
    check((pw.get("host") or {}).get("id") == mass, "the mass is their host", json.dumps(pw)[:600] + " / openings_placed " + str(pm.get("openings_placed")))
    if placedWins:
        call("select", ids=[placedWins[0]])
        t = run("ArchSet Type=facade-curtain Enter")
        check("facade-curtain" in t, "a baked window's type changed with ArchSet", t)
    call("select", ids=[mass])
    run("Hide")
    view([24000, -16000, 12000], [38000, 5000, 3300], 35)
    check(shot("50c_building_windows_components"), "picture: a baked building, its windows components on the (hidden) mass")
    run("Show")

    # ---- the node Place Components on a box
    run("Box 0,30000,0 10000,30300,0 3000")
    host = objects()[-1]["id"]
    g = {"nodes": [{"name": "h", "kind": "model.pick", "refs": {"object_ids": [host]}},
                   {"name": "c", "kind": "arch.component", "set": {"Type": "facade-punched", "Parameters": "frame_width=120 mullion=90"}},
                   {"name": "p", "kind": "arch.place", "set": {"Mode": "facade", "S": [1500, 4000, 6500, 9900], "Z": "900", "Width": "1400", "Height": "1600"}}],
         "links": ["h.Geometry -> p.Host", "c.Type -> p.Component"]}
    t, e = call("nodes", op="build", nodes=g["nodes"], links=g["links"], clear=True)
    check(not e, "nodes: Place Components", t[:800])
    check("refused" in t.lower(), "the last one goes past the end: refused (said)", t[:1500])
    call("select", ids=[host])
    run("Hide")
    view([5000, 22000, 3500], [5000, 30150, 1500], 35)
    check(shot("50c_node_place_components"), "picture: Place Components (node preview)")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
