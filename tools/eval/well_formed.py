#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Every eval task under data/mcp/eval/tasks is well formed (batch 30B), and the judge works on saved models.

Run by ctest (eval_tasks). Needs no DNURBS: the tasks' expected answers were found by building each one in a test
instance (tools/eval/reference.py); this checks their form, and judges a right and a wrong model made up here.
"""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evallib as ev  # noqa: E402
import evallib_change as ch  # noqa: E402
import evallib_image as im  # noqa: E402

TASK_KEYS = {"id", "category", "source", "prompt", "setup", "permission", "forbidden_tools", "expect", "judgement", "notes",
             "reference", "wrong", "required_tools"}
TASK_KEYS |= {"aspect", "reference_plain"}  # card 35D: a change task's aspect; its change made with plain commands
TASK_KEYS |= {"image", "change"}  # card 35L-D: an image task's image (and the original's numbers), its change step
TASK_KEYS |= {"reference_intent"}  # card 36A: the change made with the intents that move walls, delete, lower wwr
TASK_KEYS |= {"reference_code"}  # card 37F: the build written as run_code scripts
EXPECT_KEYS = {"units", "count", "kinds", "bbox", "objects", "layers", "files", "ignore_kinds", "count_hidden",
               "no_command_waiting", "patterns", "each", "gaps", "no_overlap", "aisles"}  # each, gaps, no_overlap: batch 32D; aisles: 33
EXPECT_KEYS |= ev.ARCH_EXPECT_KEYS  # batch 33E (evallib_arch.py)
REQ_KEYS = {"kind", "label", "count", "count_all", "tol", "min", "max", "size", "size_any_axis", "min_range", "max_range",
            "size_range", "name_matches", "layer_matches", "center", "has_faces",
            "size_sorted_range", "min_wall", "printable"} | set(ev.SCALAR_KEYS)  # the last three: batch 32D
REQ_KEYS |= ev.ARCH_REQ_KEYS  # batch 33E
FACE_REQ_KEYS = {"label", "type", "radius", "axis", "normal", "fillet", "area", "min", "max", "size", "center", "tol", "count",
                 "ring", "min_range", "max_range", "size_range", "center_range", "size_sorted_range",  # *_range: batch 32D
                 "row", "inset"}  # batch 33
FACE_REQ_KEYS |= ev.ARCH_FACE_KEYS  # batch 33E
EXPECT_KEYS |= ev.QUALITY_EXPECT_KEYS  # batch 34F (evallib_quality.py)
REQ_KEYS |= ev.QUALITY_REQ_KEYS
REQ_KEYS |= ev.SDF_REQ_KEYS  # card 37C (evallib_sdf.py)
FACE_REQ_KEYS |= ev.QUALITY_FACE_KEYS
EXPECT_KEYS |= ev.CHANGE_EXPECT_KEYS  # card 35D (evallib_change.py)
EXPECT_KEYS |= ev.IMAGE_EXPECT_KEYS  # card 35L-D (evallib_image.py)
RING_KEYS = {"center", "radius", "even", "tol", "tol_deg", "axis", "first_angle"}
BBOX_KEYS = {"kind", "tol", "min", "max", "size", "size_any_axis", "min_range", "max_range", "size_range", "center"}
STEP_TOOLS = {"run_command", "send_input", "select", "select_parts", "push_face", "nodes", "list_faces", "list_edges",
              "list_vertices", "get_scene", "get_object", "undo", "redo", "describe_command", "get_guide", "check", "plan"}
STEP_TOOLS |= {"name_object", "set_history_value", "select"}  # batch 33E: rooms are named solids
STEP_TOOLS |= {"intent"}  # batch 34B: a reference may use the free-form intents (envelope, floors)
STEP_TOOLS |= {"set_camera"}  # card 35L-D
STEP_TOOLS |= {"run_code"}  # card 37F
failures = []


def bad(task, why):
    failures.append("%s: %s" % (task, why))


def is_num(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def check_range(tid, where, v):
    """A number, [lo, hi] (null for open) with lo <= hi, or {"value", "tol"/"rel"}."""
    if is_num(v):
        return
    if isinstance(v, list) and len(v) == 2 and all(x is None or is_num(x) for x in v):
        if v[0] is not None and v[1] is not None and v[0] > v[1]:
            bad(tid, "%s: range %s runs backwards" % (where, v))
        return
    if isinstance(v, dict) and is_num(v.get("value")) and set(v) <= {"value", "tol", "rel"} and ("tol" in v or "rel" in v):
        return
    bad(tid, "%s: %r is not a number, [lo, hi] or {value, tol|rel}" % (where, v))


def check_vec(tid, where, v, ranges=False):
    if not isinstance(v, list) or len(v) != 3:
        bad(tid, "%s: three values wanted, got %r" % (where, v))
        return
    for i, x in enumerate(v):
        if ranges:
            if x is not None:
                check_range(tid, "%s[%d]" % (where, i), x)
        elif not (x is None or is_num(x)):
            bad(tid, "%s[%d]: %r is not a number" % (where, i, x))


def check_box_like(tid, where, d, keys):
    for k, v in d.items():
        if k not in keys:
            bad(tid, "%s: unknown key %r" % (where, k))
        elif k in ("min", "max", "size", "size_any_axis"):
            check_vec(tid, "%s.%s" % (where, k), v)
        elif k.endswith("_range"):
            check_vec(tid, "%s.%s" % (where, k), v, ranges=True)
        elif k == "tol" and not is_num(v):
            bad(tid, "%s.tol is not a number" % where)


def check_kind(tid, where, k):
    ks = k if isinstance(k, list) else [k]
    if not ks or not all(isinstance(x, str) and x for x in ks):
        bad(tid, "%s: kind %r" % (where, k))


def check_ring(tid, where, ring):
    if not isinstance(ring, dict) or "radius" not in ring or set(ring) - RING_KEYS:
        bad(tid, "%s: a ring is {center, radius, even, tol, tol_deg, axis, first_angle}" % where)
        return
    check_range(tid, where + ".radius", ring["radius"])
    for key in ("center", "axis"):
        if key in ring:
            check_vec(tid, where + "." + key, ring[key])


def check_faces(tid, where, freqs):
    """Batch 31D: face requirements of a polysurface (holes, bosses, fillets by type, radius, axis and place)."""
    if not isinstance(freqs, list) or not freqs:
        bad(tid, where + " is not a list of face requirements")
        return
    for i, f in enumerate(freqs):
        w = "%s[%d]" % (where, i)
        if not isinstance(f, dict) or set(f) - FACE_REQ_KEYS:
            bad(tid, "%s: unknown keys %s" % (w, sorted(set(f) - FACE_REQ_KEYS) if isinstance(f, dict) else f))
            continue
        for key in ("radius", "area", "count"):
            if key in f:
                check_range(tid, "%s.%s" % (w, key), f[key])
        for key in ("axis", "normal", "min", "max", "size", "center"):
            if key in f:
                check_vec(tid, "%s.%s" % (w, key), f[key])
        for key in ("min_range", "max_range", "size_range", "center_range", "size_sorted_range"):
            if key in f:
                check_vec(tid, "%s.%s" % (w, key), f[key], ranges=True)
        if "ring" in f:
            check_ring(tid, w + ".ring", f["ring"])
        if "row" in f:  # batch 33: a straight row of features, evenly spaced
            r = f["row"]
            if not isinstance(r, dict) or "spacing" not in r or set(r) - {"spacing", "axis", "tol"} \
                    or r.get("axis", "x") not in ("x", "y", "z"):
                bad(tid, "%s.row: wants spacing, optionally axis (x, y or z) and tol" % w)
            else:
                check_range(tid, w + ".row.spacing", r["spacing"])
        for key in ("shape", "gaussian_sign"):  # batch 34F: a face's curvature (list_faces)
            if key in f and not (isinstance(f[key], str) or (isinstance(f[key], list) and all(isinstance(x, str) for x in f[key]))):
                bad(tid, "%s.%s: a word or a list of words" % (w, key))
        if "radius_min" in f:
            check_range(tid, w + ".radius_min", f["radius_min"])
        if "radius_ends" in f:
            if not isinstance(f["radius_ends"], list) or len(f["radius_ends"]) != 2:
                bad(tid, "%s.radius_ends: two ranges (the variable fillet's two ends, either order)" % w)
            else:
                for r in f["radius_ends"]:
                    check_range(tid, w + ".radius_ends", r)
        if "inset" in f:  # batch 33: centres this far from the object's box sides
            if not isinstance(f["inset"], dict) or not f["inset"] or set(f["inset"]) - {"x", "y", "z"}:
                bad(tid, "%s.inset: wants x, y and/or z (each a range)" % w)
            else:
                for ax, v in f["inset"].items():
                    check_range(tid, "%s.inset.%s" % (w, ax), v)


def check_steps(tid, where, steps):
    if not isinstance(steps, list):
        bad(tid, "%s is not a list" % where)
        return
    for i, s in enumerate(steps):
        w = "%s[%d]" % (where, i)
        if isinstance(s, str):
            if not s.strip():
                bad(tid, w + ": empty command")
        elif isinstance(s, dict):
            if "tool" in s:
                if s["tool"] not in STEP_TOOLS:
                    bad(tid, w + ": tool %r is not one a build uses" % s["tool"])
                if not isinstance(s.get("args", {}), dict):
                    bad(tid, w + ": args is not an object")
                if set(s) - {"tool", "args", "answer"}:
                    bad(tid, w + ": unknown keys %s" % sorted(set(s) - {"tool", "args", "answer"}))
            elif not (set(s) <= {"press", "sleep"} and s):
                bad(tid, w + ": %r is neither a command, a tool call, press nor sleep" % s)
        else:
            bad(tid, w + ": %r" % s)


def check_task(t, filename):
    tid = t.get("id", filename)
    for k in t:
        if k not in TASK_KEYS and not k.startswith("_"):
            bad(tid, "unknown key %r" % k)
    if t.get("id") + ".json" != filename:
        bad(tid, "the file is %s, not <id>.json" % filename)
    if t.get("category") not in ev.CATEGORIES:
        bad(tid, "category %r is not one of %s" % (t.get("category"), ev.CATEGORIES))
    if not isinstance(t.get("prompt"), str) or len(t["prompt"]) < 20:
        bad(tid, "no prompt (the words the AI client is given)")
    if not isinstance(t.get("source"), str):
        bad(tid, "no source")
    if t.get("permission", "Modeling") not in ("Read", "Modeling", "Full"):
        bad(tid, "permission %r" % t.get("permission"))
    if not isinstance(t.get("forbidden_tools"), list):
        bad(tid, "forbidden_tools is not a list")
    if not isinstance(t.get("required_tools", []), list) or set(t.get("required_tools", [])) & set(t.get("forbidden_tools", [])):
        bad(tid, "required_tools is not a list, or names a forbidden tool")
    if "{OUT}" in t.get("prompt", "") and t.get("permission") != "Full":
        bad(tid, "writes files ({OUT}) but its permission is not Full")
    exp = t.get("expect")
    if not isinstance(exp, dict) or not exp:
        bad(tid, "no expected result")
        return
    judged = 0
    for k, v in exp.items():
        if k not in EXPECT_KEYS:
            bad(tid, "expect: unknown key %r" % k)
        elif k == "count":
            check_range(tid, "expect.count", v)
            judged += 1
        elif k == "kinds":
            for kind, r in v.items():
                check_kind(tid, "expect.kinds", kind)
                check_range(tid, "expect.kinds.%s" % kind, r)
            judged += 1
        elif k == "bbox":
            check_box_like(tid, "expect.bbox", v, BBOX_KEYS)
            judged += 1
        elif k == "objects":
            if not isinstance(v, list) or not v:
                bad(tid, "expect.objects is empty")
            for i, req in enumerate(v):
                w = "expect.objects[%d]" % i
                check_box_like(tid, w, {a: b for a, b in req.items() if a in BBOX_KEYS}, BBOX_KEYS)
                for a, b in req.items():
                    if a not in REQ_KEYS:
                        bad(tid, "%s: unknown key %r" % (w, a))
                    elif a == "kind":
                        check_kind(tid, w, b)
                    elif a == "count":
                        check_range(tid, w + ".count", b)
                    elif a in ("volume", "area", "length", "faces", "edges", "vertices", "open_edges", "radius"):
                        check_range(tid, "%s.%s" % (w, a), b)
                    elif a == "has_faces":
                        check_faces(tid, w + ".has_faces", b)
                    elif a == "min_wall":
                        check_range(tid, w + ".min_wall", b)
                    elif a == "size_sorted_range":
                        check_vec(tid, w + ".size_sorted_range", b, ranges=True)
                    elif a == "printable" and not isinstance(b, bool):
                        bad(tid, "%s.printable is not true/false" % w)
                    elif a in ("closed", "valid", "hidden", "locked", "layer_locked", "layer_visible", "count_all", "planar"):
                        if not isinstance(b, bool):
                            bad(tid, "%s.%s is not true/false" % (w, a))
                    elif a in ev.QUALITY_REQ_KEYS:  # batch 34F
                        check_quality_req(tid, "%s.%s" % (w, a), a, b)
                    elif a in ev.SDF_REQ_KEYS:  # card 37C
                        check_range(tid, "%s.%s" % (w, a), b)
                if len(req) <= 1 + ("label" in req):
                    bad(tid, "%s says too little to judge" % w)
            judged += 1
        elif k == "patterns":
            for i, pat in enumerate(v):
                w = "expect.patterns[%d]" % i
                if set(pat) - {"label", "objects", "count", "ring"} or not isinstance(pat.get("objects"), dict):
                    bad(tid, w + ": wants objects (a requirement), ring, optionally count and label")
                    continue
                if "count" in pat:
                    check_range(tid, w + ".count", pat["count"])
                check_ring(tid, w + ".ring", pat.get("ring"))
            judged += 1
        elif k == "each":  # batch 32D: every object meeting `of` meets `must`
            for i, e in enumerate(v):
                w = "expect.each[%d]" % i
                if set(e) - {"label", "of", "must", "count"} or not isinstance(e.get("must"), dict) or not e["must"]:
                    bad(tid, w + ": wants of (a requirement), must (a requirement), optionally count and label")
                    continue
                for part in ("of", "must"):
                    for a in e.get(part, {}):
                        if a not in REQ_KEYS:
                            bad(tid, "%s.%s: unknown key %r" % (w, part, a))
                if "count" in e:
                    check_range(tid, w + ".count", e["count"])
            judged += 1
        elif k == "gaps":  # batch 32D: clearances between parts (measured when the model is read)
            for i, g in enumerate(v):
                w = "expect.gaps[%d]" % i
                if set(g) - {"label", "a", "b", "distance", "state", "count"} or not isinstance(g.get("a"), dict) \
                        or not isinstance(g.get("b"), dict) or not ("distance" in g or "state" in g):
                    bad(tid, w + ": wants a, b (requirements), distance and/or state, optionally count and label")
                    continue
                if "distance" in g:
                    check_range(tid, w + ".distance", g["distance"])
                for st in g.get("state", []) if isinstance(g.get("state"), list) else [g.get("state")] if "state" in g else []:
                    if st not in ("intersect", "touch", "clear"):
                        bad(tid, "%s.state %r is not intersect, touch or clear" % (w, st))
                if "count" in g:
                    check_range(tid, w + ".count", g["count"])
            judged += 1
        elif k == "no_overlap":
            if not (v is True or (isinstance(v, dict) and set(v) <= {"of", "volume", "label"})):
                bad(tid, "expect.no_overlap is true or {of, volume, label}")
            judged += 1
        elif k == "aisles":  # batch 33: a clear band the parts open onto (parking bays on a driving aisle)
            for i, a in enumerate(v):
                w = "expect.aisles[%d]" % i
                if set(a) - {"label", "of", "axis", "within", "width", "tol"} or not isinstance(a.get("of"), dict) \
                        or a.get("axis", "x") not in ("x", "y") or "width" not in a:
                    bad(tid, w + ": wants of (a requirement), width, optionally axis (x or y), within, tol and label")
                    continue
                check_range(tid, w + ".width", a["width"])
            judged += 1
        elif k in ev.ARCH_EXPECT_KEYS:  # batch 33E
            check_arch(tid, k, v)
            judged += 1
        elif k in ev.QUALITY_EXPECT_KEYS:  # batch 34F
            check_quality_expect(tid, k, v)
            judged += 1
        elif k in ev.CHANGE_EXPECT_KEYS:  # card 35D
            check_change_expect(tid, k, v)
            judged += 1
        elif k in ev.IMAGE_EXPECT_KEYS:  # card 35L-D
            check_image_expect(tid, k, v)
            judged += 1
        elif k == "layers":
            for name, want in v.items():
                if set(want) - {"objects", "locked", "visible"}:
                    bad(tid, "expect.layers.%s: unknown keys" % name)
            judged += 1
        elif k == "files":
            for f in v:
                if "{OUT}" not in f.get("path", ""):
                    bad(tid, "a file to check is not under {OUT}")
            judged += 1
    if not judged:
        bad(tid, "nothing in expect is judged")
    if not t.get("reference") and not t.get("judgement"):
        bad(tid, "no reference build (how the expected answer was found)")
    for key in ("setup", "reference", "wrong", "reference_plain", "reference_intent", "reference_code"):
        if key in t:
            check_steps(tid, key, t[key])
    if t.get("category") == "image" or "image" in t:  # card 35L-D
        check_image_task(tid, t)
    if tid.startswith("a_chg_") or "aspect" in t:  # card 35D: build (setup), then change by one sentence
        if t.get("aspect") not in ev.CHANGE_ASPECTS:
            bad(tid, "aspect %r is not one of %s" % (t.get("aspect"), list(ev.CHANGE_ASPECTS)))
        if not t.get("setup"):
            bad(tid, "a change task has no setup (the plan to change)")
        if not exp.get("unchanged"):
            bad(tid, "a change task says nothing that must stay (unchanged)")
        if not (exp.get("semantics") or exp.get("changed")):
            bad(tid, "a change task judges no change (semantics or changed)")


def check_library():
    folder = ev.TASKS
    names = sorted(n for n in os.listdir(folder) if n.endswith(".json"))
    tasks = []
    import json
    for n in names:
        try:
            with open(os.path.join(folder, n), encoding="utf-8") as f:
                t = json.load(f)
        except ValueError as e:
            bad(n, "not JSON: %s" % e)
            continue
        check_task(t, n)
        tasks.append(t)
    ids = [t.get("id") for t in tasks]
    if len(set(ids)) != len(ids):
        bad("library", "two tasks share an id")
    if len(tasks) < 95:
        bad("library", "only %d tasks (about 100 wanted)" % len(tasks))
    old27 = [t for t in tasks if t["id"].startswith("b27_")]
    old29 = [t for t in tasks if t["id"].startswith("b29_")]
    if len(old27) != 20 or len(old29) != 20:
        bad("library", "the 40 tasks of batches 27-29: %d + %d" % (len(old27), len(old29)))
    cats = {}
    for t in tasks:
        cats[t["category"]] = cats.get(t["category"], 0) + 1
    for c in ("parts", "architecture", "product", "subd", "mesh", "drawings", "nodes", "editing", "organising", "files"):
        if cats.get(c, 0) < 3:
            bad("library", "category %s has %d tasks" % (c, cats.get(c, 0)))
    return tasks, cats


def check_judge():
    """A right and a wrong model, made up here, for the table task: one passes, the other fails and says why."""
    task = ev.load_task("b27_01_table")
    right = {"units": "millimeters", "running": "", "history": [],
             "objects": [{"id": 6, "kind": "Brep", "layer": "Default", "min": [0, 0, 0], "max": [1200, 800, 730],
                          "size": [1200, 800, 730], "closed": True, "volume": 35800000}]}
    ok, items = ev.judge(task, right)
    if not ok:
        bad("judge", "the right table model failed: %s" % items)
    wrong = {"units": "millimeters", "running": "", "history": ["[AI] script started (3 lines)."],
             "objects": [{"id": 1, "kind": "Brep", "layer": "Default", "min": [0, 0, 700], "max": [1200, 800, 730],
                          "size": [1200, 800, 30], "closed": True, "volume": 28800000},
                         {"id": 2, "kind": "Brep", "layer": "Default", "min": [50, 50, 0], "max": [100, 100, 700],
                          "size": [50, 50, 700], "closed": True, "volume": 1750000}]}
    ok, items = ev.judge(task, wrong)
    said = {name: diff for name, passed, diff in items if not passed}
    if ok:
        bad("judge", "the wrong table model passed")
    if not any("2 objects" in d for d in said.values()):
        bad("judge", "the wrong model's object count was not reported: %s" % said)
    if not any("size [1200, 800, 30]" in d for d in said.values()):
        bad("judge", "the nearest object's size was not reported: %s" % said)
    if "did not use run_script" not in said:
        bad("judge", "a forbidden run_script was not caught")
    # Batch 31D: holes by face (a hole split at its seam is one), a ring of holes, required tools.
    half = {"type": "cylinder", "radius": 3, "axis": [0, 0, 1]}
    plate = {"id": 9, "kind": "Brep", "min": [0, 0, 0], "max": [80, 60, 5], "closed": True, "face_list": [
        {"index": 0, "type": "plane", "normal": [0, 0, 1], "neighbours": [1, 2, 3, 4],
         "box": {"min": [0, 0, 5], "max": [80, 60, 5]}},
        dict(half, index=1, neighbours=[0, 2], box={"min": [17, 7, 0], "max": [20, 13, 5]}),
        dict(half, index=2, neighbours=[0, 1], box={"min": [20, 7, 0], "max": [23, 13, 5]}),
        dict(half, index=3, neighbours=[0], box={"min": [67, 7, 0], "max": [73, 13, 5]}),
        dict(half, index=4, neighbours=[0], box={"min": [37, 47, 0], "max": [43, 53, 5]})]}
    hole = {"type": "cylinder", "radius": 3, "axis": [0, 0, 1], "center": [20, 10, None]}
    if ev.object_fails(plate, {"kind": "Brep", "center": [40, 30, 2.5], "has_faces": [dict(hole, count=1)]}):
        bad("judge", "a hole split in two faces was not one hole at 20,10")
    if not ev.object_fails(plate, {"has_faces": [dict(hole, center=[10, 10, None])]}):
        bad("judge", "a hole at 20,10 passed for one at 10,10")
    if ev.object_fails(plate, {"has_faces": [{"type": "cylinder", "radius": 3, "count": 3,
                                              "ring": {"center": [45, 10 + 25 / 3.0 * 0, 0], "radius": [0, 50]}}]}):
        bad("judge", "three holes within 50 of a point")
    ring = {"center": [0, 0, None], "radius": 10, "even": True}
    pts = [[10 * math.cos(math.radians(a)), 10 * math.sin(math.radians(a)), 0] for a in (15, 135, 255)]
    if ev.ring_fails(pts, ring) or not ev.ring_fails(pts[:2] + [[10, 0, 0]], ring):
        bad("judge", "ring_fails")
    snap = {"running": "", "history": ["[AI] nodes add"], "objects": []}
    if not ev.judge({"required_tools": ["nodes"], "expect": {}}, snap)[0] or \
            ev.judge({"required_tools": ["nodes"], "expect": {}}, dict(snap, history=[]))[0]:
        bad("judge", "required_tools")
    # Batch 32D: open conditions (each, gaps, no_overlap, walls, printable, sizes whichever way round).
    parts = {"units": "millimeters", "running": "", "history": [], "pairs": {"1-2": {"state": "clear", "distance": 0.3, "overlap": 0},
                                                                         "1-3": {"state": "intersect", "distance": 0, "overlap": 5.0},
                                                                         "2-3": {"state": "touch", "distance": 0, "overlap": 0}},
             "objects": [{"id": 1, "kind": "Brep", "closed": True, "size": [30, 10, 20], "min": [0, 0, 0], "wall_min": 2.0, "printable": True},
                         {"id": 2, "kind": "Brep", "closed": True, "size": [10, 10, 10], "min": [30.3, 0, 0], "wall_min": 0.8, "printable": True},
                         {"id": 3, "kind": "Brep", "closed": True, "size": [5, 5, 5], "min": [1, 1, 1], "printable": False}]}
    t = {"expect": {"each": [{"of": {"kind": "Brep"}, "must": {"closed": True}, "count": 3}],
                    "gaps": [{"a": {"size_sorted_range": [[9, 11], [19, 21], [29, 31]]}, "b": {"size": [10, 10, 10]},
                              "distance": [0.2, 0.5], "state": "clear"}],
                    "objects": [{"size_sorted_range": [[None, 11], [None, 21], [29, None]], "min_wall": [1.8, None], "printable": True}]}}
    if not ev.judge(t, parts)[0]:
        bad("judge", "batch 32D conditions failed a model that meets them: %s" % [i for i in ev.judge(t, parts)[1] if not i[1]])
    for wrong in ({"expect": {"each": [{"of": {"kind": "Brep"}, "must": {"printable": True}}]}},
                  {"expect": {"no_overlap": True}},
                  {"expect": {"gaps": [{"a": {"size": [10, 10, 10]}, "b": {"size": [5, 5, 5]}, "state": "clear"}]}},
                  {"expect": {"objects": [{"size": [10, 10, 10], "min_wall": [1, None]}]}}):
        if ev.judge(wrong, parts)[0]:
            bad("judge", "batch 32D: %s passed" % wrong["expect"])
    if ev.judge({"expect": {"gaps": [{"a": {"kind": "Brep"}, "b": {"kind": "Brep"}, "state": "clear"}]}},
                dict(parts, pairs=None))[0]:
        bad("judge", "batch 32D: gaps judged without measured clearances")
    # Batch 33: aisles (bays either side of a clear band, each opening onto it).
    bay = {"size_range": [None, None, [9, 11]]}
    def bays(rows):
        return {"running": "", "history": [], "objects": [{"id": 10 * r + i, "kind": "Brep", "min": [i * 25, y, 0], "max": [(i + 1) * 25, y + 50, 10], "size": [25, 50, 10]}
                                                          for r, y in enumerate(rows) for i in range(3)]}
    aisle = {"expect": {"aisles": [{"of": bay, "axis": "x", "within": [0, 160], "width": [50, None]}]}}
    if not ev.judge(aisle, bays([0, 110]))[0] or ev.judge(aisle, bays([0, 90]))[0]:
        bad("judge", "batch 33: aisles")
    # Batch 33: a row of holes evenly spaced, holes inset from the plate's sides, the intent tool's trace.
    def plate_with(centres, size=(140, 60, 8)):
        return {"id": 5, "kind": "Brep", "min": [0, 0, 0], "max": list(size), "closed": True, "face_list": [
            {"index": i, "type": "cylinder", "radius": 2.75, "axis": [0, 0, 1], "neighbours": [],
             "box": {"min": [x - 2.75, y - 2.75, 0], "max": [x + 2.75, y + 2.75, size[2]]}} for i, (x, y) in enumerate(centres)]}
    row = {"type": "cylinder", "radius": 2.75, "count": 4, "row": {"spacing": {"value": 25, "tol": 0.05}, "axis": "x"}}
    if ev.object_fails(plate_with([(20, 30), (45, 30), (70, 30), (95, 30)]), {"has_faces": [row]}) \
            or not ev.object_fails(plate_with([(20, 30), (40, 30), (60, 30), (80, 30)]), {"has_faces": [row]}) \
            or not ev.object_fails(plate_with([(20, 30), (45, 31), (70, 30), (95, 30)]), {"has_faces": [row]}):
        bad("judge", "batch 33: row of holes")
    corners = {"type": "cylinder", "count": 4, "inset": {"x": {"value": 8, "tol": 0.05}, "y": {"value": 8, "tol": 0.05}}}
    if ev.object_fails(plate_with([(8, 8), (132, 8), (8, 52), (132, 52)]), {"has_faces": [corners]}) \
            or not ev.object_fails(plate_with([(10, 8), (132, 8), (8, 52), (132, 52)]), {"has_faces": [corners]}):
        bad("judge", "batch 33: holes inset from the sides")
    for hist, want in ((["[AI] intent op=hole on={\"id\":1,\"face\":5}"], True), (["[AI] run Box 0,0,0 1,1,0 1"], False)):
        if ev.judge({"required_tools": ["intent"], "expect": {}}, {"running": "", "history": hist, "objects": []})[0] != want:
            bad("judge", "batch 33: required_tools intent read from %s" % hist)
    # Batch 33: the scoring AI's call counts (check.py): from the result's `ai`, else from its note.
    import tempfile
    import check
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "notes"))
        with open(os.path.join(d, "notes", "x1.txt"), "w") as f:
            f.write("x1: ~12 calls (get_scene, Box ...)\nfirst try 3 boxes")
        got = [check.ai_calls({"task": "x0", "ai": {"calls": 7, "tools": {"intent": 2}}}, d), check.ai_calls({"task": "x1"}, d),
               check.ai_calls({"task": "x2"}, d)]
    if got != [(7, {"intent": 2}), (12, {}), (None, {})]:
        bad("judge", "batch 33: call counts read as %s" % got)
    # Ranges and kinds.
    if not ev.in_range(5, [None, 5]) or ev.in_range(6, [None, 5]) or not ev.in_range(10.4, {"value": 10, "rel": 0.05}):
        bad("judge", "in_range")
    if not ev.kind_matches("PolylineCurve", "curve") or ev.kind_matches("Brep", "curve") or not ev.kind_matches("DimLinear", "dimension"):
        bad("judge", "kind groups")


# ---------------------------------------------------------------------------------------------- batch 33E: architecture
ARCH_SPEC_KEYS = {
    "openings": {"walls", "where", "count", "columns", "rows", "tol", "label"},
    "wwr": {"walls", "facing", "ratio", "doors", "depth", "label"},
    "room_openings": {"rooms", "walls", "facing", "where", "count", "rooms_count", "tol", "label"},
    "cross_vent": {"rooms", "walls", "count", "tol", "label"},
    "reach": {"rooms", "walls", "door_width", "exits", "rooms_count", "floor_tol", "tol", "label"},
    "adjacent": {"a", "b", "gap", "shared", "count", "each", "label"},
    "storeys": {"of", "count", "height", "at", "tol", "label"},
    "steps": {"of", "rise", "going", "rule", "risers", "landing", "equal", "label", "together"},
    "overhang": {"over", "under", "depth", "sides", "label"},
    "shading": {"walls", "shade", "facing", "summer", "winter", "winter_max", "label"},
    "grid": {"of", "axis", "at", "lines", "spacing", "spacings", "symmetric", "middle_widest", "about", "tol", "label"},
    "trend": {"of", "value", "from", "corr", "count", "label"},
    "twist": {"of", "step", "count", "label"},
    "stacked": {"of", "count", "tol", "label"},
    "spread": {"of", "value", "ratio", "each", "count", "label"},
    "change": {"a", "b", "value", "ratio", "a_value", "b_value", "label"},
}
OPENING_FILTER_KEYS = {"width", "height", "sill", "head", "area", "door", "facing"}


def check_arch(tid, key, specs):
    """Batch 33E: the form of the architecture checks (data/mcp/eval/README.md, "Architecture")."""
    if not isinstance(specs, list) or not specs:
        bad(tid, "expect.%s is not a list of checks" % key)
        return
    for i, sp in enumerate(specs):
        w = "expect.%s[%d]" % (key, i)
        if not isinstance(sp, dict) or set(sp) - ARCH_SPEC_KEYS[key]:
            bad(tid, "%s: unknown keys %s" % (w, sorted(set(sp) - ARCH_SPEC_KEYS[key]) if isinstance(sp, dict) else sp))
            continue
        for r in ("walls", "rooms", "a", "b", "of", "over", "under", "shade"):
            if r in sp:
                if not isinstance(sp[r], dict):
                    bad(tid, "%s.%s is not a requirement" % (w, r))
                for a in sp.get(r, {}) if isinstance(sp[r], dict) else []:
                    if a not in REQ_KEYS:
                        bad(tid, "%s.%s: unknown key %r" % (w, r, a))
        for r in ("count", "columns", "rows", "rooms_count", "exits", "lines", "risers", "ratio", "door_width", "gap", "a_value", "b_value",
                  "shared", "height", "rise", "going", "rule", "depth", "spacing", "corr", "step"):
            if r in sp:
                check_range(tid, "%s.%s" % (w, r), sp[r])
        if "where" in sp and (not isinstance(sp["where"], dict) or set(sp["where"]) - OPENING_FILTER_KEYS):
            bad(tid, "%s.where: an opening filter has %s" % (w, sorted(OPENING_FILTER_KEYS)))
        if "facing" in sp and sp["facing"] not in ("N", "S", "E", "W"):
            bad(tid, "%s.facing %r is not N, S, E or W" % (w, sp["facing"]))
        for need in {"wwr": ("facing", "ratio"), "shading": ("facing",), "overhang": ("depth",), "trend": ("from", "value", "corr"),
                     "twist": ("step",)}.get(key, ()):
            if need not in sp:
                bad(tid, "%s wants %s" % (w, need))
        if key == "spread" and "each" in sp:
            check_range(tid, w + ".each", sp["each"])
        if key == "adjacent" and "each" in sp and not isinstance(sp["each"], bool):
            bad(tid, "%s.each is true/false" % w)
        if key in ("spread", "change") and "value" not in sp:
            bad(tid, "%s wants value" % w)
        if key == "grid" and sp.get("axis", "x") not in ("x", "y", "z"):
            bad(tid, "%s.axis is x, y or z" % w)


def _box_faces(lo, hi, skip=()):
    """The six faces of a box as the control channel lists them (minus the ones in skip)."""
    out = []
    for k in range(3):
        for sgn in (-1, 1):
            n = [0, 0, 0]
            n[k] = sgn
            a, b = list(lo), list(hi)
            if sgn < 0:
                b[k] = lo[k]
            else:
                a[k] = hi[k]
            area = 1.0
            for j in range(3):
                if j != k:
                    area *= hi[j] - lo[j]
            out.append({"type": "plane", "normal": n, "box": {"min": a, "max": b}, "area": area})
    return [f for i, f in enumerate(out) if i not in skip]


def _hole_faces(lo, hi, door):
    """An opening's faces in a wall (thin along Y): head looking down, jambs, and a sill looking up unless a door."""
    fs = [{"type": "plane", "normal": [0, 0, -1], "box": {"min": [lo[0], lo[1], hi[2]], "max": [hi[0], hi[1], hi[2]]}},
          {"type": "plane", "normal": [1, 0, 0], "box": {"min": [lo[0], lo[1], lo[2]], "max": [lo[0], hi[1], hi[2]]}},
          {"type": "plane", "normal": [-1, 0, 0], "box": {"min": [hi[0], lo[1], lo[2]], "max": [hi[0], hi[1], hi[2]]}}]
    if not door:
        fs.append({"type": "plane", "normal": [0, 0, 1], "box": {"min": [lo[0], lo[1], lo[2]], "max": [hi[0], hi[1], lo[2]]}})
    return fs


