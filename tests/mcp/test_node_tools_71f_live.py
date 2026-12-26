# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 71F (docs/commands/batch71_blender_unreal.md "71F"): a node graph saved as a tool, live in a test instance of its
own (socket /tmp/f71f.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless, Modeling: the graph (Pick from Model -> Scale by a Value List -> Move up by a Number, down when a Boolean is on)
pasted into the node editor and saved with nodes op=save_tool (into the scratch settings folder); describe_command and
find_commands show it; run through run_command with its options, through played lines (a macro) and at its prompts: each
result equals the graph's own (baked from the node editor with the same inputs); adjust_last changes a number and a choice;
Live=Yes follows the box when it moves; undo is one step; get_history kind=actions has it as a command line. Then the same
settings folder in a new instance: the tool is there again.
With --shots DIR: a window instance: the Save as Tool window, the Tools menu and the Node Tools toolbar with the tool, the
adjust panel with its drop-down (form71f_*.png).
    python3 tests/mcp/test_node_tools_71f_live.py [app] [scratch folder] [--shots DIR]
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
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn71f-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f71f.sock"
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
    folder = os.path.join(scratch, sub)
    inst = evallib.Instance(app, sock, folder, tier=tier, headless=headless).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, folder)
    return folder


def stop_instance():
    try:
        m.close()
    finally:
        dog.stop_flag = True
        print("   peak memory %.0f MB" % dog.peak, flush=True)
        if inst.headless:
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


def box_of(oid):
    for o in objects():
        if o["id"] == oid:
            return [round(x, 6) + 0.0 for x in (o.get("min", []) + o.get("max", []))]
    return None


def run(line):
    t, err = call("run_command", command=line)
    if err:
        print("   run_command %s: %s" % (line, t[:300]))
    return t


# The test graph, as the node editor writes it: Pick from Model (Shape) -> Scale (Factor from the Value List Size:
# Small 1, Large 3) -> Move by (0, 0, Height * (1 - 2 * Flip)).
GRAPH = {
    "format": "dnurbs-nodes", "version": 3,
    "nodes": [
        {"id": 1, "kind": "model.pick", "x": 0, "y": 0, "preview": False, "props": {"name": "Shape"}},
        {"id": 2, "kind": "number", "x": 0, "y": 80, "preview": False, "values": {"Value": [{"n": 5}]}, "props": {"name": "Height"}},
        {"id": 3, "kind": "boolean", "x": 0, "y": 160, "preview": False, "props": {"name": "Flip"}},
        {"id": 4, "kind": "input.valuelist", "x": 0, "y": 240, "preview": False,
         "props": {"name": "Size", "valuelist.items": "Small=1\nLarge=3", "valuelist.selected": "0"}},
        {"id": 5, "kind": "expression", "x": 300, "y": 100, "preview": False, "values": {"Expression": [{"t": "x*(1-2*a)"}]}},
        {"id": 6, "kind": "vector", "x": 600, "y": 100, "preview": False, "values": {"Z": [{"n": 0}]}},
        {"id": 7, "kind": "xf.scale", "x": 300, "y": 0, "preview": False},
        {"id": 8, "kind": "xf.move", "x": 900, "y": 0},
    ],
    "links": [
        {"from": 2, "out": "Value", "to": 5, "in": "x"}, {"from": 3, "out": "Value", "to": 5, "in": "a"},
        {"from": 5, "out": "Result", "to": 6, "in": "Z"}, {"from": 1, "out": "Geometry", "to": 7, "in": "Geometry"},
        {"from": 4, "out": "Value", "to": 7, "in": "Factor"}, {"from": 7, "out": "Geometry", "to": 8, "in": "Geometry"},
        {"from": 6, "out": "Vector", "to": 8, "in": "Motion"},
    ],
}


def expected(height, flip, size, box=(0, 0, 0, 10, 10, 10)):
    f = 3 if size == "Large" else 1
    dz = height * (-1 if flip else 1)
    return [round(v, 6) for v in (box[0] * f, box[1] * f, box[2] * f + dz, box[3] * f, box[4] * f, box[5] * f + dz)]


def new_ids(before):
    return sorted(o["id"] for o in objects() if o["id"] not in before)


