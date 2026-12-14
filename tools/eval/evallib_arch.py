# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 33E (docs/commands/ai_native_intents.md): architecture checks for the eval judge.

Rooms, openings, levels, steps, sun shading, grids and parametric trends, all read from what the snapshot already holds
(each object's box, volume, face list) plus, only for tasks that ask, each object's edge list (control channel `edges`,
as list_edges gives it). DNURBS has no wall, room or opening objects yet (batch 34), so the tasks say how to model them:

- a room is a closed solid named "Room <name>" filling its clear floor area from floor to ceiling;
- an opening (door or window) is a rectangular hole through a wall solid: found from the wall's faces (a level face
  looking down, its head, between two upright jamb faces; a level face looking up under it is its sill, none: a door);
- compass: +Y is north, +X east (the Top view).

Used from evallib.py through four hooks (arch_measure, arch_object_fails, arch_face_fails, arch_judge).

Card 35C (docs/commands/arch_objects_semantics.md): the recognition and the building checks (openings, wwr,
room_openings, cross_vent, reach, adjacent, storeys, steps, shading, grid, stacked) moved into DNURBS
(core/ArchRecognize, core/ArchSemantics: MCP's read_building). When the model is read, building_measure asks the
control channel's `building` request for what each of these checks needs and keeps the answers in the snapshot
(snap["building"], and each polysurface's openings as o["openings"]); the checks below read those. The Python versions
stay only as the fallback for snapshots saved before card 35C (and for well_formed.py's made-up objects).
"""
import json
import math

import evallib as ev

ARCH_EXPECT_KEYS = {"openings", "wwr", "room_openings", "cross_vent", "reach", "adjacent", "storeys", "steps", "overhang",
                    "shading", "grid", "trend", "twist", "stacked", "spread", "change"}
EDGE_KEYS = ("kinks", "creased", "sharp_edges", "naked_edges", "smooth_edges", "curvature_jumps",
             "g2_seams", "g1_seams", "g0_seams")  # the last three: batch 34F (list_edges' continuity)
ARCH_REQ_KEYS = {"plan_area", "plan_aspect", "plan_short", "plan_long", "plan_fill", "slenderness", "module", "kinks",
                 "creased", "openings_count", "mean_thickness", "sharp_edges", "naked_edges", "smooth_edges", "curvature_jumps",
                 "g2_seams", "g1_seams", "g0_seams"}
ARCH_FACE_KEYS = {"pitch", "slope", "facing"}
COMPASS = {"N": (0, 1), "S": (0, -1), "E": (1, 0), "W": (-1, 0)}
OPPOSITE = {"N": "S", "S": "N", "E": "W", "W": "E"}


# ------------------------------------------------------------------------------------------------- measured on read
def _needs_edges(task):
    found = []

    def walk(v):
        if isinstance(v, dict):
            if any(k in v for k in EDGE_KEYS) or v.get("value") in EDGE_KEYS:
                found.append(True)
            for x in v.values():
                walk(x)
        elif isinstance(v, list):
            for x in v:
                walk(x)
    walk(task.get("expect", {}))
    return bool(found)


def arch_measure(sock, snap, task):
    """Only for tasks whose requirements read the edges (`kinks`, `creased`, the seam counts): each polysurface's and SubD's edges, kept as
    `kinks` (sharp edges that are not level: an upright or sloping crease between faces) and `creased` (a SubD's creased
    edges), so a saved result is judged again without DNURBS. Card 35C: and the building checks' readings (building_measure)."""
    building_measure(sock, snap, task)
    if not _needs_edges(task):
        return
    for o in snap["objects"]:
        if (o.get("kind") or "").lower() not in ("brep", "extrusion", "subd"):
            continue
        r = ev.ask(sock, {"cmd": "edges", "id": o["id"], "limit": ev.kMaxFaces})
        if not r.get("ok"):
            continue
        edges = r.get("edges", [])
        o["kinks"] = sum(1 for e in edges if e.get("tangent") is False and not e.get("open")
                         and abs((e.get("start") or [0, 0, 0])[2] - (e.get("end") or [0, 0, 0])[2]) > 1.0)
        o["creased"] = sum(1 for e in edges if e.get("creased"))
        seam_counts(o, edges)


ANALYTIC = ("cylinder", "cone", "sphere", "torus")


def seam_counts(o, edges):
    """How the faces meet along each edge (G0 / G1 / G2), from list_edges and the face list:
    naked_edges: open (G0 gaps: a surface edge with nothing joined); sharp_edges: joined but not tangent (G0 only);
    smooth_edges: tangent (G1 or better); g2_seams / g1_seams / g0_seams (batch 34F): joined edges whose `continuity`
    (batch 34A: list_edges measures the angle and the curvature across each edge) is G2, only G1, only G0 (or a gap);
    curvature_jumps: tangent edges where the curvature jumps (G1 but not G2), read from `continuity` when the edges have
    it (batch 34F). Edges read before batch 34A have none; then it is guessed from the faces as batch 33E did (a flat face
    meeting a round analytic face, or two analytic faces of different radii; a free-form blend counts as no jump)."""
    faces = {f.get("index", i): f for i, f in enumerate(o.get("face_list") or [])}
    o["naked_edges"] = sum(1 for e in edges if e.get("open"))
    o["sharp_edges"] = sum(1 for e in edges if not e.get("open") and e.get("tangent") is False and len(set(e.get("faces", []))) > 1)
    o["smooth_edges"] = sum(1 for e in edges if not e.get("open") and e.get("tangent") is True)
    measured = [e for e in edges if not e.get("open") and e.get("continuity")]
    if measured:
        o["g2_seams"] = sum(1 for e in measured if e["continuity"] == "G2")
        o["g1_seams"] = sum(1 for e in measured if e["continuity"] == "G1")
        o["g0_seams"] = sum(1 for e in measured if e["continuity"] in ("G0", "gap"))
        o["curvature_jumps"] = o["g1_seams"]
        return
    jumps = 0
    for e in edges:
        fs = [faces.get(i) for i in e.get("faces", [])]
        if e.get("open") or e.get("tangent") is not True or len(fs) != 2 or None in fs or fs[0] is fs[1]:
            continue
        t = [f.get("type") for f in fs]
        r = [f.get("radius") for f in fs]
        if ("plane" in t and any(x in ANALYTIC for x in t)) or (
                all(x in ANALYTIC for x in t) and ev._num(r[0]) and ev._num(r[1]) and abs(r[0] - r[1]) > 1e-3 * max(1.0, abs(r[0]))):
            jumps += 1
    o["curvature_jumps"] = jumps


# ------------------------------------------------------------------------- card 35C: the building read by DNURBS itself
PROGRAM_KEYS = ("openings", "wwr", "room_openings", "cross_vent", "reach", "adjacent", "storeys", "steps", "shading", "grid",
                "stacked")


def _spec_key(key, spec):
    return key + ":" + json.dumps(spec, sort_keys=True)


def _ids(objs, req, need_box=True):
    return [o["id"] for o in objs if (o.get("min") or not need_box) and not ev.object_fails(o, req or {})]


def _range(want):
    """A judge range ([lo, hi], a number, {"value", "tol" / "rel"}) as the program's [lo, hi]."""
    if isinstance(want, list):
        return want
    if ev._num(want):
        return [want, want]
    if isinstance(want, dict):
        t = want.get("tol", 0) + abs(want["value"]) * want.get("rel", 0)
        return [want["value"] - t, want["value"] + t]
    return None


def _ask_building(sock, req):
    req = dict(req, cmd="building", find=False, limit=100000)
    req.setdefault("include", ["summary"])
    try:
        r = ev.ask(sock, req, timeout=300)
    except OSError:  # a slow or gone instance: the check falls back to the Python reading
        return None
    if not r.get("ok"):
        return None
    r.pop("ok", None)
    return r


def building_measure(sock, snap, task):
    """Card 35C: what the building checks read, asked of DNURBS (the control channel's `building`, as MCP's read_building)
    when the model is read, and kept in the snapshot so a saved result is judged again without DNURBS. Only for tasks
    with these checks (old tasks are read as before)."""
    exp = task.get("expect", {})
    if not any(exp.get(k) for k in PROGRAM_KEYS):
        return
    objs = snap["objects"]
    store = snap.setdefault("building", {})
    # Each polysurface's openings as DNURBS finds them (walls are picked by openings_count with these).
    polys = [o["id"] for o in objs if o.get("face_list") is not None]
    if polys:
        r = _ask_building(sock, {"walls": polys, "include": ["openings"]})
        if r is not None:
            by = {i: [] for i in polys}
            for row in r.get("openings", []):
                by.setdefault(row["wall"], []).append(_op_of(row))
            for o in objs:
                if o["id"] in by:
                    o["openings"] = by[o["id"]]
    for key in PROGRAM_KEYS:
        for spec in exp.get(key, []):
            req = None
            if key in ("openings", "wwr", "shading"):
                req = {"walls": _ids(objs, spec.get("walls"), False), "include": ["openings", "facades"]}
                if "depth" in spec:
                    req["facade_depth"] = spec["depth"]
                if key == "shading":
                    req["shades"] = _ids(objs, spec.get("shade", {}))
                    req["shading"] = {"side": spec["facing"], "altitudes": [spec.get("summer", 70), spec.get("winter", 0)]}
            elif key in ("room_openings", "cross_vent", "reach"):
                req = {"walls": _ids(objs, spec.get("walls"), False), "rooms": _ids(objs, spec.get("rooms", {})),
                       "tol": spec.get("tol", 50), "include": ["openings", "climate", "circulation"]}
                if key == "reach":
                    req["floor_tol"] = spec.get("floor_tol", 100)
                    if "door_width" in spec:
                        req["door_width"] = _range(spec["door_width"])
                if not req["rooms"]:
                    continue  # nothing to read: the check says so itself
            elif key == "adjacent":
                both = sorted(set(_ids(objs, spec.get("a", {}))) | set(_ids(objs, spec.get("b", {}))))
                req = {"rooms": both, "among": both, "include": ["adjacency"]}
            elif key == "storeys":
                req = {"levels_of": {"ids": _ids(objs, spec.get("of", {})), "at": "max" if spec.get("at") == "max" else "min",
                                     "tol": spec.get("tol", 20)}}
            elif key == "steps":
                req = {"steps": {"ids": _ids(objs, spec.get("of", {}), False), "together": bool(spec.get("together")),
                                 "landing": spec.get("landing", 800)}}
            elif key == "grid":
                req = {"grid": {"ids": _ids(objs, spec.get("of", {})), "axis": spec.get("axis", "x"),
                                "at": spec.get("at", "center"), "tol": spec.get("tol", 10)}}
            elif key == "stacked":
                req = {"stacked": {"ids": _ids(objs, spec.get("of", {})), "tol": spec.get("tol", 10)}}
            r = _ask_building(sock, req) if req is not None else None
            if r is not None:
                store[_spec_key(key, spec)] = r


def _program(snap, key, spec):
    """DNURBS's reading for this check (None: a snapshot from before card 35C; the Python reading is used)."""
    return ((snap or {}).get("building") or {}).get(_spec_key(key, spec))


def _op_of(row):
    """An opening as DNURBS answers it, in the judge's own form (openings_of's)."""
    return {"axis": 0 if row["axis"] == "x" else 1, "through": row["through"], "along": row["along"], "width": row["width"],
            "sill": row["sill"], "head": row["head"], "height": row["height"], "door": row["kind"] == "door",
            "area": row["area"], "centre": row["centre"], "id": row["wall"], "facing": row.get("facing"),
            "low": row.get("low", []), "high": row.get("high", []), "index": row.get("index")}


def _program_ops(b):
    return [_op_of(row) for row in b.get("openings", [])]


def _program_exterior(b, rooms):
    """_exterior's answer from DNURBS's: each room's openings to the outside with the side they look to."""
    ops = {op["index"]: op for op in _program_ops(b)}
    per = {r["id"]: [] for r in rooms}
    for row in (b.get("climate") or {}).get("rooms", []):
        if row.get("id") in per:
            per[row["id"]] = [dict(ops[x["opening"]], facing=x["side"]) for x in row.get("exterior", []) if x["opening"] in ops]
    return per


# --------------------------------------------------------------------------------------------- object requirements
def plan(o):
    """An object's plan facts: XY box sizes, area (a closed solid's volume over its height, else the box's), fill."""
    if not o.get("min") or not o.get("max"):
        return None
    sx, sy, sz = (o["max"][i] - o["min"][i] for i in range(3))
    box = sx * sy
    area = box
    if o.get("closed") and ev._num(o.get("volume")) and sz > 1e-6:
        area = o["volume"] / sz
    elif ev._num(o.get("area")) and sz < 1e-6:
        area = o["area"]
    short, long_ = sorted((sx, sy))
    return {"area": area, "short": short, "long": long_, "aspect": long_ / short if short > 1e-9 else None,
            "fill": area / box if box > 1e-9 else None, "height": sz}


def arch_value(o, key):
    if key in EDGE_KEYS:
        return o.get(key)
    if key == "mean_thickness":  # a closed thin shell: volume over half its area (inside and outside); SubD too
        return 2 * o["volume"] / o["area"] if o.get("closed") and ev._num(o.get("volume")) and ev._num(o.get("area")) and o["area"] > 0 else None
    if key == "openings_count":
        return len(openings_of(o))
    p = plan(o)
    if p is None:
        return None
    if key == "plan_area":
        return p["area"] / 1e6  # square metres (the tasks are in millimetres)
    if key == "plan_aspect":
        return p["aspect"]
    if key == "plan_short":
        return p["short"]
    if key == "plan_long":
        return p["long"]
    if key == "plan_fill":
        return p["fill"]
    if key == "slenderness":
        return p["height"] / p["short"] if p["short"] > 1e-9 else None
    if key in EDGE_KEYS:
        return o.get(key)
    if key == "mean_thickness":  # a closed thin shell: volume over half its area (inside and outside); SubD too
        return 2 * o["volume"] / o["area"] if o.get("closed") and ev._num(o.get("volume")) and ev._num(o.get("area")) and o["area"] > 0 else None
    if key == "openings_count":
        return len(openings_of(o))
    return None


def arch_object_fails(o, req):
    why = []
    for key in ("plan_area", "plan_aspect", "plan_short", "plan_long", "plan_fill", "slenderness", "openings_count",
                "mean_thickness") + EDGE_KEYS:
        if key in req:
            got = arch_value(o, key)
            if not ev.in_range(got if ev._num(got) else None, req[key]):
                why.append("%s %s, not %s" % (key.replace("_", " "), "not measured" if got is None else ev.fmt_num(
                    round(got, 3) if isinstance(got, float) else got), ev.show_range(req[key])))
    if "module" in req:
        m, tol = req["module"].get("size"), req["module"].get("tol", 5)
        p = plan(o)
        for s in ((p["short"], p["long"]) if p else ()):
            n = round(s / m)
            if n < 1 or abs(s - n * m) > tol:
                why.append("plan side %s is not a multiple of %s" % (ev.fmt_num(round(s, 1)), ev.fmt_num(m)))
                break
    return why


# ----------------------------------------------------------------------------------------------- face requirements
def _pitch(n):
    """Degrees from level of a plane with normal n (0: a floor or roof flat, 90: a wall)."""
    if not n:
        return None
    h = math.hypot(n[0], n[1])
    return math.degrees(math.atan2(h, abs(n[2])))


def _facing(n, tol_deg=30):
    """Compass side a face looks to (N, S, E, W) when its normal's level part points there within tol_deg."""
    if not n or math.hypot(n[0], n[1]) < 1e-6:
        return None
    ang = math.degrees(math.atan2(n[1], n[0]))
    for side, (dx, dy) in COMPASS.items():
        if abs((ang - math.degrees(math.atan2(dy, dx)) + 180) % 360 - 180) <= tol_deg:
            return side
    return None


def arch_face_fails(f, req):
    n = f.get("normal")
    if "pitch" in req and not ev.in_range(_pitch(n), req["pitch"]):
        return "pitch"
    if "slope" in req:
        p = _pitch(n)
        if p is None or p >= 89.99 or not ev.in_range(math.tan(math.radians(p)), req["slope"]):
            return "slope"
    if "facing" in req and _facing(n) != req["facing"]:
        return "facing"
    return ""


# -------------------------------------------------------------------------------------------------------- openings
def _close(a, b, tol):
    return abs(a - b) <= tol


def openings_of(o, tol=2.0):
    """Rectangular holes through an object's wall faces: a level face looking down (the head) with an upright face at
    each end of its long side reaching down from it (the jambs); a level face looking up just under the head (same plan
    box) is the sill, none means the opening starts at the jambs' foot (a door cut from the floor). Each:
    {axis (0 x, 1 y: the way through), through [a0, a1], along [b0, b1], width, sill, head, height, door, area,
    centre}."""
    if isinstance(o.get("openings"), list):  # card 35C: DNURBS's own reading, kept in the snapshot
        return [dict(op) for op in o["openings"]]
    faces = o.get("face_list") or []
    if not faces:
        return []
    zmin = (o.get("min") or [0, 0, 0])[2]
    zmax = (o.get("max") or [0, 0, 0])[2]
    planes = [f for f in faces if f.get("type") == "plane" and f.get("normal") and f.get("box")]
    out = []
    for h in planes:
        n, b = h["normal"], h["box"]
        if n[2] > -0.999 or b["max"][2] - b["min"][2] > tol:
            continue
        z = b["min"][2]
        if z <= zmin + tol or z >= zmax - tol:
            continue
        sx, sy = b["max"][0] - b["min"][0], b["max"][1] - b["min"][1]
        if min(sx, sy) < 1 or max(sx, sy) < 100:
            continue
        a = 0 if sx < sy else 1  # the thin side is the way through
        bb = 1 - a
        b0, b1 = b["min"][bb], b["max"][bb]
        jambs = []
        for j in planes:
            jn, jb = j["normal"], j["box"]
            if abs(jn[2]) > 1e-3 or abs(abs(jn[bb]) - 1) > 1e-3:
                continue
            at = jb["min"][bb]
            if not (_close(at, b0, tol) or _close(at, b1, tol)) or not _close(jb["max"][2], z, tol):
                continue
            if jb["min"][a] > b["min"][a] + tol or jb["max"][a] < b["max"][a] - tol:
                continue
            jambs.append((at, jb["min"][2]))
        if not any(_close(at, b0, tol) for at, _ in jambs) or not any(_close(at, b1, tol) for at, _ in jambs):
            continue
        foot = max(min(zb for at, zb in jambs if _close(at, b0, tol)), min(zb for at, zb in jambs if _close(at, b1, tol)))
        sill, door = foot, True
        for s in planes:
            sn, sb = s["normal"], s["box"]
            if sn[2] < 0.999 or sb["min"][2] >= z - tol:
                continue
            if all(_close(sb["min"][k], b["min"][k], tol) and _close(sb["max"][k], b["max"][k], tol) for k in (0, 1)):
                if _close(sb["min"][2], foot, tol) and sb["min"][2] > zmin + tol:
                    sill, door = sb["min"][2], False
        width = b1 - b0
        centre = [0, 0, (sill + z) / 2]
        centre[a] = (b["min"][a] + b["max"][a]) / 2
        centre[bb] = (b0 + b1) / 2
        out.append({"axis": a, "through": [b["min"][a], b["max"][a]], "along": [b0, b1], "width": width, "sill": sill,
                    "head": z, "height": z - sill, "door": door, "area": width * (z - sill), "centre": centre,
                    "id": o.get("id")})
    return out


def _walls(objs, req):
    sel = [o for o in objs if not ev.object_fails(o, req or {})]
    return sel, [dict(op) for w in sel for op in openings_of(w)]


def _facing_by_centre(op, centre):
    a = op["axis"]
    mid = (op["through"][0] + op["through"][1]) / 2
    if a == 1:
        return "N" if mid > centre[1] else "S"
    return "E" if mid > centre[0] else "W"


def _opening_matches(op, f):
    for key in ("width", "height", "sill", "head", "area"):
        if key in f and not ev.in_range(op[key], f[key]):
            return False
    if "door" in f and op["door"] != f["door"]:
        return False
    if "facing" in f and op.get("facing") != f["facing"]:
        return False
    return True


def _clusters(values, tol):
    vs = sorted(values)
    groups = []
    for v in vs:
        if groups and v - groups[-1][-1] <= tol:
            groups[-1].append(v)
        else:
            groups.append([v])
    return [sum(g) / len(g) for g in groups]


def _show_op(op):
    return "%s %sx%s sill %s at %s" % ("door" if op["door"] else "window", ev.fmt_num(round(op["width"], 1)),
                                      ev.fmt_num(round(op["height"], 1)), ev.fmt_num(round(op["sill"], 1)),
                                      ev.fmt_vec([round(c) for c in op["centre"]]))


# ----------------------------------------------------------------------------------------------- rooms and doors
def _room_sides(op, rooms, tol):
    """The rooms on the low and the high side of an opening (their box faces on the opening's two ends, overlapping
    it along the wall by at least half its width, and reaching its height)."""
    a, bb = op["axis"], 1 - op["axis"]
    low, high = [], []
    for r in rooms:
        lo, hi = r["min"], r["max"]
        over = min(hi[bb], op["along"][1]) - max(lo[bb], op["along"][0])
        if over < 0.5 * op["width"] or lo[2] > op["sill"] + tol or hi[2] < op["sill"] + 0.5 * op["height"]:
            continue
        if abs(hi[a] - op["through"][0]) <= tol:
            low.append(r)
        elif abs(lo[a] - op["through"][1]) <= tol:
            high.append(r)
    return low, high


def _is_door_for(op, room, tol_floor):
    return op["sill"] <= room["min"][2] + tol_floor


def _exterior(objs, rooms_req, walls_req, tol):
    """For each room: its openings to the outside (no room on the other side), each with the side it looks to."""
    rooms = [o for o in objs if o.get("min") and not ev.object_fails(o, rooms_req)]
    _, ops = _walls(objs, walls_req)
    per = {r["id"]: [] for r in rooms}
    for op in ops:
        low, high = _room_sides(op, rooms, tol)
        a = op["axis"]
        if low and not high:
            for r in low:
                per[r["id"]].append(dict(op, facing=("N" if a == 1 else "E")))
        elif high and not low:
            for r in high:
                per[r["id"]].append(dict(op, facing=("S" if a == 1 else "W")))
    return rooms, per


def _label(r):
    return r.get("name") or "id %s" % r.get("id")


# ------------------------------------------------------------------------------------------------------- the judge
def arch_judge(exp, objs, snap, item):
    for spec in exp.get("openings", []):
        # Openings through the walls meeting a filter: how many, in how many columns (along the wall) and rows (sills).
        walls, ops = _walls(objs, spec.get("walls"))
        b = _program(snap, "openings", spec)
        if b is not None:  # card 35C: DNURBS's openings, each with the side it looks to
            ops = _program_ops(b)
        elif walls:
            c = ev.union_box(walls)
            mid = [(lo + hi) / 2 for lo, hi in zip(c["min"], c["max"])]
            for op in ops:
                op["facing"] = _facing_by_centre(op, mid)
        f = spec.get("where", {})
        sel = [op for op in ops if _opening_matches(op, f)]
        need = ev.count_range(spec.get("count", [1, None]))
        label = spec.get("label") or "openings %s" % json_short(f)
        ok = ev.in_range(len(sel), need)
        diff = "%d match (of %d openings: %s)" % (len(sel), len(ops), "; ".join(_show_op(o) for o in ops[:6]))
        tol = spec.get("tol", 20)
        if "columns" in spec:
            cols = _clusters([(op["along"][0] + op["along"][1]) / 2 for op in sel], tol)
            ok = ok and ev.in_range(len(cols), ev.count_range(spec["columns"]))
            diff += "; %d columns" % len(cols)
        if "rows" in spec:
            rows = _clusters([op["sill"] for op in sel], tol)
            ok = ok and ev.in_range(len(rows), ev.count_range(spec["rows"]))
            diff += "; %d rows (sills %s)" % (len(rows), ", ".join(ev.fmt_num(round(r)) for r in rows))
        item("%s x%s" % (label, ev.show_range(need)), ok, diff)

    for spec in exp.get("wwr", []):
        # Window-to-wall ratio of one side: the openings' area over the wall's outer area (openings included).
        walls, ops = _walls(objs, spec.get("walls"))
        side = spec["facing"]
        label = spec.get("label") or "window-to-wall ratio %s %s" % (side, ev.show_range(spec["ratio"]))
        if not walls:
            item(label, False, "no walls")
            continue
        b = _program(snap, "wwr", spec)
        if b is not None:  # card 35C: DNURBS's facade
            f = next((x for x in b.get("facades", []) if x["side"] == side), {})
            open_area = f.get("window_area", 0) + (f.get("door_area", 0) if spec.get("doors", True) else 0)
            total = f.get("wall_area", 0) + open_area
            ratio = open_area / total if total > 0 else None
            item(label, ev.in_range(ratio, spec["ratio"]),
                 "ratio %s (openings %s m2 of %s m2)" % (ev.fmt_num(round(ratio, 3)) if ratio is not None else "?",
                                                        ev.fmt_num(round(open_area / 1e6, 2)), ev.fmt_num(round(total / 1e6, 2))))
            continue
        c = ev.union_box(walls)
        mid = [(lo + hi) / 2 for lo, hi in zip(c["min"], c["max"])]
        d = COMPASS[side]
        outer = []  # upright faces looking that way, with how far out they lie: the facade is the outermost (within `depth`)
        for w in walls:
            for fc in w.get("face_list") or []:
                n = fc.get("normal")
                if fc.get("type") != "plane" or not n or abs(n[2]) > 1e-3 or _facing(n, 1) != side:
                    continue
                fb = fc["box"]
                outer.append((((fb["min"][0] + fb["max"][0]) / 2 - mid[0]) * d[0] + ((fb["min"][1] + fb["max"][1]) / 2 - mid[1]) * d[1],
                              fc.get("area", 0)))
        far = max((pos for pos, _ in outer), default=0)
        wall_area = sum(a for pos, a in outer if pos >= far - spec.get("depth", 50))
        open_area = sum(op["area"] for op in ops if _facing_by_centre(op, mid) == side and
                        (spec.get("doors", True) or not op["door"]))
        total = wall_area + open_area
        ratio = open_area / total if total > 0 else None
        item(label, ev.in_range(ratio, spec["ratio"]),
             "ratio %s (openings %s m2 of %s m2)" % (ev.fmt_num(round(ratio, 3)) if ratio is not None else "?",
                                                    ev.fmt_num(round(open_area / 1e6, 2)), ev.fmt_num(round(total / 1e6, 2))))

    for spec in exp.get("room_openings", []):
        # Each room meeting `rooms` has openings to the outside on a side (count, filter).
        rooms, per = _exterior(objs, spec.get("rooms", {}), spec.get("walls"), spec.get("tol", 50))
        b = _program(snap, "room_openings", spec)
        if b is not None:  # card 35C
            per = _program_exterior(b, rooms)
        need = ev.count_range(spec.get("count", [1, None]))
        f = dict(spec.get("where", {}), facing=spec["facing"]) if "facing" in spec else spec.get("where", {})
        label = spec.get("label") or "each room has %s opening(s) %s" % (ev.show_range(need), json_short(f))
        bad = []
        for r in rooms:
            n = sum(1 for op in per[r["id"]] if _opening_matches(op, f))
            if not ev.in_range(n, need):
                bad.append("%s has %d" % (_label(r), n))
        nr = ev.count_range(spec.get("rooms_count", [1, None]))
        item(label, rooms and not bad and ev.in_range(len(rooms), nr),
             "%d rooms%s" % (len(rooms), "; " + "; ".join(bad[:4]) if bad else ""))

    for spec in exp.get("cross_vent", []):
        # Rooms with openings to the outside on two opposite sides (N and S, or E and W).
        rooms, per = _exterior(objs, spec.get("rooms", {}), spec.get("walls"), spec.get("tol", 50))
        b = _program(snap, "cross_vent", spec)
        if b is not None:  # card 35C
            per = _program_exterior(b, rooms)
        good = [r for r in rooms if any(s in {o["facing"] for o in per[r["id"]]} and OPPOSITE[s] in {o["facing"] for o in per[r["id"]]}
                                        for s in ("N", "E"))]
        need = ev.count_range(spec.get("count", [len(rooms) or 1, None]))
        label = spec.get("label") or "rooms cross-ventilated x%s" % ev.show_range(need)
        item(label, ev.in_range(len(good), need),
             "%d of %d rooms; %s" % (len(good), len(rooms), "; ".join("%s: %s" % (_label(r), "".join(sorted({o["facing"] for o in per[r["id"]]})) or "none")
                                                              for r in rooms[:8])))

    for spec in exp.get("reach", []):
        # Every room meeting `rooms` can be walked to from outside through doors (openings from the room's floor) at
        # least `door_width` wide; `exits`: doors to the outside.
        tol = spec.get("tol", 50)
        rooms = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("rooms", {}))]
        b = _program(snap, "reach", spec)
        if b is not None:  # card 35C: DNURBS's circulation
            c = b.get("circulation") or {}
            gone = set(c.get("unreached_ids", []))
            cut = [_label(r) for r in rooms if r["id"] in gone]
            need = ev.count_range(spec.get("rooms_count", [1, None]))
            ok = not cut and ev.in_range(len(rooms), need)
            diff = "%d rooms, %d reached" % (len(rooms), len(rooms) - len(cut))
            if cut:
                diff += "; not reached: %s" % ", ".join(cut[:6])
            if c.get("narrow"):
                diff += "; doors too narrow: %s" % "; ".join(c["narrow"][:3])
            if "exits" in spec:
                ok = ok and ev.in_range(c.get("exits", 0), ev.count_range(spec["exits"]))
                diff += "; %d doors to the outside" % c.get("exits", 0)
            item(spec.get("label") or "every room reached from outside through doors", ok, diff)
            continue
        _, ops = _walls(objs, spec.get("walls"))
        links = {r["id"]: set() for r in rooms}
        links["outside"] = set()
        exits, narrow = 0, []
        for op in ops:
            low, high = _room_sides(op, rooms, tol)
            sides = low + high
            if not sides or not any(_is_door_for(op, r, spec.get("floor_tol", 100)) for r in sides):
                continue
            if "door_width" in spec and not ev.in_range(op["width"], spec["door_width"]):
                narrow.append(_show_op(op))
                continue
            ends = [r["id"] for r in sides] + (["outside"] if not (low and high) else [])
            if not (low and high):
                exits += 1
            for x in ends:
                for y in ends:
                    if x != y:
                        links[x].add(y)
        seen, todo = {"outside"}, ["outside"]
        while todo:
            for y in links[todo.pop()]:
                if y not in seen:
                    seen.add(y)
                    todo.append(y)
        cut = [_label(r) for r in rooms if r["id"] not in seen]
        need = ev.count_range(spec.get("rooms_count", [1, None]))
        ok = not cut and ev.in_range(len(rooms), need)
        diff = "%d rooms, %d reached" % (len(rooms), len(rooms) - len(cut))
        if cut:
            diff += "; not reached: %s" % ", ".join(cut[:6])
        if narrow:
            diff += "; doors too narrow: %s" % "; ".join(narrow[:3])
        if "exits" in spec:
            ok = ok and ev.in_range(exits, ev.count_range(spec["exits"]))
            diff += "; %d doors to the outside" % exits
        item(spec.get("label") or "every room reached from outside through doors", ok, diff)

    for spec in exp.get("adjacent", []):
        # Pairs (one meeting a, the other b) side by side: their plan boxes `gap` apart (a wall's thickness) and sharing
        # at least `shared` of that side, at the same level.
        A = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("a", {}))]
        B = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("b", {}))]
        gap, shared = spec.get("gap", [0, 400]), spec.get("shared", [900, None])
        pairs, alone = 0, []
        prog = _program(snap, "adjacent", spec)
        known = {}
        if prog is not None:  # card 35C: DNURBS's adjacency, every pair of these rooms
            for p in prog.get("adjacency", []):
                known[(p["a"], p["b"])] = known[(p["b"], p["a"])] = p
        for a in A:
            before = pairs
            for b in B:
                p = known.get((a["id"], b["id"]))
                if prog is not None and a["id"] != b["id"] and p is None:
                    continue
                if a["id"] == b["id"] or (not p["same_level"] if p else min(a["max"][2], b["max"][2]) - max(a["min"][2], b["min"][2]) <= 0):
                    continue
                for k in (0, 1):
                    if p:
                        g, o_ = p["gap"][k], p["shared"][k]
                    else:
                        g = max(b["min"][k] - a["max"][k], a["min"][k] - b["max"][k])
                        o_ = min(a["max"][1 - k], b["max"][1 - k]) - max(a["min"][1 - k], b["min"][1 - k])
                    if ev.in_range(g, gap) and ev.in_range(o_, shared):
                        pairs += 1
                        break
            if pairs == before:
                alone.append(_label(a))
        need = ev.count_range(spec.get("count", [1, None]))
        label = spec.get("label") or "%s next to %s" % (ev.describe_req(spec.get("a", {})), ev.describe_req(spec.get("b", {})))
        ok = ev.in_range(pairs, need) and (not spec.get("each") or (A and not alone))
        item("%s x%s" % (label, ev.show_range(need)), ok, "%d pairs (of %d x %d)%s" % (
            pairs, len(A), len(B), "; next to none: " + ", ".join(alone[:5]) if spec.get("each") and alone else ""))

    for spec in exp.get("storeys", []):
        # Levels of the objects meeting `of` (their bottoms, or tops with at="max"): how many, how far apart.
        sel = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("of", {}))]
        k = "max" if spec.get("at") == "max" else "min"
        b = _program(snap, "storeys", spec)
        levels = b["levels_of"] if b is not None and "levels_of" in b else _clusters([o[k][2] for o in sel], spec.get("tol", 20))
        steps = [b - a for a, b in zip(levels, levels[1:])]
        need = ev.count_range(spec.get("count", [1, None]))
        ok = ev.in_range(len(levels), need) and all(ev.in_range(s, spec["height"]) for s in steps) if "height" in spec else ev.in_range(len(levels), need)
        label = spec.get("label") or "%s levels%s" % (ev.show_range(need), " %s apart" % ev.show_range(spec["height"]) if "height" in spec else "")
        item(label, ok, "levels at %s" % ", ".join(ev.fmt_num(round(v, 1)) for v in levels))

    for spec in exp.get("steps", []):
        # A stair's treads (level faces looking up): equal rises in range, goings in range (landings, deeper than
        # `landing`, left out), and the rule 2 rises + going in range.
        sel = [o for o in objs if not ev.object_fails(o, spec.get("of", {}))]
        label = spec.get("label") or "stair rises %s, goings %s" % (ev.show_range(spec.get("rise", [None, None])),
                                                                    ev.show_range(spec.get("going", [None, None])))
        if not sel:
            item(label, False, "no stair")
            continue
        bad, notes = [], []
        prog = _program(snap, "steps", spec)
        if prog is not None and "stairs_of" in prog:  # card 35C: DNURBS's stair reading
            for st in prog["stairs_of"]:
                sid = ",".join(str(i) for i in st.get("ids", []))
                rises, goings = st.get("rises", []), st.get("goings", [])
                if st.get("error") or len(rises) < 2:
                    bad.append("id %s: %s" % (sid, st.get("error") or "%d treads" % len(rises)))
                    continue
                mean = sum(rises) / len(rises)
                if "rise" in spec and not all(ev.in_range(r, spec["rise"]) for r in rises):
                    bad.append("id %s rises %s" % (sid, ", ".join(ev.fmt_num(round(r, 1)) for r in sorted(set(round(r, 1) for r in rises)))))
                if max(rises) - min(rises) > spec.get("equal", 2):
                    bad.append("id %s rises not equal (%s..%s)" % (sid, ev.fmt_num(round(min(rises), 1)), ev.fmt_num(round(max(rises), 1))))
                if "going" in spec and not all(ev.in_range(g, spec["going"]) for g in goings):
                    bad.append("id %s goings %s" % (sid, ", ".join(ev.fmt_num(round(g, 1)) for g in sorted(set(round(g, 1) for g in goings)))))
                if "rule" in spec and goings and not all(ev.in_range(2 * mean + g, spec["rule"]) for g in goings):
                    bad.append("id %s 2R+G %s" % (sid, ev.fmt_num(round(2 * mean + goings[0], 1))))
                if "risers" in spec and not ev.in_range(len(rises), ev.count_range(spec["risers"])):
                    bad.append("id %s has %d risers" % (sid, len(rises)))
                notes.append("id %s: %d risers of %s, goings %s" % (sid, len(rises), ev.fmt_num(round(mean, 1)),
                                                                     ", ".join(ev.fmt_num(round(g, 1)) for g in sorted(set(round(g, 1) for g in goings)))))
            item(label, not bad, "; ".join(bad or notes))
            continue
        if spec.get("together"):
            # N-G3: the objects meeting `of` taken as one stair, so steps made as one joined solid or as one solid per step
            # (a stylobate) both count: the treads of all of them, risers measured from the lowest bottom.
            sel = [{"id": ",".join(str(o["id"]) for o in sel), "min": [min(o["min"][i] for o in sel if o.get("min")) for i in range(3)],
                    "face_list": [f for o in sel for f in o.get("face_list") or []]}] if any(o.get("min") for o in sel) else []
            if not sel:
                item(label, False, "no stair")
                continue
        for o in sel:
            treads = [f for f in o.get("face_list") or [] if f.get("type") == "plane" and f.get("normal") and f["normal"][2] > 0.999]
            levels = {}
            for t in treads:
                z = round(t["box"]["min"][2], 1)
                levels.setdefault(z, []).append(t)
            zs = sorted(levels)
            if len(zs) < 2:
                bad.append("id %s: %d treads" % (o["id"], len(zs)))
                continue
            rises = [b - a for a, b in zip([o["min"][2]] + zs, zs)]
            landing = spec.get("landing", 800)
            goings = []
            for z in zs[:-1]:
                g = max(min(t["box"]["max"][0] - t["box"]["min"][0], t["box"]["max"][1] - t["box"]["min"][1]) for t in levels[z])
                if g < landing:
                    goings.append(g)
            if "rise" in spec and not all(ev.in_range(r, spec["rise"]) for r in rises):
                bad.append("id %s rises %s" % (o["id"], ", ".join(ev.fmt_num(round(r, 1)) for r in sorted(set(round(r, 1) for r in rises)))))
            if max(rises) - min(rises) > spec.get("equal", 2):
                bad.append("id %s rises not equal (%s..%s)" % (o["id"], ev.fmt_num(round(min(rises), 1)), ev.fmt_num(round(max(rises), 1))))
            if "going" in spec and not all(ev.in_range(g, spec["going"]) for g in goings):
                bad.append("id %s goings %s" % (o["id"], ", ".join(ev.fmt_num(round(g, 1)) for g in sorted(set(round(g, 1) for g in goings)))))
            if "rule" in spec and goings and not all(ev.in_range(2 * (sum(rises) / len(rises)) + g, spec["rule"]) for g in goings):
                bad.append("id %s 2R+G %s" % (o["id"], ev.fmt_num(round(2 * sum(rises) / len(rises) + goings[0], 1))))
            if "risers" in spec and not ev.in_range(len(rises), ev.count_range(spec["risers"])):
                bad.append("id %s has %d risers" % (o["id"], len(rises)))
            notes.append("id %s: %d risers of %s, goings %s" % (o["id"], len(rises), ev.fmt_num(round(sum(rises) / len(rises), 1)),
                                                                 ", ".join(ev.fmt_num(round(g, 1)) for g in sorted(set(round(g, 1) for g in goings)))))
        item(label, not bad, "; ".join(bad or notes))

    for spec in exp.get("overhang", []):
        # How far the objects meeting `over` (a roof, a cornice, a canopy) reach past those meeting `under` (walls),
        # side by side (N, S, E, W): each side asked for in range.
        O = ev.union_box([o for o in objs if not ev.object_fails(o, spec.get("over", {}))])
        U = ev.union_box([o for o in objs if not ev.object_fails(o, spec.get("under", {}))])
        label = spec.get("label") or "overhang %s" % ev.show_range(spec["depth"])
        if not O or not U:
            item(label, False, "nothing over or under")
            continue
        got = {"W": U["min"][0] - O["min"][0], "E": O["max"][0] - U["max"][0], "S": U["min"][1] - O["min"][1], "N": O["max"][1] - U["max"][1]}
        sides = spec.get("sides", ["N", "S", "E", "W"])
        item(label, all(ev.in_range(got[s], spec["depth"]) for s in sides),
             ", ".join("%s %s" % (s, ev.fmt_num(round(got[s], 1))) for s in sides))

    for spec in exp.get("shading", []):
        # Sun shading of the windows on one side: a shade (an object meeting `shade`) over each, wide enough, that keeps
        # the sun at `summer` degrees off the glass down to the sill, and shades at most `winter_max` of the window's
        # height from the sun at `winter` degrees.
        walls, ops = _walls(objs, spec.get("walls"))
        shades = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("shade", {}))]
        side = spec["facing"]
        label = spec.get("label") or "windows facing %s shaded" % side
        if not walls:
            item(label, False, "no walls")
            continue
        c = ev.union_box(walls)
        mid = [(lo + hi) / 2 for lo, hi in zip(c["min"], c["max"])]
        mine = [op for op in ops if not op["door"] and _facing_by_centre(op, mid) == side]
        bad, notes = [], []
        d = COMPASS[side]
        prog = _program(snap, "shading", spec)
        if prog is not None and "shading" in prog:  # card 35C: DNURBS's shading, sun at the summer and winter altitudes
            rows = prog["shading"]
            for row in rows:
                if row.get("depth") is None:
                    bad.append("%s has no shade over it" % row["window"])
                    continue
                sun = row.get("sun", [])
                op = next((o for o in _program_ops(prog) if o["index"] == row["opening"]), None)
                if sun and not sun[0]["to_sill"]:
                    bad.append("%s: summer sun reaches the glass (shade %s deep, %s above the sill)" % (
                        row["window"], ev.fmt_num(round(row["depth"])), ev.fmt_num(round(row["under"] - op["sill"])) if op else "?"))
                if "winter" in spec and len(sun) > 1 and sun[1]["shaded"] > spec.get("winter_max", 0.5):
                    bad.append("%s: %d%% shaded in winter" % (row["window"], round(100 * sun[1]["shaded"])))
                notes.append("shade %s deep, %s above the sill" % (ev.fmt_num(round(row["depth"])),
                                                                   ev.fmt_num(round(row["under"] - op["sill"])) if op else "?"))
            if not rows:
                bad.append("no windows facing %s" % side)
            item(label, not bad, "; ".join(bad or notes))
            continue
        for op in mine:
            a, bb = op["axis"], 1 - op["axis"]
            face = op["through"][1] if d[a] > 0 else op["through"][0]
            best = None
            for s in shades:
                if s["min"][bb] > op["along"][0] + 1 or s["max"][bb] < op["along"][1] - 1 or s["min"][2] < op["head"] - 1:
                    continue
                depth = (s["max"][a] - face) if d[a] > 0 else (face - s["min"][a])
                if depth <= 0:
                    continue
                if best is None or depth > best[0]:
                    best = (depth, s["min"][2])
            if best is None:
                bad.append("%s has no shade over it" % _show_op(op))
                continue
            depth, under = best
            reach = depth * math.tan(math.radians(spec.get("summer", 70)))
            if reach < under - op["sill"] - 1:
                bad.append("%s: summer sun reaches the glass (shade %s deep, %s above the sill)" % (
                    _show_op(op), ev.fmt_num(round(depth)), ev.fmt_num(round(under - op["sill"]))))
            if "winter" in spec:
                shaded = max(0.0, depth * math.tan(math.radians(spec["winter"])) - (under - op["head"])) / op["height"]
                if shaded > spec.get("winter_max", 0.5):
                    bad.append("%s: %d%% shaded in winter" % (_show_op(op), round(100 * shaded)))
            notes.append("shade %s deep, %s above the sill" % (ev.fmt_num(round(depth)), ev.fmt_num(round(under - op["sill"]))))
        if not mine:
            bad.append("no windows facing %s" % side)
        item(label, not bad, "; ".join(bad or notes))

    for spec in exp.get("grid", []):
        # The objects meeting `of` stand on grid lines along an axis: how many lines, how far apart (all, or in order),
        # symmetric, the middle bay widest.
        sel = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("of", {}))]
        k = "xyz".index(spec.get("axis", "x"))
        at = spec.get("at", "center")
        prog = _program(snap, "grid", spec)
        if prog is not None and "grid" in prog:  # card 35C: DNURBS's grid lines
            lines = prog["grid"]["lines"]
        else:
            vals = [(o["min"][k] + o["max"][k]) / 2 if at == "center" else o[at][k] for o in sel]
            lines = _clusters(vals, spec.get("tol", 10))
        gaps = [b - a for a, b in zip(lines, lines[1:])]
        ok = ev.in_range(len(lines), ev.count_range(spec.get("lines", [1, None])))
        if "spacing" in spec:
            ok = ok and all(ev.in_range(g, spec["spacing"]) for g in gaps)
        if "spacings" in spec:
            ok = ok and len(gaps) == len(spec["spacings"]) and all(ev.in_range(g, w) for g, w in zip(gaps, spec["spacings"]))
        if spec.get("symmetric"):
            ok = ok and all(abs(g - h) <= spec.get("tol", 10) for g, h in zip(gaps, reversed(gaps)))
        if "about" in spec:  # the lines mirror about this coordinate
            ok = ok and all(abs((a - spec["about"]) + (b - spec["about"])) <= spec.get("tol", 10) for a, b in zip(lines, reversed(lines)))
        if spec.get("middle_widest") and gaps:
            m = len(gaps) // 2
            ok = ok and len(gaps) % 2 == 1 and all(gaps[m] > g + 1 for i, g in enumerate(gaps) if i != m)
        label = spec.get("label") or "grid along %s" % spec.get("axis", "x")
        item(label, ok, "%d lines, bays %s" % (len(lines), ", ".join(ev.fmt_num(round(g, 1)) for g in gaps)))

    for spec in exp.get("trend", []):
        # Parametric: a value of each object meeting `of` follows its distance from a point (an attractor): Spearman's
        # rank correlation in range (near 1: grows with the distance, near -1: shrinks).
        sel = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("of", {}))]
        p = spec["from"]
        dist, val = [], []
        for o in sel:
            c = ev.box_center(o)
            dist.append(math.sqrt(sum((c[i] - p[i]) ** 2 for i in range(3) if p[i] is not None)))
            val.append(_value(o, spec["value"]))
        label = spec.get("label") or "%s against the distance from %s" % (spec["value"], ev.fmt_vec(p))
        if len(sel) < 3 or None in val:
            item(label, False, "%d objects" % len(sel))
            continue
        rho = _spearman(dist, val)
        need = ev.count_range(spec.get("count", [3, None]))
        item(label, ev.in_range(rho, spec["corr"]) and ev.in_range(len(sel), need),
             "%d objects, rank correlation %s" % (len(sel), ev.fmt_num(round(rho, 3)) if rho is not None else "? (all equal)"))

    for spec in exp.get("twist", []):
        # Floors turning: the objects meeting `of`, bottom up, each turned `step` degrees from the one below (read from
        # their upright faces' directions, so square plans repeat every 90 degrees).
        sel = sorted([o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("of", {}))], key=lambda o: o["min"][2])
        angles = [_plan_angle(o) for o in sel]
        label = spec.get("label") or "each turned %s degrees from the one below" % ev.show_range(spec["step"])
        if None in angles or len(angles) < 2:
            item(label, False, "%d objects, angles %s" % (len(sel), angles))
            continue
        steps = [((b - a + 45) % 90) - 45 for a, b in zip(angles, angles[1:])]
        need = ev.count_range(spec.get("count", [2, None]))
        item(label, ev.in_range(len(sel), need) and all(ev.in_range(abs(s), spec["step"]) for s in steps)
             and (all(s > 0 for s in steps) or all(s < 0 for s in steps)),
             "%d objects, steps %s" % (len(sel), ", ".join(sorted({ev.fmt_num(round(s, 2)) for s in steps}))))

    arch_judge_more(exp, objs, item)
    for spec in exp.get("stacked", []):
        # Every object meeting `of` above the lowest has one directly under it (same plan centre, its top at or below
        # this one's bottom): columns, windows over windows.
        sel = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("of", {}))]
        tol = spec.get("tol", 10)
        if not sel:
            item(spec.get("label") or "stacked", False, "none")
            continue
        low = min(o["min"][2] for o in sel)
        lone = []
        prog = _program(snap, "stacked", spec)
        if prog is not None and "stacked" in prog:  # card 35C: DNURBS's reading
            lone = ["id %s at %s" % (x["id"], ev.fmt_vec([round(c) for c in x.get("centre", [0, 0, 0])])) for x in prog["stacked"]["lone"]]
        for o in (sel if prog is None or "stacked" not in prog else []):
            if o["min"][2] <= low + tol:
                continue
            c = ev.box_center(o)
            if not any(p is not o and p["max"][2] <= o["min"][2] + tol and abs(ev.box_center(p)[0] - c[0]) <= tol
                       and abs(ev.box_center(p)[1] - c[1]) <= tol for p in sel):
                lone.append("id %s at %s" % (o["id"], ev.fmt_vec([round(x) for x in c])))
        need = ev.count_range(spec.get("count", [2, None]))
        item(spec.get("label") or "each over another", not lone and ev.in_range(len(sel), need),
             "%d objects%s" % (len(sel), "; nothing under " + ", ".join(lone[:4]) if lone else ""))


