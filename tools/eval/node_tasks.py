#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 43D (docs/commands/batch43_plan.md): AI scoring of attributes, Element Code and loops in the node editor, through
MCP only.

Tasks are data/mcp/eval/nodes43/n43_*.json (id, prompt, setup, permission, time_limit, budget: the calls a good run
needs). The checks are here (CHECKS, by task id): they read the graph the AI built (nodes op=state / op=data) through
their own MCP bridge, not counted as the AI's calls.

A run, one task at a time, one test instance at a time (diagram_tasks.py's instance, watchdog and call log):

  node_tasks.py --prepare TASK --socket /tmp/sf43d.sock    fresh instance, the task's setup; prints the prompt
  node_tasks.py --call TOOL '{json}' --socket S             one MCP call as the AI client makes it (logged)
  node_tasks.py --tools --socket S [names]                  the tool list as the client sees it
  node_tasks.py --done TASK --socket S --save DIR           judges quietly (the result goes to DIR/TASK.json, nothing
                                                            is printed but "saved"), then stops the instance: for a
                                                            solver who must not see the checks
  node_tasks.py --check TASK --socket S [--save DIR]        judges and prints the items
  node_tasks.py --stop --socket S                           ends the instance and its watchdog
  node_tasks.py --reference TASK [...]                      the task's reference calls in a fresh instance, then the judge
  node_tasks.py --table DIR                                 the score table (markdown) of saved results
"""
import argparse
import glob
import json
import math
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evallib as ev  # noqa: E402
import diagram_tasks as dt  # noqa: E402
import reference as refrun  # noqa: E402

TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "nodes43")


def load_task(name):
    path = name if name.endswith(".json") else os.path.join(TASKS, name + ".json")
    if not os.path.exists(path):
        hits = glob.glob(os.path.join(TASKS, name + "*.json"))
        if len(hits) == 1:
            path = hits[0]
    with open(path, encoding="utf-8") as f:
        t = json.load(f)
    t["_file"] = path
    return t


# ------------------------------------------------------------------------------------------------ reading the graph
class Look:
    """The judge's own MCP bridge to the instance (its calls are not the AI's)."""

    def __init__(self, sock):
        st = dt.read_state(sock)
        self.mcp = ev.Mcp(st["app"], sock, st["scratch"])

    def close(self):
        self.mcp.close()

    def nodes(self, **args):
        a = dict(args)
        text, err = self.mcp.call("nodes", a)
        if err:
            return None
        try:
            return json.loads(text)
        except ValueError:
            i = text.find("{")
            try:
                return json.loads(text[i:]) if i >= 0 else None
            except ValueError:
                return None

    def graph(self):
        """Every node at the top level: [{id, kind, name, outputs: [names]}]."""
        text, err = self.mcp.call("nodes", {"op": "state"})
        out = []
        for line in text.splitlines():
            line = line.strip()
            if not line.startswith('{"id"'):
                continue
            try:
                n = json.loads(line)
            except ValueError:
                continue
            outs = [str(o).split(":")[0] for o in n.get("out", [])]
            out.append({"id": n.get("id"), "kind": n.get("kind", ""), "name": (n.get("props") or {}).get("name", ""), "outputs": outs,
                        "error": n.get("error", ""), "raw": n})
        return out

    def items(self, nid, port):
        """Every item of an output, flattened (numbers, points, geometry objects ...)."""
        vals, offset = [], 0
        for _ in range(200):
            r = self.nodes(op="data", id=nid, port=port, offset=offset, count=500)
            if not r:
                return vals
            for b in r.get("branches", []):
                vals += b.get("values", [])
            if "next_offset" not in r:
                return vals
            offset = r["next_offset"]
        return vals

    def rows(self, nid, port, item=0, domain=None, group=None):
        """(attributes list, rows) of one geometry of an output."""
        rows, offset, attrs = [], 0, []
        for _ in range(400):
            a = {"op": "data", "id": nid, "port": port, "attributes": True, "item": item, "offset": offset, "count": 500}
            if domain:
                a["domain"] = domain
            if group:
                a["in_group"] = group
            r = self.nodes(**a)
            if not r:
                return attrs, rows
            attrs = r.get("attributes", attrs)
            rows += r.get("rows", [])
            if "next_offset" not in r:
                return attrs, rows
            offset = r["next_offset"]
        return attrs, rows

    def geometry_outputs(self):
        """(node, port, items) for every top-level output that gives geometry."""
        out = []
        for n in self.graph():
            for port in n["outputs"]:
                its = self.items(n["id"], port)
                if its and isinstance(its[0], dict) and "geometry" in its[0]:
                    out.append((n, port, its))
        return out

    def problems(self):
        """The failing nodes (op=problems' lines after "nodes (one a line):" that have an error)."""
        text, err = self.mcp.call("nodes", {"op": "problems"})
        bad = []
        for line in text.splitlines():
            line = line.strip()
            if line.startswith("{"):
                try:
                    n = json.loads(line)
                except ValueError:
                    continue
                if n.get("error") or n.get("errors"):
                    bad.append(n)
        return bad


def near(a, b, tol):
    return a is not None and b is not None and abs(a - b) <= tol


def sorted_size(item):
    s = item.get("size") or [0, 0, 0]
    return sorted(abs(x) for x in s)


# ------------------------------------------------------------------------------------------------ the checks
def find_kind(graph, *kinds):
    return [n for n in graph if n["kind"] in kinds]


def sunlight_reference(look, graph):
    """The AI's sunlight node: (node, rows) of its Windows (building, sun_hours, pass/fail)."""
    for n in find_kind(graph, "env.sunlight_code"):
        _, rows = look.rows(n["id"], "Windows", domain="point")
        if rows:
            return n, rows
    return None, []


def check_windows(look, item):
    g = look.graph()
    sun, rows = sunlight_reference(look, g)
    item("an env.sunlight_code node with window points", sun is not None and len(rows) > 0, "%d rows" % len(rows))
    if not rows:
        return
    need = 2.0
    fail = sum(1 for r in rows if r.get("sun_hours", 99) < need - 1e-9)
    n = len(rows)
    best = None
    for node, port, its in look.geometry_outputs():
        if len(its) != n or not all(i.get("size") for i in its):
            continue
        sizes = [sorted_size(i) for i in its]
        big = sum(1 for s in sizes if near(s[2], 2.4, 0.05) and near(s[1], 2.0, 0.05))
        small = sum(1 for s in sizes if near(s[2], 1.6, 0.05) and near(s[1], 1.5, 0.05))
        flat = all(s[0] < 0.2 for s in sizes)
        upright = all(near(i["size"][2], 2.0, 0.05) or near(i["size"][2], 1.6, 0.05) for i in its)
        cand = (big == fail and small == n - fail and flat and upright, node["name"] or node["kind"], port, big, small, flat, upright)
        if best is None or cand[0]:
            best = cand
        if cand[0]:
            break
    item("one window a point: %d of 2.4 x 2.0 (short sun) and %d of 1.5 x 1.6, upright on the facades" % (fail, n - fail),
         bool(best and best[0]), "best: " + str(best[1:] if best else "no output with %d windows" % n))


def check_dark_faces(look, item):
    found = None
    for node, port, its in look.geometry_outputs():
        for k, it in enumerate(its):
            if "dark" not in (it.get("attributes") or []):
                continue
            attrs, rows = look.rows(node["id"], port, item=k, domain="face")
            nums = [a["name"] for a in attrs if a.get("domain") == "face" and a.get("type") == "number"]
            for col in nums:
                vals = [r.get(col) for r in rows]
                if any(v is None for v in vals):
                    continue
                darks = [bool(r.get("dark")) for r in rows]
                if all(d == (v < 2 - 1e-9) for d, v in zip(darks, vals)) and any(darks) and not all(darks) and max(vals) > 2:
                    found = (node["name"] or node["kind"], port, col, sum(darks), len(rows))
                    break
            if found:
                break
        if found:
            break
    item("a face group dark = the faces with under 2 h of sun (some, not all)", found is not None, str(found))
    g = look.graph()
    item("hours from the Environment analysis (env.sun_hours_faces or Sunlight Hours)",
         bool(find_kind(g, "env.sun_hours_faces", "native:Environment/sun.hours")), "")


def check_radiation_grade(look, item):
    found = None
    for node, port, its in look.geometry_outputs():
        for k, it in enumerate(its):
            if "grade" not in (it.get("attributes") or []):
                continue
            attrs, rows = look.rows(node["id"], port, item=k, domain="face")
            types = {a["name"]: a.get("type") for a in attrs}
            for col in [a["name"] for a in attrs if a.get("domain") == "face" and a.get("type") == "number"]:
                ok = True
                for r in rows:
                    v, gr = r.get(col), r.get("grade")
                    if v is None or gr is None:
                        ok = False
                        break
                    want = 0 if v <= 400 else 1 if v <= 800 else 2
                    if int(gr) != want and not (abs(v - 400) < 1e-6 or abs(v - 800) < 1e-6):
                        ok = False
                        break
                if ok and len({int(r["grade"]) for r in rows}) >= 2:
                    found = (node["name"] or node["kind"], port, col, types.get("grade"), len(rows))
                    break
            if found:
                break
        if found:
            break
    item("integer grade on every face: 0 up to 400, 1 up to 800, 2 above (kWh/m2), two grades or more", found is not None and found[3] == "integer",
         str(found))
    g = look.graph()
    item("coloured by the grade (Colour by Attribute or Colour by Group)", bool(find_kind(g, "attr.colour", "group.colour")), "")


def check_wind_screens(look, item):
    g = look.graph()
    speeds = None
    for n in find_kind(g, "env.wind_points"):
        _, rows = look.rows(n["id"], "Points", domain="point")
        if rows:
            speeds = [r.get("wind_speed", 0) for r in rows]
    if speeds is None:
        for n in find_kind(g, "native:Environment/wind.field"):
            speeds = [v for v in look.items(n["id"], "Speeds") if isinstance(v, (int, float))]
    item("a wind analysis (Wind on Points or Wind Field)", bool(speeds), "%d points" % len(speeds or []))
    if not speeds:
        return
    n = sum(1 for s in speeds if s > 5)
    best = None
    for node, port, its in look.geometry_outputs():
        if len(its) != n or n == 0:
            continue
        # upright 1.5 high; across the wind, so turned: the plan diagonal of its box is its width (1.8)
        ok = all(near(i["size"][2], 1.5, 0.05) and near(math.hypot(i["size"][0], i["size"][1]), 1.8, 0.05) for i in its)
        best = (ok, node["name"] or node["kind"], port)
        if ok:
            break
    item("%d upright 1.8 x 1.5 screens, one where the wind is over 5 m/s" % n, bool(best and best[0]), str(best))


def check_wave(look, item):
    found = None
    for node, port, its in look.geometry_outputs():
        for k, it in enumerate(its):
            names = it.get("attributes") or []
            if "h" not in names or "peak" not in names:
                continue
            attrs, rows = look.rows(node["id"], port, item=k, domain="point")
            hs = [r.get("h") for r in rows]
            if not hs or any(v is None for v in hs):
                continue
            consistent = all(bool(r.get("peak")) == (r["h"] > 1 + 1e-9) for r in rows if abs(r["h"] - 1) > 1e-6)
            span = (min(hs), max(hs))
            size = it.get("size") or [0, 0, 0]
            found = (consistent and span[0] < -1.5 and span[1] > 1.5 and near(size[2], span[1] - span[0], 0.05) and len(rows) == 441,
                     node["name"] or node["kind"], port, len(rows), sum(1 for r in rows if r.get("peak")), span, size)
            if found[0]:
                break
        if found and found[0]:
            break
    item("441 points lifted by 2 sin(x/3) cos(y/3), h on each, group peak = h > 1", bool(found and found[0]), str(found))
    g = look.graph()
    item("done with Element Code", bool(find_kind(g, "attr.code")), "")


def check_setback(look, item):
    best = None
    for node, port, its in look.geometry_outputs():
        if len(its) != 8:
            continue
        sizes = sorted((i.get("size") or [0, 0, 0]) for i in its)
        boxes = sorted(its, key=lambda i: (i.get("bbox") or [[0, 0, 0]])[0][2])
        want = [30 - 3 * k for k in range(8)]
        ok = all(near(b["size"][0], w, 0.05) and near(b["size"][1], w, 0.05) and near(b["size"][2], 3, 0.05)
                 and near(b["bbox"][0][2], 3 * k, 0.05) for k, (b, w) in enumerate(zip(boxes, want)))
        best = (ok, node["name"] or node["kind"], port, [round(b["size"][0], 2) for b in boxes])
        if ok:
            break
    item("8 slabs 3 m high, 30 m wide at the bottom, 1.5 m in on every side each floor up", bool(best and best[0]), str(best))
    g = look.graph()
    item("made with a loop (loop or foreach)", bool(find_kind(g, "loop") or [n for n in g if n["kind"].startswith(("loop", "foreach"))]), "")


def check_per_building(look, item):
    g = look.graph()
    sun, rows = sunlight_reference(look, g)
    want = []
    if rows:
        for b in sorted({int(r.get("building", 0)) for r in rows}):
            want.append(sum(1 for r in rows if int(r.get("building", 0)) == b and r.get("fail")))
    item("the sunlight node's windows read", bool(want), str(want))
    hit = None
    for n in g:
        for port in n["outputs"]:
            vals = [v for v in look.items(n["id"], port) if isinstance(v, (int, float)) and not isinstance(v, bool)]
            if want and len(vals) == len(want) and all(abs(a - b) < 1e-9 for a, b in zip(vals, want)):
                hit = (n["name"] or n["kind"], port, vals)
                break
        if hit:
            break
    item("a list of failing windows per building %s" % want, hit is not None, str(hit))
    item("a For Each block in the graph", bool([n for n in g if n["kind"].startswith("foreach")]), "")


CHECKS = {
    "n43_01_windows_short_sun": check_windows,
    "n43_02_dark_faces": check_dark_faces,
    "n43_03_radiation_grade": check_radiation_grade,
    "n43_04_wind_screens": check_wind_screens,
    "n43_05_code_wave": check_wave,
    "n43_06_setback_loop": check_setback,
    "n43_07_failing_per_building": check_per_building,
}


def judge(task, sock):
    items = []

    def item(name, ok, diff=""):
        items.append({"name": name, "ok": bool(ok), "diff": diff})

    look = Look(sock)
    try:
        CHECKS[task["id"]](look, item)
        errs = look.problems()
        item("no node fails (op=problems)", not errs, json.dumps(errs, ensure_ascii=False)[:600])
    finally:
        look.close()
    return items


def check(task, sock, save, quiet=False):
    st = dt.read_state(sock)
    items = judge(task, sock)
    calls = st.get("calls", [])
    done = all(i["ok"] for i in items)
    wall = (calls[-1]["at"] - st["started"]) if calls else 0
    res = {"task": task["id"], "done": done, "items": items, "calls": len(calls), "budget": task.get("budget"),
           "errors": sum(1 for c in calls if c["error"]), "wall_seconds": round(wall, 1),
           "tools": [c["tool"] for c in calls], "call_log": calls}
    if save:
        os.makedirs(save, exist_ok=True)
        with open(os.path.join(save, task["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump(res, f, ensure_ascii=False, indent=1)
    if quiet:
        print("saved")
    else:
        for i in items:
            print("%s %s%s" % ("PASS" if i["ok"] else "FAIL", i["name"], ("  [" + i["diff"] + "]") if i["diff"] and not i["ok"] else ""))
        print("%s: %s, %d calls (budget %s), %d errors, %.0f s" % (task["id"], "done" if done else "NOT done", len(calls), task.get("budget"),
                                                                 res["errors"], wall))
    return done


def reference_run(task, app, scratch_root, seconds, sock):
    dt.prepare(task, app, sock, scratch_root, seconds)
    try:
        for step in task.get("reference", []):
            text, err, _, _ = dt.one_call(sock, step["tool"], step.get("args", {}))
            if err:
                print("reference call failed: %s %s\n  %s" % (step["tool"], json.dumps(step.get("args"))[:300], text[:600]))
        return check(task, sock, None)
    finally:
        dt.stop(sock)


def table(folder):
    rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "n43_*.json")))]
    print("| 题 | 完成 | 调用 / 预算 | 出错的调用 | 用时 s |")
    print("|---|---|---|---|---|")
    for r in rows:
        print("| %s | %s | %d / %s | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["calls"], r["budget"], r["errors"], r["wall_seconds"]))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("args", nargs="*")
    for flag in ("prepare", "call", "tools", "check", "done", "stop", "reference"):
        p.add_argument("--" + flag, action="store_true")
    p.add_argument("--table")
    p.add_argument("--socket", default="/tmp/sf43d.sock")
    p.add_argument("--app", default=ev.default_app())
    p.add_argument("--scratch", default=None)
    p.add_argument("--seconds", type=float, default=None)
    p.add_argument("--save")
    a = p.parse_args()
    scratch_root = a.scratch or tempfile.mkdtemp(prefix="sf43d-")
    os.makedirs(scratch_root, exist_ok=True)
    if a.table:
        table(a.table)
    elif a.stop:
        dt.stop(a.socket)
    elif a.prepare:
        t = load_task(a.args[0])
        dt.prepare(t, a.app, a.socket, scratch_root, a.seconds or t.get("time_limit", 900))
    elif a.tools:
        tools, instr = dt.list_tools(a.socket)
        for t in tools:
            if not a.args or t["name"] in a.args:
                print("## %s\n%s\n%s\n" % (t["name"], t.get("description", ""), json.dumps(t.get("inputSchema", {}), ensure_ascii=False)))
        if not a.args:
            print("## instructions\n" + instr)
    elif a.call:
        tool = a.args[0]
        args = json.loads(a.args[1]) if len(a.args) > 1 else {}
        text, err, imgs, sec = dt.one_call(a.socket, tool, args)
        print(("ERROR " if err else "") + text)
        for i in imgs:
            print("[image] " + i)
        print("[%.1f s]" % sec)
    elif a.check or a.done:
        t = load_task(a.args[0])
        try:
            ok = check(t, a.socket, a.save, quiet=a.done)
        finally:
            if a.done:
                dt.stop(a.socket)
        return 0 if ok or a.done else 1
    elif a.reference:
        bad = []
        for name in a.args:
            t = load_task(name)
            if not reference_run(t, a.app, scratch_root, a.seconds or t.get("time_limit", 900), a.socket):
                bad.append(t["id"])
        print("\nreference builds not judged done: %s" % (", ".join(bad) or "none"))
        return 1 if bad else 0
    else:
        p.error("one of --prepare, --call, --tools, --check, --done, --stop, --reference, --table")
    return 0


if __name__ == "__main__":
    sys.exit(main())