def check_judge_arch():
    """Batch 33E: a made-up wall with a door and two windows, two rooms behind it, a stair, floors, a twisting tower."""
    # A south wall 0..10000 along X, 200 thick (y 0..200), 3000 high: a door 900x2100 at x 1000, windows 1500x1200
    # (sill 900) at x 4000 and 7000. Behind it two rooms (y 200..5000): A x 200..5000, B x 5200..9800, and a door
    # between them through an inner wall x 5000..5200 (an opening along X).
    wall = {"id": 1, "kind": "Brep", "closed": True, "min": [0, 0, 0], "max": [10000, 5200, 3000],
            "face_list": _box_faces([0, 0, 0], [10000, 200, 3000])
            + _hole_faces([1000, 0, 0], [1900, 200, 2100], True)
            + _hole_faces([4000, 0, 900], [5500, 200, 2100], False)
            + _hole_faces([7000, 0, 900], [8500, 200, 2100], False)
            + [{"type": "plane", "normal": [0, 0, -1], "box": {"min": [5000, 3000, 2100], "max": [5200, 3900, 2100]}},
               {"type": "plane", "normal": [0, 1, 0], "box": {"min": [5000, 3000, 0], "max": [5200, 3000, 2100]}},
               {"type": "plane", "normal": [0, -1, 0], "box": {"min": [5000, 3900, 0], "max": [5200, 3900, 2100]}}]}
    room_a = {"id": 2, "kind": "Brep", "closed": True, "name": "Room Living", "min": [200, 200, 0], "max": [5000, 5000, 2800],
              "volume": 4800 * 4800 * 2800.0}
    room_b = {"id": 3, "kind": "Brep", "closed": True, "name": "Room Bed", "min": [5200, 200, 0], "max": [9800, 5000, 2800],
              "volume": 4600 * 4800 * 2800.0}
    wall["face_list"][2]["area"] -= 900 * 2100 + 2 * 1500 * 1200  # the south face (normal -Y) has the three holes in it
    snap = {"running": "", "history": [], "objects": [wall, room_a, room_b]}
    ops = ev.openings_of(wall) if hasattr(ev, "openings_of") else __import__("evallib_arch").openings_of(wall)
    if len(ops) != 4 or sum(1 for o in ops if o["door"]) != 2:
        bad("judge", "batch 33E: openings found %s" % [(o["width"], o["sill"], o["door"]) for o in ops])
    walls = {"name_matches": "^$|^wall", "kind": "Brep", "openings_count": [1, None]}
    rooms = {"name_matches": r"^room\b"}
    good = {"expect": {
        "openings": [{"walls": walls, "where": {"door": False, "width": [1400, 1600], "sill": [890, 910], "facing": "S"},
                      "count": 2, "columns": 2, "rows": 1}],
        "reach": [{"rooms": rooms, "walls": walls, "door_width": [850, None], "exits": 1}],
        "room_openings": [{"rooms": {"name_matches": "^room living"}, "walls": walls, "facing": "S", "count": [2, 2]}],
        "adjacent": [{"a": {"name_matches": "living"}, "b": {"name_matches": "bed"}, "gap": [150, 250]}],
        "objects": [{"name_matches": "living", "plan_area": [23, 23.1], "plan_aspect": [1, 1.01], "plan_short": 4800}]}}
    ok, items = ev.judge(good, snap)
    if not ok:
        bad("judge", "batch 33E: a plan that meets its checks failed: %s" % [i for i in items if not i[1]])
    for wrong in ({"reach": [{"rooms": rooms, "walls": walls, "door_width": [1000, None]}]},
                  {"cross_vent": [{"rooms": rooms, "walls": walls}]},
                  {"openings": [{"walls": walls, "where": {"facing": "N"}}]},
                  {"wwr": [{"walls": walls, "facing": "S", "ratio": [0.3, None]}]},
                  {"objects": [{"name_matches": "bed", "module": {"size": 910, "tol": 5}}]}):
        if ev.judge({"expect": wrong}, snap)[0]:
            bad("judge", "batch 33E: %s passed" % wrong)
    # Window-to-wall: openings 0.9x2.1 + 2 x 1.5x1.2 = 5.49 m2 of 30 m2.
    w = ev.judge({"expect": {"wwr": [{"walls": walls, "facing": "S", "ratio": [0.18, 0.19]}]}}, snap)
    if not w[0]:
        bad("judge", "batch 33E: wwr %s" % w[1])
    # Card 35C: with DNURBS's own readings in the snapshot (snap["building"], o["openings"]), the checks read those, not
    # the faces: a reach answer leaving the bedroom out fails, one reaching both passes; a wall without read openings
    # is not picked by openings_count.
    import evallib_arch as arch35
    reach = good["expect"]["reach"][0]
    key = arch35._spec_key("reach", reach)
    cut = dict(snap, building={key: {"circulation": {"unreached_ids": [3], "exits": 1, "narrow": []}}})
    whole = dict(snap, building={key: {"circulation": {"unreached_ids": [], "exits": 1, "narrow": []}}})
    if ev.judge({"expect": {"reach": [reach]}}, cut)[0] or not ev.judge({"expect": {"reach": [reach]}}, whole)[0]:
        bad("judge", "card 35C: reach does not read DNURBS's circulation")
    if not ev.object_fails(dict(wall, openings=[]), {"openings_count": [1, None]}):
        bad("judge", "card 35C: openings_count does not read DNURBS's openings")
    # A stair: 16 risers of 175 (2800), goings 280, as tread faces.
    treads = [{"type": "plane", "normal": [0, 0, 1], "box": {"min": [i * 280, 0, 175 * (i + 1)], "max": [(i + 1) * 280 if i < 15 else 6000, 1100, 175 * (i + 1)]}}
              for i in range(16)]
    stair = {"id": 9, "kind": "Brep", "closed": True, "min": [0, 0, 0], "max": [6000, 1100, 2800], "face_list": treads}
    st = {"running": "", "history": [], "objects": [stair]}
    if not ev.judge({"expect": {"steps": [{"rise": [170, 180], "going": [270, 290], "rule": [600, 650], "risers": 16}]}}, st)[0]:
        bad("judge", "batch 33E: steps %s" % ev.judge({"expect": {"steps": [{"rise": [170, 180]}]}}, st)[1])
    if ev.judge({"expect": {"steps": [{"rise": [150, 170]}]}}, st)[0]:
        bad("judge", "batch 33E: steep steps passed")
    # N-G3: three steps as three boxes, or as one joined solid, both count with together=true.
    def step_box(i):
        lo, hi = [-300 * (3 - i), -300 * (3 - i), 300 * i], [6000 + 300 * (3 - i), 2000 + 300 * (3 - i), 300 * (i + 1)]
        return {"id": 60 + i, "kind": "Brep", "closed": True, "min": lo, "max": hi,
                "face_list": [{"type": "plane", "normal": [0, 0, 1], "box": {"min": [lo[0], lo[1], hi[2]], "max": [hi[0], hi[1], hi[2]]}}]}
    three = {"running": "", "history": [], "objects": [step_box(i) for i in range(3)]}
    joined = {"running": "", "history": [], "objects": [{"id": 70, "kind": "Brep", "closed": True, "min": [-900, -900, 0], "max": [6900, 2900, 900],
                                                         "face_list": [f for i in range(3) for f in step_box(i)["face_list"]]}]}
    for snap_ in (three, joined):
        r = ev.judge({"expect": {"steps": [{"together": True, "rise": [250, 350], "risers": 3}]}}, snap_)
        if not r[0]:
            bad("judge", "N-G3: steps together %s" % r[1])
        if ev.judge({"expect": {"steps": [{"together": True, "rise": [350, 400]}]}}, snap_)[0]:
            bad("judge", "N-G3: steps together passed too high a rise")
    # Floors 3000 apart, stacked columns, a turning tower (each 3 degrees), a grid, a trend, an overhang, pitch.
    def turned(i, ang):
        c, s_ = math.cos(math.radians(ang)), math.sin(math.radians(ang))
        return {"id": 20 + i, "kind": "Brep", "closed": True, "min": [-10, -10, 4000 * i], "max": [10, 10, 4000 * i + 300],
                "face_list": [{"type": "plane", "normal": [c, s_, 0], "area": 10}, {"type": "plane", "normal": [-s_, c, 0], "area": 10}]}
    tower = {"running": "", "history": [], "objects": [turned(i, 3 * i) for i in range(10)]}
    if not ev.judge({"expect": {"twist": [{"step": [2.9, 3.1], "count": 10}], "storeys": [{"count": 10, "height": [3990, 4010]}]}}, tower)[0]             or ev.judge({"expect": {"twist": [{"step": [4, 5]}]}}, tower)[0]:
        bad("judge", "batch 33E: twist / storeys")
    cols = {"running": "", "history": [], "objects": [
        {"id": 40 + 10 * z + i, "kind": "Brep", "min": [x - 200, -200, 3000 * z], "max": [x + 200, 200, 3000 * z + 2800]}
        for z in range(3) for i, x in enumerate((0, 3600, 9600, 13200))]}
    if not ev.judge({"expect": {"stacked": [{"count": 12}], "grid": [{"axis": "x", "lines": 4, "symmetric": True, "middle_widest": True}]}}, cols)[0]:
        bad("judge", "batch 33E: stacked / grid %s" % ev.judge({"expect": {"grid": [{"axis": "x", "lines": 4, "symmetric": True, "middle_widest": True}]}}, cols)[1])
    cols["objects"][-1]["min"][0] += 500
    cols["objects"][-1]["max"][0] += 500
    if ev.judge({"expect": {"stacked": [{}]}}, cols)[0]:
        bad("judge", "batch 33E: a column off its line passed as stacked")
    panes = {"running": "", "history": [], "objects": [
        {"id": 60 + i, "kind": "Brep", "min": [i * 1000, 0, 0], "max": [i * 1000 + 100 + 50 * i, 10, 100 + 50 * i]} for i in range(8)]}
    if not ev.judge({"expect": {"trend": [{"value": "size_z", "from": [0, 0, None], "corr": [0.9, 1]}]}}, panes)[0]:
        bad("judge", "batch 33E: trend")
    roofed = {"running": "", "history": [], "objects": [
        {"id": 1, "kind": "Brep", "name": "walls", "min": [0, 0, 0], "max": [8000, 6000, 3000]},
        {"id": 2, "kind": "Brep", "name": "roof", "min": [-500, -500, 3000], "max": [8500, 6500, 5000],
         "face_list": [{"type": "plane", "normal": [0, -math.sin(math.radians(30)), math.cos(math.radians(30))], "box": {"min": [0, 0, 0], "max": [1, 1, 1]}}]}]}
    if not ev.judge({"expect": {"overhang": [{"over": {"name_matches": "roof"}, "under": {"name_matches": "walls"}, "depth": [490, 510]}],
                                "objects": [{"name_matches": "roof", "has_faces": [{"type": "plane", "pitch": [29.9, 30.1], "facing": "S"}]}]}}, roofed)[0]:
        bad("judge", "batch 33E: overhang / pitch")
    # Sun shading: a south window 1500 high (sill 900, head 2400), a shade 600 deep at 2400: 600*tan 70 = 1648 >= 1500.
    shade_wall = {"id": 1, "kind": "Brep", "closed": True, "min": [0, 0, 0], "max": [6000, 200, 3000],
                  "face_list": _box_faces([0, 0, 0], [6000, 200, 3000]) + _hole_faces([2000, 0, 900], [4000, 200, 2400], False)}
    shade = {"id": 2, "kind": "Brep", "name": "shade", "min": [1800, -600, 2400], "max": [4200, 0, 2500]}
    sh = {"running": "", "history": [], "objects": [shade_wall, shade]}
    spec = {"walls": {"openings_count": [1, None]}, "shade": {"name_matches": "shade"}, "facing": "S", "summer": 70, "winter": 30, "winter_max": 0.3}
    if not ev.judge({"expect": {"shading": [spec]}}, sh)[0]:
        bad("judge", "batch 33E: shading %s" % ev.judge({"expect": {"shading": [spec]}}, sh)[1])
    shade["min"][1] = -400
    if ev.judge({"expect": {"shading": [spec]}}, sh)[0]:
        bad("judge", "batch 33E: a shallow shade passed")
    # Seams: a block with a circular fillet (G1 only: a curvature jump) and one with a free-form blend (no jump counted).
    import evallib_arch as arch
    def block(kind):
        fl = [{"index": 0, "type": "plane", "normal": [0, -1, 0]}, {"index": 1, "type": kind, "radius": 400 if kind == "cylinder" else None},
              {"index": 2, "type": "plane", "normal": [1, 0, 0]}, {"index": 3, "type": "plane", "normal": [0, 0, 1]}]
        o = {"id": 1, "kind": "Brep", "closed": True, "face_list": fl}
        arch.seam_counts(o, [{"faces": [0, 1], "tangent": True}, {"faces": [1, 2], "tangent": True},
                             {"faces": [0, 3], "tangent": False}, {"faces": [3], "open": True}])
        return o
    fil, bl = block("cylinder"), block("freeform")
    if (fil["curvature_jumps"], bl["curvature_jumps"], fil["sharp_edges"], fil["naked_edges"], fil["smooth_edges"]) != (2, 0, 1, 1, 2):
        bad("judge", "batch 33E: seam counts %s / %s" % (fil, bl))
    if not ev.object_fails(fil, {"curvature_jumps": [0, 0]}) or ev.object_fails(bl, {"curvature_jumps": [0, 0], "naked_edges": 1}):
        bad("judge", "batch 33E: curvature_jumps as a requirement")
    # Spread and change: panels within x1.5; a tower turned 3 degrees a floor, then 5.
    pan = {"running": "", "history": [], "objects": [{"id": i, "kind": "Brep", "min": [0, 0, 0], "max": [1000 + 100 * i, 10, 1000]} for i in range(5)]}
    if not ev.judge({"expect": {"spread": [{"value": "size_x", "ratio": [1.3, 1.5], "count": 5}]}}, pan)[0] or \
            ev.judge({"expect": {"spread": [{"value": "size_x", "ratio": [1, 1.2]}]}}, pan)[0]:
        bad("judge", "batch 33E: spread")
    two = {"running": "", "history": [], "objects": [dict(turned(i, 3 * i), id=100 + i) for i in range(10)] +
           [dict(turned(i, 5 * i), id=200 + i, min=[99990, -10, 4000 * i], max=[100010, 10, 4000 * i + 300]) for i in range(10)]}
    ch = {"a": {"max_range": [[None, 1000], None, None]}, "b": {"min_range": [[1000, None], None, None]}, "value": "twist"}
    if not ev.judge({"expect": {"change": [dict(ch, ratio=[1.6, 1.7], a_value=[26.9, 27.1])]}}, two)[0] or \
            ev.judge({"expect": {"change": [dict(ch, ratio=[0.9, 1.1])]}}, two)[0]:
        bad("judge", "batch 33E: change %s" % ev.judge({"expect": {"change": [dict(ch, ratio=[1.6, 1.7])]}}, two)[1])


