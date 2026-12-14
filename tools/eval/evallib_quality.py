# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 34F (docs/commands/ai_freeform.md): surface-quality, panel, groove, symmetry and node-graph checks for the judge.

The numbers come from batch 34A's measures, asked of the control channel when the model is read (only for tasks that use
them, so old tasks are read as before), and kept in the snapshot so a saved result is judged again without DNURBS:

- `check` continuity / curvature / fairness / wall / draft per object (o["continuity"], o["curvature"], o["fairness"],
  o["wall"], o["draft"]); `check symmetry` per group of objects (snap["symmetry"]);
- each panel's edges (corners, sides, warp: o["panel"]);
- the node graph (`nodes op=state`: each node's kind, name, value and output counts: snap["graph"]).

A seam's level (G0 / G1 / G2) per edge comes from list_edges' `continuity` (evallib_arch.seam_counts: g2_seams, g1_seams,
g0_seams, curvature_jumps). A face's curvature (shape, gaussian_sign, radius_min) and a fillet's `type: fillet` and
radius come from list_faces (the snapshot's face_list).

Used from evallib.py through hooks (quality_measure, quality_object_fails, quality_face_fails, quality_judge).
"""
import json
import math

import evallib as ev

QUALITY_REQ_KEYS = {"continuity", "curvature", "fairness", "wall", "draft", "face_groups", "extraordinary", "genus"}
QUALITY_FACE_KEYS = {"shape", "gaussian_sign", "radius_min", "radius_ends"}
QUALITY_EXPECT_KEYS = {"panels", "groove", "symmetry", "graph"}
CHECKED = ("continuity", "curvature", "fairness", "wall", "draft")  # requirement keys measured with `check`
SURFACE_KINDS = ("brep", "extrusion", "subd", "surface", "nurbssurface", "planesurface", "revsurface", "sumsurface")
LEVELS = ("G2", "G1", "G0", "gap", "open")
CURVATURE_SHARES = ("convex", "concave", "saddle", "single_curved", "flat")
kMaxChecked = 80  # objects measured with `check` per requirement (a panel field is judged by `panels`, not by these)


# ------------------------------------------------------------------------------------------------- measured on read
def _strip(req):
    """A requirement without the keys measured here (to pick the objects worth measuring)."""
    return {k: v for k, v in req.items() if k not in QUALITY_REQ_KEYS and k not in ("has_faces", "count", "count_all", "label")
            and k not in ev.ARCH_REQ_KEYS}


def _reqs(exp):
    """Every object requirement in an expect, the nested ones too (each, gaps, the architecture checks' of / a / b ...)."""
    for r in exp.get("objects", []):
        yield r
    for e in exp.get("each", []):
        yield e.get("of", {})
        yield e.get("must", {})
    for g in exp.get("gaps", []):
        yield g.get("a", {})
        yield g.get("b", {})
    for key in ev.ARCH_EXPECT_KEYS | QUALITY_EXPECT_KEYS:
        for spec in exp.get(key, []) if isinstance(exp.get(key), list) else []:
            for r in ("walls", "rooms", "a", "b", "of", "over", "under", "shade", "model"):
                if isinstance(spec.get(r), dict):
                    yield spec[r]


def _surfacey(o):
    return (o.get("kind") or "").lower() in SURFACE_KINDS


def _row(r, check):
    for res in r.get("results", []) if r.get("ok") else []:
        if res.get("check") == check:
            return res
    return None


def _ask_check(sock, ids, checks, **extra):
    req = {"cmd": "check", "ids": ids, "checks": checks}
    req.update(extra)
    try:
        return ev.ask(sock, req, timeout=300)
    except OSError as e:  # a slow or gone instance: the requirement then says "not measured"
        return {"ok": False, "error": str(e)}


def _measure_object(sock, o, key, req):
    """One object's batch 34A numbers for one requirement key, kept on the object."""
    if key == "continuity":
        res = _row(_ask_check(sock, [o["id"]], ["continuity"]), "continuity")
        if res and "levels" in res:
            lv = dict(res["levels"])
            lv["open"] = res.get("open_edges", 0)
            o["continuity"] = lv
    elif key == "curvature":
        res = _row(_ask_check(sock, [o["id"]], ["curvature"]), "curvature")
        if res and "shape" in res:
            c = {k: res.get(k) for k in ("shape", "gaussian_sign", "radius_min", "radius_max", "sign_changes")}
            c.update({k: (res.get("shares") or {}).get(k) for k in CURVATURE_SHARES})
            o["curvature"] = c
    elif key == "fairness":
        res = _row(_ask_check(sock, [o["id"]], ["fairness"]), "fairness")
        if res and "inflections" in res:
            o["fairness"] = {"inflections": res.get("inflections"), "variation": res.get("variation"),
                             "most_in_one_section": res.get("most_in_one_section"), "sections": res.get("sections")}
    elif key == "wall":
        res = _row(_ask_check(sock, [o["id"]], ["wall"]), "wall")
        if res and ev._num(res.get("thinnest")):
            o["wall"] = {"min": res.get("thinnest"), "max": res.get("thickest"), "mean": res.get("mean")}
    elif key == "draft":
        d = (req.get("draft") or {}).get("direction", [0, 0, 1])
        res = _row(_ask_check(sock, [o["id"]], ["draft"], direction=d), "draft")
        if res and ev._num(res.get("min_draft_degrees")):
            o.setdefault("draft", {})[_dir_key(d)] = {"min": res["min_draft_degrees"], "max": res.get("max_draft_degrees")}


def _dir_key(d):
    return ",".join(ev.fmt_num(float(x)) for x in d)


def quality_measure(sock, snap, task):
    """What a task's batch 34F conditions read, asked once when the model is read (nothing for tasks that do not ask)."""
    exp = task.get("expect", {})
    objs = snap["objects"]
    for req in list(_reqs(exp)):
        keys = [k for k in CHECKED if k in req]
        if not keys:
            continue
        base = _strip(req)
        sel = [o for o in objs if _surfacey(o) and not ev.object_fails(o, base)][:kMaxChecked]
        for o in sel:
            for k in keys:
                if k == "draft":
                    if _dir_key((req.get("draft") or {}).get("direction", [0, 0, 1])) not in (o.get("draft") or {}):
                        _measure_object(sock, o, k, req)
                elif k not in o:
                    _measure_object(sock, o, k, req)
    for spec in exp.get("panels", []):
        for o in objs:
            if "panel" not in o and _surfacey(o) and not ev.object_fails(o, _strip(spec.get("of", {}))):
                r = ev.ask(sock, {"cmd": "edges", "id": o["id"], "limit": 64})
                if r.get("ok"):
                    o["panel"] = panel_shape(r.get("edges", []))
    for spec in exp.get("symmetry", []):
        sel = [o for o in objs if o.get("min") and not ev.object_fails(o, _strip(spec.get("of", {})))]
        key = symmetry_key(spec)
        if sel:
            r = _ask_check(sock, [o["id"] for o in sel], ["symmetry"], symmetry=spec.get("plane", "x"))
            res = _row(r, "symmetry")
            snap.setdefault("symmetry", {})[key] = {"deviation": res.get("deviation") if res else None, "ids": [o["id"] for o in sel]}
    if exp.get("graph"):
        try:
            r = ev.ask(sock, {"cmd": "nodes", "op": "state"}, timeout=120)
        except OSError as e:
            r = {"ok": False, "error": str(e)}
        snap["graph"] = graph_rows(r)


def symmetry_key(spec):
    return json.dumps([spec.get("of", {}), spec.get("plane", "x")], sort_keys=True)


def graph_rows(r):
    """The node graph as the judge keeps it: each node's id, kind, name, a number value (a slider's), its outputs' item
    counts and error."""
    rows = []
    for n in r.get("nodes", []) or []:
        props = n.get("props") or {}
        outs = n.get("outputs") or {}
        counts = {p: (n.get("outputs_count") or {}).get(p, len(v) if isinstance(v, list) else 0) for p, v in outs.items()}
        value = None
        for p, v in outs.items():
            if isinstance(v, list) and len(v) == 1:
                try:
                    value = float(v[0])
                    break
                except (TypeError, ValueError):
                    pass
        rows.append({"id": n.get("id"), "kind": n.get("kind"), "name": props.get("name") or props.get("title") or "",
                     "value": value, "outputs": counts, "error": n.get("error", "")})
    return rows


# ---------------------------------------------------------------------------------------------------------- panels
def _dist(a, b):
    return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b)))


