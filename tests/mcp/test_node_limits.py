#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card N-A (docs/commands/node_editor_gh.md, "不会再卡死：上限、取消、内存"): the runaway node graphs of the Grasshopper
tutorial check, each in a test instance of its own (one at a time), watched: above 1.5 GB or 90 s a call, the instance is
killed and the case fails. Within the limits a graph computes; over them it stops with an error and memory stays down.

    python3 tests/mcp/test_node_limits.py build/Sophicfire.app/Contents/MacOS/Sophicfire [case ...]

Cases: objects runs within stellate tower boundary cancel mods mcp answers heavymesh split (all when none is given). Not part of ctest: it opens
DNURBS windows and takes about two minutes.
"""
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib as ev  # noqa: E402

LIMIT_MB = 1536
failures = []


def check(cond, what):
    print(("PASS " if cond else "FAIL ") + what)
    if not cond:
        failures.append(what)


def rss_mb(pid):
    out = subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
    return int(out) / 1024 if out else 0


class QuickAsk(ev.Instance):
    """A test instance whose questions to the user are closed unanswered after 3 s (evallib's take 30)."""

    def _write_tier(self, env):
        super()._write_tier(env)
        ini = os.path.join(env["DNURBS_SETTINGS_DIR"], "Sophicfire", "Sophicfire.ini")
        text = open(ini, encoding="utf-8").read().replace("askSeconds=30", "askSeconds=3")
        open(ini, "w", encoding="utf-8").write(text)


class Watched:
    def __init__(self, app, name, tier="Modeling"):
        # A short socket path (under 104 characters).
        self.dir = tempfile.mkdtemp(prefix="dnl-", dir="/tmp")
        self.sock = os.path.join(self.dir, "s.sock")
        self.inst = QuickAsk(app, self.sock, self.dir, tier=tier)
        self.inst.start()
        self.pid, self.peak, self.killed, self.done = self.inst.proc.pid, 0.0, False, False
        threading.Thread(target=self._watch, daemon=True).start()

    def _watch(self):
        while not self.done and self.inst.proc and self.inst.proc.poll() is None:
            m = rss_mb(self.pid)
            self.peak = max(self.peak, m)
            if m > LIMIT_MB:
                self.killed = True
                self.inst.proc.kill()
                return
            time.sleep(0.1)

    def mem(self):
        return rss_mb(self.pid)

    def nodes(self, **kw):
        try:
            r = ev.ask(self.sock, dict(cmd="nodes", **kw), timeout=90)
        except Exception as e:  # noqa: BLE001
            r = {"ok": False, "error": "no answer: %r" % e}
        return r

    def node(self, answer, nid):
        return next((n for n in answer.get("nodes", []) if n["id"] == nid), {})

    def close(self):
        self.done = True
        self.inst.stop()
        shutil.rmtree(self.dir, ignore_errors=True)


def numbers_for_points(n, step=10):
    return ";".join("%d;0;0" % (i * step) for i in range(n))


def circles(w, plane_points, radius_count, extra=None):
    """Plane: one plain list of points; Radius: a range grafted into radius_count branches. Returns (answer, circle id)."""
    rng = w.nodes(op="add", kind="list.range")["id"]
    w.nodes(op="set", id=rng, port="Count", value=str(radius_count))
    w.nodes(op="set", id=rng, port="Start", value="1")
    w.nodes(op="set", id=rng, port="End", value="5")
    p = w.nodes(op="add", kind="pt.from.numbers")["id"]
    w.nodes(op="set", id=p, port="Numbers", value=numbers_for_points(plane_points))
    c = w.nodes(op="add", kind="crv.circle")["id"]
    w.nodes(op="connect", **{"from": p, "out": "Points", "to": c, "in": "Plane"})
    w.nodes(op="modifier", id=c, side="in", port="Radius", mods="graft")
    r = w.nodes(op="connect", **{"from": rng, "out": "Range", "to": c, "in": "Radius"}, wait_s=80)
    return r, c


def case_objects(app):
    # Card §4 row 1: 37 × 1406 → the graph's objects limit (20,000) stops it before it runs.
    w = Watched(app, "objects")
    try:
        r, c = circles(w, 38, 1406)
        n = w.node(r, c)
        check("Would make about 53428 objects, more than the limit of 20000" in n.get("error", ""),
              "objects: 38 points x 1406 grafted radii stops, saying what it would make (%s)" % n.get("error", "")[:90])
        check("Graft" in n.get("error", "") and "Flatten" in n.get("error", ""), "objects: the error says how to fix it")
        check(not w.killed and w.mem() < 600, "objects: memory stays down (%.0f MB, peak %.0f)" % (w.mem(), w.peak))
    finally:
        w.close()


def case_runs(app):
    w = Watched(app, "runs")
    try:
        r, c = circles(w, 100, 1406)
        n = w.node(r, c)
        check("Would make 140600 results, more than the limit of 100000" in n.get("error", ""),
              "runs: 100 points x 1406 grafted radii stops at the results limit")
        check(not w.killed and w.mem() < 600, "runs: memory stays down (%.0f MB, peak %.0f)" % (w.mem(), w.peak))
    finally:
        w.close()


def case_within(app):
    # Within the limits: 38 x 500 = 19,000 circles compute and preview (they took DNURBS past 1.5 GB before).
    w = Watched(app, "within")
    try:
        r, c = circles(w, 38, 500)
        n = w.node(r, c)
        check(not n.get("error") and n.get("outputs_count", {}).get("Circle") == 19000,
              "within: 19,000 circles computed (%s)" % (n.get("outputs_count") or n.get("error")))
        w.nodes(op="open")
        time.sleep(3)
        check(not w.killed and w.mem() < 1024, "within: previewed under 1 GB (%.0f MB, peak %.0f)" % (w.mem(), w.peak))
    finally:
        w.close()


def case_stellate(app):
    # 768 heights on a mesh of 768 faces: 768 full meshes and 2.4 million parent numbers.
    w = Watched(app, "stellate")
    try:
        m = w.nodes(op="add", kind="mesh.box")["id"]
        for k, v in (("X Count", "16"), ("Y Count", "16"), ("Z Count", "4")):
            w.nodes(op="set", id=m, port=k, value=v)
        s = w.nodes(op="add", kind="list.series")["id"]
        st = w.nodes(op="add", kind="mesh.stellate")["id"]
        w.nodes(op="connect", **{"from": m, "out": "Mesh", "to": st, "in": "Mesh"})
        for k, v in (("Count", "50"), ("Step", "0.01")):
            w.nodes(op="set", id=s, port=k, value=v)
        r = w.nodes(op="connect", **{"from": s, "out": "Series", "to": st, "in": "Height"})
        check(not w.node(r, st).get("error") and len(w.node(r, st)["outputs"]["Mesh"]) == 50, "stellate: 50 heights make 50 meshes")
        r = w.nodes(op="set", id=s, port="Count", value="768", wait_s=80)
        e = w.node(r, st).get("error", "")
        check("Stopped after" in e and "values, more than the limit" in e, "stellate: 768 heights stop part way (%s)" % e[:70])
        check(not w.killed and w.peak < 1024, "stellate: memory stays down (peak %.0f MB)" % w.peak)
    finally:
        w.close()


def case_tower(app):
    # Card §4 row 3: about 1,800 small polysurfaces previewed: under 1 GB.
    w = Watched(app, "tower")
    try:
        g = w.nodes(op="add", kind="grid.square")["id"]
        for k, v in (("Extent X", "45"), ("Extent Y", "40"), ("Size", "1000")):
            w.nodes(op="set", id=g, port=k, value=v)
        b = w.nodes(op="add", kind="sf.center_box")["id"]
        for k, v in (("X", "450"), ("Y", "450"), ("Z", "1500")):
            w.nodes(op="set", id=b, port=k, value=v)
        w.nodes(op="preview", id=g, on=False)
        r = w.nodes(op="connect", **{"from": g, "out": "Points", "to": b, "in": "Base"}, wait_s=80)
        check(len(w.node(r, b).get("outputs", {}).get("Box", [])) == 1000 and w.node(r, b).get("outputs_count", {}).get("Box") == 1886,
              "tower: 1,886 boxes")
        w.nodes(op="open")
        time.sleep(3)
        check(not w.killed and w.mem() < 1024, "tower: previewed under 1 GB (%.0f MB)" % w.mem())
    finally:
        w.close()


def rose(w, n=4710):
    nums = []
    for i in range(n):  # crosses itself many times
        t = 2 * math.pi * i / n
        r = 100 * math.cos(7 * t) + 30
        nums += ["%.4f" % (r * math.cos(t)), "%.4f" % (r * math.sin(t)), "0"]
    p = w.nodes(op="add", kind="pt.from.numbers")["id"]
    w.nodes(op="set", id=p, port="Numbers", value=";".join(nums))
    c = w.nodes(op="add", kind="crv.interp")["id"]
    w.nodes(op="set", id=c, port="Closed", value="Yes")
    w.nodes(op="connect", **{"from": p, "out": "Points", "to": c, "in": "Points"}, wait_s=80)
    return c


def case_boundary(app):
    # Boundary Surfaces of a 4,712-span curve crossing itself ran 135 s, and the MCP connection dropped.
    w = Watched(app, "boundary")
    try:
        c = rose(w)
        w.nodes(op="limits", seconds=5)
        b = w.nodes(op="add", kind="sf.boundary")["id"]
        t0 = time.time()
        r = w.nodes(op="connect", **{"from": c, "out": "Curve", "to": b, "in": "Curves"}, wait_s=80)
        took = time.time() - t0
        e = w.node(r, b).get("error", "")
        check("Stopped after 5 s, the time limit" in e and took < 10, "boundary: stopped at the 5 s time limit (%.1f s)" % took)
    finally:
        w.close()


def case_cancel(app):
    # A long compute: the answer comes back after wait_s saying it still computes; cancel stops it at once.
    w = Watched(app, "cancel")
    try:
        c = rose(w)
        b = w.nodes(op="add", kind="sf.boundary")["id"]
        t0 = time.time()
        r = w.nodes(op="connect", **{"from": c, "out": "Curve", "to": b, "in": "Curves"}, wait_s=2)
        check(time.time() - t0 < 5 and r.get("computing") and "still_computing" in r, "cancel: the answer does not wait past wait_s")
        p = w.nodes(op="progress")
        check(p.get("computing") is True, "cancel: progress says it computes")
        t0 = time.time()
        r = w.nodes(op="cancel")
        check(not r.get("computing") and time.time() - t0 < 3, "cancel: stopped in %.2f s" % (time.time() - t0))
    finally:
        w.close()


def case_mods(app):
    # connect with mods: the pairing is computed once, with the modifier, never without it.
    w = Watched(app, "mods")
    try:
        a = w.nodes(op="add", kind="pt.from.numbers")["id"]
        w.nodes(op="set", id=a, port="Numbers", value=numbers_for_points(112))
        rng = w.nodes(op="add", kind="list.range")["id"]
        w.nodes(op="set", id=rng, port="Count", value="112")
        w.nodes(op="set", id=rng, port="Start", value="1")
        c = w.nodes(op="add", kind="crv.circle")["id"]
        w.nodes(op="connect", **{"from": a, "out": "Points", "to": c, "in": "Plane"})
        before = w.node(w.nodes(op="state"), c).get("computed", 0)
        r = w.nodes(op="connect", **{"from": rng, "out": "Range", "to": c, "in": "Radius", "mods": "graft"})
        n = w.node(r, c)
        check(n.get("computed", 0) == before + 1 and n.get("mods", {}).get("in:Radius") == "G",
              "mods: connect with mods=graft computes once, grafted")
        check(n.get("outputs_count", {}).get("Circle") == 112 * 112, "mods: 112 branches x 112 points")
        r = w.nodes(op="connect", **{"from": rng, "out": "Range", "to": c, "in": "Radius", "mods": "sideways"})
        check(not r.get("ok") and "graft, flatten" in r.get("error", ""), "mods: a word that is no modifier is refused")
    finally:
        w.close()


def case_mcp(app):
    # Through MCP (Full): limits, bake ids summarised, and save not waiting for a question nobody answers.
    w = Watched(app, "mcp", tier="Full")
    m = ev.Mcp(app, w.sock, w.dir)
    try:
        def call(args, timeout=100):
            r = m.rpc("tools/call", {"name": "nodes", "arguments": args}, timeout=timeout)
            c = r.get("result", {}).get("content", [{}])
            return c[0].get("text", "") if c else json.dumps(r)
        text = call({"op": "limits"})
        check('"runs":100000' in text and '"objects":20000' in text and '"memory_mb":2048' in text and '"seconds":60' in text,
              "mcp: limits reads the defaults")
        check('"seconds":30' in call({"op": "limits", "seconds": 30}), "mcp: limits sets one")
        p = int(call({"op": "add", "kind": "pt.from.numbers"}).split("added node ")[1].split()[0])
        call({"op": "set", "id": p, "port": "Numbers", "value": ";".join("%d;0;0" % i for i in range(1000))})
        text = call({"op": "bake", "ids": [p]})
        check('"new_object_count":1000' in text and '"new_object_ids":"1-1000"' in text and len(text) < 300,
              "mcp: bake of 1,000 objects answers their range (%d characters)" % len(text))
        t0 = time.time()
        text = call({"op": "save", "path": os.path.join(w.dir, "g.dnnodes")}, timeout=60)
        check("Nobody answered" in text and "the user must confirm" in text and time.time() - t0 < 15,
              "mcp: save answers in %.1f s that the user must confirm" % (time.time() - t0))
    finally:
        m.close()
        w.close()


class McpNodes:
    """Card N-G1: `nodes` through MCP, its node rows read back as JSON (one a line)."""

    def __init__(self, app, w):
        self.m = ev.Mcp(app, w.sock, w.dir)

    def text(self, args, timeout=100):
        r = self.m.rpc("tools/call", {"name": "nodes", "arguments": args}, timeout=timeout)
        c = r.get("result", {}).get("content", [{}])
        return c[0].get("text", "") if c else json.dumps(r)

    def add(self, kind):
        return int(self.text({"op": "add", "kind": kind}).split("added node ")[1].split()[0])

    def rows(self, args):
        out = {}
        for line in self.text(args).splitlines():
            line = line.strip()
            if line.startswith("{") and '"id"' in line:
                try:
                    o = json.loads(line)
                except ValueError:
                    continue
                out[o.get("id")] = o
        return out

    def close(self):
        self.m.close()


def case_answers(app):
    # Card N-G1: what an AI client reads in the node rows.
    w = Watched(app, "answers")
    m = McpNodes(app, w)
    try:
        g = m.add("input.graphmapper")
        m.text({"op": "prop", "id": g, "key": "graph.type", "value": "sine"})
        row = m.rows({"op": "state"}).get(g, {})
        check(row.get("graph", {}).get("type") == "sine" and "points" in row.get("graph", {}) and row.get("props", {}).get("graph.type") == "sine",
              "answers: a Graph Mapper's curve is in its row (%s)" % json.dumps(row.get("graph", {}))[:80])
        c = m.add("crv.circle")
        row = m.rows({"op": "state"}).get(c, {})
        check(any(x.startswith("Plane:Plane = O(0,0,0) X(1,0,0) Z(0,0,1)") for x in row.get("in", [])), "answers: a plane shows its X axis")
        rows = m.rows({"op": "set", "id": c, "port": "Plane", "value": "30,0,0"})
        check(any("O(30,0,0) X(1,0,0) Z(0,0,1)" in x for x in rows.get(c, {}).get("in", [])) and not rows.get(c, {}).get("error"),
              "answers: a point typed into Plane is the XY plane there")
        rows = m.rows({"op": "set", "id": c, "port": "Radius", "value": "0;0;0;2"})
        ws = rows.get(c, {}).get("warnings", [])
        check(len(ws) == 1 and ws[0].startswith("3 of 4 runs: Radius must be more than zero."), "answers: one warning for three runs (%s)" % ws)
        # A grafted Radius against a plain list of planes: a note, not a warning; the input line says graft.
        p = m.add("pt.from.numbers")
        m.text({"op": "set", "id": p, "port": "Numbers", "value": numbers_for_points(4)})
        r = m.add("list.range")
        m.text({"op": "set", "id": r, "port": "Count", "value": "3"})
        m.text({"op": "set", "id": r, "port": "Start", "value": "1"})
        m.text({"op": "connect", "from": p, "out": "Points", "to": c, "in": "Plane"})
        rows = m.rows({"op": "connect", "from": r, "out": "Range", "to": c, "in": "Radius", "mods": "graft"})
        row = rows.get(c, {})
        check(any(x.startswith("Radius:Number [graft] <- %d.Range" % r) for x in row.get("in", [])), "answers: the input line shows [graft]")
        check(not row.get("warnings") and any("is grafted" in x for x in row.get("notes", [])),
              "answers: grafted on purpose gives a note, no warning (%s)" % row.get("notes"))
        # Path Mapper (i-1): the node works, the first item is left out.
        n = m.add("number")
        m.text({"op": "set", "id": n, "port": "Value", "value": "1;2;3"})
        pm = m.add("tree.pathmapper")
        m.text({"op": "set", "id": pm, "port": "Source", "value": "{a}(i)"})
        m.text({"op": "set", "id": pm, "port": "Target", "value": "{a}(i-1)"})
        rows = m.rows({"op": "connect", "from": n, "out": "Value", "to": pm, "in": "Tree"})
        row = rows.get(pm, {})
        check(not row.get("error") and any(x.startswith("Tree:Any x2") for x in row.get("out", [])),
              "answers: Path Mapper {a}(i-1) maps, leaving one out (%s)" % (row.get("error") or row.get("out")))
    finally:
        m.close()
        w.close()


def case_heavymesh(app):
    # Card N-G1 (cmp_B wd01): a mesh of 360,000 faces taken apart would make 1,082,402 values: refused before it is
    # made, with advice for one object, and memory stays down.
    w = Watched(app, "heavymesh")
    try:
        mp = w.nodes(op="add", kind="mesh.plane")["id"]
        w.nodes(op="set", id=mp, port="Width Count", value="600")
        w.nodes(op="set", id=mp, port="Height Count", value="600")
        d = w.nodes(op="add", kind="mesh.deconstruct")["id"]
        before = w.mem()
        t0 = time.time()
        r = w.nodes(op="connect", **{"from": mp, "out": "Mesh", "to": d, "in": "Mesh"}, wait_s=80)
        e = w.node(r, d).get("error", "")
        check("would make 1082402 values" in e and "grafting or flattening does not help" in e and "Graft the input" not in e,
              "heavymesh: refused with advice for one object (%s)" % e[:90])
        check(not w.killed and time.time() - t0 < 30, "heavymesh: answered in %.1f s" % (time.time() - t0))
        check(w.mem() < before + 150, "heavymesh: memory stays down (%.0f MB before, %.0f after, peak %.0f)" % (before, w.mem(), w.peak))
    finally:
        w.close()


def case_split(app):
    # Card N-G1 (cmp_A 2-6): Voronoi cells mapped onto a curved surface, straight into Surface Split (no Pull Curve): they
    # cut it; and with many cells and a 2 s limit, the node stops at its limit, the answer comes back and memory stays down.
    w = Watched(app, "split")
    m = McpNodes(app, w)
    try:
        def add(kind, **values):
            i = m.add(kind)
            for port, v in values.items():
                m.text({"op": "set", "id": i, "port": port.replace("_", " "), "value": v})
            return i

        def con(a, o, b, i, **kw):
            return m.rows(dict({"op": "connect", "from": a, "out": o, "to": b, "in": i}, **kw))
        rect = add("curve.rect", X_Size="40", Y_Size="40")
        pop = add("pop.2d", Count="6", Seed="7")
        con(rect, "Rectangle", pop, "Region")
        vor = add("mesh.voronoi")
        con(pop, "Population", vor, "Points")
        con(rect, "Rectangle", vor, "Boundary")
        pc = add("curve.polygon.center")
        con(vor, "Cells", pc, "Polyline")
        sc = add("xf.scale", Factor="0.6")
        con(vor, "Cells", sc, "Geometry")
        con(pc, "Area Center", sc, "Center")
        fb = add("flat.bounds")
        con(rect, "Rectangle", fb, "Geometry")
        srf = add("sf.four_point", A="0,0,0", B="60,0,25", C="60,60,0", D="0,60,25")
        mp = add("morph.maptosrf")
        con(sc, "Geometry", mp, "Curve")
        con(fb, "Box", mp, "Source")
        con(srf, "Surface", mp, "Target")
        sp = add("x.surface_split")
        con(srf, "Surface", sp, "Surface")
        row = con(mp, "Curve", sp, "Curves").get(sp, {})
        check(any(x.startswith("Fragments:Geometry x7") for x in row.get("out", [])),
              "split: 6 mapped cells cut 6 holes without Pull Curve (%s)" % (row.get("warnings") or row.get("out")))
        m.text({"op": "limits", "seconds": 2})
        t0 = time.time()
        rows = m.rows({"op": "set", "id": pop, "port": "Count", "value": "300", "wait_s": 30})
        row = rows.get(sp, {})
        check(time.time() - t0 < 40 and not w.killed, "split: 300 cells answer in %.1f s" % (time.time() - t0))
        check(not w.killed and w.peak < 1200, "split: memory stays down (peak %.0f MB)" % w.peak)
        print("  300 cells: %s %s" % (row.get("error") or row.get("out"), row.get("warnings")))
    finally:
        m.close()
        w.close()


CASES = {"objects": case_objects, "runs": case_runs, "within": case_within, "stellate": case_stellate, "tower": case_tower,
         "boundary": case_boundary, "cancel": case_cancel, "mods": case_mods, "mcp": case_mcp, "answers": case_answers,
         "heavymesh": case_heavymesh, "split": case_split}

if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    app = os.path.abspath(sys.argv[1])
    for name in sys.argv[2:] or list(CASES):
        CASES[name](app)  # one instance at a time
    print("%d failed" % len(failures))
    sys.exit(1 if failures else 0)