# ------------------------------------------------------------------------------------- batch 34F: surface quality
QUALITY_SUB_KEYS = {
    "continuity": {"G2", "G1", "G0", "gap", "open"},
    "curvature": {"shape", "gaussian_sign", "radius_min", "radius_max", "sign_changes", "convex", "concave", "saddle", "single_curved", "flat"},
    "fairness": {"inflections", "variation", "most_in_one_section", "sections"},
    "wall": {"min", "max", "mean"},
    "draft": {"min", "direction"},
}
QUALITY_SPEC_KEYS = {
    "panels": {"of", "count", "side", "warp", "corners", "types", "type_tol", "label"},
    "groove": {"of", "axis", "width", "depth", "at", "count", "tol", "label"},
    "symmetry": {"of", "plane", "deviation", "label"},
    "graph": {"node", "nodes", "value", "port", "items", "model", "errors_ok", "label"},
}


def check_quality_req(tid, where, key, v):
    """Batch 34F: an object requirement's surface-quality key (evallib_quality.py)."""
    if key in QUALITY_SUB_KEYS:
        if not isinstance(v, dict) or not v or set(v) - QUALITY_SUB_KEYS[key]:
            bad(tid, "%s: a dict of %s" % (where, sorted(QUALITY_SUB_KEYS[key])))
            return
        for k, x in v.items():
            if k in ("shape", "gaussian_sign"):
                if not (isinstance(x, str) or (isinstance(x, list) and all(isinstance(y, str) for y in x))):
                    bad(tid, "%s.%s: a word or a list of words" % (where, k))
            elif k == "direction":
                check_vec(tid, where + ".direction", x)
            else:
                check_range(tid, "%s.%s" % (where, k), x)
    elif key == "face_groups":
        if not isinstance(v, dict) or not v:
            bad(tid, "%s: {group name: count}" % where)
        for name, x in (v.items() if isinstance(v, dict) else []):
            check_range(tid, "%s.%s" % (where, name), x)
    else:  # extraordinary, genus
        check_range(tid, where, v)


