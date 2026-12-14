# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 44D (docs/commands/nodes_handles.md): node handles dragged in the viewports. Live in a test instance of its own
(socket /tmp/sf44d.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched); a
watchdog stops it above 1.5 GB or when one call takes more than 90 s.

- MCP: op=build a slider -> Circle on Plane -> Extrude, a Center Box; op=handles lists the ring, the vector, the arrows
  with their values and the op=set that changes them; prop handles.arrows adds an arrow; handles.pin shows a node's handles
  unselected;
- the control channel's op=handledrag drags the ring (the slider follows, the extrusion is computed again), the extrusion's
  vector and the box's X arrow in the Perspective view with synthetic mouse events, timing each frame; a screenshot before
  and after each; MCP op=undo takes a drag back in one step;
- a heavier graph (a polar array of 60 extrusions) dragged the same way, its frame times reported.

    python3 tests/mcp/test_batch44d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn44d-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf44d.sock"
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


def shot(name, view=None):
    req = {"cmd": "screenshot"}
    if view:
        req["view"] = view
    r = ctl(req, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def handles(node=None):
    req = {"cmd": "nodes", "op": "handles"}
    if node is not None:
        req["id"] = node
    return ctl(req)


def find(rows, hid):
    for r in rows.get("handles", []):
        if r.get("handle") == hid:
            return r
    return None


def ids_by_name():
    st = ctl({"cmd": "nodes", "op": "state"})
    out = {}
    for n in st.get("nodes", []):
        name = (n.get("props") or {}).get("name")
        if name:
            out[name] = n["id"]
    return out


frames = {}
try:
    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "r", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 6}},
        {"name": "circle", "kind": "crv.circle"},
        {"name": "ext", "kind": "sf.extrude", "set": {"Direction": "0,0,12"}},
        {"name": "box", "kind": "sf.center_box", "set": {"Base": "25,0,0", "X": 4, "Y": 4, "Z": 3}}],
        links=["r.Value -> circle.Radius", "circle.Circle -> ext.Base"])
    check(not t.startswith("error"), "build: slider -> circle -> extrude, a centre box", t[:600])
    ids = ids_by_name()
    check(all(k in ids for k in ("r", "circle", "ext", "box")), "names give ids", ids)

    # ---- MCP op=handles
    t = call("nodes", op="handles", id="circle")
    check('"ring"' in t and '"Radius"' in t and '"set"' in t, "MCP handles id=circle: the ring and how to set it", t[:900])
    h = handles(ids["circle"])
    ring = find(h, "Radius")
    check(ring and ring["editable"] and abs(ring["value"] - 6) < 1e-9 and ring["set"]["id"] == ids["r"] and ring["set"]["port"] == "Value",
          "the ring writes the slider's Value (6), range 1..30", ring)
    check(ring and ring["set"].get("min") == 1 and ring["set"].get("max") == 30, "the slider's range given", ring)
    h = handles(ids["box"])
    check(all(find(h, a) for a in ("X", "Y", "Z")) and find(h, "Base"), "box: three arrows and the base plane's dot", h)
    t = call("nodes", op="prop", id="r", key="handles.arrows", value="Value:y")
    check(not t.startswith("error"), "prop handles.arrows accepted", t[:300])
    h = handles(ids["r"])
    check(find(h, "arrow:Value") is not None, "the slider has an arrow for its Value along Y", h)
    call("nodes", op="prop", id="r", key="handles.arrows", value="")

    # Nothing selected: nothing shown; pinned: shown.
    ctl({"cmd": "nodes", "op": "select", "ids": []})
    check(not handles().get("handles"), "nothing selected: no handles shown")
    call("nodes", op="prop", id="box", key="handles.pin", value="1")
    shown = handles()
    check(any(r["node"] == ids["box"] for r in shown.get("handles", [])), "the pinned box shows its handles unselected", shown)
    call("nodes", op="prop", id="box", key="handles.pin", value="")

    ctl({"cmd": "view", "name": "Perspective", "action": "camera", "fit": "all"}, timeout=30)
    ctl({"cmd": "nodes", "op": "select", "ids": [ids["circle"]]})
    time.sleep(0.5)
    check(shot("shot_ring_before", "Perspective"), "screenshot before the ring drag")
    shot("window_ring_before")

    # ---- drag the ring: from 6 to 11 in 30 steps.
    d = ctl({"cmd": "nodes", "op": "handledrag", "id": ids["circle"], "handle": "Radius", "to": [11, 0, 0], "steps": 30})
    check(d.get("ok") and abs(d["after"]["value"] - 11) < 0.05, "ring dragged to 11", d)
    frames["ring (slider -> circle -> extrude)"] = d.get("frames")
    st = ctl({"cmd": "nodes", "op": "state"})
    slider = [n for n in st["nodes"] if n["id"] == ids["r"]][0]
    check(abs(float(slider["inputs"]["Value"]) - d["after"]["value"]) < 1e-9, "the slider holds the dragged value", slider["inputs"])
    ext = [n for n in st["nodes"] if n["id"] == ids["ext"]][0]
    check(ext.get("outputs", {}).get("Extrusion"), "the extrusion computed again", ext)
    time.sleep(0.3)
    check(shot("shot_ring_after", "Perspective"), "screenshot after the ring drag")
    shot("window_ring_after")
    t = call("nodes", op="undo")
    h = handles(ids["circle"])
    check(abs(find(h, "Radius")["value"] - 6) < 1e-9, "one MCP undo takes the whole drag back (6)", h)
    call("nodes", op="redo")

    # ---- the extrusion's direction vector: its tip from (0,0,12) to (5,0,12).
    ctl({"cmd": "nodes", "op": "select", "ids": [ids["ext"]]})
    time.sleep(0.3)
    shot("shot_vector_before", "Perspective")
    d = ctl({"cmd": "nodes", "op": "handledrag", "id": ids["ext"], "handle": "Direction", "to": [5, 0, 12], "steps": 30})
    v = d.get("after", {}).get("value", [0, 0, 0])
    check(d.get("ok") and abs(v[0] - 5) < 0.2 and abs(v[2] - 12) < 1e-6, "vector tip dragged to (5, 0, 12)", d)
    frames["vector (extrude direction)"] = d.get("frames")
    time.sleep(0.3)
    shot("shot_vector_after", "Perspective")

    # ---- the box's X arrow: 4 -> 8 (from the base at 25,0,0).
    ctl({"cmd": "nodes", "op": "select", "ids": [ids["box"]]})
    time.sleep(0.3)
    shot("shot_box_before", "Perspective")
    d = ctl({"cmd": "nodes", "op": "handledrag", "id": ids["box"], "handle": "X", "to": [33, 0, 0], "steps": 30})
    check(d.get("ok") and abs(d["after"]["value"] - 8) < 0.1, "box X dragged to 8", d)
    frames["arrow (centre box X)"] = d.get("frames")
    time.sleep(0.3)
    shot("shot_box_after", "Perspective")
    shot("window_box_after")

    # ---- a heavier graph: 60 extrusions in a polar array, the ring dragged.
    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "r", "kind": "slider", "set": {"Min": 0.5, "Max": 10, "Value": 2}},
        {"name": "c", "kind": "crv.circle", "set": {"Plane": "20,0,0"}},
        {"name": "ext", "kind": "sf.extrude", "set": {"Direction": "0,0,15"}},
        {"name": "arr", "kind": "xf.array.polar", "set": {"Count": 60}}],
        links=["r.Value -> c.Radius", "c.Circle -> ext.Base", "ext.Extrusion -> arr.Geometry"])
    check(not t.startswith("error"), "build: 60 extrusions in a polar array", t[:600])
    ids = ids_by_name()
    ctl({"cmd": "view", "name": "Perspective", "action": "camera", "fit": "all"}, timeout=30)
    ctl({"cmd": "nodes", "op": "select", "ids": [ids["c"]]})
    time.sleep(0.5)
    shot("shot_array_before", "Perspective")
    d = ctl({"cmd": "nodes", "op": "handledrag", "id": ids["c"], "handle": "Radius", "to": [25, 0, 0], "steps": 40})
    check(d.get("ok") and abs(d["after"]["value"] - 5) < 0.1, "array: ring dragged to 5", d)
    frames["ring, 60 extrusions in a polar array"] = d.get("frames")
    print("   array drag: moves %s writes %s passes %s" % (d.get("moves"), d.get("writes"), d.get("passes")))
    time.sleep(0.3)
    shot("shot_array_after", "Perspective")
    shot("window_array_after")
    pr = call("nodes", op="problems")
    check("error" not in pr.lower() or "errors: 0" in pr.lower(), "no problems", pr[:400])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

for k, f in frames.items():
    if f:
        print("frames %-40s mean %.1f ms  median %.1f  p90 %.1f  max %.1f  (%d steps, settle %.0f ms)" % (
            k, f["mean_ms"], f["median_ms"], f["p90_ms"], f["max_ms"], f["steps"], f["settle_ms"]))
print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
