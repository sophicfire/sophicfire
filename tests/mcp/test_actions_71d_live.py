# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 71D (docs/commands/batch71_blender_unreal.md "71D 操作即命令"): every action recorded as a command line, live, in
test instances of their own (socket /tmp/f71d.sock, scratch settings, scratch Claude Desktop config; the user's
Sophicfire is never touched), one at a time, with a watchdog (1.5 GB, or 90 s a call).

Instance A (with a window) is worked by hand through the control channel: a menu's Sphere with its inputs typed, a Box
typed, a gumball drag (the centre ball), the Properties panel's name and layer, a -Layer colour; then an AI client's own
changes through MCP (modifiers op=add / set, nodes op=add / set). get_history kind=actions gives the lines (format=macro
and format=python their texts). The "All actions" page's picture is saved. Instance B (fresh) plays the macro with
ReadCommandFile, instance C (fresh) runs the Python script with python3 through the control channel (as the Script
Editor does); both models must equal A's, and each other.
    python3 tests/mcp/test_actions_71d_live.py [app] [scratch folder] [--shots DIR]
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

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn71d-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f71d.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2000].replace("\n", "\n     ")), flush=True)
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


state = {}


def start(name, headless):
    folder = os.path.join(scratch, name)
    inst = evallib.Instance(app, sock, folder, tier="Full", headless=headless).start()
    state["inst"], state["dog"] = inst, Watchdog(inst)
    state["mcp"] = evallib.Mcp(app, sock, folder)
    return inst


def stop():
    if not state.get("inst"):
        return
    inst = state.pop("inst")
    pid = inst.proc.pid if inst.proc else None
    try:
        state["mcp"].close()
    finally:
        state["dog"].stop_flag = True
        print("   peak memory %.0f MB" % state["dog"].peak, flush=True)
        inst.quit(timeout=20)
        inst.stop()
        # Gone before the next one starts on the same socket (at most 15 s; then killed by its PID).
        for _ in range(30):
            try:
                os.kill(pid, 0)
            except (OSError, TypeError):
                break
            time.sleep(0.5)
        else:
            os.kill(pid, 9)


def call(tool, **args):
    state["dog"].call_started = time.time()
    try:
        r = state["mcp"].rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        state["dog"].call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def ask(req):
    state["dog"].call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S + 10)
    finally:
        state["dog"].call_started = None


def run(text):
    r = ask({"cmd": "run", "text": text})
    evallib.wait_idle(sock, 60)
    return r


def model():
    """The model in short: each object's id, kind, name, layer, box (to 1e-4) and how many modifier layers it has."""
    out = []
    for o in ask({"cmd": "scene"}).get("objects", []):
        box = [round(v, 4) for v in (o.get("min", []) + o.get("max", []))]
        out.append((o["id"], o.get("kind"), o.get("name", ""), o.get("layer"), box, o.get("modifiers", 0)))
    return sorted(out)


def node_values():
    return {n["id"]: n.get("inputs", {}) for n in ask({"cmd": "nodes", "op": "state"}).get("nodes", [])}


def strip_revision(text):
    # The MCP service starts every answer with the document's revision (card 60C); the saved files start after it.
    lines = (text or "").split("\n")
    while lines and (lines[0].startswith("revision:") or not lines[0].strip()):
        lines.pop(0)
    return "\n".join(lines)


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