def check_quality_expect(tid, key, specs):
    """Batch 34F: panels, groove, symmetry, graph checks (evallib_quality.py)."""
    if not isinstance(specs, list) or not specs:
        bad(tid, "expect.%s is not a list of checks" % key)
        return
    for i, sp in enumerate(specs):
        w = "expect.%s[%d]" % (key, i)
        if not isinstance(sp, dict) or set(sp) - QUALITY_SPEC_KEYS[key]:
            bad(tid, "%s: unknown keys %s" % (w, sorted(set(sp) - QUALITY_SPEC_KEYS[key]) if isinstance(sp, dict) else sp))
            continue
        for r in ("of", "model"):
            if r in sp:
                if not isinstance(sp[r], dict):
                    bad(tid, "%s.%s is not a requirement" % (w, r))
                for a in sp.get(r, {}) if isinstance(sp[r], dict) else []:
                    if a not in REQ_KEYS:
                        bad(tid, "%s.%s: unknown key %r" % (w, r, a))
        for r in ("count", "side", "warp", "corners", "types", "width", "depth", "at", "deviation", "value", "items", "nodes"):
            if r in sp:
                check_range(tid, "%s.%s" % (w, r), sp[r])
        if key == "groove" and sp.get("axis", "z") not in ("x", "y", "z"):
            bad(tid, "%s.axis is x, y or z" % w)
        if key == "symmetry" and sp.get("plane", "x") not in ("x", "y", "z"):
            bad(tid, "%s.plane is x, y or z" % w)
        if key == "graph" and not ("node" in sp or "nodes" in sp):
            bad(tid, "%s wants node (a name or kind) or nodes (a count)" % w)
        if key == "groove" and not ("width" in sp or "depth" in sp):
            bad(tid, "%s wants width and/or depth" % w)