def _sub(a, b):
    return [x - y for x, y in zip(a, b)]


def _cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def _dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def panel_shape(edges):
    """A panel's outline from its edges: corners (in order round it), side lengths, the two diagonals and the warp (for
    a quad: half the distance between its diagonals, how far each corner lies off the best plane; 0 for a triangle)."""
    outer = [e for e in edges if e.get("open", True)] or edges
    if not outer:
        return {"sides": [], "corners": [], "warp": None}
    sides = [e.get("length") for e in outer if ev._num(e.get("length"))]
    corners = []
    for e in outer:
        for p in (e.get("start"), e.get("end")):
            if p and not any(_dist(p, q) <= 1e-6 * max(1.0, max(abs(x) for x in p)) + 1e-6 for q in corners):
                corners.append(p)
    out = {"sides": sides, "corners": corners, "warp": 0.0 if len(corners) <= 3 else None}
    if len(corners) == 4:
        # Order round the outline: start at a corner, then the end of the edge leaving it.
        order = [corners[0]]
        for _ in range(3):
            last = order[-1]
            nxt = None
            for e in outer:
                s, t = e.get("start"), e.get("end")
                for a, b in ((s, t), (t, s)):
                    if a and b and _dist(a, last) < 1e-3 * max(1.0, _dist(corners[0], corners[2])) and not any(_dist(b, q) < 1e-6 for q in order):
                        nxt = b
                        break
                if nxt:
                    break
            if not nxt:
                break
            order.append(nxt)
        if len(order) == 4:
            p0, p1, p2, p3 = order
            out["diagonals"] = sorted([_dist(p0, p2), _dist(p1, p3)])
            d1, d2 = _sub(p2, p0), _sub(p3, p1)
            n = _cross(d1, d2)
            ln = math.sqrt(_dot(n, n))
            out["warp"] = abs(_dot(_sub(p1, p0), n)) / ln / 2 if ln > 1e-12 else 0.0
    return out


