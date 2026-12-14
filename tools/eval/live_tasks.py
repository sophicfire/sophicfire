#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 62F (docs/commands/batch62_live_modeling.md "62F"): AI scoring of live modeling through MCP only, the 45G way
(tools/eval/comp_tasks.py, form_tasks.py): a change said in words is made by changing a value (a named parameter, a
modifier layer, a field, a cloner, a kept relation), not by deleting and modelling again.

Tasks are data/mcp/eval/live62/l62_*.json (id, prompt, setup, permission, time_limit, budget, reference). The checks
are here (CHECKS): they read the model through their own MCP bridge (get_scene, get_object, params, relations, cloners),
not counted as the AI's calls. Where a task asks for something that stays live, the judge changes the driving value
itself (a parameter, the shared base, the host, the field) and looks that the result follows, then puts it back.

Every task also counts the AI's geometry rebuilds: calls that delete and remake geometry or bake a stack where changing
a value would have done (Delete, BakeCloner, CollapseModifiers, Explode, modifiers op=collapse, cloners op=bake; in
run_command, batch and plan). It is in the saved result ("rebuilds", "rebuild_calls") and the table.

The same commands as comp_tasks.py (one task at a time, one instance, the watchdog stops it above 1.5 GB, past the
time limit or after 90 s with no call):

  live_tasks.py --prepare TASK --socket /tmp/f62f.sock --app APP   fresh instance, the setup; prints the prompt
  live_tasks.py --call TOOL '{json}' --socket S                     one MCP call as the AI client makes it (logged)
  live_tasks.py --done TASK --socket S --save DIR                   judges quietly, stops the instance
  live_tasks.py --check TASK --socket S                             judges and prints the items
  live_tasks.py --stop --socket S
  live_tasks.py --reference TASK [...] --app APP                    the reference calls in a fresh instance, then the judge
  live_tasks.py --table DIR
