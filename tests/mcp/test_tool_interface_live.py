# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card TOOL-IF (docs/commands/tool_interface.md): a node tool's parameter interface and what it reports, live in a test
instance of its own (socket /tmp/ftoolif.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless, Modeling, through MCP as an AI client works: a graph with no value nodes (Pick from Model -> Scale -> a subnet
that moves up -> Volume, Area) built in the node editor; nodes op=tool_inputs lists what can be named and reported;
nodes op=save_tool with expose= (the Scale's Factor, the Z inside the subnet), a range, help and outputs=; describe_command
shows the range, the help and what is reported; runs answer the sizes worked out on paper (a box of 10 scaled by F:
volume (10 F)^3, area 6 (10 F)^2); a value outside the range is refused and nothing is made; a live result's options and
reports are in get_object; set_history_value takes the tool's words and answers the reports before and after; undo brings
them back. A second tool of value nodes: its choice set by its word. Then the same settings folder in a new instance: the
tool is there again with all of it.
    python3 tests/mcp/test_tool_interface_live.py [app] [scratch folder]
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
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dntoolif-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/ftoolif.sock"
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


# Pick from Model (Shape) -> Scale about the origin (Factor 2, not linked) -> Vector (Z 10, not linked) -> Move -> Volume,
# Area. No number, slider or list node. The Vector and the Move are packed into a subnet after pasting.
LIFT = {
    "format": "dnurbs-nodes", "version": 3,
    "nodes": [
        {"id": 1, "kind": "model.pick", "x": 0, "y": 0, "preview": False, "props": {"name": "Shape"}},
        {"id": 2, "kind": "xf.scale", "x": 300, "y": 0, "preview": False, "values": {"Factor": [{"n": 2}]}},
        {"id": 3, "kind": "vector", "x": 300, "y": 200, "preview": False, "values": {"Z": [{"n": 10}]}},
        {"id": 4, "kind": "xf.move", "x": 600, "y": 0},
        {"id": 5, "kind": "srf.volume", "x": 900, "y": 0, "preview": False},
        {"id": 6, "kind": "srf.area", "x": 900, "y": 200, "preview": False},
    ],
    "links": [
        {"from": 1, "out": "Geometry", "to": 2, "in": "Geometry"}, {"from": 2, "out": "Geometry", "to": 4, "in": "Geometry"},
        {"from": 3, "out": "Vector", "to": 4, "in": "Motion"}, {"from": 4, "out": "Geometry", "to": 5, "in": "Geometry"},
        {"from": 4, "out": "Geometry", "to": 6, "in": "Geometry"},
    ],
}


def lifted(f, z, side=10):
    return [0.0, 0.0, round(z, 6) + 0.0, round(side * f, 6), round(side * f, 6), round(side * f + z, 6)]


def new_ids(before):
    return sorted(o["id"] for o in objects() if o["id"] not in before)


def kinds():
    st = ask({"cmd": "nodes", "op": "state"})
    return {n.get("kind"): n.get("id") for n in st.get("nodes", [])}, st


def obj(oid):
    t, err = call("get_object", id=oid)
    return t


def timed(fn):
    t0 = time.time()
    r = fn()
    return r, time.time() - t0


try:
    folder = start("a", "Modeling", True)
    before = {o["id"] for o in objects()}
    run("Box 0,0,0 10,10,0 10")
    box = new_ids(before)[-1]
    run("SelNone")

    # ---- the graph, its subnet
    t, err = call("nodes", op="paste", text=json.dumps(LIFT))
    check(not err, "the graph pasted into the node editor", t[:400])
    ids, st = kinds()
    check(all(k in ids for k in ("model.pick", "xf.scale", "vector", "xf.move", "srf.volume", "srf.area")), "the graph's nodes", ids)
    r = ask({"cmd": "nodes", "op": "subnet", "ids": [ids["vector"], ids["xf.move"]], "name": "Lift"})
    sub = r.get("subnet")
    check(bool(sub), "the Vector and the Move packed into a subnet", str(r)[:400])
    ask({"cmd": "nodes", "op": "enter", "id": sub})
    inner, _ = kinds()
    ask({"cmd": "nodes", "op": "exit"})
    vec_in = inner.get("vector")
    check(bool(vec_in), "the Vector inside the subnet", inner)
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    call("nodes", op="pick", id=ids["model.pick"])
    run("SelNone")

    # ---- what the graph offers a tool
    t, err = call("nodes", op="tool_inputs")
    check(not err and '"can_expose"' in t and '"Factor"' in t and ('"%d/%d"' % (sub, vec_in)) in t, "tool_inputs: the Factor and the Z inside the subnet can be named", t[:1500])
    check(not err and re.search(r'"now":\s*"8000"', t) and '"Volume"' in t, "tool_inputs: Volume can be reported, 8000 now", t[-900:])

    # ---- refused, each with its reason
    t, err = call("nodes", op="save_tool", command="Lifted", expose=[{"node": ids["xf.scale"], "port": "Geometry"}])
    check(err and "linked" in t, "an input that is linked cannot be an option", t[:400])
    t, err = call("nodes", op="save_tool", command="Lifted", expose=[{"node": ids["xf.scale"], "port": "Factor", "min": 3, "max": 10}])
    check(err and "outside the range" in t, "a range that leaves the present value out is refused", t[:400])
    t, err = call("nodes", op="save_tool", command="Lifted", outputs=[{"node": ids["srf.volume"], "port": "Weight"}])
    check(err and "it has Volume, Centroid" in t, "an output the node does not have is refused, with what it has", t[:400])

    # ---- saved
    t, err = call("nodes", op="save_tool", command="Lifted", name="Lifted", name_zh="放大并抬起",
                  expose=[{"node": ids["xf.scale"], "port": "Factor", "name": "Scale", "min": 0.1, "max": 10, "help": "how many times larger"},
                          {"node": "%d/%d" % (sub, vec_in), "port": "Z", "name": "Rise"}],
                  help={"Rise": "how far up"}, ranges={"Rise": [-100, 100]},
                  outputs=[{"node": ids["srf.volume"], "port": "Volume", "help": "the result's volume"}, {"node": ids["srf.area"], "name": "Skin"}])
    check(not err and "Lifted Scale=2 Rise=10" in t and '"reports"' in t and '"Skin"' in t, "save_tool with expose=, help=, ranges=, outputs=", t[:1200])
    t, err = call("describe_command", name="Lifted")
    check(not err and all(w in t for w in ("0.1 to 10", "how many times larger", "how far up", "-100 to 100", "reports Volume", "Skin")),
          "describe_command: the ranges, the help and what it reports", t[:2500])

    # ---- runs
    before = {o["id"] for o in objects()}
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    t, secs = timed(lambda: run("Lifted Scale=3 Rise=4"))
    made = new_ids(before)
    check(len(made) == 1 and box_of(made[0]) == lifted(3, 4), "run_command Lifted Scale=3 Rise=4: scaled 3, lifted 4", (t[:400], made and box_of(made[0])))
    check("Volume = 27000; Skin = 5400." in t, "its answer says Volume = 27000; Skin = 5400.", t[:600])
    print("   one run: %.2f s" % secs)
    t, err = call("adjust_last", options={"Scale": 2})
    after = new_ids(before)
    check(not err and len(after) == 1 and box_of(after[0]) == lifted(2, 4), "adjust_last Scale 3 -> 2", (t[:500], after and box_of(after[0])))
    call("undo")
    check(new_ids(before) == [], "undo once: back to before the tool", new_ids(before))
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    t = run("Lifted Scale=20")
    check("Scale is from 0.1 to 10" in t and "Nothing was made" in t and new_ids(before) == [], "a value outside the range: refused, nothing made", t[:600])
    stt = ask({"cmd": "state"})
    check(not stt.get("command"), "no command left waiting after the refusal", {k: stt.get(k) for k in ("command", "prompt")})

    # ---- a live result: read and changed in the tool's words
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    t = run("Lifted Scale=2 Rise=1 Live=Yes")
    made = new_ids(before)
    check(len(made) == 1 and box_of(made[0]) == lifted(2, 1) and "Volume = 8000" in t, "Live=Yes: a live result", (t[:400], made and box_of(made[0])))
    live = made[0] if made else 0
    t = obj(live)
    check(re.search(r'"tool":', t) and re.search(r'"Scale":\s*"2"', t) and re.search(r'"Rise":\s*"1"', t) and re.search(r'"Volume":\s*"8000"', t),
          "get_object: the tool's options and what it reports now", t[-1800:])
    (t, err), secs = timed(lambda: call("set_history_value", id=live, key="Scale", value=3))
    check(not err and box_of(live) == lifted(3, 1) and re.search(r'"Volume":\s*"27000"', t) and "reports_before" in t and "8000" in t,
          "set_history_value Scale 3: made again, the reports before and after", (t[:900], box_of(live)))
    print("   set_history_value: %.2f s" % secs)
    t, err = call("set_history_value", id=live, key="Rise", value="7")
    check(not err and box_of(live) == lifted(3, 7), "the option inside the subnet, its value as text", (t[:400], box_of(live)))
    t, err = call("set_history_value", id=live, key="Scale", value=50)
    check(err and "Scale is from 0.1 to 10" in t and box_of(live) == lifted(3, 7), "outside the range: refused, the result as it was", t[:400])
    t, err = call("set_history_value", id=live, key="Width", value=1)
    check(err and "it has: Scale, Rise" in t, "not an option: refused, with the options it has", t[:400])
    call("undo")
    call("undo")
    t = obj(live)
    check(box_of(live) == lifted(2, 1) and re.search(r'"Scale":\s*"2"', t) and re.search(r'"Volume":\s*"8000"', t), "undo twice: the result, its options and reports as before", (box_of(live), t[-900:]))
    # The box made larger: the result follows, and its reports.
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    run("Scale 0,0,0 2")
    run("SelNone")
    t = obj(live)
    check(box_of(live) == lifted(2, 1, 20) and re.search(r'"Volume":\s*"64000"', t), "the box scaled 2: the live result and its report follow", (box_of(live), t[-700:]))
    call("undo")

    # ---- a tool of value nodes: its choice set by its word
    _, st = kinds()
    call("nodes", op="remove", ids=[n["id"] for n in st.get("nodes", [])])
    t, err = call("nodes", op="paste", text=json.dumps(GRAPH))
    ids2, _ = kinds()
    check(not err and "input.valuelist" in ids2 and "xf.scale" not in [k for k in ids2 if k == "srf.volume"], "the second graph in the editor", ids2)
    t, err = call("nodes", op="save_tool", command="StackedBox", help={"Height": "how far up"}, ranges={"Height": [0, 50]})
    check(not err and "StackedBox Height=5 Flip=No Size=Small" in t, "a tool of value nodes, with help and a range for one of them", t[:600])
    before2 = {o["id"] for o in objects()}
    ask({"cmd": "select", "ids": [box], "mode": "set"})
    run("StackedBox Live=Yes")
    made = new_ids(before2)
    live2 = made[0] if made else 0
    t, err = call("set_history_value", id=live2, key="Size", value="Large")
    check(not err and box_of(live2) == [0.0, 0.0, 5.0, 30.0, 30.0, 35.0] and re.search(r'"Size":\s*"Large"', t), "set_history_value Size = \"Large\" (the word, not its place)", (t[:500], box_of(live2)))
    t, err = call("set_history_value", id=live2, key="Flip", value=True)
    check(not err and box_of(live2) == [0.0, 0.0, -5.0, 30.0, 30.0, 25.0], "a toggle by true", (t[:300], box_of(live2)))
    t, err = call("set_history_value", id=live2, key="Size", value=0)
    check(not err and box_of(live2) == [0.0, 0.0, -5.0, 10.0, 10.0, 5.0], "a choice by its place still works (as before this card)", (t[:300], box_of(live2)))
    t, err = call("set_history_value", id=live2, key="Height", value=80)
    check(err and "Height is from 0 to 50" in t, "the range given to a value node's option is kept", t[:300])
    t = obj(live2)
    check(re.search(r'"Size":\s*"Small"', t) and re.search(r'"Flip":\s*"Yes"', t), "get_object: the options in words", t[-900:])
    stop_instance()

    # ---- a new instance on the same settings: the tool is there with all of it
    start("a", "Modeling", True)
    t, err = call("describe_command", name="Lifted")
    check(not err and "0.1 to 10" in t and "reports Volume" in t, "after a restart: the tool, its range and reports", t[:1200])
    before = {o["id"] for o in objects()}
    run("Box 0,0,0 10,10,0 10")
    box = new_ids(before)[-1]
    before = {o["id"] for o in objects()}
    t = run("Lifted Scale=0.5 Rise=-3")
    made = new_ids(before)
    check(len(made) == 1 and box_of(made[0]) == lifted(0.5, -3) and "Volume = 125; Skin = 150." in t, "after a restart: it runs and reports", (t[:400], made and box_of(made[0])))
    stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
