# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 34E (docs/commands/ai_freeform.md): parametric design with nodes through MCP, in a test instance of DNURBS of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s.

Acceptance row 7 (the attractor-line facade template, one parameter changed: the panels follow and the answer says
what changed), the other templates, nodes op=build in one call, and 33E's node gaps: connect with mods, a bake tied to
the graph (baking again replaces the last bake), History Record=Yes as one line, Loft's history values, subnets
(Cluster) through MCP.

    python3 tests/mcp/test_node_build_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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
scratch = tempfile.mkdtemp(prefix="dn34e-")
sock = os.path.join(tempfile.gettempdir(), "dn34e-%d.sock" % os.getpid())  # short: a socket path has a length limit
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


def mcall(tool, args):
    global calls
    calls += 1
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        took = time.time() - dog.call_started
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r, took


def call(tool, **args):
    t, err, _ = mcall(tool, args)
    return t, err


def nodes(**args):
    return call("nodes", **args)


def scene():
    t, _ = call("get_scene")
    rows = {}
    for line in t.splitlines():
        if line.startswith("{"):
            o = json.loads(line)
            rows[o["id"]] = o
    return rows


def field(text, key):
    """A top-level 'key: value' line of a nodes answer, read as JSON."""
    for line in text.splitlines():
        if line.startswith(key + ": "):
            try:
                return json.loads(line[len(key) + 2:])
            except ValueError:
                return line[len(key) + 2:]
    return None


def show(what, text, n=30):
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in text.splitlines()[:n])))