def panel_type_key(p, tol):
    vals = sorted(p.get("sides") or []) + list(p.get("diagonals") or [])
    return tuple(round(v / tol) for v in vals)


# ---------------------------------------------------------------------------------------------- object requirements
def _show(v):
    return ev.fmt_num(round(v, 3) if isinstance(v, float) else v) if ev._num(v) else str(v)


def _match_word(got, want):
    if isinstance(want, list):
        return got in want
    return got == want


def quality_object_fails(o, req):
    why = []
    for key in ("continuity", "curvature", "fairness", "wall"):
        if key not in req:
            continue
        got = o.get(key)
        if not got:
            why.append("%s not measured" % key)
            continue
        for k, want in req[key].items():
            v = got.get(k)
            if isinstance(want, (str, list)) and not (isinstance(want, list) and len(want) == 2 and all(x is None or ev._num(x) for x in want)):
                if not _match_word(v, want):
                    why.append("%s %s %s, not %s" % (key, k, v, want))
            elif not ev.in_range(v if ev._num(v) else None, want):
                why.append("%s %s %s, not %s" % (key, k.replace("_", " "), _show(v) if v is not None else "not measured", ev.show_range(want)))
    if "draft" in req:
        d = (o.get("draft") or {}).get(_dir_key(req["draft"].get("direction", [0, 0, 1])))
        if not d:
            why.append("draft not measured")
        elif "min" in req["draft"] and not ev.in_range(d["min"], req["draft"]["min"]):
            why.append("smallest draft %s degrees, not %s" % (_show(d["min"]), ev.show_range(req["draft"]["min"])))
    if "face_groups" in req:
        groups = o.get("face_groups") or {}
        for name, want in req["face_groups"].items():
            n = groups.get(name, 0)
            if isinstance(n, dict):
                n = n.get("faces", 0)
            if not ev.in_range(n, ev.count_range(want)):
                why.append("face group %r has %s faces, not %s (groups: %s)" % (name, n, ev.show_range(want), json.dumps(groups)[:120]))
    if "genus" in req:
        # How many through-holes (handles) a closed SubD or polysurface has, from its points, edges and faces (V - E + F).
        v, e, f = o.get("vertices"), o.get("edges"), o.get("faces")
        g = (2 - (v - e + f)) / 2 if o.get("closed") and all(ev._num(x) for x in (v, e, f)) else None
        if not ev.in_range(g, ev.count_range(req["genus"])):
            why.append("genus %s, not %s" % (_show(g) if g is not None else "not known", ev.show_range(req["genus"])))
    if "extraordinary" in req:
        x = o.get("extraordinary_vertices")
        n = x.get("count") if isinstance(x, dict) else (len(x) if isinstance(x, list) else x)
        if not ev.in_range(n if ev._num(n) else None, ev.count_range(req["extraordinary"])):
            why.append("%s extraordinary vertices, not %s" % (n, ev.show_range(req["extraordinary"])))
    return why


