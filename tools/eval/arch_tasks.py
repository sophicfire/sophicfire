#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 45G (docs/commands/batch45_plan.md): AI scoring of batch 45's procedural architecture (roofs, blocks and lots,
rule buildings, terrain, OSM import, recipes) through MCP only.

Tasks are data/mcp/eval/arch45/a45_*.json (id, prompt, setup, permission, time_limit, budget: the calls a good run
needs, reference: the calls of a good run). The checks are here (CHECKS, by task id): they read the model (get_scene,
get_object), the node graph (nodes op=state / data / problems), the files written and the calls the AI made, through
their own MCP bridge (not counted as the AI's calls). Results are judged, not the way: commands, nodes or both.

A run, one task at a time, one test instance at a time (diagram_tasks.py's instance, watchdog and call log):

  arch_tasks.py --prepare TASK --socket /tmp/sf45g.sock    fresh instance, the task's setup; prints the prompt
  arch_tasks.py --call TOOL '{json}' --socket S             one MCP call as the AI client makes it (logged)
  arch_tasks.py --tools --socket S [names]                  the tool list as the client sees it
  arch_tasks.py --done TASK --socket S --save DIR           judges quietly (saved to DIR/TASK.json), stops the instance
  arch_tasks.py --check TASK --socket S [--save DIR]        judges and prints the items
  arch_tasks.py --stop --socket S                           ends the instance and its watchdog
  arch_tasks.py --reference TASK [...]                      the task's reference calls in a fresh instance, then the judge
  arch_tasks.py --table DIR                                 the score table (markdown) of saved results
"""
import argparse
import glob
import json
import os
import re
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evallib as ev  # noqa: E402
import diagram_tasks as dt  # noqa: E402
import node_tasks as nt  # noqa: E402

TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "arch45")
M = 1000.0  # the tasks' models are in millimetres; prompts speak metres


def load_task(name):
    path = name if name.endswith(".json") else os.path.join(TASKS, name + ".json")
    if not os.path.exists(path):
        hits = glob.glob(os.path.join(TASKS, name + "*.json"))
        if len(hits) == 1:
            path = hits[0]
    with open(path, encoding="utf-8") as f:
        t = json.loads(f.read().replace("{REPO}", ev.REPO))
    t["_file"] = path
    return t


# ------------------------------------------------------------------------------------------------ reading the result
class Look(nt.Look):
    """The judge's bridge: the model, the graph, the files, the AI's calls."""

    def __init__(self, sock):
        super().__init__(sock)
        self.st = dt.read_state(sock)
        self._scene = None

    def scene(self):
        if self._scene is None:
            text, _ = self.mcp.call("get_scene", {})
            self._scene = [json.loads(line) for line in text.splitlines() if line.strip().startswith("{")]
        return self._scene

    def details(self, ids):
        out = {}
        ids = list(ids)
        for k in range(0, len(ids), 40):
            text, _ = self.mcp.call("get_object", {"ids": ids[k:k + 40]})
            for line in text.splitlines():
                line = line.strip()
                if line.startswith("{"):
                    try:
                        o = json.loads(line)
                    except ValueError:
                        continue
                    out[o.get("id")] = o
        return out

    def calls(self, tool=None):
        return [c for c in self.st.get("calls", []) if tool is None or c["tool"] == tool]

    def kinds(self):
        return [n["kind"] for n in self.graph()]

    def out_dir(self):
        return self.st["out"]


def layer_of(o):
    return o.get("layer_path") or o.get("layer", "")


def on_layer(objs, name):
    """Objects on a layer whose name or path (or last part) is `name` (case and spaces not minded)."""
    want = re.sub(r"\s+", "", name).lower()
    out = []
    for o in objs:
        path = re.sub(r"\s+", "", layer_of(o)).lower()
        if path == want or path.split("::")[-1] == want or o.get("layer", "").replace(" ", "").lower() == want:
            out.append(o)
    return out


def union_box(objs):
    if not objs:
        return None
    lo = [min(o["min"][k] for o in objs) for k in range(3)]
    hi = [max(o["max"][k] for o in objs) for k in range(3)]
    return lo, hi


def storeys_named(objs):
    """{building number: set of storey numbers} from bake names 'Building 3 / 7F / wall'."""
    out = {}
    for o in objs:
        m = re.match(r"Building (\d+) / (\d+)F / ", o.get("name", ""))
        if m:
            out.setdefault(int(m.group(1)), set()).add(int(m.group(2)))
    return out


def near(a, b, tol):
    return a is not None and b is not None and abs(a - b) <= tol


def file_ok(path, min_bytes=2000):
    return os.path.exists(path) and os.path.getsize(path) >= min_bytes


def text_of(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def svg_words(path):
    """The words in an SVG's <text> elements."""
    return [re.sub(r"<[^>]+>", "", t).strip() for t in re.findall(r"<text[^>]*>(.*?)</text>", text_of(path), re.S)]


def analysis_calls(look, kind):
    """The AI's diagram op=analysis calls without an error that asked for `kind` (sun, hours, wind, sunlight_code ...)."""
    out = []
    for c in look.calls("diagram"):
        a = c.get("args") or {}
        if a.get("op") == "analysis" and not c["error"] and kind in (a.get("analyses") or []):
            out.append(c)
    return out


def node_present(look, *kinds):
    ks = look.kinds()
    return any(k in ks for k in kinds)


# ------------------------------------------------------------------------------------------------ the checks
def check_far_schemes(look, item):
    objs = look.scene()
    target = 2.5 * 176 * 136  # m2: the block inside the four 24 m roads (200 x 160 m between centre lines)
    gfas, counts = {}, {}
    for s in "ABC":
        lay = [o for o in on_layer(objs, "Scheme " + s) if o["kind"] in ("Brep", "Extrusion")]
        counts[s] = len(lay)
        det = look.details([o["id"] for o in lay])
        vol = sum((d.get("volume") or 0) for d in det.values()) / M ** 3
        gfas[s] = vol / 3.2
    item("three schemes, each on its own layer Scheme A / B / C with three masses or more",
         all(counts[s] >= 3 for s in "ABC"), str(counts))
    item("each scheme about FAR 2.5 on the block (volume / 3.2 m within 0.7-1.3 x %.0f m2)" % target,
         all(0.7 * target <= gfas[s] <= 1.3 * target for s in "ABC"), json.dumps({k: round(v) for k, v in gfas.items()}))
    item("the three schemes differ (counts or floor areas)", len({(counts[s], round(gfas[s], -2)) for s in "ABC"}) == 3,
         str(counts))
    files = [os.path.join(look.out_dir(), "sun_%s.png" % s) for s in "ABC"]
    item("sun_A.png, sun_B.png, sun_C.png written", all(file_ok(f) for f in files), str([os.path.basename(f) for f in files if not file_ok(f)]))
    item("a sunlight analysis per scheme (diagram op=analysis with sunlight_code, three times or more)",
         len(analysis_calls(look, "sunlight_code")) >= 3, "%d" % len(analysis_calls(look, "sunlight_code")))


def check_mass_12f(look, item):
    objs = look.scene()
    st = storeys_named(objs)
    floors = sorted(st.get(1, set())) if st else []
    item("one building from the rules, storeys 1F-12F (names 'Building 1 / kF / ...')",
         len(st) == 1 and floors == list(range(1, 13)), str({k: sorted(v) for k, v in st.items()}))
    walls = [o for o in objs if o.get("name", "").endswith("/ wall")]
    box = union_box(walls)
    ok = box is not None and near(box[0][0], 0, 600) and near(box[0][1], 0, 600) and near(box[1][0], 36000, 600) and near(box[1][1], 14000, 600)
    item("the walls stand on the mass's plan (36 x 14 m at 0,0)", ok, str(box))
    roofs = [o for o in objs if "Roof" in layer_of(o) and o.get("name", "").endswith("roof")]
    rbox = union_box(roofs)
    item("a pitched roof over the top storey (roof 2 m or more high, above the walls)",
         rbox is not None and rbox[1][2] - rbox[0][2] >= 2000 and box is not None and rbox[0][2] >= box[1][2] - 2000, str(rbox))
    item("homes: balconies or windows on the facades", bool([o for o in objs if "Balcon" in layer_of(o) or "Glass" in layer_of(o)]), "")


def check_hillside(look, item):
    objs = look.scene()
    ter = [o for o in on_layer(objs, "Terrain") if o["kind"] in ("Mesh", "SubD", "Brep")]
    big = [o for o in ter if o["size"][0] >= 120 * M and o["size"][1] >= 80 * M]
    item("a terrain about 140 x 100 m on layer Terrain, rising 12 m or more", bool([o for o in big if o["size"][2] >= 12 * M]),
         str([o["size"] for o in ter][:3]))
    bld = [o for o in on_layer(objs, "Buildings") if o["kind"] in ("Brep", "Extrusion")]
    det = look.details([o["id"] for o in bld])
    closed = [o for o in bld if det.get(o["id"], {}).get("closed")]
    item("three closed buildings on layer Buildings", len(closed) == 3, "%d objects, %d closed" % (len(bld), len(closed)))
    if len(closed) == 3:
        bottoms = [o["min"][2] for o in closed]
        item("the three stand on one level (the pad): bottoms within 0.3 m", max(bottoms) - min(bottoms) <= 300, str(bottoms))
        item("each about 12 m high", all(near(o["size"][2], 12 * M, 1200) for o in closed), str([o["size"][2] for o in closed]))
        if big:
            t = big[0]
            item("the pad level is inside the hill's height range (not left at 0 below a hill)",
                 t["min"][2] + 1000 < bottoms[0] < t["max"][2] - 1000, "pad %.0f, terrain %.0f..%.0f" % (bottoms[0], t["min"][2], t["max"][2]))
    trees = on_layer(objs, "Trees")
    n = len(trees)
    if n == 1 and trees[0]["kind"] in ("Mesh", "PointCloud"):
        n = 30  # one mesh or cloud of trees: judged by being there
    item("trees on layer Trees (30 or more)", n >= 30, "%d objects" % len(trees))
    inside = 0
    # a cloud: its box is the whole site; a row without a box (block instances, 45G run) is not judged here
    for tr in [t for t in trees if t["kind"] != "PointCloud" and "min" in t and "max" in t]:
        c = [(tr["min"][k] + tr["max"][k]) / 2 for k in range(2)]
        for b in closed:
            if b["min"][0] - 500 < c[0] < b["max"][0] + 500 and b["min"][1] - 500 < c[1] < b["max"][1] + 500:
                inside += 1
    item("no tree inside a building", inside == 0, "%d" % inside)
    item("the pad graded (Grade Pads in the graph or a TerrainFlatten-like command)",
         node_present(look, "terrain.grade") or any("Flatten" in json.dumps(c.get("args")) for c in look.calls("run_command")), "")


OSM_SPOT = (-40.0, -90.0)  # metres: an empty corner of tests/data/osm_45e_site.osm near its middle


def check_osm(look, item):
    objs = look.scene()
    ctx = on_layer(objs, "Buildings")
    item("the OSM buildings imported (layer Buildings, 4 or more)", len(ctx) >= 4, "%d" % len(ctx))
    roads = on_layer(objs, "Roads") + on_layer(objs, "Road Areas")
    item("the OSM roads imported", len(roads) >= 3, "%d" % len(roads))
    st = storeys_named(objs)
    new = [o for o in objs if re.match(r"Building \d+ / \d+F / ", o.get("name", ""))]
    box = union_box(new)
    floors = sorted(next(iter(st.values()))) if len(st) == 1 else []
    item("one new building from the rules, 8 storeys (1F-8F)", len(st) == 1 and floors == list(range(1, 9)), str({k: sorted(v) for k, v in st.items()}))
    if box:
        cx, cy = (box[0][0] + box[1][0]) / 2 / M, (box[0][1] + box[1][1]) / 2 / M
        sx, sy = sorted([(box[1][0] - box[0][0]) / M, (box[1][1] - box[0][1]) / M])
        item("at about (%.0f, %.0f) m, about 30 x 20 m" % OSM_SPOT,
             near(cx, OSM_SPOT[0], 8) and near(cy, OSM_SPOT[1], 8) and near(sx, 20, 3.5) and near(sy, 30, 3.5),
             "centre %.1f, %.1f; plan %.1f x %.1f" % (cx, cy, sx, sy))
    else:
        item("at about (%.0f, %.0f) m, about 30 x 20 m" % OSM_SPOT, False, "no building")
    item("office: curtain wall (glass on every storey) and no balconies",
         bool([o for o in objs if "Glass" in layer_of(o)]) and not [o for o in objs if "Balcon" in layer_of(o)], "")
    sun = analysis_calls(look, "sun") + analysis_calls(look, "hours") + analysis_calls(look, "sunlight_code")
    wind = [c for c in analysis_calls(look, "wind") + analysis_calls(look, "annual_wind")
            if (c["args"].get("analyses") and "annual_wind" in c["args"]["analyses"]) or
            (near(c["args"].get("wind_direction"), 315, 25) and near(c["args"].get("wind_speed"), 5, 0.6))]
    item("a sun analysis and a north-west 5 m/s wind analysis (diagram op=analysis)", bool(sun) and bool(wind),
         "sun %d, wind %d" % (len(sun), len(wind)))
    item("{OUT}/analysis.png written", file_ok(os.path.join(look.out_dir(), "analysis.png")), "")


def check_perimeter(look, item):
    objs = look.scene()
    st = storeys_named(objs)
    floors = set()
    for v in st.values():
        floors |= v
    item("rule buildings of 6 storeys (1F-6F, nothing higher)", bool(st) and sorted(floors) == list(range(1, 7)), str(sorted(floors)))
    walls = [o for o in objs if o.get("name", "").endswith("/ wall")]
    box = union_box(walls)
    item("around the 80 x 60 m lot (walls' box within 3 m of it)",
         box is not None and all(near(box[0][k], 0, 3000) for k in range(2)) and near(box[1][0], 80000, 3000) and near(box[1][1], 60000, 3000), str(box))
    mid = [o for o in walls if o["min"][0] < 40000 < o["max"][0] and o["min"][1] < 30000 < o["max"][1]
           and o["max"][0] - o["min"][0] < 50000]
    item("a courtyard: no wall piece spans the lot's middle", not mid, "%d" % len(mid))
    item("shops below: shopfront canopies baked", bool([o for o in objs if "Canop" in layer_of(o)]), "")
    ex = os.path.join(look.out_dir(), "exploded.svg")
    words = svg_words(ex)
    labels = [w for w in words if re.fullmatch(r"\d+F|RF", w)]
    item("exploded.svg: an exploded axon by floor labelled 1F ... 6F in order (and RF at most)",
         file_ok(ex) and [w for w in labels if w != "RF"] and sorted({int(w[:-1]) for w in labels if w != "RF"}) == list(range(1, 7)),
         str(labels))
    item("exploded.svg has its own title (not the default DIAGRAM)", file_ok(ex) and not any(w.startswith("DIAGRAM") for w in words), str(words[:4]))
    pr = os.path.join(look.out_dir(), "program.svg")
    t = text_of(pr)
    item("program.svg: a programme stack with homes and shops", file_ok(pr) and ("住宅" in t or "Housing" in t or "Residential" in t)
         and ("商业" in t or "Retail" in t or "Commercial" in t), "")


COURT = (8000, 8000, 32000, 32000)


def check_canopy(look, item):
    objs = look.scene()
    new = [o for o in objs if o["id"] > 4 and "Curve" not in o["kind"]]  # stays and cables may reach the roofs
    x0, y0, x1, y1 = COURT
    inside = [o for o in new if o["min"][0] > x0 - 1500 and o["min"][1] > y0 - 1500 and o["max"][0] < x1 + 1500 and o["max"][1] < y1 + 1500]
    outside = [o for o in new if o not in inside]
    item("the membrane, masts and plates stand in the courtyard (24 x 24 m)", bool(new) and not outside,
         "%d new, %d outside: %s" % (len(new), len(outside), [o.get("name") or o["kind"] for o in outside][:5]))
    # the membrane floats: off the ground (masts and posts stand on it)
    mem = [o for o in inside if o["kind"] in ("Mesh", "SubD", "Brep") and o["size"][2] > 300 and o["size"][0] * o["size"][1] > 1e8
           and o["min"][2] > 1000]
    mem.sort(key=lambda o: -o["size"][0] * o["size"][1])
    if mem:
        m = mem[0]
        cover = m["size"][0] * m["size"][1] / ((x1 - x0) * (y1 - y0))
        item("a membrane over half the courtyard or more (plan box)", cover >= 0.5, "%.2f" % cover)
        det = look.details([m["id"]]).get(m["id"], {})
        item("the membrane between 4 m and 12.5 m above the ground", m["min"][2] >= 4000 - 50 and m["max"][2] <= 12500,
             "%.0f .. %.0f" % (m["min"][2], m["max"][2]))
        item("saddle-shaped: the membrane rises 1 m or more between its low and high points", m["size"][2] >= 1000, "%.0f" % m["size"][2])
    else:
        item("a membrane over half the courtyard or more (plan box)", False, "no large surface or mesh in the courtyard")
    item("made as a tensile form (recipe.canopy or a physics form-finding in the graph)",
         node_present(look, "recipe.canopy") or any(k.startswith("phys") for k in look.kinds()), str(look.kinds())[:200])


def check_tiles(look, item):
    objs = look.scene()
    new = [o for o in objs if o["id"] > 1]
    box = union_box(new)
    ok = box is not None and near(box[0][0], 0, 1800) and near(box[1][0], 28800, 1800) and near(box[0][2], 0, 1500) \
        and near(box[1][2], 18000, 1800) and box[0][1] >= -2500 and box[1][1] <= 800
    item("modules cover the south facade (x 0-28.8 m, z 0-18 m) on its face (y about 0)", ok, str(box))
    item("tiled by adjacency rules (tile.wfc in the graph, solved)", node_present(look, "tile.wfc"), "")
    det = look.details([o["id"] for o in new[:40]])
    faces = sum(int(det.get(o["id"], {}).get("faces") or 0) for o in new[:40])
    item("many modules (40 objects or more, or meshes of 400 faces or more)", len(new) >= 40 or faces >= 400,
         "%d objects, %d faces" % (len(new), faces))


def check_contours(look, item):
    objs = look.scene()
    meshes = [o for o in objs if o["kind"] in ("Mesh",) and o["size"][0] > 80 * M]
    item("a terrain from the contours (a mesh 80 m or more across, top about 8 m)",
         bool([o for o in meshes if near(o["max"][2], 8000, 700)]), str([(o["size"], o["max"][2]) for o in meshes][:3]))
    curves = [o for o in objs if "Curve" in o["kind"] and o["id"] > 5]
    levels = sorted({round(o["min"][2] / 1000.0, 1) for o in curves if o["size"][2] < 50})
    item("new contour lines every 1 m (7 levels or more between 0 and 8 m)", len([z for z in levels if 0.5 <= z <= 7.5]) >= 6, str(levels))
    roles = [c for c in look.calls("diagram") if (c.get("args") or {}).get("op") == "roles" and "contour" in str((c.get("args") or {}).get("role", ""))]
    item("contours marked with the diagram contour roles (or drawn from a node that marks them)", bool(roles) or node_present(look, "terrain.contours"), "")
    f = os.path.join(look.out_dir(), "terrain_plan.png")
    item("terrain_plan.png written", file_ok(f), "")
    plans = [c for c in look.calls("diagram") if (c.get("args") or {}).get("view") == "plan" and not c["error"]]
    item("drawn as a plan diagram (diagram view=plan)", bool(plans), "")


def check_l_roof(look, item):
    objs = look.scene()
    new = [o for o in objs if o["id"] > 1]
    det = look.details([o["id"] for o in new if o["kind"] in ("Brep", "Extrusion")])
    walls = [o for o in new if det.get(o["id"], {}).get("closed") and near(o["size"][2], 9000, 400) and near(o["min"][2], 0, 100)]
    item("walls 9 m high on the L (a closed solid 30 x 24 x 9 m)",
         bool([o for o in walls if near(o["size"][0], 30000, 700) and near(o["size"][1], 24000, 700)]), str([o["size"] for o in walls][:3]))
    roofs = [o for o in new if o["min"][2] > 7000 and o["max"][2] > 11000 and det.get(o["id"], {}).get("closed")]
    item("a closed roof on top of the walls rising 2.5 m or more (30 degrees over the 10 m wings)", bool(roofs), str([(o["min"][2], o["max"][2]) for o in roofs][:3]))
    item("with overhang (roof plan about 0.6 m beyond the walls on every side)",
         bool([o for o in roofs if near(o["size"][0], 31200, 500) and near(o["size"][1], 25200, 500)]), str([o["size"] for o in roofs][:3]))
    rr = [n for n in look.graph() if n["kind"] == "arch.roof"]
    typ = ""
    for n in rr:
        for i in n["raw"].get("in", []):
            if i.startswith("Type:"):
                typ = i
    item("hip-and-gable (歇山) roof", "hip-and-gable" in typ or any("hip-and-gable" in json.dumps(c.get("args"), ensure_ascii=False) for c in look.calls()), typ)
    item("winter-solstice sun hours on the roof faces (env.sun_hours_faces or an hours analysis)",
         node_present(look, "env.sun_hours_faces", "native:Environment/sun.hours") or bool(analysis_calls(look, "hours")), "")


CHECKS = {
    "a45_01_far_three_schemes": check_far_schemes,
    "a45_02_mass_to_12f_hip": check_mass_12f,
    "a45_03_hillside_pad_trees": check_hillside,
    "a45_04_osm_new_office": check_osm,
    "a45_05_perimeter_block_exploded": check_perimeter,
    "a45_06_courtyard_canopy": check_canopy,
    "a45_07_facade_tiles": check_tiles,
    "a45_08_contours_terrain_plan": check_contours,
    "a45_09_l_roof_sun": check_l_roof,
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
    res = {"task": task["id"], "done": done, "passed": sum(1 for i in items if i["ok"]), "of": len(items), "items": items,
           "calls": len(calls), "budget": task.get("budget"), "errors": sum(1 for c in calls if c["error"]),
           "doc_calls": sum(1 for c in calls if c["tool"] in ("describe_node", "nodes_kinds", "describe_command", "describe_tool",
                                                                 "get_guide", "find_commands")),
           "wall_seconds": round(wall, 1), "tools": [c["tool"] for c in calls], "call_log": calls}
    if save:
        os.makedirs(save, exist_ok=True)
        with open(os.path.join(save, task["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump(res, f, ensure_ascii=False, indent=1)
    if quiet:
        print("saved")
    else:
        for i in items:
            print("%s %s%s" % ("PASS" if i["ok"] else "FAIL", i["name"], ("  [" + i["diff"] + "]") if i["diff"] and not i["ok"] else ""))
        print("%s: %s (%d / %d items), %d calls (budget %s), %d errors, %.0f s" % (
            task["id"], "done" if done else "NOT done", res["passed"], res["of"], len(calls), task.get("budget"), res["errors"], wall))
    return done


def reference_run(task, app, scratch_root, seconds, sock):
    dt.prepare(task, app, sock, scratch_root, seconds)
    try:
        st = dt.read_state(sock)
        ref = ev.substitute({"r": task.get("reference", [])}, {"OUT": st["out"]})["r"]
        for step in ref:
            text, err, _, _ = dt.one_call(sock, step["tool"], step.get("args", {}))
            if err:
                print("reference call failed: %s %s\n  %s" % (step["tool"], json.dumps(step.get("args"), ensure_ascii=False)[:300], text[:600]))
        return check(task, sock, None)
    finally:
        dt.stop(sock)


def table(folder):
    rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "a45_*.json")))]
    print("| 题 | 完成 | 判对的项 | 调用 / 预算 | 其中查文档 | 出错的调用 | 用时 s |")
    print("|---|---|---|---|---|---|---|")
    for r in rows:
        print("| %s | %s | %d / %d | %d / %s | %d | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["passed"], r["of"], r["calls"],
                                                             r["budget"], r["doc_calls"], r["errors"], r["wall_seconds"]))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("args", nargs="*")
    for flag in ("prepare", "call", "tools", "check", "done", "stop", "reference"):
        p.add_argument("--" + flag, action="store_true")
    p.add_argument("--table")
    p.add_argument("--socket", default="/tmp/sf45g.sock")
    p.add_argument("--app", default=ev.default_app())
    p.add_argument("--scratch", default=None)
    p.add_argument("--seconds", type=float, default=None)
    p.add_argument("--save")
    a = p.parse_args()
    scratch_root = a.scratch or tempfile.mkdtemp(prefix="sf45g-")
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
        args = json.loads(a.args[1]) if len(a.args) > 1 and a.args[1].strip() else {}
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