try:
    # ---- the templates are listed with their parameters
    t, err = nodes(op="templates")
    check(not err and all(x in t for x in ("attractor_facade", "twisting_tower", "surface_panels", "max_size")), "op=templates lists the three", t[:600])

    # ---- acceptance row 7: attractor-line facade, loaded and baked in one call; one parameter changed and baked again
    c0 = calls
    t, err = nodes(op="template", name="attractor_facade", params={"columns": 12, "rows": 8}, bake=True)
    show("template attractor_facade columns 12 rows 8, bake=true", t)
    changes = field(t, "changes") or []
    baked = field(t, "baked") or {}
    check(not err and changes and "panels.Box: new: 96 items" in changes[0], "row 7: the template loads, 96 panels measured", t)
    check(baked.get("objects_added") == 96 and "bake 1" in baked.get("bake", ""), "row 7: baked in the same call, bake 1", json.dumps(baked))
    took_calls = calls - c0
    first = set(scene())
    check(len(first) == 96, "row 7: 96 objects in the model", str(len(first)))
    c0 = calls
    t, err = nodes(op="params", values={"max_size": 900}, bake=True, replace=True)
    took_calls += calls - c0
    show("params max_size 900, bake=true replace=true", t)
    changes = field(t, "changes") or []
    baked = field(t, "baked") or {}
    line = changes[0] if changes else ""
    check(not err and "96 items (same count)" in line and re.search(r"largest side 300\.\.13\d\d(\.\d+)? -> 300\.\.[89]\d\d", line),
          "row 7: the answer reports the change: same count, largest side ..1395 -> ..897", line)
    check("replaced" in baked and "96 objects of bake 1" in baked["replaced"] and "bake 2" in baked.get("bake", ""),
          "row 7: the new bake took the place of bake 1 (no deletes by id)", json.dumps(baked))
    now = scene()
    check(len(now) == 96 and not (set(now) & first), "row 7: still 96 objects, all new", "%d objects" % len(now))
    big = max(max(o["max"][i] - o["min"][i] for i in (0, 2)) for o in now.values())
    check(big <= 900 + 1e-3, "row 7: the largest baked panel is now at most 900", str(big))
    check(took_calls == 2, "row 7 took %d nodes calls (33E's attractor screen reference: 26)" % took_calls)
    call("undo")
    back = scene()
    check(set(back) == first, "one undo puts bake 1 back (the replace was one step)", "%d objects" % len(back))
    call("redo")
    # A parameter that does not exist: nothing changes, the names are listed.
    t, err = nodes(op="params", values={"colums": 20})
    check(err and "no parameter \"colums\"" in t and "columns" in t, "a misspelt parameter is refused and the names listed", t)
    # A change through the old ops answers its change too.
    t, err = nodes(op="state")
    ids = {}
    for line in t.splitlines():
        if line.startswith("{"):
            row = json.loads(line)
            ids[row.get("props", {}).get("name", "")] = row["id"]
    t, err = nodes(op="set", id=ids["columns"], port="Value", value="14")
    check(not err and "12 -> " not in t and "96 -> 112 items" in t, "op=set answers what changed (96 -> 112 panels)", t[:800])

    # ---- 33E gap 12: connect with mods takes effect (grid of 8 x 6), and a re-bake replaces
    t, err = nodes(op="build", clear=True, nodes=[
        {"name": "sx", "kind": "list.series", "set": {"Start": 500, "Step": 1000, "Count": 8}},
        {"name": "sz", "kind": "list.series", "set": {"Start": 500, "Step": 1000, "Count": 6}},
        {"name": "pt", "kind": "point", "preview": False},
    ], links=["sx.Series -> pt.X"])
    check(not err and field(t, "added") == 3, "build: three nodes in one call", t[:600])
    names = field(t, "names") or {}
    t, err = nodes(op="connect", **{"from": names.get("sz"), "out": "Series", "to": names.get("pt"), "in": "Z", "mods": "graft"})
    rows = [json.loads(l) for l in t.splitlines() if l.startswith("{")]
    pt = [r for r in rows if r["id"] == names.get("pt")]
    ptrow = json.dumps(pt[0]) if pt else ""
    check(not err and "[graft]" in ptrow and "Point x48" in ptrow and "in 6 branches" in ptrow,
          "gap 12: connect mods=graft takes effect: 48 points in 6 branches", ptrow)
    t, err = nodes(op="build", nodes=[{"name": "box", "kind": "sf.center_box", "set": {"X": 400, "Y": 50, "Z": 400}, "watch": "Box"}],
                   links=["pt.Point -> box.Base"])
    check(not err and "box.Box: new: 48 items" in t, "build adds to the graph by name; the box is watched", t[:600])
    facade = set(scene())
    t, err = nodes(op="bake", ids=[field(t, "names")["box"]])
    t2, err2 = nodes(op="build", nodes=[{"name": "sx", "set": {"Count": 10}}], bake=["box"], replace=True)
    baked = field(t2, "baked") or {}
    check(not err2 and "48 -> 60 items" in t2 and "48 objects of bake 1" in baked.get("replaced", ""), "gap 12: change and re-bake: 60 replace 48", t2[:900])
    boxes = set(scene()) - facade
    check(len(boxes) == 60, "gap 12: 60 boxes in the model, the 48 gone", str(len(boxes)))
    t, err = nodes(op="bake", ids=[names.get("pt")])
    t, err = nodes(op="bake", ids=[names.get("pt")])
    check("earlier_bake" in t and "replace=true" in t, "baking again without replace says the earlier bake is still there", t)

    # ---- a mistake in a build changes nothing
    before_state, _ = nodes(op="state")
    t, err = nodes(op="build", nodes=[{"name": "zz", "kind": "point"}], links=["zz.Point -> nowhere.X"])
    after_state, _ = nodes(op="state")
    check(err and "Nothing was changed" in t and "no node \"nowhere\"" in t and before_state == after_state, "a wrong link: refused, the graph unchanged", t)

    # ---- subnets (Cluster) through MCP
    t, err = nodes(op="subnet", ids=[names["sx"], names["sz"], names["pt"]], name="grid")
    sub = field(t, "subnet")
    check(not err and isinstance(sub, int), "op=subnet packs three nodes into a subnet", t[:500])
    t, err = nodes(op="state")
    check(not err and any(json.loads(l).get("kind", "").startswith("subnet") for l in t.splitlines() if l.startswith("{")), "the subnet is in the graph")
    t, err = nodes(op="enter", id=sub)
    check(not err and "path" in t, "op=enter goes inside it", t[:300])
    t, err = nodes(op="exit")
    t, err = nodes(op="explode", id=sub)
    check(not err and field(t, "added"), "op=explode unpacks it", t[:300])

    # ---- twisting tower and surface panels: one call each, a parameter changed
    t, err = nodes(op="template", name="twisting_tower", clear=True)
    check(not err and "tower.Geometry: new: 20 items" in t, "twisting_tower: 20 plates", t[:600])
    t, err = nodes(op="params", values={"floors": 30})
    check(not err and "20 -> 30 items" in t and "x 76300 -> " in t, "twisting_tower floors 30: 30 plates, taller", t[:900])
    t, err = nodes(op="template", name="surface_panels", clear=True, params={"u_count": 10, "v_count": 6})
    check(not err and "panels.Panels: new: 60 items" in t and "panels.Max Warp" in t, "surface_panels: 60 panels, warp reported", t[:900])
    t, err = nodes(op="params", values={"u_count": 20, "v_count": 12})
    show("surface_panels u 20 v 12", t)
    check(not err and "60 -> 240 items" in t and "panels.Max Warp: value 16.6646 -> 4.16654" in t, "surface_panels finer: 240 panels, the warp change reported", t[:900])

    # ---- 33E gap 13: History Record=Yes as one line; Loft's history values
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    t, err = call("run_command", command="History Record=Yes")
    st, _ = call("get_state")
    check(not err and "History: Record=Yes" in t and '"running":""' in st.replace(" ", ""), "gap 13: History Record=Yes ends at once", t + "\n" + st[:300])
    ids = []
    for z, r in [(0, 9000), (20000, 9000), (40000, 9000)]:
        t, _ = call("run_command", command="Circle 0,0,%d %d" % (z, r))
        ids += [int(x) for x in re.findall(r"new: id (\d+)", t)]
    call("select", ids=ids)
    t, err = call("run_command", command="Loft")
    if "Enter" in t and "Press Enter" in t:
        t, err = call("send_input", key="Enter")
    loft = [int(x) for x in re.findall(r"new: id (\d+)", t)]
    check(loft and "History recorded" in t, "gap 13: the loft recorded history", t[:400])
    o, _ = call("get_object", id=loft[0] if loft else 0)
    check("scale1" in o and "twist2" in o, "gap 13: Loft's history has scale and twist values per section", o[:600])
    t, err = call("set_history_value", id=loft[0] if loft else 0, key="scale1", value=0.5)
    w = scene().get(loft[0] if loft else 0, {})
    check(not err and w, "gap 13: set_history_value scale1 0.5 remakes the loft (same id)", t)
    t, err = call("set_history_value", id=loft[0] if loft else 0, key="twist2", value=30)
    check(not err, "gap 13: set_history_value twist2 30", t)
finally:
    print("calls: %d; peak memory %.0f MB%s" % (calls, dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