macro_text = python_text = None
model_a = None
node_value = None
try:
    start("a", headless=False)
    tools = state["mcp"].rpc("tools/list", {}).get("result", {}).get("tools", [])
    gh = [t for t in tools if t["name"] == "get_history"]
    props = gh[0]["inputSchema"]["properties"] if gh else {}
    check("kind" in props and props["kind"].get("enum") == ["history", "actions"], "get_history has kind=history|actions", props)
    check("format" in props, "get_history has format=lines|macro|python")
    # By hand (the control channel is the user's hands; nothing here is an AI client's).
    r = ask({"cmd": "menu", "path": ["Solid", "Sphere", "Center, Radius"]})
    if not r.get("ok"):
        r = ask({"cmd": "menu", "path": ["Solid", "Sphere"]})
    check(r.get("ok"), "Solid > Sphere from the menu", r)
    for words in ["30,0,0", "4"]:
        ask({"cmd": "type", "text": words})
        ask({"cmd": "key", "key": "Enter"})
    for words in ["Box", "0,0,0", "10,20,0", "5"]:  # typed on the command line, a word at a time
        ask({"cmd": "type", "text": words})
        ask({"cmd": "key", "key": "Enter"})
    evallib.wait_idle(sock, 30)
    objs = ask({"cmd": "scene"}).get("objects", [])
    check(len(objs) == 2, "a sphere and a box made by hand", objs)
    box = max(o["id"] for o in objs)
    run("SelNone\nZoomExtents All")
    ask({"cmd": "select", "ids": [box]})
    # The gumball's centre ball dragged in Top, from the box's middle 15 units along x.
    r = ask({"cmd": "view", "name": "Top", "action": "drag", "at": [5, 10, 5], "to": [20, 10, 5]})
    check(r.get("ok"), "a gumball drag in Top", r)
    # A layer and the Properties panel: a layer made and coloured by its command line, the box named and moved onto it.
    ask({"cmd": "type", "text": "-Layer New Walls Enter"})
    ask({"cmd": "key", "key": "Enter"})
    evallib.wait_idle(sock, 30)
    run("SelNone")
    ask({"cmd": "select", "ids": [box]})
    run("SetObjectName \"Wall A\"")
    # An AI client's own changes outside commands (marked [AI]): a modifier, a value of it, and a node's value.
    t, e = call("modifiers", op="add", id=box, type="Twist", params={"Degrees": 45})
    check(not e, "modifiers op=add (MCP)", t[:300])
    t, e = call("modifiers", op="set", id=box, layer="m1", params={"Degrees": 60})
    check(not e, "modifiers op=set (MCP)", t[:300])
    t, e = call("nodes", op="add", kind="slider")
    check(not e, "nodes op=add (MCP)", t[:300])
    node_id = None
    try:
        node_id = json.loads(t).get("id")
    except (ValueError, AttributeError):
        for w in t.replace(",", " ").split():
            if w.isdigit():
                node_id = int(w)
                break
    t, e = call("nodes", op="set", id=node_id or 1, port="Value", value="7.5")
    check(not e, "nodes op=set (MCP)", t[:300])
    node_value = "7.5"
    time.sleep(0.3)
    # The lines.
    t, e = call("get_history", kind="actions", lines=60)
    print("   --- get_history kind=actions\n   " + t.replace("\n", "\n   "), flush=True)
    check(not e and "Box 0,0,0 10,20,0 5" in t, "get_history kind=actions: the typed Box", t)
    check("Sphere" in t and "30,0,0 4" in t, "the menu's Sphere with its inputs", t)
    check("Move " in t, "the gumball drag as Move", t)
    check("SetObjectName \"Wall A\"" in t, "the name", t)
    check("-Layer New Walls" in t, "the layer", t)
    check("[AI] AddModifier Type=Twist" in t and "[AI] EditModifiers Layer=m1" in t, "the AI client's modifier lines, marked [AI]", t)
    check("[AI] NodeSet " in t, "the node value as NodeSet, marked [AI]", t)
    macro_text, e = call("get_history", kind="actions", lines=60, format="macro")
    macro_text = strip_revision(macro_text)
    check(not e and macro_text.startswith("# Sophicfire"), "format=macro", macro_text)
    python_text, e = call("get_history", kind="actions", lines=60, format="python")
    python_text = strip_revision(python_text)
    check(not e and "import dnurbs" in python_text and "dnurbs.command(" in python_text, "format=python", python_text)
    model_a = model()
    nodes_a = node_values()
    print("   A: %s\n   nodes %s" % (model_a, nodes_a), flush=True)
    # The picture: the CommandHistory window on its All actions page.
    run("CommandHistory Actions")
    time.sleep(0.5)
    w = ask({"cmd": "windows", "controls": False})
    names = [x.get("name") for x in w.get("windows", [])]
    check("CommandHistory" in names, "the CommandHistory window is open", names)
    r = ask({"cmd": "screenshot", "window": "CommandHistory"})
    if not r.get("ok"):
        r = ask({"cmd": "screenshot", "window": "Command History"})
    check(r.get("ok"), "the All actions page's picture", r.get("error"))
    save_png(r.get("png"), "form71d_all_actions.png")
    r = ask({"cmd": "screenshot", "window": "main"})
    save_png(r.get("png"), "form71d_main_window.png")
    ask({"cmd": "save_as", "path": os.path.join(scratch, "a.3dm")})  # nothing unsaved: it quits without asking
finally:
    stop()

with open(os.path.join(scratch, "actions.txt"), "w") as f:
    f.write(macro_text or "")
with open(os.path.join(scratch, "actions.py"), "w") as f:
    f.write(python_text or "")


def replayable(text):
    # The node's value needs the node; a fresh instance gets the same node first (its add is a note: no command form).
    return text


models = {}
for name, how in [("b", "macro"), ("c", "python")]:
    try:
        start(name, headless=True)
        call("nodes", op="add", kind="slider")
        if how == "macro":
            # Typed on the command line (a played line may not read another command file).
            ask({"cmd": "type", "text": "ReadCommandFile \"%s\"" % os.path.join(scratch, "actions.txt")})
            r = ask({"cmd": "key", "key": "Enter"})
            evallib.wait_idle(sock, 60)
            hist = ask({"cmd": "history", "lines": 80}).get("lines", [])
            check(r.get("ok") and any("ReadCommandFile: done" in l for l in hist), "B: ReadCommandFile of the saved macro ran to its end",
                  "\n".join(hist[-30:]))
        else:
            env = dict(os.environ, DNURBS_CONTROL_SOCKET=sock, PYTHONPATH=os.path.join(HERE, "..", "..", "src", "scripting"))
            p = subprocess.run([sys.executable, os.path.join(scratch, "actions.py")], env=env, capture_output=True, text=True, timeout=LIMIT_S)
            check(p.returncode == 0, "C: the saved Python script ran", p.stderr[-1500:])
        models[name] = model()
        nv = node_values()
        check(nv.get(1, {}).get("Value") == node_value, "%s: the node's value came back (%s)" % (name.upper(), node_value), nv)
        # Note lines were not run: nothing in the history says a note's words ran.
        hist = ask({"cmd": "history", "lines": 400}).get("lines", [])
        check(not any(l.startswith("Command: note") for l in hist), "%s: no note line ran" % name.upper())
    finally:
        stop()

check(models.get("b") == model_a, "B (the macro) equals A", "%s\n%s" % (models.get("b"), model_a))
check(models.get("c") == model_a, "C (the Python script) equals A", "%s\n%s" % (models.get("c"), model_a))
check(models.get("b") == models.get("c"), "the macro and the Python script give the same model")

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
