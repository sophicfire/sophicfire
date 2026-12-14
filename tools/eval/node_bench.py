#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 40B (docs/commands/batch40_plan.md, docs/commands/node_benchmark.md): the node benchmark.

Drives a built binary; changes nothing. Re-run it after any change to the node system:

    python3 tools/eval/node_bench.py all            # graphs, trees, batch 38 graphs, canvas, long run, fuzz
    python3 tools/eval/node_bench.py graphs         # 1000/3000/5000-node graphs: open, compute, slider, save, undo
    python3 tools/eval/node_bench.py trees          # 10k / 100k item data trees
    python3 tools/eval/node_bench.py gh38           # the batch 38 rebuilt user definitions (testfiles/gh_rebuild)
    python3 tools/eval/node_bench.py canvas         # editor canvas frame time (offscreen panel test binary)
    python3 tools/eval/node_bench.py long           # 1000 recomputes of one graph, memory
    python3 tools/eval/node_bench.py fuzz --cases 20000 [--seed 1]
    python3 tools/eval/node_bench.py sweep          # every kind alone, each input given NaN / inf / empty / 2^40 ... (40G)
    python3 tools/eval/node_bench.py replay <repro.json>   # one fuzz repro: does it still crash / hang?
    python3 tools/eval/node_bench.py report         # markdown tables from the saved results
    python3 tools/eval/node_bench.py sample <graph.dnnodes> --slider 1:Value:3   # macOS sample while it computes

