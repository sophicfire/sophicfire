# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 62D (docs/commands/batch62_live_modeling.md "62D"): fields through MCP, live in a test instance of its own (socket
/tmp/f62d.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog stops
it above 1.5 GB or when one call takes more than 90 s.
The fields tool listed and its intent sentences in the instructions; op=kinds; a sphere field made and sampled; it masks a
twisted column's layer (fields op=mask) and the twist follows the field (moved away: no twist; moved back: twist); a
second layer (linear x sphere); get_object lists the layers; the mask set through modifiers op=set Mask too; AddField /
EditField typed; undo and redo; saved and opened again with the field and the mask kept. With a window: a handle dragged
with fields_ui (each frame timed, one undo step) and the pictures.
With --shots DIR it saves form62d_field_gradient_handles.png (a field selected: its gradient and handles),
form62d_twist_in_sphere.png (a column twisted only inside a sphere field) and form62d_two_layer_field.png (linear x
sphere), shaded in Perspective, ZoomExtents first.
    python3 tests/mcp/test_fields_62d_live.py [app] [scratch folder] [--shots DIR]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn62d-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f62d.sock"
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


def size_of(i):
    for o in objects():
        if o["id"] == i:
            return o.get("size")
    return None


def newest():
    return max(o["id"] for o in objects())


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


def column(x=0):
    """A 4 x 4 x 24 box, twisted 180 degrees about its height (layer m1)."""
    call("run_command", command="Box %g,0,0 %g,4,0 24" % (x, x + 4))
    c = newest()
    t, e = call("modifiers", op="add", id=c, type="Twist", params={"Degrees": 180})
    check(not e, "column %d twisted" % c, t[:300])
    return c


def sphere_field(center, radius=9, falloff=6, name="near the top"):
    t, e = call("fields", op="add", kind="Sphere", params={"Center": center, "Radius": radius, "Falloff": falloff}, name=name)
    check(not e and "field object" in t, "a sphere field made", t[:500])
    return newest()


def shoot(name, select=None):
    call("run_command", command="SelNone")
    call("run_command", command="ZoomExtents")
    if select:
        call("select", ids=select)
    r = ask({"cmd": "screenshot", "view": "Perspective", "display": "shaded"})
    check(r.get("ok"), "picture " + name, str(r.get("error")))
    save_png(r.get("png"), name)


# ---- headless: the checks
start("headless", "Full", True)
try:
    tools = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    check(any(t["name"] == "fields" for t in tools), "tools/list has fields")
    check("Fields (card 62D)" in m.instructions and "gets bigger from left to right" in m.instructions and "open near the entrance" in m.instructions,
          "the instructions say how intents map to fields")
    t, e = call("fields", op="kinds")
    check(not e and "Linear:" in t and "Say:" in t and "Image:" in t, "op=kinds", t[:600])
    col = column()
    twisted = size_of(col)
    f = sphere_field([2, 2, 22])
    t, e = call("fields", op="sample", id=f, points=[[2, 2, 22], [2, 2, 16], [2, 2, 0]])
    check(not e and "[2,2,22] 1" in t and "[2,2,16] 0.5" in t and "[2,2,0] 0" in t, "op=sample: 1 at the centre, 0.5 half way down the falloff, 0 far", t)
    t, e = call("fields", op="mask", object=col, layer="m1", id=f)
    check(not e and "masked by field %d" % f in t, "op=mask: the twist masked by the field", t[:500])
    masked = size_of(col)
    t, e = call("get_object", id=col)
    check("field object %d (Sphere)" % f in t and "mask_means" in t, "get_object: the layer's mask and what it means", t[-1500:])
    t, e = call("get_object", id=f)
    check('"kind":"Sphere"' in t.replace(" ", "") or "Sphere" in t, "get_object lists the field's layers", t[-1200:])
    # The twist follows the field: away, nothing twists (a plain 4 x 4 box); back, the top twists.
    t, e = call("fields", op="set", id=f, layer="f1", params={"Center": [2, 2, 80]})
    away = size_of(col)
    check(not e and "1 object it masks followed" in t and away and abs(away[0] - 4) < 1e-3 and abs(away[1] - 4) < 1e-3,
          "the field moved away: the column untwisted (4 x 4)", (t[:300], away))
    t, e = call("fields", op="set", id=f, layer="f1", params={"Center": [2, 2, 22]})
    back = size_of(col)
    check(back and abs(back[0] - masked[0]) < 1e-6 and back[0] > 4.2, "moved back: twisted at the top again", (masked, back, twisted))
    call("undo")
    check(abs(size_of(col)[0] - 4) < 1e-3, "undo: the field away again, the column untwisted", size_of(col))
    call("redo")
    check(abs(size_of(col)[0] - masked[0]) < 1e-6, "redo", size_of(col))
    # A second layer: linear x sphere.
    t, e = call("fields", op="add", id=f, kind="Linear", params={"Start": [0, 0, 0], "End": [0, 0, 24]})
    check(not e and "f2 Linear Blend=Multiply" in t, "a second layer: Linear, multiplied", t[:600])
    t, e = call("fields", op="sample", id=f, points=[[2, 2, 22], [2, 2, 12]], layers=True)
    check(not e and "layers:" in t, "op=sample layers=true gives each layer's value", t)
    # The mask through modifiers op=set too.
    col2 = column(10)
    t, e = call("modifiers", op="set", id=col2, layer="m1", params={"Mask": "#%d" % f})
    check(not e and "mask" in call("get_object", id=col2)[0], "modifiers op=set params={Mask: #field}", t[:300])
    t, e = call("fields", op="list")
    check(not e and ("masks modifier layers of objects %d, %d" % (col, col2)) in t, "op=list says which objects a field masks", t[:600])
    # Typed: AddField, EditField.
    call("select", ids=[col])
    t, e = call("run_command", command="AddField Type=Linear")
    ramp = newest()
    check(not e and "Field object %d added" % ramp in t, "AddField typed (a ramp along the column's height)", t[:400])
    call("select", ids=[ramp])
    t, e = call("run_command", command="EditField Layer=f1 ClampMax=0.5")
    t2, _ = call("fields", op="sample", id=ramp, points=[[2, 2, 24]])
    check(not e and "] 0.5" in t2, "EditField typed: the top clamped to 0.5", t + t2)
    # Saved and opened again.
    path = os.path.join(scratch, "headless", "f62d_fields.3dm")
    t, e = call("save_as", path=path)
    check(not e and os.path.exists(path), "save_as", t[:300])
    ask({"cmd": "run", "text": "-Open \"%s\"" % path})
    evallib.wait_idle(sock, 30)
    t, e = call("fields", op="list")
    check(not e and "f2 Linear" in t and "masks modifier layers" in t, "opened again: the fields and their masks kept", t[:800])
    r = ask({"cmd": "bench", "frames": 60})
    print("   bench (headless): " + str(r.get("result") or r.get("error")), flush=True)