def check_judge_quality():
    """Batch 34F: each new condition passes a made-up model that meets it and fails one that does not."""
    import evallib_arch as arch
    import evallib_quality as q
    # Seams from list_edges' continuity: a G2-cornered block (G2 seams) and a circular fillet (G1: a curvature jump).
    def block(levels):
        o = {"id": 1, "kind": "Brep", "closed": True, "face_list": [{"index": i, "type": "plane"} for i in range(4)]}
        arch.seam_counts(o, [{"faces": [0, 1], "tangent": lv != "G0", "continuity": lv} for lv in levels] + [{"faces": [3], "open": True}])
        return o
    g2, g1 = block(["G2", "G2", "G0"]), block(["G1", "G2", "G0"])
    if (g2["g2_seams"], g2["g1_seams"], g2["g0_seams"], g2["curvature_jumps"], g1["curvature_jumps"]) != (2, 0, 1, 0, 1):
        bad("judge", "batch 34F: seam levels from continuity %s / %s" % (g2, g1))
    if ev.object_fails(g2, {"g1_seams": [0, 0], "g2_seams": [2, None]}) or not ev.object_fails(g1, {"curvature_jumps": [0, 0]}):
        bad("judge", "batch 34F: g1_seams / g2_seams / curvature_jumps as requirements")
    # Edges read before batch 34A (no continuity): curvature_jumps still guessed from the face types.
    old = {"id": 2, "kind": "Brep", "face_list": [{"index": 0, "type": "plane"}, {"index": 1, "type": "cylinder", "radius": 400}]}
    arch.seam_counts(old, [{"faces": [0, 1], "tangent": True}])
    if old.get("curvature_jumps") != 1 or "g2_seams" in old:
        bad("judge", "batch 34F: old edges without continuity %s" % old)
    # Object numbers from check: curvature, fairness, wall, draft, continuity; SubD face groups, extraordinary points, genus.
    o = {"id": 3, "kind": "Brep", "closed": True, "vertices": 8, "edges": 16, "faces": 8,
         "curvature": {"shape": "saddle", "gaussian_sign": "negative", "radius_min": 12000.0, "saddle": 1.0, "convex": 0.0},
         "fairness": {"inflections": 3, "variation": 0.5, "most_in_one_section": 1},
         "wall": {"min": 248.0, "max": 262.0, "mean": 251.0}, "draft": {"0,0,1": {"min": 4.3, "max": 90.0}},
         "continuity": {"G2": 4, "G1": 0, "G0": 8, "gap": 0, "open": 0},
         "face_groups": {"roof": 9}, "extraordinary_vertices": {"count": 8}}
    good = {"curvature": {"shape": "saddle", "gaussian_sign": ["negative"], "radius_min": [10000, None], "saddle": [0.9, 1]},
            "fairness": {"most_in_one_section": [0, 2], "variation": [None, 1]}, "wall": {"min": [240, 260], "mean": [245, 255]},
            "draft": {"min": [4, 5]}, "continuity": {"G1": [0, 0], "gap": 0}, "face_groups": {"roof": [9, None]}, "extraordinary": [8, 8],
            "genus": 1}
    if ev.object_fails(o, good):
        bad("judge", "batch 34F: surface numbers failed a model that meets them: %s" % ev.object_fails(o, good))
    for wrong in ({"curvature": {"radius_min": [15000, None]}}, {"curvature": {"shape": "convex"}}, {"fairness": {"inflections": [0, 2]}},
                  {"wall": {"max": [None, 255]}}, {"draft": {"min": [5, None]}}, {"draft": {"min": [0, 90], "direction": [1, 0, 0]}},
                  {"continuity": {"G0": [0, 0]}}, {"face_groups": {"walls": [1, None]}}, {"extraordinary": [9, None]}, {"genus": 0}):
        if not ev.object_fails(o, wrong):
            bad("judge", "batch 34F: %s passed" % wrong)
    if not ev.object_fails({"id": 4, "kind": "Brep"}, {"wall": {"min": [0, None]}}):
        bad("judge", "batch 34F: an unmeasured wall passed")
    # Faces: a free-form face's curvature shape and smallest radius, a variable fillet's ends in either order.
    face_obj = {"id": 5, "kind": "Brep", "face_list": [
        {"index": 0, "type": "freeform", "curvature": {"shape": "saddle", "gaussian_sign": "negative", "radius_min": 48000}},
        {"index": 1, "type": "fillet", "radius_start": 496.3, "radius_end": 103.7}]}
    if ev.object_fails(face_obj, {"has_faces": [{"shape": "saddle", "gaussian_sign": "negative", "radius_min": [40000, None]},
                                                {"radius_ends": [[95, 115], [480, 505]]}]}) or \
            not ev.object_fails(face_obj, {"has_faces": [{"shape": "convex"}]}) or \
            not ev.object_fails(face_obj, {"has_faces": [{"radius_ends": [[95, 115], [600, 700]]}]}):
        bad("judge", "batch 34F: face curvature / radius_ends")
    # Panels: four flat quads and one warped quad, their sides and types.
    def quad(i, lift):
        p = [[i * 2000, 0, 0], [i * 2000 + 1800, 0, 0], [i * 2000 + 1800, 1800, lift], [i * 2000, 1800, 0]]
        edges = [{"start": p[k], "end": p[(k + 1) % 4], "length": q._dist(p[k], p[(k + 1) % 4]), "open": True} for k in range(4)]
        return {"id": 10 + i, "kind": "Brep", "min": [i * 2000, 0, 0], "max": [i * 2000 + 1800, 1800, lift], "panel": q.panel_shape(edges)}
    flat = {"running": "", "history": [], "objects": [quad(i, 0) for i in range(4)]}
    spec = {"of": {"kind": "Brep"}, "count": 4, "corners": 4, "side": [1700, 1900], "warp": [0, 0.5], "types": 1}
    if not ev.judge({"expect": {"panels": [spec]}}, flat)[0]:
        bad("judge", "batch 34F: flat panels %s" % ev.judge({"expect": {"panels": [spec]}}, flat)[1])
    warped = {"running": "", "history": [], "objects": [quad(i, 0) for i in range(3)] + [quad(3, 40)]}
    w = warped["objects"][3]["panel"]["warp"]
    if abs(w - 10) > 0.5 or ev.judge({"expect": {"panels": [spec]}}, warped)[0]:
        bad("judge", "batch 34F: a warped panel (warp %s, 10 wanted) passed as flat" % w)
    # A groove round a block: walls at z 585 (looking up) and 615 (looking down), the floor 15 in from the sides.
    blk = {"id": 20, "kind": "Brep", "closed": True, "min": [0, 0, 0], "max": [4000, 2400, 1200], "face_list": [
        {"type": "plane", "normal": [0, 0, 1], "box": {"min": [5, 5, 585], "max": [3995, 2395, 585]}},
        {"type": "plane", "normal": [0, 0, -1], "box": {"min": [5, 5, 615], "max": [3995, 2395, 615]}},
        {"type": "freeform", "normal": [0, 1, 0], "box": {"min": [15, 15, 585], "max": [3985, 2385, 615]}},
        {"type": "plane", "normal": [0, 0, 1], "box": {"min": [0, 0, 1200], "max": [4000, 2400, 1200]}}]}
    gr = {"running": "", "history": [], "objects": [blk]}
    if not ev.judge({"expect": {"groove": [{"axis": "z", "width": [29, 31], "depth": [14, 16], "at": [590, 610], "count": 1}]}}, gr)[0] or \
            ev.judge({"expect": {"groove": [{"axis": "z", "width": [19, 21]}]}}, gr)[0]:
        bad("judge", "batch 34F: groove %s" % q.grooves_of(blk))
    # Symmetry measured when the model was read; the node graph: a slider's value and an output matching the model.
    sym = {"of": {"kind": "SubD"}, "plane": "x", "deviation": [0, 5]}
    snap = {"running": "", "history": [], "objects": [{"id": 1, "kind": "SubD", "min": [0, 0, 0], "max": [1, 1, 1]}],
            "symmetry": {q.symmetry_key(sym): {"deviation": 0.003, "ids": [1]}}}
    if not ev.judge({"expect": {"symmetry": [sym]}}, snap)[0] or ev.judge({"expect": {"symmetry": [dict(sym, plane="y")]}}, snap)[0]:
        bad("judge", "batch 34F: symmetry")
    graph = q.graph_rows({"nodes": [{"id": 5, "kind": "slider", "props": {"name": "max_size"}, "outputs": {"Value": ["900"]}},
                                    {"id": 20, "kind": "sf.center_box", "props": {"name": "panels"}, "outputs": {"Box": ["b"] * 1000},
                                     "outputs_count": {"Box": 1200}}]})
    model = {"running": "", "history": [], "graph": graph, "objects": [{"id": i, "kind": "Brep", "min": [0, 0, 0], "max": [1, 1, 1]} for i in range(1200)]}
    if not ev.judge({"expect": {"graph": [{"node": "max_size", "value": [899, 901]}, {"node": "panels", "port": "Box", "items": 1200, "model": {"kind": "Brep"}},
                                          {"nodes": [2, 2]}]}}, model)[0]:
        bad("judge", "batch 34F: graph %s" % graph)
    for wrong in ({"node": "max_size", "value": [1000, None]}, {"node": "panels", "port": "Box", "model": {"kind": "SubD"}}, {"node": "min_size"}):
        if ev.judge({"expect": {"graph": [wrong]}}, model)[0]:
            bad("judge", "batch 34F: graph %s passed" % wrong)
    # check.py: the four aspects of batch 34 told apart, the new tasks from the earlier ones.
    import check
    if [check.focus_of({"id": x}) for x in ("a_fluid_07_x", "a_facade_04_panels", "a_org_1", "a_param_2", "a_space_1")] != \
            ["fluid", "hard", "organic", "parametric", None] or not check.is_new34({"source": "new (batch 34F: ...)"}):
        bad("judge", "batch 34F: check.py's aspects")