Binaries: build/dnurbs_code_tests (the driver, DNURBS_NODE_BENCH, tests/code/test_node_bench_40b.cpp) and
build/dnurbs_panel_tests (DNURBS_CANVAS_BENCH, tests/panel/test_node_canvas_bench_40b.cpp). --build DIR picks another
build folder. Every process is capped: killed above 2 GB resident or after 300 s (fuzz chunks too).
Results: data/mcp/eval/results/node_bench/*.json; fuzz repros in .../repros/. Scratch files go in --scratch (a temp folder).
"""

import argparse
import json
import os
import random
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RESULTS = ROOT / "data/mcp/eval/results/node_bench"
GH38 = [  # (model, graph) under testfiles/gh_rebuild (not in git: looked for in this checkout, then --gh38-root)
    ("brick/brick_wall.3dm", "brick/brick_wall_nodes.dnnodes"),
    ("brick/brick_wall.3dm", "brick/brick_wall_loop.dnnodes"),
    ("brick/brick_wall.3dm", "brick/brick_wall_script.dnnodes"),
    ("brick/brick_wall.3dm", "brick/brick_wall_python_dn.dnnodes"),
    ("mesh_catenary/mesh_catenary.3dm", "mesh_catenary/mesh_catenary.dnnodes"),
]
MEM_CAP_KB = 2_000_000
TIME_CAP = 300.0


# ---------------------------------------------------------------- running capped


def rss_kb(pid):
    try:
        out = subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True, text=True, timeout=5).stdout.strip()
        return int(out) if out else 0
    except Exception:
        return 0


def run_capped(cmd, env, time_cap=TIME_CAP, mem_cap_kb=MEM_CAP_KB, on_line=None, stall=None):
    """Runs cmd with env added; kills it above mem_cap_kb resident, after time_cap s, or (stall) when no line came for
    that long. Returns dict: lines, code, why ('done', 'MEM', 'TIME', 'STALL', 'SIGNAL n'), seconds, peak_mb."""
    e = dict(os.environ)
    e.update(env)
    start = time.time()
    p = subprocess.Popen(cmd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1,
                         start_new_session=True)
    os.set_blocking(p.stdout.fileno(), False)
    lines, peak, why, buf = [], 0, "done", ""
    last_line = time.time()
    last_ps = 0.0
    while True:
        chunk = None
        try:
            chunk = p.stdout.read()
        except Exception:
            chunk = None
        if chunk:
            buf += chunk
            while "\n" in buf:
                line, buf = buf.split("\n", 1)
                lines.append(line)
                last_line = time.time()
                if on_line:
                    on_line(line)
        if p.poll() is not None:
            try:
                rest = p.stdout.read() or ""
            except Exception:
                rest = ""
            buf += rest
            for line in buf.split("\n"):
                if line:
                    lines.append(line)
                    if on_line:
                        on_line(line)
            break
        now = time.time()
        if now - last_ps > 0.25:
            last_ps = now
            r = rss_kb(p.pid)
            peak = max(peak, r)
            if r > mem_cap_kb:
                why = "MEM"
            elif now - start > time_cap:
                why = "TIME"
            elif stall and now - last_line > stall:
                why = "STALL"
            if why != "done":
                try:
                    os.killpg(p.pid, signal.SIGKILL)
                except Exception:
                    p.kill()
                p.wait(timeout=10)
                break
        time.sleep(0.02)
    code = p.returncode
    if why == "done" and code is not None and code < 0:
        why = "SIGNAL %d" % -code
    return {"lines": lines, "code": code, "why": why, "seconds": round(time.time() - start, 2), "peak_mb": round(peak / 1024, 1)}


def bench_lines(res):
    out = []
    for line in res["lines"]:
        if line.startswith("NODEBENCH "):
            try:
                out.append(json.loads(line[len("NODEBENCH "):]))
            except json.JSONDecodeError:
                pass
    return out


class Driver:
    def __init__(self, build, scratch):
        self.code = str(Path(build) / "dnurbs_code_tests")
        self.panel = str(Path(build) / "dnurbs_panel_tests")
        self.scratch = Path(scratch)
        self.scratch.mkdir(parents=True, exist_ok=True)
        self.assets = self.scratch / "assets"

    def run(self, mode, time_cap=TIME_CAP, **env):
        e = {"DNURBS_NODE_BENCH": mode}
        e.update({k: str(v) for k, v in env.items()})
        res = run_capped([self.code, "node_bench_40b"], e, time_cap=time_cap)
        got = bench_lines(res)
        if not got:  # stopped by a cap: the phases it finished
            part = {}
            for line in res["lines"]:
                if line.startswith("NODEPHASE "):
                    _, name, rest = line.split(" ", 2)
                    try:
                        part[name] = json.loads(rest)
                    except json.JSONDecodeError:
                        pass
            if part:
                part["partial"] = True
                return part, res
        return (got[-1] if got else None), res

    def kinds(self):
        out = self.scratch / "kinds.json"
        self.run("kinds", DNB_OUT=out)
        return json.loads(out.read_text())


# ---------------------------------------------------------------- graph generators (dnnodes version 3)


class G:
    def __init__(self):
        self.nodes, self.links, self.next = [], [], 1

    def add(self, kind, x=0, y=0, values=None, mods=None):
        i = self.next
        self.next += 1
        n = {"id": i, "kind": kind, "x": x, "y": y, "preview": False}
        if values:
            n["values"] = values
        if mods:
            n["mods"] = mods
        self.nodes.append(n)
        return i

    def link(self, a, out, b, inp):
        self.links.append({"from": a, "out": out, "to": b, "in": inp})

    def doc(self):
        return {"format": "dnurbs-nodes", "version": 3, "nodes": self.nodes, "links": self.links, "groups": []}


def num(v):
    return [{"n": v}]


def text(v):
    return [{"t": v}]


def slider(g, x, y, v=5.0, lo=0.0, hi=100.0):
    return g.add("slider", x, y, {"Min": num(lo), "Max": num(hi), "Value": num(v)})


def gen_chain(n, items=10):
    """A long chain: slider -> Series (items) -> n expressions one after another, each item by item. A second slider
    feeds one node 90 % down the chain (its change computes the last tenth)."""
    g = G()
    s = slider(g, 0, 0, 1.0)
    ser = g.add("list.series", 200, 0, {"Count": [{"i": items}]})
    g.link(s, "Value", ser, "Start")
    probe = slider(g, 0, 200, 2.0)
    prev, port = ser, "Series"
    body = n - 3
    for k in range(body):
        e = g.add("expression", 400 + 220 * (k % 50), 120 * (k // 50), {"Expression": text("x*0.999+a" if k == int(body * 0.9) else "x*0.999+1")})
        g.link(prev, port, e, "x")
        if k == int(body * 0.9):
            g.link(probe, "Value", e, "a")
        prev, port = e, "Result"
    return g, {"slider": "%d:Value:3" % s, "probe": "%d:Value:4" % probe}


def gen_fan(n, items=10):
    """Wide fan-out: one Series feeds n expressions directly (all at depth one)."""
    g = G()
    s = slider(g, 0, 0, 1.0)
    ser = g.add("list.series", 200, 0, {"Count": [{"i": items}]})
    g.link(s, "Value", ser, "Start")
    probe = slider(g, 0, 200, 2.0)
    body = n - 3
    for k in range(body):
        e = g.add("expression", 400 + 220 * (k % 50), 120 * (k // 50), {"Expression": text("x*2+a")})
        g.link(ser, "Series", e, "x")
        if k < 10:
            g.link(probe, "Value", e, "a")
    return g, {"slider": "%d:Value:3" % s, "probe": "%d:Value:4" % probe}


def gen_grid(n, items=10):
    """Grid-like dependencies: a side x side lattice, each node x+y of its left and upper neighbours (the first row and
    column fed by the Series). The probe slider feeds the node at three quarters of each side (a sixteenth downstream)."""
    g = G()
    side = max(2, int((n - 3) ** 0.5))
    s = slider(g, 0, 0, 1.0)
    ser = g.add("list.series", 200, 0, {"Count": [{"i": items}]})
    g.link(s, "Value", ser, "Start")
    probe = slider(g, 0, 200, 2.0)
    ids = {}
    q = int(side * 0.75)
    for r in range(side):
        for c in range(side):
            e = g.add("expression", 400 + 220 * c, 140 * r, {"Expression": text("(x+y)*0.5+a")})
            ids[(r, c)] = e
            g.link(ids[(r, c - 1)] if c else ser, "Result" if c else "Series", e, "x")
            g.link(ids[(r - 1, c)] if r else ser, "Result" if r else "Series", e, "y")
            if (r, c) == (q, q):
                g.link(probe, "Value", e, "a")
    return g, {"slider": "%d:Value:3" % s, "probe": "%d:Value:4" % probe}


def gen_subnets(n, items=10):
    """The chain, with nine in ten of its expressions folded into subnets of ten, and two saved subnet kinds (each used
    by one subnet's worth of nodes) - the subnets' and saved nodes' cost."""
    g, sl = gen_chain(n, items)
    expr = [x["id"] for x in g.nodes if x["kind"] == "expression"]
    groups = [expr[i:i + 10] for i in range(0, len(expr) - 10, 10)]
    # keep the probe's node outside (its slider links into it from outside: fine either way), every tenth group plain
    subs = [grp for k, grp in enumerate(groups) if k % 10 != 9]
    saved = subs[:2]
    subs = subs[2:]
    return g, dict(sl, subnets=subs, saved=saved)


def gen_tree(items, geometry=False):
    """A data tree of `items` items: Series -> points -> Graft -> item-wise expression -> Path Mapper -> Flatten ->
    whole-list nodes (Sort, Mass Addition, List Length), mixed with tree-wise nodes."""
    g = G()
    s = slider(g, 0, 0, 1.0)
    side = int(items ** 0.5)
    ser = g.add("list.series", 200, 0, {"Count": [{"i": items}], "Step": num(0.5)})
    g.link(s, "Value", ser, "Start")
    # item-wise numbers
    e1 = g.add("expression", 400, 0, {"Expression": text("sin(x)*10+x")})
    g.link(ser, "Series", e1, "x")
    # graft each item into its own branch, then item-wise across the branches
    e2 = g.add("expression", 600, 0, {"Expression": text("x*2")}, mods={"in": {"x": ["graft"]}})
    g.link(e1, "Result", e2, "x")
    # partition into rows of `side` (a branch each), path mapper {A;B} -> {B;A}, flip, flatten
    part = g.add("sets.partition", 800, 0, {"Size": [{"i": side}]})
    g.link(e1, "Result", part, "List")
    gr = g.add("tree.graft", 900, 0)
    g.link(part, "Chunks", gr, "Tree")
    pm = g.add("tree.pathmapper", 1000, 0, {"Source": text("{A;B;C}"), "Target": text("{C;A}")})
    g.link(gr, "Tree", pm, "Tree")
    fl = g.add("tree.flip", 1100, 0)
    g.link(part, "Chunks", fl, "Tree")
    # item-wise across the flipped branches, then per-branch whole-list nodes
    e3 = g.add("expression", 1200, 0, {"Expression": text("x+y")})
    g.link(fl, "Tree", e3, "x")
    g.link(part, "Chunks", e3, "y")
    madd = g.add("maths.massadd", 1300, 200)  # per branch of the path-mapped tree
    g.link(pm, "Tree", madd, "Values")
    flat = g.add("tree.flatten", 1300, 0)  # the grafted tree (one branch per item) back to one list
    g.link(e2, "Result", flat, "Tree")
    e4 = g.add("expression", 1300, 400, {"Expression": text("x*0.5")})  # the partitioned, flipped sums item by item
    g.link(e3, "Result", e4, "x")
    srt = g.add("list.sort", 1400, 0)
    g.link(flat, "Tree", srt, "Keys")
    ln = g.add("list.length", 1400, 200)
    g.link(flat, "Tree", ln, "List")
    pts = g.add("point", 1600, 0)
    g.link(srt, "Keys", pts, "X")
    g.link(ser, "Series", pts, "Y")
    if geometry:  # a command node per point (geometry made for every item)
        circ = g.add("cmd:curve.circle", 1800, 0, {"Radius": num(0.5)})
        g.link(pts, "Point", circ, "Center")
    return g, {"slider": "%d:Value:2" % s}


# ---------------------------------------------------------------- benches


def write_gen(drv, name, g, extra):
    gen = {"graph": g.doc(), "subnets": extra.get("subnets", []), "saved": extra.get("saved", [])}
    src = drv.scratch / (name + ".gen.json")
    src.write_text(json.dumps(gen))
    out = drv.scratch / (name + ".dnnodes")
    if gen["subnets"] or gen["saved"]:
        info, res = drv.run("prepare", DNB_IN=src, DNB_OUT=out, DNB_ASSETS=drv.assets)
        if not info:
            raise RuntimeError("prepare failed: %s %s" % (res["why"], res["lines"][-5:]))
    else:
        out.write_text(json.dumps(g.doc()))
    return out


def bench_one(drv, name, path, slider, model=None, probe=None):
    row = {"case": name}
    env = {"DNB_IN": path, "DNB_SLIDER": slider, "DNB_ASSETS": drv.assets}
    if model:
        env["DNB_MODEL"] = model
    info, res = drv.run("bench", **env)
    row.update({"process": {k: res[k] for k in ("why", "seconds", "peak_mb")}})
    if info:
        row.update(info)
    else:
        row["fail"] = res["lines"][-8:]
    if probe and not row.get("partial"):  # the same, with the slider that feeds only part of the graph
        env["DNB_SLIDER"] = probe
        info2, res2 = drv.run("bench", **env)
        if info2:
            row["probe_slider"] = info2.get("slider")
            row["probe_downstream"] = info2.get("downstream")
            row["probe_undo"] = info2.get("undo")
    print("  %-26s %s" % (name, brief(row)), flush=True)
    return row


def brief(r):
    def ms(k):
        v = r.get(k)
        return "%.0f" % v["ms"] if isinstance(v, dict) and "ms" in v else "-"
    first = r.get("first") or {}
    return "open %s  first %s  slider %s  save %s  undo %s  peak %s MB  errors %s  (%s)" % (
        ms("open"), ms("first"), ms("slider"), ms("save"), ms("undo"), (r.get("end") or r.get("first") or {}).get("peak_mb", "-"),
        first.get("errors", "-"), r["process"]["why"])


def cmd_graphs(drv, sizes, shapes=("chain", "fan", "grid", "subnets"), save_name=None):
    gens = {"chain": gen_chain, "fan": gen_fan, "grid": gen_grid, "subnets": gen_subnets}
    rows = []
    for n in sizes:
        for gen_name in shapes:
            g, extra = gens[gen_name](n)
            name = "%s_%d" % (gen_name, n)
            path = write_gen(drv, name, g, extra)
            rows.append(bench_one(drv, name, path, extra["slider"], probe=extra.get("probe")))
            if save_name:
                save(save_name, rows)  # after each case: a run cut short keeps what it measured
    return rows


def cmd_trees(drv, sizes):
    rows = []
    for n in sizes:
        g, extra = gen_tree(n)
        name = "tree_%dk" % (n // 1000)
        path = write_gen(drv, name, g, extra)
        rows.append(bench_one(drv, name, path, extra["slider"]))
    return rows


def find_gh38_root(given):
    for c in [given, ROOT / "testfiles/gh_rebuild", ROOT.parents[2] / "testfiles/gh_rebuild" if len(ROOT.parents) > 2 else None]:
        if c and Path(c).exists():
            return Path(c)
    return None


def first_slider(path):
    d = json.loads(Path(path).read_text())
    for n in d.get("nodes", []):
        if n.get("kind") in ("slider", "number"):
            v = n.get("values", {}).get("Value", [{"n": 1}])[0]
            val = v.get("n", v.get("i", 1))
            return "%d:Value:%s" % (n["id"], repr(float(val) * 1.01 + (0.01 if val == 0 else 0)))
    return ""


def cmd_gh38(drv, root):
    rows = []
    if not root:
        print("  (no testfiles/gh_rebuild: skipped)")
        return rows
    for model, graph in GH38:
        p = root / graph
        if not p.exists():
            continue
        rows.append(bench_one(drv, "gh38_" + Path(graph).stem, p, first_slider(p), model=root / model))
    return rows


def cmd_canvas(drv, sizes, shapes=("chain", "grid")):
    rows = []
    for n in sizes:
        for gen_name, gen in (("chain", gen_chain), ("grid", gen_grid)):
            if gen_name not in shapes:  # card 40H: --shapes chain measures the chains only
                continue
            g, extra = gen(n, items=1)
            name = "canvas_%s_%d" % (gen_name, n)
            path = drv.scratch / (name + ".dnnodes")
            path.write_text(json.dumps(g.doc()))
            res = run_capped([drv.panel], {"DNURBS_CANVAS_BENCH": str(path)})
            got = bench_lines(res)
            row = {"case": name, "process": {k: res[k] for k in ("why", "seconds", "peak_mb")}}
            row.update(got[-1] if got else {"fail": res["lines"][-8:]})
            print("  %-22s %s" % (name, json.dumps({k: v for k, v in row.items() if k not in ("case",)})), flush=True)
            rows.append(row)
    return rows


def cmd_long(drv, runs, tree_runs=200):
    rows = []
    # 300 nodes: a chain of 1000 takes ~0.5 s a recompute today (Graph::order per node), 1000 of them past the time cap
    for name, (g, extra), undo in (("long_chain_300", gen_chain(300), "0"), ("long_chain_300_undo", gen_chain(300), "1"),
                                   ("long_tree_10k", gen_tree(10000), "0")):
        path = write_gen(drv, name, g, extra)
        # the 10k tree takes ~0.7 s a recompute: tree_runs of them fit the time cap
        info, res = drv.run("long", DNB_IN=path, DNB_SLIDER=extra["slider"], DNB_N=tree_runs if "tree" in name else runs, DNB_UNDO=undo)
        row = {"case": name, "process": {k: res[k] for k in ("why", "seconds", "peak_mb")}}
        row.update(info or {"fail": res["lines"][-8:]})
        s = row.get("series") or []
        if s:
            row["footprint_first_mb"] = s[0]["footprint_mb"]
            row["footprint_last_mb"] = s[-1]["footprint_mb"]
            mid = s[len(s) // 2]["footprint_mb"]
            row["growth_second_half_mb"] = round(s[-1]["footprint_mb"] - mid, 1)
        print("  %-22s mean %.1f ms, footprint %s -> %s MB (second half %+.1f), %s" % (
            name, row.get("mean_ms", -1), row.get("footprint_first_mb"), row.get("footprint_last_mb"),
            row.get("growth_second_half_mb", 0), row["process"]["why"]), flush=True)
        rows.append(row)
    return rows


# ---------------------------------------------------------------- fuzzing

SKIP_KIND_PARTS = ("script", "import", "file", "http", "web", "read.", "write.", "export", "bake", "timer", "evolve",
                   "solver", "physics", "loop", "subnet", "user:", "model.pick", "cmd:")
NUMS = [0.0, 1.0, -1.0, 2.5, 10.0, 0.001, -1e-9, 1e9, 1e300, -1e300, 3.0, 100.0, 7.0, 1e-300]
SPECIAL = ["nan", "inf", "-inf", "empty", "emptyitem", "nans"]
# Card 40G: the sweep also gives 2^40, a point at 1e300 and a list with an empty item among good ones.
SWEEP_SPECIAL = SPECIAL + ["big", "far", "emptymix"]


def rand_value(rng, typ):
    r = rng.random()
    if r < 0.15:
        return None  # a special (NaN, infinity, empty ...) put in by the driver
    if r < 0.25:  # the wrong type
        return rng.choice([[{"t": "abc"}], [{"t": ""}], [{"b": True}], [{"p": [1, 2, 3]}], [{"i": -5}], []])
    if r < 0.32:  # a list
        return [{"n": rng.choice(NUMS)} for _ in range(rng.randint(0, 6))]
    if typ in ("Number", "Any"):
        return [{"n": rng.choice(NUMS)}]
    if typ == "Integer":
        return [{"i": rng.choice([0, 1, -1, 3, 1000, 100000, -100000, 2**40])}]
    if typ == "Boolean":
        return [{"b": rng.random() < 0.5}]
    if typ == "Text":
        return [{"t": rng.choice(["x", "", "{0;1}", "{A}", "x*2", "a b", "1/0", "{", "0", "sin(x)", "999999"])}]
    if typ == "Point":
        return [{"p": [rng.choice(NUMS), rng.choice(NUMS), 0]}]
    if typ == "Vector":
        return [{"v": rng.choice([[0, 0, 0], [0, 0, 1], [1e300, 0, 0], [1, 1, 0]])}]
    if typ == "Plane":
        return [{"pl": rng.choice([[0, 0, 0, 1, 0, 0, 0, 1, 0], [0, 0, 0, 0, 0, 0, 0, 0, 0], [1, 2, 3, 1, 1, 0, 0, 0, 1]])}]
    return [{"n": rng.choice(NUMS)}]


def fuzz_kinds(kinds, commands=False):
    out = []
    for k in kinds:
        key = k["key"]
        if commands and key.startswith("cmd:"):  # --commands: the command nodes only
            out.append(k)
            continue
        if commands or any(p in key for p in SKIP_KIND_PARTS):
            continue
        out.append(k)
    return out


def gen_fuzz_case(rng, kinds, producers):
    """2-9 nodes: geometry sources first, then anything; random values (normal, huge, NaN, infinity, empty, the wrong
    type) and random links (mostly of a matching type, sometimes not), sometimes a graft / flatten on an input."""
    g = G()
    specials = []
    count = rng.randint(2, 9)
    ids = []
    for i in range(count):
        k = rng.choice(producers) if i < 3 and producers and rng.random() < 0.6 else rng.choice(kinds)
        nid = g.next
        values, mods = {}, {}
        for p in k["inputs"]:
            geo = p["type"] == "Geometry"
            if rng.random() < (0.08 if geo else 0.5):
                v = rand_value(rng, p["type"])
                if v is None:
                    specials.append({"node": nid, "input": p["name"], "v": rng.choice(SPECIAL)})
                else:
                    values[p["name"]] = v
            if rng.random() < 0.06:
                mods.setdefault("in", {})[p["name"]] = [rng.choice(["graft", "flatten", "reverse", "simplify"])]
        g.add(k["key"], 220 * i, 0, values or None, mods or None)
        ids.append((nid, k))
    for j, (nid, k) in enumerate(ids):
        if j == 0:
            continue
        for p in k["inputs"]:
            geo = p["type"] == "Geometry"
            if rng.random() >= (0.85 if geo else 0.35):
                continue
            outs = [(src, o) for src, sk in ids[:j] for o in sk["outputs"]]
            if not outs:
                continue
            same = [x for x in outs if x[1]["type"] == p["type"] or p["type"] == "Any" or (geo and x[1]["type"] == "Any")]
            src, o = rng.choice(same) if same and rng.random() < 0.85 else rng.choice(outs)
            g.link(src, o["name"], nid, p["name"])
    return {"graph": g.doc(), "special": specials}


def run_fuzz_chunk(drv, cases, label, stall=40.0):
    """Runs cases (list of dicts) in one capped process from case 0, restarting after the case that crashed or hung.
    Returns (problems, done count, footprints)."""
    path = drv.scratch / ("fuzz_%s.jsonl" % label)
    path.write_text("\n".join(json.dumps(c) for c in cases) + "\n")
    problems, footprints, start = [], [], 0
    done = 0
    while start < len(cases):
        state = {"case": None, "done": set()}

        def on_line(line):
            if line.startswith("CASE "):
                state["case"] = int(line.split()[1])
            elif line.startswith("DONE "):
                parts = line.split()
                state["done"].add(int(parts[1]))
                if "fp" in parts:
                    footprints.append(float(parts[parts.index("fp") + 1]))

        res = run_capped([drv.code, "node_bench_40b"], {"DNURBS_NODE_BENCH": "fuzz", "DNB_IN": str(path), "DNB_FROM": str(start),
                                                       "DNB_SECONDS": "5"}, on_line=on_line, stall=stall)
        done += len(state["done"])
        finished = any(l.startswith("NODEBENCH ") for l in res["lines"])
        if finished and res["why"] == "done" and res["code"] == 0:
            break
        bad = state["case"]
        if bad is None:
            problems.append({"case": None, "why": res["why"], "tail": res["lines"][-5:]})
            break
        if bad in state["done"]:  # it died after a case was done (between cases, or on the way out)
            bad += 1
            if bad >= len(cases):
                problems.append({"case": None, "why": res["why"] + " after the last case", "tail": res["lines"][-5:]})
                break
        problems.append({"case": bad, "why": res["why"] if res["why"] != "done" else "exit %s" % res["code"],
                         "spec": cases[bad], "tail": [l for l in res["lines"][-6:] if not l.startswith(("CASE", "DONE"))]})
        start = bad + 1
    return problems, done, footprints


def still_fails(drv, spec, why, stall=20.0, label="shrink"):
    probs, _, _ = run_fuzz_chunk(drv, [spec], label, stall=stall)
    return any(p["case"] == 0 and p["why"].split()[0] == why.split()[0] for p in probs)


def shrink(drv, spec, why, budget=60, stall=20.0, label="shrink"):
    """Greedy: drop nodes, then links, then values and specials, while it still fails the same way."""
    cur = json.loads(json.dumps(spec))
    tries = 0

    def attempt(c):
        nonlocal tries
        tries += 1
        return still_fails(drv, c, why, stall, label)

    changed = True
    while changed and tries < budget:
        changed = False
        for n in list(cur["graph"]["nodes"]):
            if tries >= budget:
                break
            c = json.loads(json.dumps(cur))
            c["graph"]["nodes"] = [x for x in c["graph"]["nodes"] if x["id"] != n["id"]]
            c["graph"]["links"] = [l for l in c["graph"]["links"] if l["from"] != n["id"] and l["to"] != n["id"]]
            c["special"] = [s for s in c["special"] if s["node"] != n["id"]]
            if attempt(c):
                cur, changed = c, True
        for l in list(cur["graph"]["links"]):
            if tries >= budget:
                break
            c = json.loads(json.dumps(cur))
            c["graph"]["links"] = [x for x in c["graph"]["links"] if x != l]
            if attempt(c):
                cur, changed = c, True
        for idx in range(len(cur["special"]) - 1, -1, -1):
            if tries >= budget:
                break
            c = json.loads(json.dumps(cur))
            del c["special"][idx]
            if attempt(c):
                cur, changed = c, True
        for n in cur["graph"]["nodes"]:
            for key in list((n.get("values") or {}).keys()):
                if tries >= budget:
                    break
                c = json.loads(json.dumps(cur))
                for m in c["graph"]["nodes"]:
                    if m["id"] == n["id"]:
                        del m["values"][key]
                if attempt(c):
                    cur, changed = c, True
    return cur, tries


def cmd_fuzz(drv, total, seed, chunk=400, shrink_budget=40, commands=False, jobs=3, budget=2400.0, save_name="fuzz"):
    """`total` random cases in chunks of `chunk`, `jobs` chunk processes at once; stops starting chunks after `budget`
    seconds. What it found so far is saved after every chunk."""
    from concurrent.futures import ThreadPoolExecutor
    kinds = fuzz_kinds(drv.kinds(), commands)
    producers = [k for k in kinds if any(o["type"] == "Geometry" for o in k["outputs"])
                 and not any(p["type"] == "Geometry" and not p["optional"] for p in k["inputs"])]
    rng = random.Random(seed)
    print("  %d kinds fuzzed (%d giving geometry), %d cases, seed %d, %d at once" % (len(kinds), len(producers), total, seed, jobs),
          flush=True)
    starts = list(range(0, total, chunk))
    batches = {c0: [gen_fuzz_case(rng, kinds, producers) for _ in range(min(chunk, total - c0))] for c0 in starts}
    problems, done, chunks = [], 0, []
    t0 = time.time()

    def one(c0):
        if time.time() - t0 > budget:
            return c0, None
        return c0, run_fuzz_chunk(drv, batches[c0], "c%d" % c0)

    def snapshot(partial):
        if save_name:
            save(save_name, {"cases": total, "seed": seed, "done": done, "seconds": round(time.time() - t0, 1), "kinds": len(kinds),
                             "partial": partial, "problems": [{k: v for k, v in p.items() if k != "spec"} for p in problems],
                             "chunks": chunks})

    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for c0, got in ex.map(one, starts):
            if got is None:
                continue
            probs, d, f = got
            for p in probs:
                if p.get("case") is not None:
                    p["case_global"] = c0 + p["case"]
            problems += probs
            done += d
            if f:
                chunks.append({"from": c0, "fp_first": f[0], "fp_last": f[-1], "fp_max": max(f)})
            print("  chunk %5d: %d done, %d problems, footprint %s -> %s MB, max %s (%.0f s so far)" % (
                c0, d, len(probs), f[0] if f else "-", f[-1] if f else "-", max(f) if f else "-", time.time() - t0), flush=True)
            snapshot(True)
    # one repro per distinct failure (kinds involved + why), shrunk
    repros, seen = [], set()
    rdir = RESULTS / "repros"
    rdir.mkdir(parents=True, exist_ok=True)
    for p in problems:
        if not p.get("spec"):
            continue
        sig = (p["why"].split()[0], tuple(sorted({n["kind"] for n in p["spec"]["graph"]["nodes"]})))
        if sig in seen or len(repros) >= 12:
            continue
        seen.add(sig)
        small, tries = shrink(drv, p["spec"], p["why"], shrink_budget)
        kinds_in = sorted({n["kind"] for n in small["graph"]["nodes"]})
        name = "repro_%02d_%s_%s.json" % (len(repros) + 1, p["why"].split()[0].lower().replace(" ", ""),
                                           "_".join(k.replace(":", "-").replace(".", "-") for k in kinds_in)[:60])
        rec = {"why": p["why"], "kinds": kinds_in, "case_global": p.get("case_global"), "shrink_tries": tries,
               "still_fails": still_fails(drv, small, p["why"]), "spec": small, "original": p["spec"]}
        (rdir / name).write_text(json.dumps(rec, indent=1))
        repros.append({"file": "repros/" + name, "why": p["why"], "kinds": kinds_in, "nodes": len(small["graph"]["nodes"])})
        print("  repro %s: %s, %d nodes (%d tries)" % (name, p["why"], len(small["graph"]["nodes"]), tries), flush=True)
    return {"cases": total, "seed": seed, "done": done, "seconds": round(time.time() - t0, 1), "kinds": len(kinds),
            "problems": [{k: v for k, v in p.items() if k != "spec"} for p in problems], "repros": repros, "chunks": chunks}


def cmd_sweep(drv, chunk=600, jobs=3, budget=2400.0):
    """Card 40G: every kind alone, every input given each special value in turn (NaN, infinity, empty, an empty item,
    2^40, a point at 1e300 ...): one node a case, so a failure is its own repro. Same chunks and caps as fuzz."""
    from concurrent.futures import ThreadPoolExecutor
    kinds = fuzz_kinds(drv.kinds())
    cases = []
    for k in kinds:
        for p in k["inputs"]:
            for v in SWEEP_SPECIAL:
                g = G()
                nid = g.add(k["key"])
                cases.append({"graph": g.doc(), "special": [{"node": nid, "input": p["name"], "v": v}]})
    print("  %d kinds, %d cases, %d at once" % (len(kinds), len(cases), jobs), flush=True)
    starts = list(range(0, len(cases), chunk))
    problems, done = [], 0
    t0 = time.time()

    def one(c0):
        if time.time() - t0 > budget:
            return c0, None
        return c0, run_fuzz_chunk(drv, cases[c0:c0 + chunk], "s%d" % c0, stall=20.0)

    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for c0, got in ex.map(one, starts):
            if got is None:
                continue
            probs, d, _ = got
            for pr in probs:
                if pr.get("case") is not None:
                    pr["case_global"] = c0 + pr["case"]
                    sp = pr["spec"]
                    pr["kind"] = sp["graph"]["nodes"][0]["kind"]
                    pr["special"] = sp["special"][0]
                    print("  %s: %s %s=%s" % (pr["why"], pr["kind"], pr["special"]["input"], pr["special"]["v"]), flush=True)
            problems += probs
            done += d
    print("  %d of %d cases done, %d problems, %.0f s" % (done, len(cases), len(problems), time.time() - t0), flush=True)
    return {"cases": len(cases), "kinds": len(kinds), "done": done, "seconds": round(time.time() - t0, 1),
            "problems": [{k: v for k, v in p.items() if k not in ("spec", "tail")} for p in problems]}


def cmd_sample(drv, path, slider, seconds=4, delay=3.0, model=None, out=None):
    """macOS `sample` on the driver while it computes `path` (bench mode): the functions on top of the stack, heaviest
    first. The full call tree is kept in `out`."""
    e = dict(os.environ)
    e.update({"DNURBS_NODE_BENCH": "bench", "DNB_IN": str(path), "DNB_SLIDER": slider, "DNB_ASSETS": str(drv.assets)})
    if model:
        e["DNB_MODEL"] = str(model)
    p = subprocess.Popen([drv.code, "node_bench_40b"], env=e, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         start_new_session=True)
    try:
        time.sleep(delay)
        out = out or (drv.scratch / (Path(path).stem + ".sample.txt"))
        subprocess.run(["sample", str(p.pid), str(seconds), "-file", str(out)], capture_output=True, timeout=seconds + 60)
    finally:
        try:
            p.wait(timeout=TIME_CAP)
        except subprocess.TimeoutExpired:
            os.killpg(p.pid, signal.SIGKILL)
            p.wait(timeout=10)
    top = []
    text = Path(out).read_text(errors="replace") if Path(out).exists() else ""
    if "Sort by top of stack" in text:
        for line in text.split("Sort by top of stack", 1)[1].splitlines()[1:40]:
            line = line.strip()
            if line and not line.startswith("Binary Images"):
                top.append(line)
            if line.startswith("Binary Images"):
                break
    return {"file": str(out), "top_of_stack": top[:25]}


def cmd_report():
    """Markdown tables from the saved results (for docs/commands/node_benchmark.md)."""
    def load(n):
        f = RESULTS / (n + ".json")
        return json.loads(f.read_text()) if f.exists() else None

    def ms(x):
        if not isinstance(x, dict) or "ms" not in x:
            return "-"
        v = x["ms"]
        return "%.0f" % v if v >= 10 else "%.1f" % v

    out = []
    for n in ("graphs", "graphs_5000", "trees", "gh38"):
        d = load(n)
        if not d:
            continue
        out.append("\n### %s (%s, load %.1f)\n" % (n, d["meta"]["date"], d["meta"]["load"]))
        out.append("| case | nodes | open ms | first ms (node sum) | slider ms (nodes computed) | part slider ms (computed) | save ms | undo ms (computed) | peak MB | errors |")
        out.append("|---|---|---|---|---|---|---|---|---|---|")
        for r in d["rows"]:
            f = r.get("first") or {}
            sl = r.get("slider") or {}
            ps = r.get("probe_slider") or {}
            u = r.get("undo") or {}
            peak = (r.get("end") or f or {}).get("peak_mb")
            out.append("| %s | %s | %s | %s (%s) | %s (%s) | %s (%s) | %s | %s (%s) | %s | %s |" % (
                r["case"] + (" (cut at %s)" % r["process"]["why"] if r.get("partial") or r["process"]["why"] != "done" else ""),
                f.get("nodes", "-"), ms(r.get("open")), ms(f), "%.0f" % r["node_ms_sum"] if "node_ms_sum" in r else "-",
                ms(sl), sl.get("computed", "-"), ms(ps), ps.get("computed", "-") if ps else "-", ms(r.get("save")), ms(u),
                u.get("computed", "-"), "%.0f" % peak if peak else "-", f.get("errors", "-")))
    d = load("canvas")
    if d:
        out.append("\n### canvas (%s, load %.1f)\n" % (d["meta"]["date"], d["meta"]["load"]))
        out.append("| case | load ms | compute ms | fit all still | fit all pan | zoom in/out (median / p95) | 100 % pan | 30 % pan |")
        out.append("|---|---|---|---|---|---|---|---|")
        for r in d["rows"]:
            def st(k):
                v = r.get(k) or {}
                return "%.1f" % v["median_ms"] if v else "-"
            z = r.get("zoom_in_out") or {}
            out.append("| %s | %s | %s | %s | %s | %s | %s | %s |" % (r["case"], r.get("load_ms", "-"), r.get("compute_ms", "-"), st("fit_all_still"),
                       st("fit_all_pan"), "%.1f / %.1f" % (z.get("median_ms", 0), z.get("p95_ms", 0)) if z else "-", st("zoom100_pan"), st("zoom30_pan")))
    d = load("long")
    if d:
        out.append("\n### long (%s)\n" % d["meta"]["date"])
        out.append("| case | runs | mean ms | footprint first / last MB | second half growth MB | peak MB |")
        out.append("|---|---|---|---|---|---|")
        for r in d["rows"]:
            out.append("| %s | %s | %.1f | %.1f / %.1f | %+.1f | %.0f |" % (r["case"], r.get("runs"), r.get("mean_ms", 0), r.get("footprint_first_mb", 0),
                       r.get("footprint_last_mb", 0), r.get("growth_second_half_mb", 0), r.get("peak_mb", 0)))
    for n in ("fuzz", "fuzz_commands"):
        d = load(n)
        if not d:
            continue
        r = d["rows"]
        out.append("\n### %s: %s of %s cases, %s s, %s kinds\n" % (n, r["done"], r["cases"], r["seconds"], r["kinds"]))
        from collections import Counter
        out.append(", ".join("%s: %d" % kv for kv in Counter(p["why"] for p in r["problems"]).most_common()))
        for x in r.get("repros", []):
            out.append("- %s: %s, %s nodes, kinds %s" % (x["file"], x["why"], x["nodes"], ", ".join(x["kinds"])))
    print("\n".join(out))


def cmd_reshrink(drv, seed, total, chunk=400, jobs=3, per_kind=None):
    """The problems a fuzz run saved (fuzz.json), their cases made again from the seed (the generator is deterministic),
    each shrunk to a small repro (crashes all; memory and hangs a few, with shorter waits); repros/ and fuzz.json."""
    from concurrent.futures import ThreadPoolExecutor
    data = json.loads((RESULTS / "fuzz.json").read_text())
    rows = data["rows"]
    kinds = fuzz_kinds(drv.kinds())
    producers = [k for k in kinds if any(o["type"] == "Geometry" for o in k["outputs"])
                 and not any(p["type"] == "Geometry" and not p["optional"] for p in k["inputs"])]
    rng = random.Random(seed)
    cases = [gen_fuzz_case(rng, kinds, producers) for _ in range(total)]
    todo, counts = [], {}
    for p in rows["problems"]:
        g = p.get("case_global")
        if g is None:
            continue
        w = p["why"].split()[0]
        limit = {"SIGNAL": 40, "MEM": 5, "STALL": 6}.get(w, 3)
        if counts.get(w, 0) >= limit:
            continue
        counts[w] = counts.get(w, 0) + 1
        todo.append((g, p["why"]))
    rdir = RESULTS / "repros"
    rdir.mkdir(parents=True, exist_ok=True)

    def work(item):
        g, why = item
        w = why.split()[0]
        stall = 10.0 if w == "STALL" else 20.0
        budget = 10 if w == "STALL" else 30
        small, tries = shrink(drv, cases[g], why, budget, stall, label="s%d" % g)
        return g, why, small, tries

    repros = []
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for g, why, small, tries in ex.map(work, todo):
            kinds_in = sorted({n["kind"] for n in small["graph"]["nodes"]})
            name = "repro_%05d_%s_%s.json" % (g, why.split()[0].lower(), "_".join(k.replace(":", "-").replace(".", "-") for k in kinds_in)[:60])
            (rdir / name).write_text(json.dumps({"why": why, "kinds": kinds_in, "case_global": g, "seed": seed, "shrink_tries": tries,
                                                  "spec": small, "original": cases[g]}, indent=1))
            repros.append({"file": "repros/" + name, "why": why, "kinds": kinds_in, "nodes": len(small["graph"]["nodes"])})
            print("  %s: %s, %d nodes (%d tries)" % (name, why, len(small["graph"]["nodes"]), tries), flush=True)
    rows["repros"] = repros
    save("fuzz", rows)


def cmd_replay(drv, path):
    rec = json.loads(Path(path).read_text())
    spec = rec.get("spec", rec)
    probs, done, _ = run_fuzz_chunk(drv, [spec], "replay")
    print(json.dumps({"done": done, "problems": [{k: v for k, v in p.items() if k != "spec"} for p in probs]}, indent=1))


# ---------------------------------------------------------------- main


def save(name, data):
    RESULTS.mkdir(parents=True, exist_ok=True)
    meta = {"date": time.strftime("%Y-%m-%d %H:%M"), "load": os.getloadavg()[0], "machine": os.uname().machine}
    (RESULTS / (name + ".json")).write_text(json.dumps({"meta": meta, "rows": data}, indent=1))


SHAPES_DEFAULT = "chain,fan,grid,subnets"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["all", "graphs", "trees", "gh38", "canvas", "long", "fuzz", "sweep", "replay", "sample", "report",
                                     "reshrink"])
    ap.add_argument("file", nargs="?")
    ap.add_argument("--build", default=str(ROOT / "build"))
    ap.add_argument("--scratch", default=str(Path(tempfile.gettempdir()) / "dnurbs_node_bench"))
    ap.add_argument("--sizes", default="1000,3000,5000")
    ap.add_argument("--tree-sizes", default="10000,100000")
    ap.add_argument("--runs", type=int, default=1000)
    ap.add_argument("--cases", type=int, default=20000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--gh38-root", default=None)
    ap.add_argument("--no-save", action="store_true")
    ap.add_argument("--slider", default="1:Value:3")
    ap.add_argument("--shapes", default=SHAPES_DEFAULT, help="graphs: which shapes (canvas: chain, grid)")
    ap.add_argument("--save-as", default=None, help="graphs, canvas: the results file's name (default graphs, canvas)")
    ap.add_argument("--jobs", type=int, default=3, help="fuzz: chunk processes at once")
    ap.add_argument("--budget", type=float, default=2400, help="fuzz: no new chunk after this many seconds")
    ap.add_argument("--commands", action="store_true", help="fuzz: the command nodes (cmd:...) instead of the others")
    ap.add_argument("--model", default=None)
    a = ap.parse_args()
    drv = Driver(a.build, a.scratch)
    sizes = [int(x) for x in a.sizes.split(",")]
    todo = ["graphs", "trees", "gh38", "canvas", "long", "fuzz"] if a.what == "all" else [a.what]
    for w in todo:
        print("== %s" % w, flush=True)
        if w == "graphs":
            r = cmd_graphs(drv, sizes, a.shapes.split(","), None if a.no_save else a.save_as or "graphs")
            w = a.save_as or w
        elif w == "trees":
            r = cmd_trees(drv, [int(x) for x in a.tree_sizes.split(",")])
        elif w == "gh38":
            r = cmd_gh38(drv, find_gh38_root(a.gh38_root))
        elif w == "canvas":
            r = cmd_canvas(drv, sizes, a.shapes.split(",") if a.shapes != SHAPES_DEFAULT else ("chain", "grid"))
            w = a.save_as or w  # card 40H: before / after runs kept side by side
        elif w == "long":
            r = cmd_long(drv, a.runs)
        elif w == "fuzz":
            r = cmd_fuzz(drv, a.cases, a.seed, chunk=100 if a.commands else 400, commands=a.commands, jobs=a.jobs,
                         budget=a.budget, save_name=None if a.no_save else "fuzz_commands" if a.commands else "fuzz")  # 40G: --no-save keeps the saved run
            if a.commands:
                w = "fuzz_commands"
        elif w == "sweep":
            r = cmd_sweep(drv, jobs=a.jobs, budget=a.budget)
        elif w == "replay":
            cmd_replay(drv, a.file)
            continue
        elif w == "reshrink":  # after a fuzz run cut short: shrink what fuzz.json lists
            cmd_reshrink(drv, a.seed, a.cases)
            continue
        elif w == "report":
            cmd_report()
            continue
        elif w == "sample":  # sample <graph.dnnodes> --slider id:input:value
            print(json.dumps(cmd_sample(drv, a.file, a.slider, model=a.model), indent=1))
            continue
        if not a.no_save:
            save(w, r)


if __name__ == "__main__":
    main()
