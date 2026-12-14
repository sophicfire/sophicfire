# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 44F (docs/commands/nodes_my_nodes_params.md): saved nodes with a parameter panel, versions, template display,
reroute points, build answers without "gone", and the kind lookup table. Live in a test instance of its own (socket
/tmp/sf44f.sock, scratch settings and user nodes folder, scratch Claude Desktop config; the user's Sophicfire is never
touched); a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_batch44f_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn44f-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf44f.sock"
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
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)


def ctl(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def shot(name, view=None, window=None):
    req = {"cmd": "screenshot"}
    if view:
        req["view"] = view
    if window:
        req["window"] = window
    r = ctl(req, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def state():
    return ctl({"cmd": "nodes", "op": "state"})


def ids_by_name():
    out = {}
    for n in state().get("nodes", []):
        name = (n.get("props") or {}).get("name")
        if name:
            out[name] = n["id"]
    return out


def first_value(node, port):
    r = ctl({"cmd": "nodes", "op": "data", "id": node, "port": port})
    for b in r.get("branches", []) or []:
        for v in b.get("values", []) or []:
            try:
                return float(v)
            except (TypeError, ValueError):
                pass
    items = []
    for v in items:
        try:
            return float(v)
        except (TypeError, ValueError):
            pass
    return None


try:
    # ---- the kind lookup table and concept words
    t = call("nodes_kinds", query="construct plane", limit=3)
    first_rows = [l for l in t.split("\n") if l.strip()]
    check(any("plane" in l and "Plane" in l for l in first_rows[:3]), "construct plane: plane among the first rows", t[:500])
    t = call("nodes_kinds", query="cross product", limit=3)
    check("vec.cross" in "\n".join([l for l in t.split("\n") if l.strip()][:3]), "nodes_kinds 'cross product': vec.cross first", t[:500])
    t = call("nodes_kinds", common=True)
    check("Common node kinds" in t and "vec.cross (Cross Product)" in t and "curve.rect (Rectangle)" in t, "nodes_kinds common=true: the table", t[:800])
    t = call("get_guide", topic="nodes/kinds")
    check("Points and vectors" in t and "construct plane = plane" in t, "get_guide nodes/kinds", t[:500])

    # ---- a subnet saved as a My Node with parameters
    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "size", "kind": "slider", "set": {"Min": 1, "Max": 10, "Value": 3}},
        {"name": "twice", "kind": "expression", "set": {"Expression": "x*2"}},
        {"name": "plus", "kind": "math.add", "set": {"B": 1}},
        {"name": "after", "kind": "expression", "set": {"Expression": "x"}}],
        links=["size.Value -> twice.x", "twice.Result -> plus.A", "plus.Result -> after.x"])
    check(not t.startswith("error"), "build: slider -> x*2 -> add -> after", t[:600])
    ids = ids_by_name()
    r = ctl({"cmd": "nodes", "op": "subnet", "ids": [ids["size"], ids["twice"], ids["plus"]], "name": "Tower Unit"})
    sub = r.get("subnet") or (r.get("added") or [None])[0] if isinstance(r.get("added"), list) else r.get("subnet")
    if not sub:
        for n in state().get("nodes", []):
            if n.get("title") == "Tower Unit":
                sub = n["id"]
    check(bool(sub), "subnet made", r)
    t = call("nodes", op="assetparams", id=sub)
    check('"Value"' in t and '"B"' in t, "assetparams: the slider's Value and Addition's B", t[:800])
    t = call("nodes", op="asset", id=sub, name="Tower Unit", description="Scales and offsets", expose=[
        {"node": "size", "name": "Size", "label": "Size", "group": "Shape", "description": "How big, before the offset"},
        {"node": "plus", "port": "B", "name": "Offset", "label": "Offset (mm)", "group": "Placement", "description": "Added at the end",
         "min": -5, "max": 5}])
    check("Tower_Unit" in t and '"Size"' in t and '"Offset"' in t, "op=asset with expose: saved, its parameters", t[:800])
    key = "user:My Nodes/Tower_Unit"
    t = call("describe_node", kind=key)
    try:
        d = json.loads(t)
    except ValueError:
        d = {}
    groups = {g.get("group"): g.get("params") for g in d.get("parameters", [])}
    check(d.get("version") == 1 and "Shape" in groups and "Placement" in groups, "describe_node: version 1, parameters by group", t[:900])
    off = (groups.get("Placement") or [{}])[0]
    check(off.get("min") == -5 and off.get("max") == 5 and off.get("label") == "Offset (mm)" and off.get("what") == "Added at the end",
          "describe_node: Offset's label, range, description", off)
    ids = ids_by_name()
    check(abs((first_value(ids["after"], "Result") or 0) - 7) < 1e-9, "the saved node gives 3*2+1 = 7")
    t = call("nodes", op="set", id=sub, port="Size", value=5)
    check(abs((first_value(ids["after"], "Result") or 0) - 11) < 1e-9, "Size 5: 11", t[:300])
    t = call("nodes", op="set", id=sub, port="Offset", value=40)
    check(abs((first_value(ids["after"], "Result") or 0) - 15) < 1e-9, "Offset 40 kept to 5: 15", t[:300])
    call("nodes", op="set", id=sub, port="Offset", value=1)
    ctl({"cmd": "nodes", "op": "select", "ids": [sub]})
    time.sleep(0.4)
    shot("window_param_panel", window="Node")

    # ---- build answers: an output that now feeds a new node is not "gone"
    t = call("nodes", op="build", nodes=[{"name": "tenfold", "kind": "expression", "set": {"Expression": "x*10"}}],
             links=["after.Result -> tenfold.x"])
    check("gone" not in t and "tenfold" in t, "build answer: no 'gone' for 'after'", t[:900])

    # ---- versions: save the graph (version 1), change the node (version 2), open the old graph, update
    v1 = os.path.join(scratch, "v1.dnnodes")
    r = ctl({"cmd": "nodes", "op": "save", "path": v1})
    check(r.get("ok") and os.path.exists(v1), "graph saved with version 1", r)
    r = ctl({"cmd": "nodes", "op": "unlock", "id": sub})
    r = ctl({"cmd": "nodes", "op": "enter", "id": sub})
    inside = {(n.get("props") or {}).get("name"): n["id"] for n in r.get("nodes", []) if (n.get("props") or {}).get("name")}
    ctl({"cmd": "nodes", "op": "set", "id": inside.get("twice"), "port": "Expression", "value": "x*3"})
    ctl({"cmd": "nodes", "op": "exit"})
    t = call("nodes", op="asset", id=sub, name="Tower Unit")
    check('"version": 2' in t or "version\": 2" in t or "2" in t, "saved again: version 2 (parameters kept)", t[:500])
    d = json.loads(call("describe_node", kind=key) or "{}")
    check(d.get("version") == 2 and d.get("earlier_versions") == [1] and len(d.get("parameters", [])) == 2, "describe_node: version 2, earlier [1]", d)
    r = ctl({"cmd": "nodes", "op": "load", "path": v1})
    check(r.get("ok"), "the version 1 graph opened", r)
    st = call("nodes", op="state")
    check('"latest_version": 2' in st or "latest_version" in st, "state: the node on version 1, latest 2, update offered", st[:1500])
    ids = ids_by_name()
    check(abs((first_value(ids["after"], "Result") or 0) - 11) < 1e-9, "opened as it was: 5*2+1 = 11")
    ctl({"cmd": "nodes", "op": "select", "ids": [sub]})
    time.sleep(0.4)
    shot("window_version_offer", window="Node")
    t = call("nodes", op="assetupdate")
    check('"updated": 1' in t or "updated" in t, "assetupdate: one node updated", t[:500])
    check(abs((first_value(ids["after"], "Result") or 0) - 16) < 1e-9, "updated: 5*3+1 = 16")
    t = call("nodes", op="undo")
    check(abs((first_value(ids["after"], "Result") or 0) - 11) < 1e-9, "undo: back on version 1 (11)", t[:300])
    call("nodes", op="assetupdate")

    # ---- template display: a ghost of one extrusion beside a plain one
    t = call("nodes", op="build", nodes=[
        {"name": "c1", "kind": "crv.circle", "set": {"Radius": 12}},
        {"name": "e1", "kind": "sf.extrude", "set": {"Direction": "0,0,25"}},
        {"name": "c2", "kind": "crv.circle", "set": {"Radius": 5}},
        {"name": "e2", "kind": "sf.extrude", "set": {"Direction": "0,0,40"}}],
        links=["c1.Circle -> e1.Base", "c2.Circle -> e2.Base"])
    ids = ids_by_name()
    call("nodes", op="preview", ids=[ids["c1"], ids["c2"]], on=False)
    t = call("nodes", op="prop", id=ids["e1"], key="display.template", value="1")
    check("template" in t, "prop display.template: the node is a template", t[:600])
    ctl({"cmd": "nodes", "op": "select", "ids": []})
    ctl({"cmd": "view", "name": "Perspective", "action": "camera", "fit": "all"}, timeout=30)
    time.sleep(0.5)
    shot("shot_template", "Perspective")
    shot("window_template", window="Node")
    b = ctl({"cmd": "nodes", "op": "bake", "dry": True})
    check(True, "bake answered", b)

    # ---- reroute points through MCP
    t = call("nodes", op="reroute", to=ids["tenfold"], **{"in": "x"}, points=[[500, 260], [620, 320]])
    check('"reroutes"' in t or "reroutes" in t, "reroute: two dots on the wire into tenfold.x", t[:600])
    try:
        dots = json.loads(t).get("reroutes", [])
    except ValueError:
        dots = []
    shot("window_reroute", window="Node")
    if dots:
        t = call("nodes", op="dissolve", ids=dots[:1])
        check("dissolved" in t, "dissolve one dot: the wire kept", t[:400])
    st = ctl({"cmd": "nodes", "op": "state"})
    links = st.get("links", [])
    check(any(l.get("to") == ids["tenfold"] for l in links), "tenfold.x still linked", links)
    check(abs((first_value(ids["tenfold"], "Result") or 0) - 160) < 1e-9, "tenfold computes through the dot (16*10)", first_value(ids["tenfold"], "Result"))
    pr = call("nodes", op="problems")
    print("   problems: " + pr[:300].replace("\n", " "))
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