CHANGE_SPEC_KEYS = {"semantics": {"path", "range", "is", "has", "label"}, "unchanged": {"path", "tol", "rel", "except", "label", "same_rows"},
                    "changed": {"path", "by", "ratio", "to", "label"}}


def check_change_expect(tid, key, specs):
    """Card 35D: semantics / unchanged / changed, each a list of {path, ...} on the building reading."""
    if not isinstance(specs, list) or not specs:
        bad(tid, "expect.%s is not a list of checks" % key)
        return
    for i, sp in enumerate(specs):
        w = "expect.%s[%d]" % (key, i)
        if not isinstance(sp, dict) or set(sp) - CHANGE_SPEC_KEYS[key] or not isinstance(sp.get("path"), str):
            bad(tid, "%s: wants path and %s" % (w, sorted(CHANGE_SPEC_KEYS[key] - {"path"})))
            continue
        try:
            ch._parse(sp["path"])
        except ValueError as e:
            bad(tid, "%s: %s" % (w, e))
        for a in ("range", "by", "ratio", "to"):
            if a in sp:
                check_range(tid, "%s.%s" % (w, a), sp[a])
        for a in ("tol", "rel"):
            if a in sp and not (is_num(sp[a]) and sp[a] >= 0):
                bad(tid, "%s.%s is not a number >= 0" % (w, a))
        if key == "semantics" and len(set(sp) & {"range", "is", "has"}) != 1:
            bad(tid, "%s: give one of range, is, has" % w)
        if key == "changed" and not set(sp) & {"by", "ratio", "to"}:
            bad(tid, "%s: give by, ratio and/or to" % w)
        if "except" in sp and not (isinstance(sp["except"], list) and all(isinstance(x, str) for x in sp["except"])):
            bad(tid, "%s.except is a list of names" % w)