def make_box():
    before = {o["id"] for o in objects()}
    run("Box 0,0,0 10,10,0 10")
    ids = new_ids(before)
    run("SelNone")
    return ids[-1] if ids else None


def paste_graph():
    t, err = call("nodes", op="paste", text=json.dumps(GRAPH))
    check(not err, "the graph pasted into the node editor", t[:400])
    st = ask({"cmd": "nodes", "op": "state"})
    ids = {n.get("kind"): n.get("id") for n in st.get("nodes", [])}
    return ids


def graph_result(ids, box, height, flip, size):
    """The node editor's own result for these inputs: its pick given the box, its values set, baked."""
    before = {o["id"] for o in objects()}
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    call("nodes", op="pick", id=ids["model.pick"])
    call("nodes", op="set", id=ids["number"], port="Value", value=height)
    call("nodes", op="set", id=ids["boolean"], port="Value", value=flip)
    call("nodes", op="prop", id=ids["input.valuelist"], key="valuelist.selected", value="1" if size == "Large" else "0")
    t, err = call("nodes", op="bake", ids=[ids["xf.move"]])
    made = new_ids(before)
    out = box_of(made[-1]) if made else None
    if made:
        ask({"cmd": "select", "ids": made, "mode": "set"})
        run("Delete")
    run("SelNone")
    return out


