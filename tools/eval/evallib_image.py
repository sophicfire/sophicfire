# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 35L-D (docs/commands/ai_modeling_logic.md): image tasks. Build from a reference image, then change it.

The image is one of DNURBS's own models (a reference build of the library) rendered from a fixed camera with DNURBS's
own screenshot (tools/eval/image_tasks.py --render); the original model is the answer. The AI is given the image and
one known dimension; it must first submit a layered plan (plan with steps by level: relations, masses, details,
commands) and then build. Some tasks then give one sentence that changes something structural.

Task keys:
- `image`: {"file", "from" (the task whose reference build is the original), "view", "camera" {eye, target, lens},
  "known" {"what", "axis", "value"}, "original" {"size", "masses", "holes", "openings"}, "points" (a file next to the
  image: points spread over the original's surfaces, its box)}.
- `change`: {"prompt", "reference", "wrong", "expect"}: the change step, judged against the model as built
  (`semantics` / `unchanged` / `changed` of card 35D on the shape reading below).

Expect keys:
- `plan`: {"masses": [{"label", "methods"}], "also": [methods], "levels": [...], "before_build": true}: the layered
  plans the window kept (control channel `logic`, read when the model is read): one given before the model had objects;
  the levels present (default all four; commands: a commands step, or steps with calls; card 37D: a step that says
  "none" keeps its level and is never out of order) and in order; fillets and other
  details after the last mass; each listed mass's forming method among the accepted ones (a distinct masses step each),
  and every masses step's method among the accepted ones. Methods are told from the step's `what` and its commands.
- `image_model`: {"known_tol", "proportions_tol", "masses", "holes", "openings", "symmetry" {"plane", "max"},
  "deviation" {"mean", "p90"}, "rotations"}: the model's size along the known axis, its box's proportions against the
  original's, the solid count, holes through and openings (get_object's topology), symmetry (the model against its own
  mirror) and the deviation from the original placed on it (scaled to its size on the known axis, centred, turned about
  Z in `rotations` steps; the best turn). Lengths are fractions of the known dimension.
- Checks against the image (view_proportions, overlay) are recorded per level as an item that always passes.

Shape reading (for the change step's paths): whole.{count, size.x/y/z, volume, area}, kinds.<brep|subd|mesh>.{count,
volume, area}, holes, openings, round_up (upright round faces of polysurfaces: legs, posts), objects[...] rows.
"""
import json
import math
import os
import re

import evallib as ev

IMAGES = os.path.join(ev.REPO, "data", "mcp", "eval", "images")
IMAGE_EXPECT_KEYS = {"plan", "image_model"}
LEVELS = ("relations", "masses", "details", "commands")
SOLIDISH = ("brep", "extrusion", "subd", "mesh", "surface", "planesurface", "nurbssurface", "revsurface", "sumsurface")

# Forming methods, told from a step's commands (lower case, first word) and the words of its `what`.
METHODS = {
    "revolve": ({"revolve", "railrevolve"}, ("revolv", "lathe", "spun", "turned about the")),
    "loft": ({"loft", "intent envelope"}, ("loft",)),
    "sweep": ({"sweep1", "sweep2", "pipe"}, ("sweep", "pipe", "piped")),
    "extrude": ({"extrudecrv", "extrudesrf", "extrude", "extrudecrvtapered", "slab"}, ("extru",)),
    "primitive": ({"box", "sphere", "cylinder", "cone", "torus", "ellipsoid", "truncatedcone"},
                  ("box", "sphere", "cylinder", "cone", "torus", "ball", "disc", "disk", "block")),
    "subd": ({"extrudesubd", "tosubd", "intent subd_from_blocks", "intent thicken", "intent bridge"},
             ("subd", "cage", "grow", "grown")),
    "cut": ({"booleandifference", "booleansplit", "split", "trim", "intent hole", "intent pocket"},
            ("boolean", "cut", "subtract", "carve", "notch", "difference")),
    "array": ({"arraypolar", "array", "arraycrv", "arraylinear", "nodes"}, ("array", "repeat", "copies", "copied", "polar")),
    "network": ({"networksrf", "edgesrf"}, ("network",)),
}
FILLET_CMDS = {"filletedge", "chamferedge", "blendedge", "intent fillet", "intent chamfer", "filletsrf", "bevel"}
FILLET_WORDS = ("fillet", "chamfer", "round the", "round its", "round each", "rounded", "bevel", "soften the edge")


def needs(task):
    return bool(task.get("image"))


# ------------------------------------------------------------------------------------------------ reading the model
def _solid_objs(objs):
    return [o for o in objs if (o.get("kind") or "").lower() in SOLIDISH and not o.get("hidden") and o.get("min")]


def _box(objs):
    b = ev.union_box(objs)
    if b is None:
        return None
    return {"min": b["min"], "max": b["max"], "size": b["size"], "center": [(a + c) / 2 for a, c in zip(b["min"], b["max"])]}


def topology_of(o):
    t = o.get("topology") if isinstance(o.get("topology"), dict) else None
    if t is None:
        return None, None
    g = t.get("genus")
    b = t.get("openings")
    return (g if ev._num(g) else None), (b if ev._num(b) else None)


def round_up(o):
    """Upright round features (cylinder / cone faces about Z) of a polysurface: legs, posts, a hub."""
    n = 0
    for f in ev.features(o) or []:
        ax = f.get("axis")
        if f.get("type") in ("cylinder", "cone") and isinstance(ax, list) and len(ax) == 3 and abs(abs(ax[2]) - 1) < 1e-3:
            n += 1
    return n


def shape_reading(snap):
    """The model as the change step's paths read it (see the module's doc); made from a snapshot, no DNURBS needed."""
    objs = _solid_objs(snap.get("objects", []))
    box = _box(objs)
    kinds, rows = {}, []
    holes = openings = rup = 0
    for o in objs:
        k = (o.get("kind") or "").lower()
        k = "brep" if k in ("extrusion", "surface", "planesurface", "nurbssurface", "revsurface", "sumsurface") else k
        d = kinds.setdefault(k, {"count": 0, "volume": 0.0, "area": 0.0})
        d["count"] += 1
        d["volume"] += o.get("volume") or 0.0
        d["area"] += o.get("area") or 0.0
        g, b = topology_of(o)
        holes += g or 0
        openings += b or 0
        r = round_up(o)
        rup += r
        size = o.get("size") or [0, 0, 0]
        rows.append({"id": o["id"], "name": o.get("name") or "", "kind": k, "volume": o.get("volume"), "area": o.get("area"),
                     "size": {"x": size[0], "y": size[1], "z": size[2]}, "genus": g, "openings": b, "round_up": r})
    whole = {"count": len(objs), "volume": sum(d["volume"] for d in kinds.values()), "area": sum(d["area"] for d in kinds.values())}
    if box:
        whole["size"] = dict(zip("xyz", box["size"]))
        whole["min"] = dict(zip("xyz", box["min"]))
        whole["max"] = dict(zip("xyz", box["max"]))
    return {"whole": whole, "kinds": kinds, "holes": holes, "openings": openings, "round_up": rup, "objects": rows}


def load_points(task):
    im = task.get("image") or {}
    path = os.path.join(IMAGES, im.get("points", ""))
    if not im.get("points") or not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def place_points(orig, box, axis, rotation_deg):
    """The original's points on the model: scaled to its size on the known axis, centred on its box, turned about Z."""
    ai = "xyz".index(axis)
    s = box["size"][ai] / max(orig["box"]["size"][ai], 1e-12)
    oc = [(a + b) / 2 for a, b in zip(orig["box"]["min"], orig["box"]["max"])]
    c, sn = math.cos(math.radians(rotation_deg)), math.sin(math.radians(rotation_deg))
    out = []
    for p in orig["points"]:
        x, y, z = ((p[i] - oc[i]) * s for i in range(3))
        out.append([box["center"][0] + c * x - sn * y, box["center"][1] + sn * x + c * y, box["center"][2] + z])
    return out, s