def check_judge_change():
    """Card 35D: a made-up building read after the setup and after a change; the right change passes, wrong ones fail."""
    def bld(living, bed, wwr_n, doors, storey=3300, roof="gable"):
        return {"summary": {"rooms": 2, "doors": doors, "unreached": 0},
                "rooms": [{"name": "Room Living", "area_m2": living, "depth": 1}, {"name": "Room Bed", "area_m2": bed, "depth": 2}],
                "facades": [{"side": "N", "wwr": wwr_n}, {"side": "S", "wwr": 0.3}],
                "levels": [{"name": "Level 1", "z": 0, "height": storey}, {"name": "Level 2", "z": storey, "height": storey}],
                "objects": [{"id": 7, "name": "Roof 1", "kind": "roof", "params": {"type": roof, "pitch": 30}, "facts": {}},
                            {"id": 8, "name": "Door 1", "kind": "door", "params": {"width": 900}, "facts": {}},
                            {"id": 9, "name": "Door 2", "kind": "door", "params": {"width": 1000}, "facts": {}}]}
    before = bld(24.0, 14.0, 0.4, 2)
    task = {"expect": {"semantics": [{"path": "rooms[Living].area_m2", "range": [29.5, 30.5]}, {"path": "facades[N].wwr", "range": [0.23, 0.27]},
                                     {"path": "objects[kind=roof].params.type", "is": "hip"}, {"path": "rooms#", "range": [2, 2]},
                                     {"path": "objects[kind=door]#", "range": [2, 2]}],
                       "unchanged": [{"path": "rooms[*].area_m2", "except": ["Living"], "tol": 0.05}, {"path": "facades[S].wwr", "tol": 0.005},
                                     {"path": "objects[kind=roof].params.pitch"}, {"path": "summary.doors"}],
                       "changed": [{"path": "levels[Level 2].z", "by": [300, 300]}, {"path": "rooms[Living].area_m2", "ratio": [1.2, 1.3]}]}}
    snap = {"running": "", "history": [], "objects": [], "before": before, "after": bld(30.0, 14.02, 0.25, 2, 3600, "hip")}
    ok, items = ev.judge(task, snap)
    if not ok:
        bad("judge", "card 35D: the right change failed: %s" % [i for i in items if not i[1]])
    for wrong, why in ((bld(30.0, 12.0, 0.25, 2, 3600, "hip"), "the bedroom shrank"), (bld(30.0, 14.0, 0.4, 2, 3600, "hip"), "the north wwr kept"),
                       (bld(30.0, 14.0, 0.25, 3, 3600, "hip"), "a door more"), (bld(30.0, 14.0, 0.25, 2, 3300, "hip"), "the storey kept"),
                       (bld(30.0, 14.0, 0.25, 2, 3600, "gable"), "still a gable"), (bld(24.0, 14.0, 0.25, 2, 3600, "hip"), "living not changed")):
        if ev.judge(task, dict(snap, after=wrong))[0]:
            bad("judge", "card 35D: a wrong change passed (%s)" % why)
    no_before = dict(snap)
    no_before.pop("before")
    if ev.judge(task, no_before)[0]:
        bad("judge", "card 35D: judged without the reading after the setup")
    gone = dict(snap["after"], rooms=snap["after"]["rooms"][:1])
    if ev.judge({"expect": {"unchanged": [{"path": "rooms[*].area_m2", "except": ["Living"]}]}}, dict(snap, after=gone))[0]:
        bad("judge", "card 35D: a room gone was not seen")
    if [v for _, v in ch.resolve("rooms[*].area_m2", before)[0]] != [24.0, 14.0] or ch.resolve("rooms#", before)[0] != [("", 2)] \
            or ch.resolve("objects[kind=door].params.width", before)[0] != [("Door 1", 900), ("Door 2", 1000)] \
            or ch.resolve("rooms[Room Bed].depth", before)[0] != [("Room Bed", 2)]:
        bad("judge", "card 35D: paths %s" % ch.resolve("rooms[*].area_m2", before)[0])
    import check
    if check.change_aspect({"id": "a_chg_01_x", "aspect": "space"}) != "space" or check.change_aspect({"id": "a_space_01", "aspect": "x"}):
        bad("judge", "card 35D: check.py's change aspects")


# ---------------------------------------------------------------------------------------------- card 35L-D: image tasks
IMAGE_KEYS = {"from", "view", "camera", "known", "original", "points", "file"}
PLAN_SPEC_KEYS = {"masses", "also", "levels", "before_build"}
MODEL_SPEC_KEYS = {"known_tol", "proportions_tol", "masses", "holes", "openings", "symmetry", "deviation", "rotations"}
CHANGE_KEYS = {"prompt", "reference", "wrong", "expect"}


def check_image_expect(tid, key, v):
    if not isinstance(v, dict):
        bad(tid, "expect.%s is an object" % key)
        return
    if key == "plan":
        if set(v) - PLAN_SPEC_KEYS:
            bad(tid, "expect.plan: unknown keys %s" % sorted(set(v) - PLAN_SPEC_KEYS))
        for i, slot in enumerate(v.get("masses", [])):
            if set(slot) - {"label", "methods"} or not slot.get("methods") or set(slot["methods"]) - set(im.METHODS):
                bad(tid, "expect.plan.masses[%d]: label and methods (of %s)" % (i, sorted(im.METHODS)))
        if set(v.get("also", [])) - set(im.METHODS) or set(v.get("levels", [])) - set(im.LEVELS):
            bad(tid, "expect.plan: also / levels")
    else:
        if set(v) - MODEL_SPEC_KEYS:
            bad(tid, "expect.image_model: unknown keys %s" % sorted(set(v) - MODEL_SPEC_KEYS))
        for k in ("masses", "holes", "openings"):
            if k in v:
                check_range(tid, "expect.image_model." + k, v[k])
        if "deviation" in v and not (set(v["deviation"]) <= {"mean", "p90"} and all(is_num(x) and 0 < x < 1 for x in v["deviation"].values())):
            bad(tid, "expect.image_model.deviation: mean and p90, fractions of the known size")