def _aggregate(sel, value):
    """A group's measure for `change`: count, height (its box's), twist (degrees turned bottom to top), or the sum of a
    value over its objects."""
    if value == "count":
        return float(len(sel))
    if value == "height":
        b = ev.union_box(sel)
        return b["size"][2] if b else None
    if value == "twist":
        sel = sorted(sel, key=lambda o: o["min"][2])
        a = [_plan_angle(o) for o in sel]
        if None in a or len(a) < 2:
            return None
        return abs(sum(((y - x + 45) % 90) - 45 for x, y in zip(a, a[1:])))
    vals = [_value(o, value) for o in sel]
    return sum(vals) if vals and None not in vals else None


def arch_judge_more(exp, objs, item):
    for spec in exp.get("spread", []):
        # A value over the objects meeting `of` (panels, slabs): its largest over its smallest in `ratio`, each in `each`.
        sel = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("of", {}))]
        vals = [_value(o, spec["value"]) for o in sel]
        label = spec.get("label") or "%s spread %s" % (spec["value"], ev.show_range(spec.get("ratio", [None, None])))
        need = ev.count_range(spec.get("count", [1, None]))
        if not vals or None in vals or min(vals) <= 0:
            item(label, False, "%d objects, values %s" % (len(sel), vals[:5]))
            continue
        r = max(vals) / min(vals)
        ok = ev.in_range(len(sel), need) and ("ratio" not in spec or ev.in_range(r, spec["ratio"])) and (
            "each" not in spec or all(ev.in_range(v, spec["each"]) for v in vals))
        item(label, ok, "%d objects, %s .. %s (x%s)" % (len(sel), ev.fmt_num(round(min(vals), 2)), ev.fmt_num(round(max(vals), 2)), ev.fmt_num(round(r, 3))))
    for spec in exp.get("change", []):
        # Parametric: the same measure of two groups (before and after a parameter changed): b over a in `ratio`, and
        # each in its own range (`a_value`, `b_value`).
        A = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("a", {}))]
        B = [o for o in objs if o.get("min") and not ev.object_fails(o, spec.get("b", {}))]
        va, vb = _aggregate(A, spec["value"]), _aggregate(B, spec["value"])
        label = spec.get("label") or "%s changes x%s" % (spec["value"], ev.show_range(spec.get("ratio", [None, None])))
        ok = va is not None and vb is not None and va > 0
        if ok and "ratio" in spec:
            ok = ev.in_range(vb / va, spec["ratio"])
        if ok and "a_value" in spec:
            ok = ev.in_range(va, spec["a_value"])
        if ok and "b_value" in spec:
            ok = ev.in_range(vb, spec["b_value"])
        item(label, ok, "before %s (%d objects), after %s (%d objects)" % (
            ev.fmt_num(round(va, 2)) if va is not None else "?", len(A), ev.fmt_num(round(vb, 2)) if vb is not None else "?", len(B)))


