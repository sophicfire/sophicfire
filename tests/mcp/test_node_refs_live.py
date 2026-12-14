# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 37A (docs/commands/batch37_plan.md, "37A 做完"): model objects into the node graph through MCP, in a test
instance of DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never
touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

nodes op=reference (by ids, by layer, by name; add / remove; ids not in the model refused), the node following its
objects (scaled, deleted), the older op=pick, refs in op=build; templates found by find_commands and get_guide; the
attractor facade with a point; surface_components; a bake with offset / at; a graph made op by op (as the editor does)
against the same template made in one call.

    python3 tests/mcp/test_node_refs_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn37a-")
sock = os.path.join(tempfile.gettempdir(), "dn37a-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
calls = 0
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
    global calls
    calls += 1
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


def nodes(**args):
    return call("nodes", **args)


def new_ids(text):
    return [int(x) for x in re.findall(r"new: id (\d+)", text)]


def make(command):
    t, err = call("run_command", command=command)
    ids = new_ids(t)
    check(not err and ids, "made: " + command, t[:300])
    return ids[0] if ids else 0


def added_id(text):
    m = re.search(r"added node (\d+)", text)
    return int(m.group(1)) if m else field(text, "id")


def field(text, key):
    for line in text.splitlines():
        if line.startswith(key + ": "):
            try:
                return json.loads(line[len(key) + 2:])
            except ValueError:
                return line[len(key) + 2:]
    return None


def row(text, name):
    """A node's row (one JSON line) by its name setting."""
    for line in text.splitlines():
        if line.startswith("{"):
            o = json.loads(line)
            if o.get("props", {}).get("name") == name:
                return o
    return {}


def scene():
    t, _ = call("get_scene")
    rows = {}
    for line in t.splitlines():
        if line.startswith("{"):
            o = json.loads(line)
            rows[o["id"]] = o
    return rows


def show(what, text, n=24):
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in text.splitlines()[:n])))