def _deviation_row(r):
    for res in r.get("results", []) if r.get("ok") else []:
        if res.get("check") == "deviation":
            return res
    return None


def two_ways(res, spacing):
    """The deviation as judged: the mean of the points' distances to the model (exact: the points lie on the original), and
    the 90th percentile of both ways, the model's own points' distances to the nearest point less the points' spacing (a
    point of the model lies up to about half the spacing from the nearest sample even on the original itself)."""
    if not res or not isinstance(res.get("points_to_objects"), dict):
        return None
    a, b = res["points_to_objects"], res.get("objects_to_points") or {}
    if not ev._num(a.get("mean")):
        return None
    p90 = max(a.get("p90") or 0, (b.get("p90") or 0) - spacing)
    return {"mean": a["mean"], "p90": p90, "max": res.get("max"), "back_mean": b.get("mean"), "spacing": spacing}


def image_measure(sock, snap, task):
    """Hooked into evallib.snapshot: the logic records, and for image tasks the deviation from the original and the
    symmetry, both asked of the control channel's check (with points: card 35L-D's extension)."""
    if not needs(task):
        return
    try:
        snap["logic"] = ev.ask(sock, {"cmd": "logic", "action": "read"}).get("records", [])
    except OSError:
        snap["logic"] = None
    spec = task.get("expect", {}).get("image_model") or {}
    objs = _solid_objs(snap["objects"])
    box = _box(objs)
    out = snap.setdefault("image", {})
    if not objs or box is None:
        return
    ids = [o["id"] for o in objs]
    orig = load_points(task)
    known = task["image"].get("known", {})
    if "deviation" in spec and orig:
        steps = max(1, int(spec.get("rotations", 24)))
        best = None
        for k in range(steps):
            pts, s = place_points(orig, box, known.get("axis", "z"), 360.0 * k / steps)
            res = _deviation_row(ev.ask(sock, {"cmd": "check", "ids": ids, "checks": ["deviation"], "points": pts}, timeout=300))
            got = two_ways(res, orig.get("spacing", 0) * s)
            if got and (best is None or got["mean"] < best["mean"]):
                best = dict(got, rotation=360.0 * k / steps, scale=s)
        out["deviation"] = best
    if "symmetry" in spec:
        plane = spec["symmetry"].get("plane", "x")
        r = ev.ask(sock, {"cmd": "check", "ids": ids, "sample": 2000}, timeout=300)
        pts = []
        for res in r.get("results", []) if r.get("ok") else []:
            if res.get("check") == "sample":
                pts = res.get("points", [])
        if pts:
            ai = "xyz".index(plane)
            mirrored = [[(2 * box["center"][i] - p[i]) if i == ai else p[i] for i in range(3)] for p in pts]
            got = two_ways(_deviation_row(ev.ask(sock, {"cmd": "check", "ids": ids, "checks": ["deviation"], "points": mirrored}, timeout=300)), 0)
            out["symmetry"] = {"plane": plane, "mean": got["mean"] if got else None, "p90": got["p90"] if got else None}