def face_radius_min(f):
    c = f.get("curvature")
    if isinstance(c, dict) and ev._num(c.get("radius_min")):
        return c["radius_min"]
    return f.get("radius") if ev._num(f.get("radius")) else None


def quality_face_fails(f, req):
    c = f.get("curvature") if isinstance(f.get("curvature"), dict) else {}
    shape = c.get("shape") or ("flat" if f.get("type") == "plane" else None)
    if "shape" in req and not _match_word(shape, req["shape"]):
        return "shape"
    if "gaussian_sign" in req and not _match_word(c.get("gaussian_sign") or ("zero" if f.get("type") in ("plane", "cylinder", "cone") else None),
                                                  req["gaussian_sign"]):
        return "gaussian_sign"
    if "radius_min" in req and not ev.in_range(face_radius_min(f), req["radius_min"]):
        return "radius_min"
    if "radius_ends" in req:
        # A variable fillet's two end radii, in either order (which end list_faces calls the start follows the edge).
        a, b = f.get("radius_start"), f.get("radius_end")
        ra, rb = req["radius_ends"]
        if not (ev._num(a) and ev._num(b)) or not ((ev.in_range(a, ra) and ev.in_range(b, rb)) or (ev.in_range(a, rb) and ev.in_range(b, ra))):
            return "radius_ends"
    return ""


# ------------------------------------------------------------------------------------------------------- the judge
def _sel(objs, req):
    return [o for o in objs if not ev.object_fails(o, req or {})]