try:
    # ---- one object of every kind; two lines on a layer of their own, named
    rail1 = make("Line 0,0,0 10000,0,0")
    rail2 = make("Line 0,5000,0 10000,5000,0")
    call("select", ids=[rail1, rail2])
    t, err = call("run_command", command="ChangeLayer New Rails")
    check(not err, "the rails on layer Rails", t[:200])
    call("name_object", id=rail1, name="Rail 1")
    call("name_object", id=rail2, name="Rail 2")
    sphere = make("Sphere 20000,0,0 1000")
    box = make("Box 30000,0,0 31000,1000,0 1000")
    mesh = make("MeshBox XFaces=2 YFaces=2 ZFaces=2 40000,0,0 41000,1000,0 1000")
    subd = make("SubDBox XFaces=1 YFaces=1 ZFaces=1 50000,0,0 51000,1000,0 1000")
    point = make("Point 60000,0,0")
    call("select", ids=[])
    every = [rail1, rail2, sphere, box, mesh, subd, point]

    # ---- before (the older way): add a node, select the objects, pick: 3 calls. After: one call.
    c0 = calls
    t, err = nodes(op="reference", object_ids=every, name="all")
    after_calls = calls - c0
    show("reference object_ids=[7 objects] name=all", t)
    ref = field(t, "reference") or {}
    holds = ref.get("holds", "")
    check(not err and holds.startswith("7 objects") and all(k in holds for k in ("curve", "surface", "polysurface", "mesh", "SubD", "point")),
          "op=reference: one call, a node holding all 7 kinds", holds or t[:600])
    check(sorted(ref.get("object_ids", [])) == sorted(every), "the answer lists their ids", json.dumps(ref))
    all_id = ref.get("id")
    r = row(t, "all")
    check("holds" in r and "Types" in " ".join(r.get("out", [])), "the node's row says what it holds, with Names / Layers / Types", json.dumps(r)[:500])

    c0 = calls
    t, err = nodes(op="add", kind="model.pick")
    old_id = added_id(t)
    call("select", ids=every)
    t, err = nodes(op="pick", id=old_id)
    before_calls = calls - c0
    check(not err and "7 objects" in json.dumps(row(t, "") or {}) or "7 objects" in t, "op=pick (the older way) still works", t[:300])
    print("calls to bring 7 objects in: before %d (add, select, pick), after %d (reference)" % (before_calls, after_calls))
    nodes(op="remove", id=old_id)
    call("select", ids=[])

    # ---- by layer: the rails, measured; scaled in the model: the graph follows
    t, err = nodes(op="reference", layer="Rails", name="rails")
    ref = field(t, "reference") or {}
    check(not err and ref.get("holds", "").startswith("by layer Rails: 2 objects: 2 curves"), "op=reference layer=Rails: the two rails", t[:400])
    t, err = nodes(op="build", nodes=[{"name": "len", "kind": "crv.length", "watch": True}], links=["rails.Geometry -> len.Curve"])
    check(not err and "10000" in json.dumps(row(t, "len")), "Curve Length of the rails: 10000 each", t[:600])
    call("select", ids=[rail1])
    t, err = call("run_command", command="Scale 0,0,0 2")
    t, err = nodes(op="state")
    check("20000" in json.dumps(row(t, "len")), "a rail scaled 2 in the model: the length follows (20000)", json.dumps(row(t, "len"))[:400])
    # A third rail drawn on the layer joins.
    rail3 = make("Line 0,9000,0 10000,9000,0")
    call("select", ids=[rail3])
    call("run_command", command="ChangeLayer Rails")
    t, err = nodes(op="state")
    check("3 objects" in row(t, "rails").get("holds", ""), "a rail added to the layer joins the node", json.dumps(row(t, "rails"))[:300])
    t, err = nodes(op="reference", object_name="Rail*", name="named")
    check(not err and "2 objects" in (field(t, "reference") or {}).get("holds", ""), "op=reference object_name=Rail*: the two named rails", t[:300])

    # ---- deleted: said; mode=remove / add; an id not in the model refused, nothing changed
    call("select", ids=[sphere])
    call("run_command", command="Delete")
    t, err = nodes(op="state")
    r = row(t, "all")
    check(any("1 of 7 referenced objects were deleted" in w for w in r.get("warnings", [])) and "1 deleted" in r.get("holds", ""),
          "a referenced object deleted: the node says so", json.dumps(r)[:600])
    t, err = nodes(op="reference", id="all", mode="remove", object_ids=[box, mesh])
    check(not err and (field(t, "reference") or {}).get("holds", "").startswith("4 objects"), "mode=remove takes two off", t[:300])
    t, err = nodes(op="reference", id="all", mode="add", object_ids=[box])
    check(not err and (field(t, "reference") or {}).get("holds", "").startswith("5 objects"), "mode=add puts one back", t[:300])
    st0, _ = nodes(op="state")
    t, err = nodes(op="reference", id="all", object_ids=[99999])
    st1, _ = nodes(op="state")
    check(err and "No object 99999" in t and st0 == st1, "an id not in the model: refused, nothing changed", t[:300])
    t, err = nodes(op="build", nodes=[{"name": "boxref", "kind": "model.pick", "refs": {"object_ids": [box, subd]}}])
    check(not err and "2 objects" in row(t, "boxref").get("holds", ""), "op=build with refs: a Pick from Model node holding two", t[:400])

    # ---- templates found by words and in the guide
    t, err = call("find_commands", query="facade with an attractor point")
    check(not err and "nodes op=template name=attractor_facade" in t.split("Commands")[0], "find_commands finds the attractor facade template", t[:500])
    t, err = call("find_commands", query="components on a curved surface")
    check(not err and "name=surface_components" in t, "find_commands finds surface_components", t[:500])
    t, err = call("find_commands", query="round the edges of a solid")
    check(not err and "Node templates" not in t, "find_commands: no templates for unrelated words", t[:300])
    t, err = call("get_guide", topic="templates")
    check(not err and all(x in t for x in ("attractor_facade", "twisting_tower", "surface_panels", "surface_components")), "get_guide topic=templates lists all four", t[:300])
    t, err = call("get_guide", topic="nodes")
    check(not err and "## Templates" in t, "get_guide topic=nodes ends with the templates", t[-300:])

    # ---- attractor point; a bake moved away from the preview
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    t, err = nodes(op="template", name="attractor_facade", clear=True, params={"columns": 12, "rows": 8, "attractor": 1, "point_x": 3000, "point_z": 1500},
                   bake=True, offset=[0, 20000, 0])
    show("attractor_facade attractor=1, bake offset y 20000", t, 14)
    baked = field(t, "baked") or {}
    check(not err and baked.get("objects_added") == 96 and "placed" in baked, "attractor point: 96 panels baked, where said", json.dumps(baked))
    ys = [o.get("box", o.get("bbox", [[0, 0, 0], [0, 0, 0]])) for o in scene().values()]
    check("20000" in baked.get("placed", "") or "19950" in baked.get("placed", ""), "the bake is 20000 along y", baked.get("placed", ""))
    t2, err = nodes(op="params", values={"attractor": 0})
    check(not err and "panels.Box" in t2, "attractor back to the line: the change reported", t2[:400])

    # ---- surface_components, baked with its bottom centre at a point
    t, err = nodes(op="template", name="surface_components", clear=True, bake=True, at=[100000, 0, 0])
    show("surface_components bake at 100000,0,0", t, 14)
    baked = field(t, "baked") or {}
    check(not err and "morph.Geometry: new: 60 items" in t and baked.get("objects_added") == 60, "surface_components: 60 components baked", t[:700])
    check("bottom centre 100000,0,0" in baked.get("placed", ""), "its bottom centre at 100000,0,0", baked.get("placed", ""))

    # ---- the same graph op by op (as the editor builds it) and by op=template: the same results
    t, err = nodes(op="template", name="surface_panels", clear=True, params={"u_count": 10, "v_count": 6})
    one_call = row(t, "panels") or {}
    t, _ = nodes(op="state")
    one_call = row(t, "panels")
    ids = {}
    for name, kind in [("pb", "point"), ("pc", "point"), ("pd", "point"), ("roof", "sf.four_point"), ("panels", "facade.panels")]:
        t, err = nodes(op="add", kind=kind)
        ids[name] = added_id(t)
    for node, port, value in [("pb", "X", 30000), ("pc", "X", 30000), ("pc", "Y", 18000), ("pc", "Z", 4000), ("pd", "Y", 18000),
                              ("panels", "Mode", 1), ("panels", "U Count", 10), ("panels", "V Count", 6), ("panels", "Gap", 20)]:
        nodes(op="set", id=ids[node], port=port, value=str(value))
    for a, o, b, i in [("pb", "Point", "roof", "B"), ("pc", "Point", "roof", "C"), ("pd", "Point", "roof", "D"), ("roof", "Surface", "panels", "Surface")]:
        nodes(op="connect", **{"from": ids[a], "out": o, "to": ids[b], "in": i})
    t, _ = nodes(op="state")
    by_hand = {}
    for line in t.splitlines():
        if line.startswith("{") and json.loads(line).get("id") == ids["panels"]:
            by_hand = json.loads(line)
    print("   one call: %s\n   op by op: %s" % (one_call.get("out"), by_hand.get("out")))
    check(one_call.get("out") and one_call.get("out") == by_hand.get("out"), "surface_panels by op=template and op by op: the same outputs",
          json.dumps(one_call.get("out")) + "\n" + json.dumps(by_hand.get("out")))
finally:
    print("calls: %d; peak memory %.0f MB%s" % (calls, dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