# ------------------------------------------------------------------------------------------------ the plan
def step_methods(step):
    cmds = {c.lower() for c in step.get("commands", [])}
    text = (step.get("what") or "").lower()
    found = set()
    for m, (cm, words) in METHODS.items():
        if cmds & cm or any(c.startswith("subd") for c in cmds) and m == "subd" or any(re.search(r"\b" + re.escape(w), text) for w in words):
            found.add(m)
    return found


def is_fillet(step):
    """A step that rounds or chamfers edges: by its commands, or its `what` (or name) starting with such a word ("fillet
    the foot", "round the top edge"); a mass whose sections carry the chamfers ("a loft ... the chamfers in the sections")
    is not one."""
    cmds = {c.lower() for c in step.get("commands", [])}
    starts = [(step.get("what") or "").lower().lstrip(), (step.get("name") or "").lower().lstrip()]
    return bool(cmds & FILLET_CMDS) or any(t.startswith(w) for t in starts for w in FILLET_WORDS)


def says_none(step):
    """Card 37D: a step that only says its level has nothing ({"level": "details", "what": "none"}): it keeps the level
    and is never early or late."""
    text = re.sub(r"[\s.!。]+", " ", (step.get("what") or "").lower()).strip()
    return not (step.get("calls") or 0) and (text in ("none", "no details", "nothing", "n/a", "无", "没有", "无细节", "没有细节")
                                             or text.startswith("none ") or text.startswith("no details"))


def plans_of(snap):
    return [r for r in (snap.get("logic") or []) if r.get("kind") == "plan" and r.get("steps")]


def best_plan(plans):
    """The most complete layered plan given (most levels, then most steps; the first of equals)."""
    best = None
    for p in plans:
        key = (len({s.get("level") for s in p["steps"]}), len(p["steps"]))
        if best is None or key > best[0]:
            best = (key, p)
    return best[1] if best else None