def quality_judge(exp, objs, snap, item):
    for spec in exp.get("panels", []):
        # Panels (a facade or roof cut into pieces): how many, every side in range, the largest warp, how many types.
        sel = _sel(objs, spec.get("of", {}))
        need = ev.count_range(spec.get("count", [1, None]))
        label = spec.get("label") or "panels x%s" % ev.show_range(need)
        shapes = [o.get("panel") for o in sel]
        if not sel or None in shapes:
            item(label, False, "%d panels%s" % (len(sel), "; their edges were not read (snapshot before batch 34F?)" if sel else ""))
            continue
        bad = []
        sides = [s for p in shapes for s in p["sides"]]
        warps = [p["warp"] for p in shapes if p["warp"] is not None]
        if not ev.in_range(len(sel), need):
            bad.append("%d panels" % len(sel))
        if "side" in spec and not all(ev.in_range(s, spec["side"]) for s in sides):
            bad.append("sides %s .. %s, not all %s" % (_show(min(sides)), _show(max(sides)), ev.show_range(spec["side"])))
        if "corners" in spec and not all(ev.in_range(len(p["corners"]), ev.count_range(spec["corners"])) for p in shapes):
            bad.append("corners %s" % sorted({len(p["corners"]) for p in shapes}))
        if "warp" in spec and (len(warps) < len(shapes) and spec.get("corners") != 3 or not warps or not ev.in_range(max(warps), spec["warp"])):
            bad.append("largest warp %s (of %d measured), not %s" % (_show(max(warps)) if warps else "?", len(warps), ev.show_range(spec["warp"])))
        types = len({panel_type_key(p, spec.get("type_tol", 1.0)) for p in shapes})
        if "types" in spec and not ev.in_range(types, ev.count_range(spec["types"])):
            bad.append("%d types" % types)
        item(label, not bad, "; ".join(bad) or "%d panels, sides %s .. %s, warp up to %s, %d types" % (
            len(sel), _show(min(sides)) if sides else "?", _show(max(sides)) if sides else "?", _show(max(warps)) if warps else "?", types))

    for spec in exp.get("groove", []):
        # Grooves (parting lines, reveals) cut round a solid across `axis`: pairs of flat walls facing each other inside
        # the solid's height, `width` apart, and the groove's floor set in `depth` from the solid's side.
        label = spec.get("label") or "groove %s wide, %s deep" % (ev.show_range(spec.get("width", [None, None])), ev.show_range(spec.get("depth", [None, None])))
        found = []
        for o in _sel(objs, spec.get("of", {})):
            found += grooves_of(o, spec.get("axis", "z"), spec.get("tol", 1.0))
        good = [g for g in found if ("width" not in spec or ev.in_range(g["width"], spec["width"]))
                and ("depth" not in spec or ev.in_range(g["depth"], spec["depth"]))
                and ("at" not in spec or ev.in_range(g["at"], spec["at"]))]
        need = ev.count_range(spec.get("count", [1, None]))
        item("%s x%s" % (label, ev.show_range(need)), ev.in_range(len(good), need),
             "%d match (grooves: %s)" % (len(good), "; ".join("at %s width %s depth %s" % (_show(g["at"]), _show(g["width"]), _show(g["depth"]))
                                                             for g in found[:6]) or "none"))

    for spec in exp.get("symmetry", []):
        # The objects meeting `of` mirror onto themselves across a plane through their middle (check symmetry).
        label = spec.get("label") or "symmetric across %s" % spec.get("plane", "x")
        got = (snap.get("symmetry") or {}).get(symmetry_key(spec))
        if not got:
            item(label, False, "not measured (nothing met the requirement, or a snapshot before batch 34F)")
            continue
        dev = got.get("deviation")
        item(label, ev.in_range(dev if ev._num(dev) else None, spec.get("deviation", [None, 1.0])),
             "deviation %s over %d objects" % (_show(dev) if dev is not None else "?", len(got.get("ids", []))))

    for spec in exp.get("graph", []):
        # The node graph: a node (by its name, else its kind) has a value / an output with so many items; `model`: the
        # model holds as many objects meeting it as that output has items (the bake follows the graph, the old one
        # replaced); `nodes`: how many nodes the graph has.
        graph = snap.get("graph")
        label = spec.get("label") or "graph %s" % (spec.get("node") or "nodes")
        if graph is None:
            item(label, False, "the snapshot has no node graph")
            continue
        if "node" not in spec:
            item(label, ev.in_range(len(graph), ev.count_range(spec.get("nodes", [1, None]))), "%d nodes" % len(graph))
            continue
        want = spec["node"]
        nodes = [n for n in graph if (n.get("name") or "").lower() == want.lower()] or [n for n in graph if n.get("kind") == want]
        if not nodes:
            item(label, False, "no node named or of kind %r (names: %s)" % (want, ", ".join(sorted({n["name"] for n in graph if n["name"]}))[:200]))
            continue
        n = nodes[0]
        bad = []
        if "value" in spec and not ev.in_range(n.get("value"), spec["value"]):
            bad.append("value %s" % _show(n.get("value")))
        port = spec.get("port") or next(iter(n.get("outputs") or {"": 0}))
        items = (n.get("outputs") or {}).get(port)
        if "items" in spec and not ev.in_range(items, ev.count_range(spec["items"])):
            bad.append("%s has %s items" % (port, items))
        if "model" in spec:
            m = len(_sel(objs, spec["model"]))
            if m != items:
                bad.append("the model has %d such objects, the graph's %s %s" % (m, port, items))
        if n.get("error") and not spec.get("errors_ok"):
            bad.append("error: %s" % n["error"][:120])
        item(label, not bad, "; ".join(bad) or "%s: value %s, %s %s items" % (n.get("name") or n.get("kind"), _show(n.get("value")), port, items))