try:
    # ---- Headless, Modeling: save, describe, run three ways, adjust, live, undo, actions
    folder = start("a", "Modeling", True)
    box = make_box()
    check(box is not None, "a box 10 x 10 x 10")
    ids = paste_graph()
    check(all(k in ids for k in ("model.pick", "number", "boolean", "input.valuelist", "xf.move")), "the graph's nodes", ids)
    t, err = call("nodes", op="save_tool", command="StackedBox", name="Stacked box", name_zh="叠起的盒子", menu="Tools", toolbar=True)
    check(not err and "StackedBox Height=5 Flip=No Size=Small" in t, "nodes op=save_tool makes the command", t[:800])
    check(os.path.exists(os.path.join(folder, "settings", "assets", "tool-stackedbox.json")), "kept in the scratch settings folder")
    t, err = call("describe_command", name="StackedBox")
    check(not err and all(w in t for w in ("Select objects for Shape", "\"Height\"", "\"Flip\"", "\"Size\"", "Small", "Large", "Live")),
          "describe_command lists the inputs", t[:1500])
    t, err = call("find_commands", query="stacked box")
    check(not err and "StackedBox" in t, "find_commands finds it", t[:600])
    t, err = call("assets", op="find", query="叠起的盒子")
    check(not err and "user:tool-stackedbox" in t, "an asset of kind node_tool in the library", t[:400])

    # Through MCP run_command, the box selected first.
    want = graph_result(ids, box, 8, True, "Large")
    check(want == expected(8, True, "Large"), "the graph's own result", want)
    before = {o["id"] for o in objects()}
    n_undo = len(ask({"cmd": "history"}).get("undo", [])) if isinstance(ask({"cmd": "history"}).get("undo"), list) else None
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    t = run("StackedBox Height=8 Flip=Yes Size=Large")
    made = new_ids(before)
    check(len(made) == 1 and box_of(made[0]) == want, "run_command with options = the graph's result", (t[:300], made and box_of(made[0]), want))
    # adjust_last: a number, then a choice; the result follows.
    t, err = call("adjust_last")
    check(not err and "Size = Large (choice" in t and "Small|Large" in t and "Height = 8" in t, "adjust_last lists the values, the choice with its values", t[:800])
    t, err = call("adjust_last", options={"Height": 2})
    after = new_ids(before)
    check(not err and len(after) == 1 and box_of(after[0]) == expected(2, True, "Large"), "adjust_last Height 8 -> 2: computed again", (t[:400], after and box_of(after[0])))
    t, err = call("adjust_last", options={"Size": "Small"})
    after = new_ids(before)
    check(not err and len(after) == 1 and box_of(after[0]) == expected(2, True, "Small"), "adjust_last Size Large -> Small", (t[:400], after and box_of(after[0])))
    # Undo once: the model before the tool.
    call("undo")
    check(new_ids(before) == [], "undo once: back to before the tool (one step)", new_ids(before))

    # Through played lines (a macro).
    want = graph_result(ids, box, 6, False, "Large")
    before = {o["id"] for o in objects()}
    r = ask({"cmd": "run", "text": "SelID #%d\nStackedBox Height=6 Flip=No Size=Large" % box})
    for _ in range(40):
        if not ask({"cmd": "state"}).get("playing"):
            break
        time.sleep(0.25)
    made = new_ids(before)
    check(len(made) == 1 and box_of(made[0]) == want, "a macro (played lines) = the graph's result", (r, made and box_of(made[0]), want))

    # At its prompts: typed, the box given at the prompt.
    want = graph_result(ids, box, 3, True, "Small")
    before = {o["id"] for o in objects()}
    # Every option is given: a tool starts from its last run's values (card 77J), not from its defaults.
    run("StackedBox")
    call("send_input", text="Height=3")
    call("send_input", text="Flip=Yes")
    call("send_input", text="Size=Small")
    call("send_input", object={"id": box})
    call("send_input", key="Enter")
    made = new_ids(before)
    check(len(made) == 1 and box_of(made[0]) == want, "at its prompts = the graph's result", (made and box_of(made[0]), want))

    # Live: the result follows the box.
    before = {o["id"] for o in objects()}
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    run("StackedBox Height=5 Flip=No Size=Small Live=Yes")
    live = new_ids(before)
    check(len(live) == 1, "a live result", live)
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    run("Move 0,0,0 100,0,0")
    run("SelNone")
    check(live and box_of(live[0]) == expected(5, False, "Small", (100, 0, 0, 110, 10, 10)), "it follows the box moved 100 along X",
          live and box_of(live[0]))
    # 71D: the run is a command line.
    t, err = call("get_history", kind="actions")
    check(not err and "StackedBox" in t, "get_history kind=actions has the tool's line", t[-800:])
    stop_instance()

    # ---- Restart on the same settings folder: the tool is there again.
    start("a", "Modeling", True)
    box = make_box()
    before = {o["id"] for o in objects()}
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    t = run("StackedBox Size=Large")
    made = new_ids(before)
    check(len(made) == 1 and box_of(made[0]) == expected(5, False, "Large"), "after a restart the tool runs", (t[:300], made and box_of(made[0])))
    t, err = call("describe_command", name="StackedBox")
    check(not err and "Size" in t, "and describe_command still shows it")
    stop_instance()

    # ---- a window, for the pictures
    if shots:
        os.makedirs(shots, exist_ok=True)
        start("a", "Modeling", False)
        box = make_box()
        ids = paste_graph()
        p = os.path.join(shots, "form71f_dialog.png")
        r = ask({"cmd": "node_tool_ui", "op": "dialog", "path": p, "command": "StackedBox", "name": "Stacked box",
                 "name_zh": "叠起的盒子", "description": "Scales the objects and lifts them.", "menu": "menu.tools", "icon": "solid.box"})
        check(r.get("ok") and len(r.get("inputs", [])) == 4, "picture of the Save as Tool window", r)
        p = os.path.join(shots, "form71f_menu.png")
        r = ask({"cmd": "node_tool_ui", "op": "menu", "menu": "menu.tools", "path": p})
        check(r.get("ok") and any("Stacked" in x or "叠起" in x for x in r.get("items", [])), "the tool in the Tools menu", r.get("items", [])[-8:])
        p = os.path.join(shots, "form71f_toolbar.png")
        r = ask({"cmd": "node_tool_ui", "op": "toolbar", "path": p})
        check(r.get("ok") and r.get("buttons"), "the tool on the Node Tools toolbar", r)
        ask({"cmd": "select", "ids": [box], "mode": "set"})
        r = ask({"cmd": "node_tool_ui", "op": "press", "command": "StackedBox"})
        check(r.get("ok"), "its toolbar button runs it", r)
        t, err = call("adjust_last", options={"Size": "Large"})
        time.sleep(1.0)
        r = ask({"cmd": "adjust_last_ui", "op": "read"}) if True else {}
        run("Zoom Extents")
        time.sleep(0.5)
        r = ask({"cmd": "screenshot"})
        check(r.get("ok") and r.get("png"), "picture of the window with the adjust panel", str(r.get("error")))
        if r.get("png"):
            p = os.path.join(shots, "form71f_adjust.png")
            with open(p, "wb") as f:
                f.write(base64.b64decode(r["png"]))
            print("   picture: " + p)
        stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