def check_image_task(tid, t):
    img = t.get("image")
    if t.get("category") != "image" or not isinstance(img, dict):
        bad(tid, "an image task is in category image and has an image")
        return
    if set(img) - IMAGE_KEYS:
        bad(tid, "image: unknown keys %s" % sorted(set(img) - IMAGE_KEYS))
    k = img.get("known") or {}
    if k.get("axis") not in ("x", "y", "z") or not is_num(k.get("value")) or not k.get("what"):
        bad(tid, "image.known: what, axis (x, y or z), value")
    if "{IMAGES}/%s.png" % tid not in t.get("prompt", ""):
        bad(tid, "the prompt names its image as {IMAGES}/%s.png" % tid)
    for key in ("file", "points"):
        if key not in img or not os.path.exists(os.path.join(ev.IMAGES, img[key])):
            bad(tid, "image.%s missing (tools/eval/image_tasks.py --render %s)" % (key, tid))
    if img.get("file") and os.path.exists(os.path.join(ev.IMAGES, img["file"])):
        with open(os.path.join(ev.IMAGES, img["file"]), "rb") as f:
            head = f.read(24)
        if head[:8] != b"\x89PNG\r\n\x1a\n" or int.from_bytes(head[16:20], "big") > 800:
            bad(tid, "image.file is not a PNG at most 800 wide")
    if not isinstance(img.get("camera"), dict) or not {"eye", "target"} <= set(img.get("camera", {})):
        bad(tid, "image.camera (eye, target) missing")
    if not isinstance(img.get("original"), dict) or "size" not in img.get("original", {}):
        bad(tid, "image.original missing")
    if not (t.get("reference") and isinstance(t["reference"][0], dict) and t["reference"][0].get("tool") == "plan"):
        bad(tid, "the reference build starts with its layered plan")
    if not {"plan", "image_model"} <= set(t.get("expect", {})):
        bad(tid, "an image task judges the plan and the model")
    ch_ = t.get("change")
    if ch_ is not None:
        if set(ch_) - CHANGE_KEYS or not isinstance(ch_.get("prompt"), str) or not ch_.get("reference"):
            bad(tid, "change: prompt, reference, optionally wrong and expect")
            return
        for key in ("reference", "wrong"):
            if key in ch_:
                check_steps(tid, "change." + key, ch_[key])
        exp = ch_.get("expect", {})
        for k, v in exp.items():
            if k not in ev.CHANGE_EXPECT_KEYS:
                bad(tid, "change.expect: unknown key %r" % k)
            else:
                check_change_expect(tid, k, v)
        if not exp.get("unchanged") or not (exp.get("changed") or exp.get("semantics")):
            bad(tid, "change.expect: what must stay (unchanged) and what must change (changed or semantics)")


def check_judge_image():
    """Card 35L-D: a made-up plan record and model judged; the right ones pass, wrong ones fail."""
    def step(n, level, what, commands=(), calls=0, name=""):
        return {"number": n, "level": level, "what": what, "name": name, "commands": list(commands), "calls": calls}
    good_plan = {"kind": "plan", "objects_before": 0, "mode": "dry_run",
                 "steps": [step(1, "relations", "a post with three balls"), step(2, "masses", "revolve the post profile", ["Revolve"], 2, "post"),
                           step(3, "masses", "three balls", ["Sphere", "ArrayPolar"], 2, "balls"), step(4, "details", "fillet the foot", ["FilletEdge"], 1),
                           step(5, "commands", "the commands")]}
    if im.step_methods(good_plan["steps"][1]) != {"revolve"} or "array" not in im.step_methods(good_plan["steps"][2]) \
            or not im.is_fillet(good_plan["steps"][3]) or im.is_fillet(good_plan["steps"][1]):
        bad("judge", "card 35L-D: forming methods told from steps")

    def obj(i, lo, hi, kind="Brep", genus=0, openings=0):
        return {"id": i, "kind": kind, "min": lo, "max": hi, "size": [b - a for a, b in zip(lo, hi)], "closed": True, "volume": 1.0,
                "topology": {"genus": genus, "openings": openings}}
    objs = [obj(1, [-20, -20, 0], [20, 20, 300], genus=1), obj(2, [20, -10, 200], [40, 10, 220])]
    task = {"id": "im_x", "image": {"known": {"what": "height", "axis": "z", "value": 300}, "original": {"size": [60, 40, 300]}},
            "expect": {"plan": {"masses": [{"label": "post", "methods": ["revolve", "loft"]}, {"label": "balls", "methods": ["primitive", "subd"]}], "also": ["array"]},
                       "image_model": {"masses": [2, 2], "holes": [1, 1], "deviation": {"mean": 0.02, "p90": 0.05}}}}
    snap = {"running": "", "history": [], "objects": objs, "logic": [good_plan, {"kind": "proportions", "objects": 2}],
            "image": {"deviation": {"mean": 1.0, "p90": 3.0, "max": 9.0, "rotation": 0, "scale": 1}}}
    ok, items = ev.judge(task, snap)
    if not ok:
        bad("judge", "card 35L-D: the right image model failed: %s" % [i for i in items if not i[1]])
    late = dict(good_plan, objects_before=2)
    early_fillet = dict(good_plan, steps=[good_plan["steps"][0], step(2, "masses", "fillet the post", ["FilletEdge"])] + good_plan["steps"][1:])
    back = dict(good_plan, steps=good_plan["steps"][:3] + [step(4, "relations", "oops")] + good_plan["steps"][3:])
    wrong_method = dict(good_plan, steps=[good_plan["steps"][0], step(2, "masses", "extrude a square post", ["ExtrudeCrv"])] + good_plan["steps"][2:])
    no_details = dict(good_plan, steps=[s for s in good_plan["steps"] if s["level"] != "details"])
    for logic, why in (([late], "plan after the build"), ([early_fillet], "fillet before the masses"), ([back], "level going back"),
                       ([wrong_method], "wrong forming method"), ([no_details], "no details level"), ([], "no plan")):
        if ev.judge(task, dict(snap, logic=logic))[0]:
            bad("judge", "card 35L-D: a wrong plan passed (%s)" % why)
    for model, why in (([obj(1, [-20, -20, 0], [20, 20, 300]), objs[1]], "no hole"), ([objs[0]], "a mass missing"),
                       ([obj(1, [-20, -20, 0], [20, 20, 240], genus=1), obj(2, [20, -10, 200], [40, 10, 220])], "the known height off"),
                       ([obj(1, [-50, -20, 0], [50, 20, 300], genus=1), objs[1]], "too wide")):
        if ev.judge(task, dict(snap, objects=model))[0]:
            bad("judge", "card 35L-D: a wrong model passed (%s)" % why)
    if ev.judge(task, dict(snap, image={"deviation": {"mean": 20.0, "p90": 40.0}}))[0]:
        bad("judge", "card 35L-D: a far deviation passed")
    # The change step on shape readings: one more leg, same height.
    before = {"running": "", "objects": objs}
    after = {"running": "", "objects": objs + [obj(3, [-40, -10, 200], [-20, 10, 220])]}
    ctask = {"change": {"expect": {"changed": [{"path": "whole.count", "by": [1, 1]}], "unchanged": [{"path": "whole.size.z", "rel": 0.01}, {"path": "holes"}]}}}
    if not ev.image_change_judge(ctask, before, after)[0]:
        bad("judge", "card 35L-D: the right change failed: %s" % ev.image_change_judge(ctask, before, after)[1])
    taller = {"running": "", "objects": objs[:1] + [obj(3, [-40, -10, 200], [-20, 10, 220]), obj(4, [0, 0, 0], [1, 1, 400])]}
    if ev.image_change_judge(ctask, before, before)[0] or ev.image_change_judge(ctask, before, taller)[0]:
        bad("judge", "card 35L-D: a wrong change passed")
    if ev.shape_reading({"objects": objs})["holes"] != 1 or ev.shape_reading({"objects": objs})["whole"]["size"]["z"] != 300:
        bad("judge", "card 35L-D: the shape reading")
    pts, s = im.place_points({"box": {"min": [0, 0, 0], "max": [10, 10, 10], "size": [10, 10, 10]}, "points": [[10, 5, 5]]},
                             {"size": [20, 20, 20], "center": [0, 0, 0]}, "z", 90)
    if abs(s - 2) > 1e-9 or max(abs(a - b) for a, b in zip(pts[0], [0, 10, 0])) > 1e-9:
        bad("judge", "card 35L-D: placing the original's points %s" % pts)
    import check
    if check.image_row({"id": "im_1", "image": {}, "category": "image"}, True, {"calls": 9}, {"passed": False, "ai": {"calls": 2}}) is None:
        bad("judge", "card 35L-D: check.py's image table")


def check_judge_sdf():
    """Card 37C: an SDF object and its NURBS copy, judged by parts and deviation (as measured when the model is read)."""
    sdf = {"id": 1, "kind": "SDF", "min": [-10, -10, -10], "max": [10, 10, 10], "size": [20, 20, 20], "closed": True,
           "volume": 4180.0, "sdf_field": {"parts": 2, "mesh_deviation": 0.01}}
    nurbs = {"id": 2, "kind": "Brep", "min": [-10, -10, -10], "max": [10, 10, 10], "size": [20, 20, 20], "closed": True,
             "volume": 4185.0, "sdf_deviation": 0.04, "sdf_deviation_mean": 0.01}
    task = {"id": "sdf_x", "expect": {"objects": [{"kind": "SDF", "sdf_parts": [2, 3], "count": 1},
                                                  {"kind": "Brep", "closed": True, "sdf_deviation": [None, 0.2], "count": 1}]}}
    ok, items = ev.judge(task, {"running": "", "history": [], "objects": [sdf, nurbs]})
    if not ok:
        bad("judge", "card 37C: the right SDF model failed: %s" % [i for i in items if not i[1]])
    for wrong in (dict(nurbs, sdf_deviation=0.9), {k: v for k, v in nurbs.items() if k != "sdf_deviation"}):
        if ev.judge(task, {"running": "", "history": [], "objects": [sdf, wrong]})[0]:
            bad("judge", "card 37C: a NURBS copy far from the SDF (or not measured) passed")
    if ev.judge(task, {"running": "", "history": [], "objects": [dict(sdf, sdf_field={"parts": 1}), nurbs]})[0]:
        bad("judge", "card 37C: an SDF object with too few parts passed")


def main():
    tasks, cats = check_library()
    check_judge()
    check_judge_arch()  # batch 33E
    check_judge_quality()  # batch 34F
    check_judge_change()  # card 35D
    check_judge_image()  # card 35L-D
    check_judge_sdf()  # card 37C
    for f in failures:
        print("FAIL " + f)
    print("%d tasks: %s" % (len(tasks), ", ".join("%s %d" % (c, n) for c, n in sorted(cats.items()))))
    print("ok" if not failures else "%d problems" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