finally:
    stop_instance()

# ---- with a window: a handle dragged, and the pictures
start("window", "Modeling", False)
try:
    col = column()
    f = sphere_field([2, 2, 22], radius=10, falloff=7)
    call("fields", op="mask", object=col, layer="m1", id=f)
    call("run_command", command="ZoomExtents")
    r = ask({"cmd": "fields_ui", "op": "handles", "id": f})
    check(r.get("ok") and len(r.get("handles", [])) == 3, "fields_ui: the sphere's three handles", r)
    before = size_of(col)
    r = ask({"cmd": "fields_ui", "op": "drag", "id": f, "layer": "f1", "handle": "center", "to": [2, 2, 12], "steps": 30})
    fr = r.get("frames", {})
    check(r.get("ok") and r.get("undo_steps") == 1 and fr.get("masked") == 1, "a handle dragged: the column followed at every frame, one undo step", r)
    print("   drag (window, 30 frames): handler mean %.2f ms, worst %.2f ms; with the redraw %.1f ms a frame"
          % (fr.get("mean_ms", -1), fr.get("max_ms", -1), fr.get("wall_per_frame_ms", -1)), flush=True)
    after = size_of(col)
    check(after and before and abs(after[0] - before[0]) > 1e-3, "the twisted part moved down with the field", (before, after))
    t, e = call("fields", op="list")
    check("Center=2,2,22" not in t and "Center=" in t, "the field's centre moved where it was dropped", t[:400])
    call("undo")
    check(abs(size_of(col)[0] - before[0]) < 1e-6, "undo the drag: the column as before", size_of(col))
    call("redo")
    if shots:
        # A fresh scene: a column twisted 270 degrees, the twist only inside a sphere field round its upper part.
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        call("run_command", command="Gumball Off")  # the pictures show the field's own handles, not the gumball
        call("run_command", command="Box 0,0,0 4,4,0 30")
        c = newest()
        call("modifiers", op="add", id=c, type="Twist", params={"Degrees": 270})
        f = sphere_field([2, 2, 26], radius=12, falloff=9)
        t, e = call("fields", op="mask", object=c, layer="m1", id=f)
        check(not e, "window: the column's twist masked by the sphere", t[:300])
        shoot("form62d_twist_in_sphere.png")
        shoot("form62d_field_gradient_handles.png", select=[f])
        # Linear x sphere: bigger toward the right, only round the sphere.
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        t, e = call("fields", op="add", kind="Linear", params={"Start": [-14, 0, 0], "End": [14, 0, 0]}, name="left to right")
        two = newest()
        t, e = call("fields", op="add", id=two, kind="Sphere", params={"Center": [6, 0, 0], "Radius": 14, "Falloff": 10})
        check(not e and "Multiply" in t, "linear x sphere", t[:400])
        shoot("form62d_two_layer_field.png", select=[two])
finally:
    stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
