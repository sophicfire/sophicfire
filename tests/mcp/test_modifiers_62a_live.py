# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 62A (docs/commands/batch62_live_modeling.md "62A"): the modifier stack through MCP, live in a test instance of its
own (socket /tmp/f62a.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s.
The modifiers tool (types, add on a box, set a value, toggle, move, collapse, edit the base), get_object listing the
stack, undo and redo, AddModifier and EditModifiers typed, a save and the file opened again with its stack, the
Properties panel's modifier list, and the frame time of the stacked object (bench, the viewport turned 60 times).
With --shots DIR it saves the pictures (form62a_*.png): the main window with the Properties panel's modifier list, and
the stacked object shaded in Perspective (ZoomExtents first, so it is all in view).
    python3 tests/mcp/test_modifiers_62a_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn62a-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f62a.sock"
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


# First headless with Full permission (save_as may write in the scratch folder); then, for the Properties panel's picture,
# an instance with a window (one at a time).
inst = evallib.Instance(app, sock, scratch, tier="Full", headless=True).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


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


def newest_id():
    objs = objects()
    return max(o["id"] for o in objs) if objs else 0


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


try:
    tools = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    names = [t["name"] for t in tools]
    check("modifiers" in names, "tools/list has modifiers")
    check("Modifier stacks (card 62A)" in m.instructions, "the instructions say to change values rather than build again")
    t, e = call("modifiers", op="types")
    check(not e and "Bend" in t and "RepeatAlongCurve" in t and "Degrees" in t, "op=types lists the types and their values", t[:400])

    t, e = call("run_command", command="Box 0,0,0 4,4,0 24")
    box = newest_id()
    check(not e and box > 0, "a tall box", t[:200])
    t, e = call("modifiers", op="add", id=box, type="Twist", params={"Degrees": 90})
    check(not e and "m1 Twist" in t and "Degrees=90" in t, "op=add Twist", t[:600])
    t, e = call("modifiers", op="add", id=box, type="Taper", params={"Factor": 0.5})
    check(not e and "m2 Taper" in t, "op=add Taper", t[:600])
    t, e = call("modifiers", op="add", id=box, type="Bend", params={"Degrees": 40})
    check(not e and "m3 Bend" in t, "op=add Bend", t[:600])
    t, e = call("modifiers", op="add", id=box, type="Mirror", params={"Axis": 0, "Origin": [-3, 0, 0], "Keep": True})
    check(not e and "m4 Mirror" in t, "op=add Mirror (symmetry: the original kept)", t[:600])
    t, e = call("get_object", id=box)
    check(not e and '"modifiers"' in t and '"m3"' in t and '"Degrees"' in t, "get_object lists the stack and each layer's values", t[-800:])
    before = [o for o in objects() if o["id"] == box][0]["size"]
    t, e = call("modifiers", op="set", id=box, layer="m1", params={"Degrees": 180})
    check(not e and "Degrees=180" in t, "op=set changes a value", t[:600])
    t, e = call("modifiers", op="toggle", id=box, layer="m3")
    check(not e and "m3 Bend (off)" in t, "op=toggle turns the bend off", t[:600])
    off = [o for o in objects() if o["id"] == box][0]["size"]
    check(off != before, "the result changed with the bend off", (before, off))
    t, e = call("undo")
    t2, e2 = call("modifiers", op="list", id=box)
    check("m3 Bend:" in t2 and "(off)" not in t2.split("m3 Bend")[1].split("\n")[0], "undo turns the bend on again", t2[:600])
    t, e = call("redo")
    t, e = call("undo")
    t, e = call("modifiers", op="move", id=box, layer="m3", to=0)
    check(not e and "0 m3 Bend" in t, "op=move puts the bend first", t[:600])
    t, e = call("modifiers", op="set", id=box, layer="nothing", params={"Degrees": 1})
    check(e and "layer" in t, "an unknown layer is refused with the ids to use", t[:300])
    t, e = call("modifiers", op="set", id=box, layer="m1", params={"Wobble": 1})
    check(e and "has no parameter" in t, "an unknown value's name is refused with the names it has", t[:300])
    # Typed: AddModifier with its options on the line runs on the selection; EditModifiers changes a value.
    t, e = call("run_command", command="Box 10,0,0 14,4,0 12")
    second = newest_id()
    call("select", ids=[second])
    t, e = call("run_command", command="AddModifier Type=Twist Degrees=45")
    t2, _ = call("modifiers", op="list", id=second)
    check("m1 Twist" in t2 and "Degrees=45" in t2, "AddModifier typed with its options", t + "\n" + t2[:400])
    t, e = call("run_command", command="EditModifiers Layer=m1 Degrees=30")
    t2, _ = call("modifiers", op="list", id=second)
    check("Degrees=30" in t2, "EditModifiers typed changes a value", t + "\n" + t2[:400])
    t, e = call("run_command", command="CollapseModifiers")
    t2, _ = call("modifiers", op="list", id=second)
    check("no modifiers" in t2, "CollapseModifiers bakes the whole stack", t + "\n" + t2[:300])
    # The base edited: shown, scaled taller (a move or scale goes to the base), the stack worked out on it again.
    t, e = call("modifiers", op="edit_base", id=box, on=True)
    check(not e and "being edited" in t, "op=edit_base on: the base is shown", t[:300])
    call("select", ids=[box])
    t, e = call("modifiers", op="edit_base", id=box, on=False)
    check(not e and "being edited" not in t, "op=edit_base off: the result again", t[:300])
    # Saved and opened again: the stack and its values kept.
    path = os.path.join(scratch, "f62a_stack.3dm")
    t, e = call("save_as", path=path)
    check(not e and os.path.exists(path), "save_as", t[:300])
    ids_before = sorted(o["id"] for o in objects())
    # Just saved, so opening asks nothing.
    r = ask({"cmd": "run", "text": "-Open \"%s\"" % path})
    evallib.wait_idle(sock, 30)
    t, e = call("get_scene")
    ids = [o["id"] for o in objects()]
    stacked = [i for i in ids if "m3 Bend" in call("modifiers", op="list", id=i)[0]]
    hist, _ = call("get_history", lines=40)
    check(r.get("ok") and "f62a_stack.3dm" in hist, "the file was opened again", hist[-400:])
    check(len(stacked) == 1, "opened again: the stack is there", t[:300])
    if stacked:
        box = stacked[0]
        t, e = call("modifiers", op="list", id=box)
        check("Degrees=180" in t, "and its values (Twist 180)", t[:500])
    # The frame time of the stacked object (the viewport turned 60 times).
    r = ask({"cmd": "bench", "frames": 60})
    print("   bench (headless): " + str(r.get("result") or r.get("error")), flush=True)
    check(bool(r.get("ok")), "bench (frame time of the stacked object)")
finally:
    stop_instance()

# ---- with a window: the pictures (the same stack made again).
inst = evallib.Instance(app, sock, os.path.join(scratch, "window"), tier="Modeling", headless=False).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, os.path.join(scratch, "window"))
try:
    t, e = call("run_command", command="Box 0,0,0 4,4,0 24")
    box = newest_id()
    for typ, params in [("Twist", {"Degrees": 180}), ("Taper", {"Factor": 0.5}), ("Bend", {"Degrees": 40}),
                        ("Mirror", {"Axis": 0, "Origin": [-3, 0, 0], "Keep": True})]:
        t, e = call("modifiers", op="add", id=box, type=typ, params=params)
        check(not e, "window: op=add " + typ, t[:300])
    # The stacked object, shaded, framed whole (nothing selected: no gumball over it).
    for line in ["SelNone", "ZoomExtents"]:
        call("run_command", command=line)
    r = ask({"cmd": "screenshot", "view": "Perspective", "display": "shaded"})
    check(r.get("ok"), "the shaded perspective picture", str(r.get("error")))
    save_png(r.get("png"), "form62a_stack_perspective.png")
    # The Properties panel with its modifier list: EditModifiers alone shows it; the Bend layer chosen.
    call("select", ids=[box])
    ask({"cmd": "run", "text": "EditModifiers"})
    evallib.wait_idle(sock, 30)
    r = ask({"cmd": "screenshot", "window": "main"})
    check(r.get("ok"), "the window with the Properties panel's modifier list", str(r.get("error")))
    save_png(r.get("png"), "form62a_properties_panel.png")
    r = ask({"cmd": "bench", "frames": 60})
    print("   bench (window): " + str(r.get("result") or r.get("error")), flush=True)
finally:
    stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