def _value(o, key):
    if key.startswith("size_"):
        i = "xyz".index(key[-1])
        return o["max"][i] - o["min"][i]
    if key in ARCH_REQ_KEYS:
        return arch_value(o, key)
    v = o.get(key)
    return v if ev._num(v) else None


def _ranks(xs):
    order = sorted(range(len(xs)), key=lambda i: xs[i])
    r = [0.0] * len(xs)
    i = 0
    while i < len(order):
        j = i
        while j + 1 < len(order) and abs(xs[order[j + 1]] - xs[order[i]]) <= 1e-9 * max(1, abs(xs[order[i]])):
            j += 1
        for k in range(i, j + 1):
            r[order[k]] = (i + j) / 2.0
        i = j + 1
    return r


def _spearman(a, b):
    ra, rb = _ranks(a), _ranks(b)
    ma, mb = sum(ra) / len(ra), sum(rb) / len(rb)
    cov = sum((x - ma) * (y - mb) for x, y in zip(ra, rb))
    va = math.sqrt(sum((x - ma) ** 2 for x in ra))
    vb = math.sqrt(sum((y - mb) ** 2 for y in rb))
    return cov / (va * vb) if va > 0 and vb > 0 else None


def _plan_angle(o):
    """The direction (degrees, 0..90) of an object's largest upright planar face, from its normal."""
    best = None
    for f in o.get("face_list") or []:
        n = f.get("normal")
        if f.get("type") != "plane" or not n or abs(n[2]) > 1e-3:
            continue
        if best is None or f.get("area", 0) > best[0]:
            best = (f.get("area", 0), math.degrees(math.atan2(n[1], n[0])) % 90)
    return best[1] if best else None


def json_short(d):
    return ", ".join("%s %s" % (k, ev.show_range(v) if not isinstance(v, (bool, str)) else v) for k, v in d.items()) or "any"
