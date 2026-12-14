# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 72A (docs/commands/batch72_node_ecosystem.md "72A"): a node graph's own window, live in a test instance of its own
(socket /tmp/f72a.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless, Modeling: the 71F test graph (Pick from Model -> Scale by a Value List -> Move up by a Slider, down when a
Boolean is on; Height * 2 as a number; a Fibonacci list of Count numbers) pasted into the node editor; nodes op=ui reads
the layout (none yet: what auto would make), makes the auto layout, adds a group, moves a control into it, relabels it,
removes an item; value / pick change the window's controls and its results follow; the graph saved as a tool keeps the
window: ToolPanel opens it, and its Add to model runs the tool's command (one undo step) with the panel's values, the
result as the panel showed it. Then the same settings folder in a new instance: the tool's window is there again.
With --shots DIR: a window instance: the graph's window (tabs, a folding group, controls, a chart, the 3-D view) and the
tool's panel, grabbed off screen (form72a_*.png).
    python3 tests/mcp/test_node_ui_72a_live.py [app] [scratch folder] [--shots DIR]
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

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn72a-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f72a.sock"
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


def call(tool_name, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool_name, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def ui(**args):
    """nodes op=ui through MCP; the answer's JSON."""
    t, err = call("nodes", op="ui", **args)
    try:
        return json.loads(t), err
    except ValueError:
        return {"text": t}, err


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


GRAPH = {
    "format": "dnurbs-nodes", "version": 3,
    "nodes": [
        {"id": 1, "kind": "model.pick", "x": 0, "y": 0, "preview": False, "props": {"name": "Shape"}},
        {"id": 2, "kind": "slider", "x": 0, "y": 80, "preview": False,
         "values": {"Min": [{"n": 0}], "Max": [{"n": 20}], "Value": [{"n": 5}]}, "props": {"name": "Height"}},
        {"id": 3, "kind": "boolean", "x": 0, "y": 160, "preview": False, "props": {"name": "Flip"}},
        {"id": 4, "kind": "input.valuelist", "x": 0, "y": 240, "preview": False,
         "props": {"name": "Size", "valuelist.items": "Small=1\nLarge=3", "valuelist.selected": "0"}},
        {"id": 9, "kind": "number", "x": 0, "y": 320, "preview": False, "values": {"Value": [{"n": 6}]},
         "props": {"name": "Count", "number.type": "integer"}},
        {"id": 5, "kind": "expression", "x": 300, "y": 100, "preview": False, "values": {"Expression": [{"t": "x*(1-2*a)"}]}},
        {"id": 6, "kind": "vector", "x": 600, "y": 100, "preview": False, "values": {"Z": [{"n": 0}]}},
        {"id": 7, "kind": "xf.scale", "x": 300, "y": 0, "preview": False},
        {"id": 8, "kind": "xf.move", "x": 900, "y": 0},
        {"id": 10, "kind": "expression", "x": 300, "y": 200, "values": {"Expression": [{"t": "x*2"}]}, "props": {"name": "Double"}},
        {"id": 11, "kind": "sets.fibonacci", "x": 300, "y": 320},
    ],
    "links": [
        {"from": 2, "out": "Value", "to": 5, "in": "x"}, {"from": 3, "out": "Value", "to": 5, "in": "a"},
        {"from": 5, "out": "Result", "to": 6, "in": "Z"}, {"from": 1, "out": "Geometry", "to": 7, "in": "Geometry"},
        {"from": 4, "out": "Value", "to": 7, "in": "Factor"}, {"from": 7, "out": "Geometry", "to": 8, "in": "Geometry"},
        {"from": 6, "out": "Vector", "to": 8, "in": "Motion"}, {"from": 2, "out": "Value", "to": 10, "in": "x"},
        {"from": 9, "out": "Value", "to": 11, "in": "Count"},
    ],
    "groups": [{"name": "Size", "members": [2, 3, 9]}, {"name": "Look", "members": [4]}],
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


def items_of(layout):
    out = []

    def walk(it):
        out.append(it)
        for c in it.get("items", []):
            walk(c)
    walk(layout.get("root", {}))
    return out


def id_of(layout, type_, node=None, action=None):
    for it in items_of(layout):
        if it.get("type") == type_ and (node is None or it.get("node") == node) and (action is None or it.get("action") == action):
            return it.get("id")
    return None


def paste_graph():
    t, err = call("nodes", op="paste", text=json.dumps(GRAPH))
    check(not err, "the graph pasted into the node editor", t[:400])
    st = ask({"cmd": "nodes", "op": "state"})
    by_name = {}
    for n in st.get("nodes", []):
        by_name.setdefault(n.get("kind"), []).append(n.get("id"))
    return by_name


def expect_layout_ops(ids):
    """nodes op=ui: get (none yet), auto, add, move, edit, remove; the answer's text and problems each time."""
    r, err = ui(action="get")
    check(not err and r.get("stored") is False and len(r.get("inputs", [])) >= 5, "ui get: no window yet, the inputs it could have", r)
    r, err = ui(action="auto", title="Lift UI")
    lay = r.get("layout", {})
    check(not err and lay.get("title") == "Lift UI" and not r.get("problems"), "ui auto: a layout, no problems", r)
    slider = id_of(lay, "slider", ids["slider"][0])
    check(bool(slider) and id_of(lay, "pick") and id_of(lay, "toggle") and id_of(lay, "dropdown") and id_of(lay, "number"),
          "ui auto: pick, slider, toggle, drop-down, number", r.get("text"))
    check(id_of(lay, "view3d") and id_of(lay, "chart") and id_of(lay, "value") and id_of(lay, "button", action="bake"),
          "ui auto: 3-D view, chart, value, Add to model", r.get("text"))
    check(any(it.get("type") == "group" and it.get("label") == "Size" for it in items_of(lay)), "ui auto: the frame Size is a group", r.get("text"))
    # A tabs container with a tab, the slider moved into it, relabelled with a range; the chart's table added; one removed.
    r, err = ui(action="add", entry={"type": "tabs"})
    tabs = id_of(r.get("layout", {}), "tabs")
    check(not err and tabs, "ui add tabs", r)
    r, err = ui(action="add", entry={"type": "tab", "label": "Main"}, parent=tabs)
    tab = id_of(r.get("layout", {}), "tab")
    check(not err and tab, "ui add a tab into the tabs", r)
    r, err = ui(action="add", entry={"type": "slider", "node": ids["slider"][0]}, parent=tabs)
    check(err and "only tab" in json.dumps(r), "ui add: a slider straight into tabs is refused", r)
    r, err = ui(action="move", target=slider, parent=tab)
    check(not err and id_of(r.get("layout", {}), "slider") == slider, "ui move the slider into the tab", r)
    r, err = ui(action="edit", target=slider, fields={"label": "Lift", "min": 0, "max": 12, "step": 0.5})
    lay = r.get("layout", {})
    s = [it for it in items_of(lay) if it.get("id") == slider]
    check(not err and s and s[0].get("label") == "Lift" and s[0].get("max") == 12, "ui edit: label and range", r)
    check('slider "Lift"' in r.get("text", "") and "[0..12]" in r.get("text", ""), "ui text shows the slider's label and range", r.get("text"))
    r, err = ui(action="add", entry={"type": "table", "node": ids["sets.fibonacci"][0]})
    table = id_of(r.get("layout", {}), "table")
    check(not err and table and "6 rows" in r.get("text", ""), "ui add a table of the Fibonacci list", r.get("text"))
    r, err = ui(action="remove", target=table)
    check(not err and not id_of(r.get("layout", {}), "table"), "ui remove", r)
    r, err = ui(action="add", entry={"type": "slider", "node": 999})
    check(not err and any("999" in p for p in r.get("problems", [])), "ui: a control on a missing node is reported", r.get("problems"))
    bad = id_of(r.get("layout", {}), "slider", 999)
    ui(action="remove", target=bad)
    r, err = ui(action="get")
    check(not err and r.get("layout", {}).get("title") == "Lift UI" and not r.get("problems"), "ui get: the edited layout is kept in the graph", r)
    return r.get("layout", {})


try:
    # ---- Headless, Modeling: the layout, the window's controls, the tool's panel
    folder = start("a", "Modeling", True)
    box = make_box()
    check(box is not None, "a box 10 x 10 x 10")
    ids = paste_graph()
    lay = expect_layout_ops(ids)
    slider = id_of(lay, "slider")
    # The window's controls: Height 8 -> Double 16; the box picked; the 3-D view has it.
    r, err = ui(action="value", target=slider, value=8)
    check(not err and r.get("shown") == "8" and ": 16" in r.get("text", ""), "ui value: Height 8, Double 16", r)
    r, err = ui(action="value", target=id_of(lay, "number"), value=9)
    check(not err and "9 numbers" in r.get("text", ""), "ui value: Count 9, the chart has 9 numbers", r.get("text"))
    r, err = ui(action="value", target=id_of(lay, "dropdown"), value="Huge")
    check(err and "Small, Large" in json.dumps(r), "ui value: a choice not in the list is refused", r)
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    r, err = ui(action="pick", target=id_of(lay, "pick"))
    check(not err and r.get("shown") == "1 object" and "view3d" in r.get("text", "") and ": 1 object" in r.get("text", ""),
          "ui pick: the selected box is the window's input; the 3-D view shows it", r)
    # Saved as a tool: the window goes with it.
    t, err = call("nodes", op="save_tool", command="LiftUi", name="Lift UI", name_zh="抬起界面", menu="Tools")
    check(not err and "LiftUi" in t, "nodes op=save_tool", t[:400])
    r, err = ui(action="get", tool="LiftUi")
    check(not err and r.get("layout", {}).get("title") == "Lift UI" and r.get("stored") is not False, "ui get tool=: the tool keeps the window", r)
    t = run("ToolPanel LiftUi")
    r = ask({"cmd": "node_ui", "action": "state", "tool": "LiftUi"})
    check("does not know" not in t and "error" not in t.split("\n")[0] and r.get("ok") and r.get("source") == "tool:LiftUi",
          "ToolPanel opens the tool's panel", [t[:300], r])
    tl = r.get("layout") or ui(action="get", tool="LiftUi")[0].get("layout", {})
    before = {o["id"] for o in objects()}
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    r1 = ask({"cmd": "node_ui", "tool": "LiftUi", "action": "pick", "target": id_of(tl, "pick")})
    r2 = ask({"cmd": "node_ui", "tool": "LiftUi", "action": "value", "target": id_of(tl, "slider"), "value": "7"})
    r3 = ask({"cmd": "node_ui", "tool": "LiftUi", "action": "value", "target": id_of(tl, "dropdown"), "value": "Large"})
    check(r1.get("ok") and r2.get("ok") and r3.get("ok"), "the panel's controls set (pick, Height 7, Size Large)", [r1, r2, r3])
    undo_before = ask({"cmd": "state"}).get("undo_count")
    r = ask({"cmd": "node_ui", "tool": "LiftUi", "action": "click", "target": id_of(tl, "button", action="bake")})
    check(r.get("ok"), "the panel's Add to model clicked", r)
    made = new_ids(before)
    check(len(made) == 1 and box_of(made[0]) == expected(7, False, "Large"), "the tool ran with the panel's values: the result as the panel showed it",
          [made, box_of(made[0]) if made else None, expected(7, False, "Large")])
    hist, _ = call("get_history", kind="actions")
    check("LiftUi" in hist and "Height=7" in hist and "Size=Large" in hist, "it ran as the tool's command line", hist[-600:])
    t, err = call("undo")
    check(not err and not new_ids(before), "one undo step takes it away", t[:200])
    stop_instance()

    # ---- The same settings folder again: the tool and its window are there
    inst = evallib.Instance(app, sock, folder, tier="Modeling", headless=True).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, folder)
    r, err = ui(action="get", tool="LiftUi")
    check(not err and r.get("layout", {}).get("title") == "Lift UI", "after a restart the tool's window is there", r)
    stop_instance()

    # ---- Pictures: a window instance, the graph's window and the tool's panel grabbed off screen
    if shots:
        os.makedirs(shots, exist_ok=True)
        start("b", "Modeling", False)
        box = make_box()
        ids = paste_graph()
        auto_lay = ui(action="auto", title="Stacked box")[0].get("layout", {})
        double = [it.get("node") for it in items_of(auto_lay) if it.get("type") == "value"]
        # Tabs: Shape (pick, Height, Flip), Look (Size, Count in a folding group); results: 3-D view, Double, chart.
        layout = {"title": "Stacked box", "width": 820, "height": 520, "root": {"type": "column", "items": [{"type": "columns", "items": [
            {"type": "column", "items": [
                {"type": "tabs", "items": [
                    {"type": "tab", "label": "Shape", "items": [
                        {"type": "pick", "node": ids["model.pick"][0]},
                        {"type": "slider", "node": ids["slider"][0], "step": 0.5},
                        {"type": "toggle", "node": ids["boolean"][0]}]},
                    {"type": "tab", "label": "Look", "items": [
                        {"type": "dropdown", "node": ids["input.valuelist"][0]},
                        {"type": "group", "label": "Series", "items": [{"type": "number", "node": ids["number"][0]}]}]}]},
                {"type": "button", "action": "bake"}]},
            {"type": "column", "items": [
                {"type": "view3d", "nodes": [ids["xf.move"][0]], "height": 260},
                {"type": "value", "node": double[0] if double else 0},
                {"type": "chart", "node": ids["sets.fibonacci"][0]}]}]}]}}
        r, err = ui(action="set", layout=layout)
        check(not err and not r.get("problems"), "ui set: the pictures' layout", r.get("problems") or r)
        lay = r.get("layout", {})
        ask({"cmd": "select", "ids": [box], "mode": "set"})
        ask({"cmd": "node_ui", "action": "pick", "target": id_of(lay, "pick")})
        ask({"cmd": "node_ui", "action": "value", "target": id_of(lay, "slider"), "value": "8"})
        ask({"cmd": "node_ui", "action": "value", "target": id_of(lay, "dropdown"), "value": "Large"})
        p = os.path.join(shots, "form72a_window.png")
        r = ask({"cmd": "node_ui", "action": "shot", "path": p})
        check(r.get("ok") and os.path.exists(p), "picture: the graph's window", p)
        tabs_id = id_of(lay, "tabs")
        look = [it for it in items_of(lay) if it.get("type") == "tab" and it.get("label") == "Look"]
        p = os.path.join(shots, "form72a_window_look.png")
        r = ask({"cmd": "node_ui", "action": "shot", "path": p, "tabs": [look[0]["id"]] if look else [], "editing": True,
                 "size": {"w": 1180, "h": 560}})
        check(r.get("ok") and os.path.exists(p), "picture: the Look tab and the layout editor", p)
        t, err = call("nodes", op="save_tool", command="StackedUi", name="Stacked box", name_zh="叠起的盒子", menu="Tools")
        run("ToolPanel StackedUi")
        tl = ui(action="get", tool="StackedUi")[0].get("layout", {})
        ask({"cmd": "select", "ids": [box], "mode": "set"})
        ask({"cmd": "node_ui", "tool": "StackedUi", "action": "pick", "target": id_of(tl, "pick")})
        ask({"cmd": "node_ui", "tool": "StackedUi", "action": "value", "target": id_of(tl, "slider"), "value": "4"})
        p = os.path.join(shots, "form72a_tool_panel.png")
        r = ask({"cmd": "node_ui", "tool": "StackedUi", "action": "shot", "path": p})
        check(r.get("ok") and os.path.exists(p), "picture: the tool's panel", p)
        stop_instance()
finally:
    if dog:
        dog.stop_flag = True
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("%s node_ui_72a_live (%d failed)" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