def _match_masses(slots, steps):
    """Each slot (accepted methods) to a distinct masses step with one of them (small: try in order, backtracking)."""
    cand = [[i for i, s in enumerate(steps) if s["methods"] & set(slot["methods"])] for slot in slots]

    def go(k, used):
        if k == len(slots):
            return []
        for i in cand[k]:
            if i not in used:
                rest = go(k + 1, used | {i})
                if rest is not None:
                    return [i] + rest
        return None
    return go(0, frozenset())


def plan_judge(spec, snap, item):
    plans = plans_of(snap)
    if snap.get("logic") is None:
        item("a layered plan was given", False, "the snapshot has no logic records (taken before card 35L-D?)")
        return
    if not plans:
        item("a layered plan was given", False, "no plan with steps by level was given (plan steps=[{level ...}])")
        return
    first = plans[0]
    if spec.get("before_build", True):
        item("the layered plan came before the build", first.get("objects_before", 0) == 0,
             "the first layered plan came when the model had %s objects" % first.get("objects_before"))
    plan = best_plan(plans)
    steps = plan["steps"]
    want = spec.get("levels", list(LEVELS))
    seen = {s.get("level") for p in plans for s in p["steps"]}
    if any((s.get("calls") or 0) > 0 for p in plans for s in p["steps"]):
        seen.add("commands")
    missing = [lv for lv in want if lv not in seen]
    none = [lv for lv in LEVELS if any(s.get("level") == lv and says_none(s) for s in steps)]
    order = [LEVELS.index(s.get("level")) for s in steps if s.get("level") in LEVELS and not says_none(s)]
    back = [i for i in range(1, len(order)) if order[i] < order[i - 1]]
    item("the plan's levels %s, in order" % " > ".join(want), not missing and not back,
         ("missing: %s" % ", ".join(missing) if missing else "") + ("; a step goes back a level" if back else "")
         + ("; %s: none (said so)" % ", ".join(none) if none and not missing and not back else ""))
    last_mass = max([i for i, s in enumerate(steps) if s.get("level") == "masses"], default=-1)
    early = [s for i, s in enumerate(steps) if not says_none(s) and (
             (is_fillet(s) and s.get("level") != "relations" and (s.get("level") == "masses" or i < last_mass))
             or (s.get("level") == "details" and i < last_mass))]
    item("fillets and details after the masses", not early,
         "; ".join("step %s (%s) %s" % (s.get("number"), s.get("level"), (s.get("what") or s.get("name") or "")[:50]) for s in early[:3]))
    masses = [dict(s, methods=step_methods(s)) for s in steps if s.get("level") == "masses"]
    slots = spec.get("masses", [])
    accepted = {m for slot in slots for m in slot["methods"]} | set(spec.get("also", []))
    match = _match_masses(slots, masses) if slots else []
    off = [s for s in masses if s["methods"] and not s["methods"] & accepted]
    told = "; ".join("%s: %s" % (s.get("name") or s.get("number"), "/".join(sorted(s["methods"])) or "?") for s in masses)
    item("forming methods: %s" % ", ".join("%s %s" % (sl["label"], "/".join(sl["methods"])) for sl in slots),
         bool(masses) and match is not None and not off,
         ("masses %s" % (told or "none")) + ("; not accepted: %s" % ", ".join(str(s.get("name") or s.get("number")) for s in off) if off else ""))


def checks_by_level(snap):
    """Which checks against the image came after which level ran (recorded, not judged)."""
    out, level = [], "before any plan"
    for r in snap.get("logic") or []:
        if r.get("kind") == "plan":
            if r.get("mode") == "run":
                level = "after %s" % (r.get("until_level") or "all levels")
        elif r.get("kind") in ("proportions", "overlay"):
            out.append("%s %s" % (r["kind"], level))
    return out


