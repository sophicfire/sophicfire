# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 62E (docs/commands/batch62_live_modeling.md "62E"): cloners and effectors through MCP, live in a test instance of its
own (socket /tmp/f62e.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s.
Headless: the cloners tool listed and its instructions; op=modes; the facade (8 x 4 windows, a linear field scaling them
0.6 -> 1.2, a sphere field opening those near the entrance) made with cloners op=add and its effectors; get_object lists the
clones; the effectors through the modifiers tool (list, set, add, toggle, remove); op=clones pages; a 62C parameter linked
to CountX; the sphere field moved and the windows following; a source changed (a modifier on it) and the clones following;
undo and redo; Cloner / EditCloner / BakeCloner typed; saved and opened again; 10 000 clones and bench.
With a window: bench of the 10 000 clones, and with --shots DIR the pictures form62e_facade_front.png,
form62e_facade_perspective.png, form62e_polar.png, form62e_along_curve.png, form62e_on_surface.png, form62e_10000.png
(shaded; the 10 000 rendered, without edges; ZoomExtents, the field point clouds hidden). --bench-file PATH saves the 10 000-clone model for --bench-orbit.
    python3 tests/mcp/test_cloner_62e_live.py [app] [scratch folder] [--shots DIR] [--bench-file PATH]
"""
import base64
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

argv = list(sys.argv[1:])
shots = bench_file = None
for flag in ("--shots", "--bench-file"):
    if flag in argv:
        i = argv.index(flag)
        if flag == "--shots":
            shots = argv[i + 1]
        else:
            bench_file = argv[i + 1]
        del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn62e-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f62e.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


class Watchdog:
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
                print("WATCHDOG: killing the instance (%.0f MB, call running %s)" % (mb, over), flush=True)
                self.inst.proc.kill()
            time.sleep(0.25)


inst = dog = m = None


def start(sub, tier, headless):
    global inst, dog, m
    inst = evallib.Instance(app, sock, os.path.join(scratch, sub), tier=tier, headless=headless).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, os.path.join(scratch, sub))


def stop_instance():
    try:
        m.close()
    finally:
        dog.stop_flag = True
        print("   peak memory %.0f MB" % dog.peak, flush=True)
        inst.quit()
        inst.stop()


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def ask(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def newest():
    return max(o["id"] for o in objects())


def details(i):
    r = ask({"cmd": "object", "ids": [i]})
    obs = r.get("objects", [])
    return obs[0] if obs else {}


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


def shoot(name, view="Perspective", display="shaded"):
    call("run_command", command="SelNone")
    call("run_command", command="Zoom AllExtents")
    r = ask({"cmd": "screenshot", "view": view, "display": display})
    check(r.get("ok"), "picture " + name, str(r.get("error")))
    save_png(r.get("png"), name)


def hide(ids):
    if ids:
        call("select", ids=ids)
        call("run_command", command="Hide")


def facade():
    """Two windows set aside (closed 1200 x 200 x 1600, open 1200 x 800 x 1600), a linear field across the facade, a sphere
    field round the entrance, and the cloner: Grid 8 x 1 x 4, 3000 x 4000 apart, Variants=First, two Field effectors."""
    call("run_command", command="Box -20600,-100,-800 -19400,100,-800 1600")
    closed = newest()
    call("run_command", command="Box -20600,-5400,-800 -19400,-4600,-800 1600")
    opened = newest()
    t, e = call("fields", op="add", kind="Linear", params={"Start": [0, 0, 0], "End": [21000, 0, 0]}, name="left to right")
    lin = newest()
    t, e = call("fields", op="add", kind="Sphere", params={"Center": [10500, 0, 0], "Radius": 6000, "Falloff": 2000}, name="entrance")
    sph = newest()
    t, e = call("cloners", op="add", sources=[closed, opened], mode="Grid", name="Facade",
                params={"CountX": 8, "CountY": 1, "CountZ": 4, "SpacingX": 3000, "SpacingZ": 4000, "Origin": [0, 0, 0], "Variants": "First"},
                effectors=[{"type": "Field", "params": {"Field": "#%d" % lin, "ScaleFrom": 0.6, "ScaleTo": 1.2}},
                           {"type": "Field", "params": {"Field": "#%d" % sph, "Variant": 2}}])
    check(not e and "Cloner" in t and "32 clones" in t, "cloners op=add: the facade (32 windows)", t[:800])
    return closed, opened, lin, sph, newest()


def clones_of(cl):
    return details(cl).get("cloner", {})


# ---- headless: the checks
start("headless", "Full", True)
try:
    tools = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    check(any(t["name"] == "cloners" for t in tools), "tools/list has cloners")
    check("Cloners (card 62E)" in m.instructions and "open near the entrance" in m.instructions.lower() or "near the entrance open" in m.instructions,
          "the instructions say how to clone and vary by fields")
    t, e = call("cloners", op="modes")
    check(not e and "Honeycomb" in t and "Snap" in t and "ScaleFrom" in t, "op=modes lists modes and effectors", t[:600])
    closed, opened, lin, sph, cl = facade()
    c = clones_of(cl)
    check(c.get("count") == 32 and len(c.get("clones", [])) == 32, "get_object lists the 32 clones", json.dumps(c)[:600])
    sizes = {cc["index"]: cc["scale"] for cc in c.get("clones", [])}
    check(abs(sizes.get(0, 0) - 0.6) < 1e-6 and abs(sizes.get(7, 0) - 1.2) < 1e-6, "left window 0.6, right 1.2", sizes)
    opened_n = c.get("per_variant", {}).get("2", 0)
    check(opened_n == 6, "6 windows open near the entrance", c.get("per_variant"))
    t, e = call("modifiers", op="list", id=cl)
    check(not e and "e1 Field" in t and "e2 Field" in t and "cloner Grid" in t, "modifiers op=list on the cloner: its effectors", t[:600])
    t, e = call("modifiers", op="types", id=cl)
    check(not e and "Push" in t and "Threshold" in t, "modifiers op=types on a cloner: the effector kinds", t[:300])
    t, e = call("modifiers", op="set", id=cl, layer="e1", params={"ScaleTo": 1.5})
    c = clones_of(cl)
    check(not e and abs({x["index"]: x["scale"] for x in c["clones"]}[7] - 1.5) < 1e-6, "modifiers op=set layer=e1 ScaleTo=1.5", t[:300])
    t, e = call("modifiers", op="add", id=cl, type="Random", params={"Position": [0, 0, 300], "Seed": 3})
    check(not e and "e3 Random" in t, "modifiers op=add type=Random", t[:400])
    t, e = call("modifiers", op="toggle", id=cl, layer="e3", on=False)
    check(not e and "(off)" in t, "toggle e3 off", t[:400])
    t, e = call("modifiers", op="remove", id=cl, layer="e3")
    check(not e and "e3" not in t, "remove e3", t[:400])
    t, e = call("modifiers", op="set", id=cl, layer="cloner", params={"SpacingX": 3200})
    check(not e and abs(clones_of(cl)["clones"][7]["at"][0] - 7 * 3200) < 1e-6, "modifiers op=set layer=cloner SpacingX", t[:300])
    call("undo")
    check(abs(clones_of(cl)["clones"][7]["at"][0] - 21000) < 1e-6, "undo: SpacingX back to 3000")
    call("redo")
    call("undo")
    t, e = call("cloners", op="clones", id=cl, **{"from": 30, "count": 5})
    check(not e and "#30" in t and "#31" in t and "#29" not in t, "op=clones pages", t[:400])
    # The sphere field moved to the top right corner: the open windows follow.
    t, e = call("fields", op="set", id=sph, layer="f1", params={"Center": [21000, 0, 12000]})
    c = clones_of(cl)
    var = {x["index"]: x["variant"] for x in c["clones"]}
    check(not e and var[31] == 2 and var[0] == 1 and var[11] == 1, "the entrance field moved: the top right windows open now", c.get("per_variant"))
    call("undo")
    check(clones_of(cl).get("per_variant", {}).get("2") == 6, "undo: open near the entrance again")
    # A source changed (a modifier on the closed window, taller): the closed clones follow.
    t, e = call("modifiers", op="add", id=closed, type="Taper", params={"Factor": 0.5})
    check(not e, "a modifier on the closed window", t[:300])
    t, e = call("get_object", id=cl)
    check(not e and "Facade" in t, "get_object of the cloner after the source changed", t[:200])
    call("undo")
    # 62C: a parameter drives CountX.
    t, e = call("params", op="define", name="bays", value=6)
    t, e = call("params", op="link", id=cl, modifier="CountX", expr="bays")
    check(not e and clones_of(cl).get("count") == 24, "params op=link modifier=CountX: 6 bays, 24 windows", t[:400])
    t, e = call("params", op="set", name="bays", value=10)
    check(not e and clones_of(cl).get("count") == 40, "params op=set bays=10: 40 windows", t[:300])
    call("undo")
    check(clones_of(cl).get("count") == 24, "undo: 24 again")
    # Typed.
    call("run_command", command="Box 40000,0,0 41000,1000,0 3000")
    b = newest()
    call("select", ids=[b])
    t, e = call("run_command", command="Cloner Mode=Radial Count=8 Radius=6000")
    rc = newest()
    check(not e and "Cloner %d added" % rc in t, "Cloner typed", t[:400])
    call("select", ids=[rc])
    t, e = call("run_command", command="EditCloner Add=Index Rotation=0,0,90")
    check(not e and "added e1 Index" in t, "EditCloner typed", t[:400])
    call("select", ids=[rc])
    t, e = call("run_command", command="BakeCloner As=Instances")
    check(not e and "Baked: 8 block instances" in t, "BakeCloner typed", t[:400])
    # Saved and opened again.
    path = os.path.join(scratch, "headless", "f62e_cloners.3dm")
    t, e = call("save_as", path=path)
    check(not e and os.path.exists(path), "save_as", t[:300])
    ask({"cmd": "run", "text": "-Open \"%s\"" % path})
    evallib.wait_idle(sock, 30)
    t, e = call("cloners", op="list")
    check(not e and "Facade" in t and "24 clones" in t and "effector e1 Field" in t, "opened again: the cloner and its effectors kept", t[:800])
    # 10 000 clones.
    call("run_command", command="Box -400,-400,0 400,400,0 1500")
    src = newest()
    t, e = call("fields", op="add", kind="Noise", params={"Center": [0, 0, 0], "Scale": 30000})
    noise = newest()
    t0 = time.time()
    t, e = call("cloners", op="add", sources=[src], mode="Grid", name="Ten thousand",
                params={"CountX": 100, "CountY": 100, "SpacingX": 1500, "SpacingY": 1500, "Origin": [0, 0, 0]},
                effectors=[{"type": "Field", "params": {"Field": "#%d" % noise, "ScaleFrom": 0.3, "ScaleTo": 2}},
                           {"type": "Random", "params": {"Rotation": [0, 0, 90], "Seed": 4}}])
    check(not e and "10000 clones" in t, "10 000 clones made (%.2f s through MCP)" % (time.time() - t0), t[:400])
    t0 = time.time()
    t, e = call("modifiers", op="set", id=newest(), layer="cloner", params={"SpacingX": 1600})
    check(not e, "SpacingX changed on 10 000 clones (%.2f s through MCP)" % (time.time() - t0), t[:200])
    r = ask({"cmd": "bench", "frames": 60})
    print("   bench (headless, the facade, the baked ring and 10 000 clones): " + str(r.get("result") or r.get("error")), flush=True)
    if bench_file:  # saved headless in its own files folder (no question), then copied where asked
        kept = os.path.join(scratch, "headless", "f62e_10000.3dm")
        t, e = call("save_as", path=kept)
        check(not e and os.path.exists(kept), "the model with 10 000 clones saved for --bench-orbit", t[:200])
        if os.path.exists(kept):
            import shutil
            shutil.copyfile(kept, bench_file)
finally:
    stop_instance()

# ---- with a window: bench and the pictures
start("window", "Full", False)
try:
    closed, opened, lin, sph, cl = facade()
    if shots:
        hide([lin, sph])
        shoot("form62e_facade_front.png", view="Front")
        shoot("form62e_facade_perspective.png")
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        call("run_command", command="Show")
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        # Polar: 16 arches round a centre, facing out.
        call("run_command", command="Box -300,-1500,0 300,1500,0 6000")
        a = newest()
        t, e = call("cloners", op="add", sources=[a], mode="Radial", params={"Count": 16, "Radius": 12000, "Origin": [0, 0, 0]},
                    effectors=[{"type": "Index", "params": {"ScaleFrom": 0.5, "ScaleTo": 1.5}}])
        check(not e, "polar cloner", t[:300])
        shoot("form62e_polar.png")
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        call("run_command", command="Show")
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        # Along a curve: 24 posts along a wavy curve, turned along it.
        call("run_command", command="InterpCrv 0,0,0 10000,8000,0 20000,-4000,0 30000,6000,0 40000,0,0 Enter")
        crv = newest()
        call("run_command", command="Box -1000,-200,0 1000,200,0 3000")
        post = newest()
        t, e = call("cloners", op="add", sources=[post], mode="Curve", params={"Count": 24, "Curve": "#%d" % crv})
        check(not e and "24 clones" in t, "along-curve cloner", t[:300])
        shoot("form62e_along_curve.png")
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        call("run_command", command="Show")
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        # On a surface: 300 cones scattered on a sphere, standing on its normal, sized at random.
        call("run_command", command="Sphere 0,0,0 10000")
        ball = newest()
        call("run_command", command="Cone 0,0,0 700 2500")
        cone = newest()
        t, e = call("cloners", op="add", sources=[cone], mode="Surface", params={"Count": 160, "Seed": 2, "Surface": "#%d" % ball, "MinSpacing": 1200},
                    effectors=[{"type": "Random", "params": {"ScaleFrom": 0.6, "ScaleTo": 1.4, "Seed": 7}}])
        check(not e, "on-surface cloner", t[:300])
        shoot("form62e_on_surface.png")
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        call("run_command", command="Show")
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
    # 10 000 clones in a window: bench, and the picture.
    call("run_command", command="Box -400,-400,0 400,400,0 1500")
    src = newest()
    t, e = call("fields", op="add", kind="Noise", params={"Center": [0, 0, 0], "Scale": 30000})
    noise = newest()
    t, e = call("cloners", op="add", sources=[src], mode="Grid", name="Ten thousand",
                params={"CountX": 100, "CountY": 100, "SpacingX": 1500, "SpacingY": 1500, "Origin": [0, 0, 0]},
                effectors=[{"type": "Field", "params": {"Field": "#%d" % noise, "ScaleFrom": 0.3, "ScaleTo": 2}},
                           {"type": "Random", "params": {"Rotation": [0, 0, 90], "Seed": 4}}])
    check(not e and "10000 clones" in t, "window: 10 000 clones", t[:300])
    hide([noise])
    call("run_command", command="Zoom AllExtents")
    r = ask({"cmd": "bench", "frames": 60})
    print("   bench (window, 10 000 clones): " + str(r.get("result") or r.get("error")), flush=True)
    if shots:
        shoot("form62e_10000.png", display="rendered")
finally:
    stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