"""
import glob
import json
import math
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import comp_tasks as ct  # noqa: E402
import diagram_tasks as dt  # noqa: E402
import evallib as ev  # noqa: E402

ct.TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "live62")

# ------------------------------------------------------------------------------------------------------ rebuilds
REBUILD_LINE = re.compile(r"\s*[-_!]*\s*(Delete|BakeCloner|CollapseModifiers|Explode|ExplodeBlock)\b", re.I)


def command_lines(tool, a):
    """The command lines a call runs (run_command, batch, plan's run_command calls)."""
    if tool == "run_command":
        return [a.get("command", "")]
    if tool == "batch":
        return [x if isinstance(x, str) else (x or {}).get("command", "") for x in (a.get("commands") or [])]
    if tool == "plan":
        out = []
        for c in a.get("calls") or []:
            if isinstance(c, dict) and c.get("tool") == "run_command":
                out.append((c.get("args") or {}).get("command", ""))
        return out
    return []


def rebuild_calls(calls):
    """The AI's calls that threw values away: deleted geometry (to make it again), baked a stack or a cloner."""
    out = []
    for c in calls:
        if c.get("error"):
            continue
        tool, a = c.get("tool", ""), c.get("args") or {}
        if tool == "plan" and a.get("mode") != "run":
            continue
        why = ""
        for line in command_lines(tool, a):
            if REBUILD_LINE.match(line or ""):
                why = line.strip()
                break
        if tool == "modifiers" and a.get("op") == "collapse":
            why = "modifiers op=collapse"
        if tool == "cloners" and a.get("op") == "bake":
            why = "cloners op=bake"
        if why:
            out.append("%s: %s" % (tool, why[:120]))
    return out


# ------------------------------------------------------------------------------------------------- reading the model
def near(a, b, tol):
    return a is not None and b is not None and abs(a - b) <= tol


def objs(look, fresh=False):
    if fresh:
        look._scene = None
    return look.scene()


def by_id(look, oid, fresh=False):
    return next((o for o in objs(look, fresh) if o.get("id") == oid), None)


def detail(look, oid):
    return look.details([oid]).get(oid, {})


def params(look):
    """{name: (value, plain)} from params op=list; plain: neither an expression nor driven."""
    out = {}
    t = look.text("params", {"op": "list"})
    for line in t.splitlines():
        m = re.match(r"\s{2}(\S.*?) = (-?[\d.e+-]+)(.*)$", line)
        if m and "affects objects" in line:
            out[m.group(1)] = (float(m.group(2)), "(=" not in m.group(3) and "(driven" not in m.group(3))
    return out


def link_count(look):
    m = re.search(r"(\d+) links:", look.text("params", {"op": "list"}))
    return int(m.group(1)) if m else 0


def set_param(look, name, value):
    return look.text("params", {"op": "set", "name": name, "value": value})


def cloners(look, fresh=False):
    """Every cloner object's get_object 'cloner' item, by id."""
    out = {}
    for o in objs(look, fresh):
        d = detail(look, o["id"])
        if isinstance(d.get("cloner"), dict):
            out[o["id"]] = d["cloner"]
    return out


def clone_list(look, cid):
    """The cloner's clones (index, at, scale, variant, visible) from cloners op=clones."""
    out, start = [], 0
    for _ in range(50):
        t = look.text("cloners", {"op": "clones", "id": cid, "from": start, "count": 200})
        for line in t.splitlines():
            m = re.match(r"\s*#(\d+) at \[?(-?[\d.e+-]+),(-?[\d.e+-]+),(-?[\d.e+-]+)", line)
            if not m:
                continue
            sc = re.search(r"scale \[?(-?[\d.e+-]+)", line)
            va = re.search(r"variant (\d+)", line)
            out.append({"index": int(m.group(1)), "at": [float(m.group(k)) for k in (2, 3, 4)],
                        "scale": float(sc.group(1)) if sc else 1.0, "variant": int(va.group(1)) if va else 1,
                        "visible": "hidden" not in line})
        nm = re.search(r"\(more: from=(\d+)\)", t)
        if not nm:
            break
        start = int(nm.group(1))
    return out


def size(o):
    return [o["max"][k] - o["min"][k] for k in range(3)] if o else [0, 0, 0]


def select_and_run(look, ids, line):
    look.text("select", {"ids": ids})
    return look.text("run_command", {"command": line})


# ----------------------------------------------------------------------------------------------------------- checks
def check_storey(look, item):
    p = params(look)
    item("层高 = 4200", near((p.get("层高") or (None,))[0], 4200, 1e-6), json.dumps(p, ensure_ascii=False))
    cols = [by_id(look, i) for i in (5, 6, 7, 8)]
    item("the four columns (5-8) 12.6 m tall", all(o and near(o["max"][2], 12600, 1) for o in cols), json.dumps([o and o["max"][2] for o in cols]))
    slabs = [by_id(look, i) for i in (9, 10, 11)]
    item("the slabs (9-11) at 4.2 / 8.4 / 12.6 m (tops)", all(o and near(o["max"][2], 4200 * (k + 1), 1) for k, o in enumerate(slabs)),
         json.dumps([o and o["max"][2] for o in slabs]))
    wins = [by_id(look, i) for i in (12, 13, 14)]
    item("the windows (12-14) sills at 0.9 / 5.1 / 9.3 m, each still a row of three",
         all(o and near(o["min"][2], 4200 * k + 900, 1) and near(o["max"][0], 7900, 2) for k, o in enumerate(wins)),
         json.dumps([o and (o["min"][2], o["max"][0]) for o in wins]))
    n = link_count(look)
    item("still live: the 13 links kept (the next change is one value again)", n >= 13, "%d links" % n)


def check_facade(look, item):
    cl = {i: c for i, c in cloners(look).items() if any(s.get("object") == 1 for s in c.get("sources") or [])}
    item("a cloner of object 1 (one object, live; not 32 drawn by hand)", bool(cl), json.dumps(list(cloners(look).keys())))
    cid = next(iter(cl), None)
    cs = [c for c in clone_list(look, cid) if c["visible"]] if cid else []
    want = {(1500 + 3000 * i, 2000 + 4000 * j) for i in range(8) for j in range(4)}
    got = {(round(c["at"][0]), round(c["at"][2])) for c in cs}
    item("32 windows, 8 columns 3000 apart and 4 rows 4000 apart from (1500, 0, 2000), on y=0",
         len(cs) == 32 and got == want and all(near(c["at"][1], 0, 1) for c in cs), json.dumps(sorted(got))[:400])
    bad = [(c["at"][0], c["scale"]) for c in cs if not near(c["scale"], 0.6 + 0.6 * ((c["at"][0] - 1500) / 21000), 0.02)]
    item("sizes from 0.6 (left) to 1.2 (right) by column", bool(cs) and not bad, json.dumps(bad)[:400])
    eff = (cl.get(cid) or {}).get("effectors") or []
    item("graded by an effector (the range is one value to change)", bool(eff), json.dumps(eff, ensure_ascii=False)[:300])


def door_box(theta_deg):
    t = math.radians(theta_deg)
    c, s = math.cos(t), math.sin(t)
    pts = [(0, 0), (900 * c, 900 * s), (-40 * s, 40 * c), (900 * c - 40 * s, 900 * s + 40 * c)]
    return min(p[0] for p in pts), max(p[0] for p in pts), min(p[1] for p in pts), max(p[1] for p in pts)


def door_at(look, theta):
    o = by_id(look, 4, fresh=True)
    if not o:
        return False, "door gone"
    x0, x1, y0, y1 = door_box(theta)
    ok = near(o["min"][0], x0, 3) and near(o["max"][0], x1, 3) and near(o["min"][1], y0, 3) and near(o["max"][1], y1, 3) \
        and near(o["min"][2], 0, 1) and near(o["max"][2], 2100, 1)
    return ok, json.dumps([o["min"], o["max"]])


def check_door(look, item):
    ok, d = door_at(look, 30)
    item("the door (4) open 30 degrees towards +y now", ok, d)
    p = params(look)
    cand = [n for n, (v, plain) in p.items() if plain and near(v, 0.5, 1e-9)]
    name = "开合" if "开合" in cand else (cand[0] if cand else None)
    item("a plain 0..1 parameter at 0.5 (开合)", name is not None, json.dumps(p, ensure_ascii=False))
    if not name:
        return
    set_param(look, name, 1)
    ok1, d1 = door_at(look, 90)
    set_param(look, name, 0)
    ok0, d0 = door_at(look, 0)
    set_param(look, name, 0.5)
    item("%s = 1 opens it 90 degrees" % name, ok1, d1)
    item("%s = 0 closes it" % name, ok0, d0)


def check_mate(look, item):
    b, p = by_id(look, 1), by_id(look, 2)
    item("object 1 pushed to 4.5 m (its footprint kept)", b and near(b["max"][2], 4500, 1) and near(b["min"][2], 0, 1) and near(b["max"][0], 4000, 1), json.dumps(b))
    item("object 2 on its top (4.5 to 5 m), where it was in plan", p and near(p["min"][2], 4500, 1) and near(p["max"][2], 5000, 1)
         and near(p["min"][0], 1000, 1) and near(p["min"][1], 1000, 1), json.dumps(p))
    t = look.text("relations", {"op": "list_kept"})
    item("a kept relation that holds", "holds" in t, t[:300])
    select_and_run(look, [1], "Move 0,0,0 2000,0,0")
    p2 = by_id(look, 2, fresh=True)
    look.text("undo", {})
    item("live: object 1 moved 2 m, object 2 went with it (the judge's move, undone)", p2 and near(p2["min"][0], 3000, 1), json.dumps(p2))


def windows_of(look, h, fresh=False):
    return sorted([o for o in objs(look, fresh) if near(size(o)[0], 1200, 2) and near(size(o)[1], 200, 2) and near(size(o)[2], h, 2)
                   and near(o["min"][2], 0, 1)], key=lambda o: o["min"][0])


def shade_of(look, h, fresh=False):
    return [o for o in objs(look, fresh) if near(o["min"][2], h, 3) and near(size(o)[2], 100, 3) and o["min"][1] <= -550
            and o["min"][0] >= 8990 and o["max"][0] <= 10210 and size(o)[0] >= 1150]


def check_refs(look, item):
    ws = windows_of(look, 2000)
    xs = [round(o["min"][0]) for o in ws]
    item("four windows 2000 tall at x 0, 3000, 6000, 9000", xs == [0, 3000, 6000, 9000], json.dumps([(o["id"], o["min"], o["max"]) for o in ws]))
    shares = []
    for o in ws:
        m = detail(look, o["id"]).get("modifiers") or {}
        shares.append(json.dumps(m.get("sharing") or m.get("shared_with") or "", ensure_ascii=False))
    item("the four share one base (reference copies)", len(ws) == 4 and all(s.strip('"') for s in shares), json.dumps(shares, ensure_ascii=False)[:400])
    sh = shade_of(look, 2000)
    item("a sun-shade on the right-hand window's top, 600 out (-y), 100 thick", len(sh) == 1, json.dumps([(o["id"], o["min"], o["max"]) for o in sh]))
    others = [o for o in objs(look) if near(o["min"][2], 2000, 3) and o["min"][1] <= -300 and o["max"][0] < 8990]
    item("no shade on the other three", not others, json.dumps([o["id"] for o in others]))
    if len(ws) != 4:
        return
    o1 = ws[0]["id"]
    look.text("modifiers", {"op": "edit_base", "id": o1, "on": True})
    look.text("push_face", {"id": o1, "faces": ["top"], "distance": 500, "boolean": "none"})
    look.text("modifiers", {"op": "edit_base", "id": o1, "on": False})
    ws2 = windows_of(look, 2500, fresh=True)
    sh2 = shade_of(look, 2500)
    for _ in range(3):
        look.text("undo", {})
    item("live: the judge makes the first one 2500 tall, all four follow (undone after)", len(ws2) == 4, json.dumps([o["id"] for o in ws2]))
    item("live: and the shade stays on the right-hand one's top", len(sh2) == 1, json.dumps([(o["id"], o["min"]) for o in sh2]))


def morph_layers(d):
    m = d.get("modifiers") or {}
    out = []
    for lay in m.get("layers") or []:
        if isinstance(lay, dict) and "morph" in (lay.get("type") or lay.get("kind") or "").lower():
            out.append(lay)
    return out


OPTIONS_HEIGHT = 34500.0  # 0.7 x 30000 + 0.3 x 45000, both SubD boxes measured the same way


def check_options(look, item):
    found = []
    for o in objs(look):
        if o.get("id") == 2:
            continue
        lays = morph_layers(detail(look, o["id"]))
        if lays:
            found.append((o, lays))
    item("an object with a MorphBlend layer (the ratio is one value)", bool(found), "")
    o = found[0][0] if found else None
    h = size(o)[2] if o else 0
    item("30 %% of the way from A to B: %.0f tall (A 30000, B 45000)" % OPTIONS_HEIGHT, near(h, OPTIONS_HEIGHT, 150), "height %.1f" % h)
    lay = found[0][1][0] if found else {}
    item("its weight 0.3 towards B (or 0.7 towards A)", "0.3" in json.dumps(lay) or "0.7" in json.dumps(lay), json.dumps(lay)[:300])


def open_set(cs, entrance, r=5000):
    inside = sorted(c["index"] for c in cs if math.dist((c["at"][0], c["at"][2]), (entrance[0], entrance[2])) < r)
    return inside


def check_entrance(look, item):
    cl = cloners(look)
    c = cl.get(3)
    item("the cloner (3) still there", c is not None, json.dumps(list(cl.keys())))
    cs = clone_list(look, 3) if c else []
    want = open_set(cs, (10500, 0, 0))
    got = sorted(x["index"] for x in cs if x["variant"] == 2)
    item("the windows within 5 m of (10500, 0, 0) open (variant 2), all the others closed", bool(cs) and got == want and len(want) == 3,
         "open %s, want %s" % (got, want))
    item("done by an effector (live)", bool((c or {}).get("effectors")), json.dumps((c or {}).get("effectors"))[:300])
    fields = [o["id"] for o in objs(look) if "field" in detail(look, o["id"])]
    item("a field object marks the entrance", bool(fields), json.dumps(fields))
    if not fields or not cs:
        return
    select_and_run(look, [fields[0]], "Move 0,0,0 6000,0,0")
    cs2 = clone_list(look, 3)
    look.text("undo", {})
    got2 = sorted(x["index"] for x in cs2 if x["variant"] == 2)
    want2 = open_set(cs2, (16500, 0, 0))
    item("live: the judge moves the field 6 m right, the open windows follow (undone after)", got2 == want2 and got2 != got, "open %s, want %s" % (got2, want2))


def column_xs(look, fresh=False):
    xs = []
    for cid, c in cloners(look, fresh).items():
        if any(s.get("object") == 1 for s in c.get("sources") or []):
            xs += [x["at"][0] for x in clone_list(look, cid) if x["visible"]]
    for o in objs(look):
        if near(size(o)[0], 600, 2) and near(size(o)[1], 600, 2) and near(size(o)[2], 3600, 2) and not o.get("hidden") and o.get("visible", True):
            xs.append((o["min"][0] + o["max"][0]) / 2)
    return sorted(set(round(x) for x in xs))


def check_columns(look, item):
    p = params(look)
    item("parameters 柱距 = 7200 and 根数 = 9", near((p.get("柱距") or (None,))[0], 7200, 1e-6) and near((p.get("根数") or (None,))[0], 9, 1e-9),
         json.dumps(p, ensure_ascii=False))
    xs = column_xs(look)
    item("9 columns 7200 apart from x 0", xs == [7200 * k for k in range(9)], json.dumps(xs))
    if "根数" not in p or "柱距" not in p:
        return
    set_param(look, "根数", 5)
    set_param(look, "柱距", 8000)
    xs2 = column_xs(look, fresh=True)
    set_param(look, "根数", 9)
    set_param(look, "柱距", 7200)
    item("live: the judge sets 根数 5 and 柱距 8000, the row follows (put back after)", xs2 == [8000 * k for k in range(5)], json.dumps(xs2))


def check_twist(look, item):
    d = detail(look, 1)
    lays = (d.get("modifiers") or {}).get("layers") or []
    kinds = [(lay.get("type") or lay.get("kind") or "") for lay in lays if isinstance(lay, dict)]
    item("object 1 still has its two layers, Twist then Taper", kinds[:2] == ["Twist", "Taper"] and len(kinds) == 2, json.dumps(kinds))
    tw = next((lay for lay in lays if isinstance(lay, dict) and (lay.get("type") or lay.get("kind")) == "Twist"), {})
    ta = next((lay for lay in lays if isinstance(lay, dict) and (lay.get("type") or lay.get("kind")) == "Taper"), {})
    deg = (tw.get("params") or tw.get("values") or {}).get("Degrees")
    fac = (ta.get("params") or ta.get("values") or {}).get("Factor")
    item("the twist 45 degrees", near(float(deg) if deg is not None else None, 45, 1e-6), json.dumps(tw)[:300])
    item("the taper still 0.6", near(float(fac) if fac is not None else None, 0.6, 1e-9), json.dumps(ta)[:300])
    o = by_id(look, 1)
    item("still 30 m tall, standing on the ground", o and near(o["max"][2], 30000, 1) and near(o["min"][2], 0, 1), json.dumps(o))


ct.CHECKS = {
    "l62_01_storey": check_storey,
    "l62_02_facade_field": check_facade,
    "l62_03_door": check_door,
    "l62_04_mate": check_mate,
    "l62_05_refs_shade": check_refs,
    "l62_06_options": check_options,
    "l62_07_entrance": check_entrance,
    "l62_08_columns": check_columns,
    "l62_09_twist": check_twist,
}


def check(task, sock, save, quiet=False):
    """comp_tasks.check with the rebuilds counted."""
    st = dt.read_state(sock)
    calls = st.get("calls", [])
    rb = rebuild_calls(calls)
    items = ct.judge(task, sock)
    done = all(i["ok"] for i in items)
    wall = (calls[-1]["at"] - st["started"]) if calls else 0
    docs = ("describe_node", "nodes_kinds", "describe_command", "describe_tool", "get_guide", "find_commands", "describe_component")
    res = {"task": task["id"], "done": done, "passed": sum(1 for i in items if i["ok"]), "of": len(items), "items": items,
           "calls": len(calls), "budget": task.get("budget"), "errors": sum(1 for c in calls if c["error"]),
           "doc_calls": sum(1 for c in calls if c["tool"] in docs), "wall_seconds": round(wall, 1),
           "rebuilds": len(rb), "rebuild_calls": rb, "tools": [c["tool"] for c in calls], "call_log": calls}
    if save:
        os.makedirs(save, exist_ok=True)
        with open(os.path.join(save, task["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump(res, f, ensure_ascii=False, indent=1)
    if quiet:
        print("saved")
    else:
        for i in items:
            print("%s %s%s" % ("PASS" if i["ok"] else "FAIL", i["name"], ("  [" + i["diff"] + "]") if i["diff"] and not i["ok"] else ""))
        print("%s: %s (%d / %d items), %d calls (budget %s), %d errors, %d rebuilds, %.0f s" % (
            task["id"], "done" if done else "NOT done", res["passed"], res["of"], len(calls), task.get("budget"), res["errors"], len(rb), wall))
        for r in rb:
            print("  rebuild: " + r)
    return done


ct.check = check


def table(folder):
    rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "l62_*.json")))]
    print("| 题 | 完成 | 判对的项 | 调用 / 预算 | 其中查文档 | 出错的调用 | 重建 | 用时 s |")
    print("|---|---|---|---|---|---|---|---|")
    for r in rows:
        print("| %s | %s | %d / %d | %d / %s | %d | %d | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["passed"], r["of"], r["calls"], r["budget"],
                                                                       r["doc_calls"], r["errors"], r.get("rebuilds", 0), r["wall_seconds"]))


if __name__ == "__main__":
    if "--table" in sys.argv:
        table(sys.argv[sys.argv.index("--table") + 1])
        sys.exit(0)
    sys.exit(ct.main())