# ------------------------------------------------------------------------------------------------ the model
def model_judge(spec, task, snap, objs, item):
    im = task["image"]
    orig = im.get("original", {})
    known = im.get("known", {})
    solids = _solid_objs(objs)
    box = _box(solids)
    if box is None:
        item("a model was built", False, "no solids or surfaces")
        return
    ax = "xyz".index(known.get("axis", "z"))
    kv = float(known.get("value", 1))
    tol = spec.get("known_tol", 0.05)
    item("%s %s (±%d%%)" % (known.get("what", "the known size"), ev.fmt_num(kv), round(100 * tol)),
         abs(box["size"][ax] - kv) <= tol * kv, "%s along %s" % (ev.fmt_num(box["size"][ax]), "xyz"[ax]))
    if orig.get("size"):
        ptol = spec.get("proportions_tol", 0.12)
        o = orig["size"]
        bad = []
        for i in range(3):
            if i == ax:
                continue
            want = o[i] / o[ax]
            got = box["size"][i] / box["size"][ax]
            if abs(got - want) > ptol * max(want, 0.05):
                bad.append("%s/%s %.3f, not %.3f" % ("xyz"[i], "xyz"[ax], got, want))
        item("proportions of the box (±%d%%)" % round(100 * ptol), not bad, "; ".join(bad))
    if "masses" in spec:
        r = ev.count_range(spec["masses"])
        item("masses %s" % ev.show_range(r), ev.in_range(len(solids), r), "%d objects" % len(solids))
    for key in ("holes", "openings"):
        if key in spec:
            vals = [topology_of(o)[0 if key == "holes" else 1] for o in solids]
            n = None if any(v is None for v in vals) else sum(vals)
            r = ev.count_range(spec[key])
            item("%s through %s" % (key, ev.show_range(r)) if key == "holes" else "openings %s" % ev.show_range(r),
                 n is not None and ev.in_range(n, r), "%s" % (n if n is not None else "not known (no topology on an object)"))
    got = snap.get("image") or {}
    if "symmetry" in spec:
        sy = got.get("symmetry") or {}
        lim = spec["symmetry"].get("max", 0.02)
        m = sy.get("mean")
        item("symmetric across %s (mean ≤ %s of %s)" % (spec["symmetry"].get("plane", "x"), lim, ev.fmt_num(kv)),
             ev._num(m) and m <= lim * kv, "mean %s" % (ev.fmt_num(m) if ev._num(m) else "not measured"))
    if "deviation" in spec:
        d = got.get("deviation")
        lim = spec["deviation"]
        if not d:
            item("deviation from the original", False, "not measured (no points of the original, or no answer)")
        else:
            ok = d["mean"] <= lim.get("mean", 0.04) * kv and (not ev._num(d.get("p90")) or d["p90"] <= lim.get("p90", 0.1) * kv)
            item("deviation from the original (mean ≤ %s, p90 ≤ %s of %s)" % (lim.get("mean", 0.04), lim.get("p90", 0.1), ev.fmt_num(kv)), ok,
                 "mean %s, p90 %s (turned %s°, scale %.3f)" % (ev.fmt_num(d["mean"]), ev.fmt_num(d.get("p90") or 0),
                                                                ev.fmt_num(d.get("rotation", 0)), d.get("scale", 1)))


def image_judge(exp, task, snap, objs, item):
    if not task or not needs(task):
        return
    if "plan" in exp:
        plan_judge(exp["plan"], snap, item)
    if "image_model" in exp:
        model_judge(exp["image_model"], task, snap, objs, item)
    checks = checks_by_level(snap)
    item("checks against the image (recorded, not judged): %s" % (", ".join(checks[:6]) or "none"), True, "")


def change_judge(task, before_snap, after_snap):
    """The change step: card 35D's semantics / unchanged / changed on the shape readings before and after."""
    items = []

    def item(name, ok, diff=""):
        items.append((name, bool(ok), diff))
    ch = task.get("change") or {}
    pseudo = {"before": shape_reading(before_snap) if before_snap else None, "after": shape_reading(after_snap)}
    ev.change_judge(ch.get("expect", {}), pseudo, item)
    if ch.get("expect", {}).get("valid", True):
        bad = [o["id"] for o in _solid_objs(after_snap.get("objects", [])) if o.get("valid") is False]
        item("the model is still valid", not bad, "invalid: %s" % bad)
    item("no command left waiting", not after_snap.get("running"), "%s is still waiting" % after_snap.get("running"))
    return all(ok for _, ok, _ in items), items


def before_path(sock):
    from evallib_change import before_path as bp
    return bp(sock)[:-5] + ".image.json"