def grooves_of(o, axis="z", tol=1.0):
    """Grooves round a solid across an axis, from its flat faces: a wall looking down the axis (the groove's upper side)
    over a wall looking up it (the lower side), inside the solid's extent along the axis and overlapping in plan; the
    width is their distance, the depth how far the floor (the faces between them, looking out across the axis) lies in
    from the solid's box on that side, the smallest over the floor's faces (the floor follows the solid all round)."""
    k = "xyz".index(axis)
    faces = [f for f in o.get("face_list") or [] if f.get("type") == "plane" and f.get("normal") and f.get("box")]
    if not faces or not o.get("min"):
        return []
    lo, hi = o["min"][k], o["max"][k]
    down = [f for f in faces if f["normal"][k] < -0.999 and lo + tol < f["box"]["min"][k] < hi - tol]
    up = [f for f in faces if f["normal"][k] > 0.999 and lo + tol < f["box"]["min"][k] < hi - tol]
    out = []
    seen = set()
    for d in down:
        zd = d["box"]["min"][k]
        best = None
        for u in up:
            zu = u["box"]["min"][k]
            if zu >= zd - tol or not _overlap(d["box"], u["box"], k):
                continue
            if best is None or zu > best["box"]["min"][k]:
                best = u
        if best is None:
            continue
        zu = best["box"]["min"][k]
        key = (round(zd, 1), round(zu, 1))
        if key in seen:
            continue
        seen.add(key)
        depth = None
        for f in o.get("face_list") or []:
            n, fb = f.get("normal"), f.get("box")
            if not n or not fb or abs(n[k]) > 0.5 or fb["min"][k] < zu - tol or fb["max"][k] > zd + tol:
                continue
            if f.get("type") == "plane":
                # A flat floor face: how far in from the box side it looks to.
                j = max((i for i in range(3) if i != k), key=lambda i: abs(n[i]))
                if abs(n[j]) < 0.999:
                    continue
                at = (fb["min"][j] + fb["max"][j]) / 2
                d_in = (o["max"][j] - at) if n[j] > 0 else (at - o["min"][j])
            else:
                # A curved floor running round the solid (one face over its rounded corners): its box inside the solid's.
                d_in = min(min(fb["min"][j] - o["min"][j], o["max"][j] - fb["max"][j]) for j in range(3) if j != k)
            if d_in > tol and (depth is None or d_in < depth):
                depth = d_in
        if depth is not None:
            out.append({"at": (zd + zu) / 2, "width": zd - zu, "depth": depth})
    return out


def _overlap(a, b, k):
    return all(min(a["max"][i], b["max"][i]) - max(a["min"][i], b["min"][i]) > 0 for i in range(3) if i != k)
