# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The AI scoring frame (batch 30B, docs/commands/ai_native_schema.md): read a DNURBS model through the control channel,
judge it against a task's expected result, start a test instance, and talk MCP to `DNURBS --mcp`.

Standard library only. Used by tools/eval/check.py, tools/eval/reference.py and tools/eval/well_formed.py.
"""
import json
import math
import os
import re
import select
import socket
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
TASKS = os.path.join(REPO, "data", "mcp", "eval", "tasks")
CATEGORIES = ["parts", "architecture", "product", "subd", "mesh", "drawings", "nodes", "editing", "organising", "files",
              "curves_surfaces", "sdf", "image"]  # image: card 35L-D
# What a tool leaves in DNURBS's command history (the "[AI] ..." lines), to tell a forbidden tool was used.
TOOL_TRACES = {
    "run_script": [r"\[AI\] script started"],
    # bake from the node graph (31D: required_tools); nodes bake out= (28A) says "Baked ..." without the prefix (batch 32 scoring)
    "nodes": [r"\[AI\] nodes ", r"^Node Editor: Baked ", r"^Baked \d+ objects into the model"],
    "push_face": [r"\[AI\] push_face"],
    "select_parts": [r"\[AI\] select_parts", r"\[AI\] parts"],
    # batch 33: the intent tool (33A/33B); its history lines start "[AI] intent" (op= follows). Kept loose until merged.
    "intent": [r"\[AI\] intent\b"],
}


# ---------------------------------------------------------------------------------------------------- control channel
def pipe_path(name):
    """Windows: the named pipe of a control channel given as a path (src/AppPlaces.h does the same)."""
    return name if name.startswith("\\\\.\\pipe\\") else "\\\\.\\pipe\\" + re.sub(r"[\\/:]", "-", name)


def ask_pipe(sock, request, timeout):
    end = time.time() + timeout
    while True:
        try:
            f = open(pipe_path(sock), "r+b", buffering=0)
            break
        except FileNotFoundError:
            raise
        except OSError:  # every end of it busy just now
            if time.time() > end:
                raise
            time.sleep(0.02)
    with f:
        f.write((json.dumps(request) + "\n").encode())
        buf = b""
        while not buf.endswith(b"\n"):
            chunk = f.read(1 << 16)
            if not chunk:
                break
            buf += chunk
    return json.loads(buf) if buf else {"ok": False, "error": "no answer"}


def ask(sock, request, timeout=120):
    if os.name == "nt":
        return ask_pipe(sock, request, timeout)
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    s.connect(sock)
    s.sendall((json.dumps(request) + "\n").encode())
    buf = b""
    while not buf.endswith(b"\n"):
        chunk = s.recv(1 << 20)
        if not chunk:
            break
        buf += chunk
    s.close()
    return json.loads(buf) if buf else {"ok": False, "error": "no answer"}


def wait_idle(sock, seconds=120):
    """Until no command lines are playing (run answers at once; `state` says when they are done)."""
    end = time.time() + seconds
    st = ask(sock, {"cmd": "state"})
    while st.get("playing") and time.time() < end:
        time.sleep(0.1)
        st = ask(sock, {"cmd": "state"})
    return st


def snapshot(sock, history_lines=4000, task=None):
    """Everything the judge needs, read only: units, every object with its details, the history (for forbidden tools).
    With a task (batch 32D), also what its open conditions need measured: walls, printable, clearances between parts."""
    state = ask(sock, {"cmd": "state"})
    scene = ask(sock, {"cmd": "scene"}).get("objects", [])
    scene = [o for o in scene if not o.get("reference")]  # card 39N: a reference mesh is not part of the result
    ids = [o["id"] for o in scene]
    details = {}
    for i in range(0, len(ids), 200):
        for d in ask(sock, {"cmd": "object", "ids": ids[i:i + 200]}).get("objects", []):
            details[d.get("id")] = d
    objects = []
    for o in scene:
        merged = dict(details.get(o["id"], {}))
        merged.update(o)  # the scene row's min/max/size/layer/hidden/locked win
        objects.append(merged)
    for o in objects:  # batch 31D: a polysurface's faces (type, radius, axis, box), for hole and fillet checks
        if (o.get("kind") or "").lower() in ("brep", "extrusion") and _num(o.get("faces")) and o["faces"] <= kMaxFaces:
            r = ask(sock, {"cmd": "faces", "id": o["id"], "limit": kMaxFaces})
            if r.get("ok"):
                o["face_list"] = [{k: f[k] for k in FACE_KEYS if k in f} for f in r.get("faces", [])]
    hist = ask(sock, {"cmd": "history", "lines": history_lines}).get("lines", [])
    snap = {"units": state.get("units"), "prompt": state.get("prompt"), "running": state.get("running"),
            "objects": objects, "history": hist, "taken": time.strftime("%Y-%m-%d %H:%M:%S")}
    if task is not None:
        measure(sock, snap, task)
        arch_measure(sock, snap, task)  # batch 33E: edges for kinks / creases (evallib_arch.py)
        quality_measure(sock, snap, task)  # batch 34F: check's surface numbers, panels, symmetry, the graph (evallib_quality.py)
        change_measure(sock, snap, task)  # card 35D: the building read after a change (evallib_change.py)
        image_measure(sock, snap, task)  # card 35L-D: logic records, deviation from the original (evallib_image.py)
    return snap


# ------------------------------------------------------------------------- batch 32D: open conditions, measured once
SOLID_KINDS = ("brep", "extrusion", "mesh", "subd")


def _solid(o):
    return (o.get("kind") or "").lower() in SOLID_KINDS and o.get("closed") is True


def _walk_reqs(exp):
    """Every object requirement in an expect, nested ones too (each, gaps, no_overlap)."""
    for r in exp.get("objects", []):
        yield r
    for e in exp.get("each", []):
        yield e.get("of", {})
        yield e.get("must", {})
    for g in exp.get("gaps", []):
        yield g.get("a", {})
        yield g.get("b", {})


def measure_needs(task):
    exp = task.get("expect", {})
    needs = set()
    for r in _walk_reqs(exp):
        if "min_wall" in r:
            needs.add("wall")
        if "printable" in r:
            needs.add("printable")
    if exp.get("gaps") or exp.get("no_overlap"):
        needs.add("pairs")
    return needs


def measure(sock, snap, task):
    """What a task's open conditions read, asked of the control channel's check (the MCP check tool's own measure) when
    the model is read, so a saved result can be judged again later: each closed object's thinnest wall ("wall_min") and
    whether it is printable ("printable"), and each pair of closed objects' clearance ("pairs": state, distance,
    overlap). Only what the task asks for (old tasks read nothing more)."""
    sdf_measure(sock, snap, task)  # card 37C: deviation from the SDF objects (evallib_sdf.py)
    needs = measure_needs(task)
    if not needs:
        return
    solids = [o for o in snap["objects"] if _solid(o) and not o.get("hidden")]
    for o in solids:
        if "wall" in needs:
            r = ask(sock, {"cmd": "check", "ids": [o["id"]], "checks": ["wall"]}, timeout=300)
            o["wall_min"] = _check_number(r, ("thinnest", "min", "value"))
        if "printable" in needs:
            r = ask(sock, {"cmd": "check", "ids": [o["id"]], "checks": ["printable"]}, timeout=300)
            o["printable"] = bool(r.get("ok") and r.get("pass"))
            if not o["printable"]:
                o["printable_why"] = "; ".join(r.get("failed", []))[:300] or r.get("error", "")
    if "pairs" in needs and len(solids) > 1:
        pairs = {}
        for i, a in enumerate(solids):
            for b in solids[i + 1:]:
                r = ask(sock, {"cmd": "check", "ids": [a["id"]], "against": [b["id"]], "checks": ["clearance"]}, timeout=300)
                res = (r.get("results") or [{}])[0] if r.get("ok") else {}
                pairs["%s-%s" % tuple(sorted((a["id"], b["id"])))] = {
                    "state": res.get("state") or res.get("relation"),
                    "distance": _num_or_none(res.get("distance", res.get("nearest"))),
                    "overlap": _num_or_none(res.get("overlap_volume", res.get("overlap"))) or 0.0}
        snap["pairs"] = pairs


def _num_or_none(v):
    return v if _num(v) else None


def _check_number(r, keys):
    for res in r.get("results", []) if r.get("ok") else []:
        for k in keys:
            if _num(res.get(k)):
                return res[k]
    return None


kMaxFaces = 500  # the control channel's rows per answer (ObjectInfo.h kMaxRows)
FACE_KEYS = ("index", "type", "radius", "axis", "normal", "box", "area", "fillet", "neighbours",
             "curvature", "surface", "radius_start", "radius_end")  # the last four: batch 34A's, judged since 34F


# ----------------------------------------------------------------------------------------------------------- judging
def _num(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def in_range(value, want):
    """want: a number (exact), [lo, hi] (either may be null), or {"value": v, "tol": t} / {"value": v, "rel": r}."""
    if value is None:
        return False
    if isinstance(want, bool) or isinstance(want, str):
        return value == want
    if _num(want):
        return abs(value - want) <= 1e-6 * max(1.0, abs(want))
    if isinstance(want, list) and len(want) == 2:
        lo, hi = want
        return (lo is None or value >= lo - 1e-9) and (hi is None or value <= hi + 1e-9)
    if isinstance(want, dict):
        tol = want.get("tol", 0) + abs(want["value"]) * want.get("rel", 0)
        return abs(value - want["value"]) <= tol + 1e-9
    return False


def show_range(want):
    if isinstance(want, list):
        lo, hi = want
        if lo == hi:
            return str(lo)
        return "%s..%s" % ("" if lo is None else lo, "" if hi is None else hi)
    if isinstance(want, dict):
        return "%s ±%s" % (want["value"], want.get("tol", 0) + abs(want["value"]) * want.get("rel", 0))
    return str(want)


def kind_matches(kind, want):
    """Exact kind (Brep, Mesh, SubD, NurbsCurve ...) or a group: curve, dimension, text, any; a list is any of them."""
    if isinstance(want, list):
        return any(kind_matches(kind, w) for w in want)
    k, w = (kind or "").lower(), want.lower()
    if w == "any":
        return True
    if w == "curve":
        return k.endswith("curve")
    if w == "dimension":
        return k.startswith("dim") or k in ("annotation", "leader", "dimension") or "dimension" in k
    if w == "text":
        return k in ("text", "textdot", "annotation") or k.startswith("text")
    return k == w


def vec_close(got, want, tol):
    if got is None or len(got) != len(want):
        return False
    for g, w in zip(got, want):
        if w is None:
            continue
        t = tol if _num(tol) else tol[0]
        if abs(g - w) > t:
            return False
    return True


def vec_in_ranges(got, ranges):
    """Each axis in its [lo, hi] (null: any)."""
    if got is None:
        return False
    return all(r is None or in_range(g, r) for g, r in zip(got, ranges))


def show_ranges(ranges):
    return "[" + ", ".join("any" if r is None else show_range(r) for r in ranges) + "]"


def size_sorted_close(got, want, tol):
    """Sizes compared sorted (the object may lie along X or Y): "size_any_axis"."""
    if got is None:
        return False
    return all(abs(g - w) <= tol for g, w in zip(sorted(got), sorted(want)))


def obj_value(o, key):
    """A detail of an object, with the few names that differ between readers."""
    if key == "faces":
        v = o.get("faces")
        if isinstance(v, list):
            return len(v)
        return v if _num(v) else o.get("face_count")
    if key == "layer_locked":
        for k in ("layer_locked", "layerLocked"):
            if k in o:
                return o[k]
        lay = o.get("layer_state") or o.get("layer_info")
        if isinstance(lay, dict):
            return lay.get("locked")
        return None
    if key == "layer_visible":
        for k in ("layer_visible", "layer_on", "layerVisible"):
            if k in o:
                return o[k]
        lay = o.get("layer_state") or o.get("layer_info")
        if isinstance(lay, dict):
            return lay.get("visible", lay.get("on"))
        return None
    if key in ("hidden", "locked"):
        return bool(o.get(key, False))
    return o.get(key)


SCALAR_KEYS = ["closed", "valid", "volume", "area", "length", "faces", "edges", "vertices", "open_edges", "layer", "name",
               "hidden", "locked", "layer_locked", "layer_visible", "points", "degree", "periodic", "planar", "radius",
               "value", "text", "pattern", "pattern_scale", "pattern_angle_degrees"]  # the last three: batch 32D (a hatch's)


def object_fails(o, req):
    """What in one requirement this object does not meet (empty: it meets it)."""
    why = []
    if "kind" in req and not kind_matches(o.get("kind"), req["kind"]):
        why.append("kind %s, not %s" % (o.get("kind"), req["kind"]))
        return why
    tol = req.get("tol", 0.5)
    for key in ("min", "max", "size"):
        if key in req and not vec_close(o.get(key), req[key], tol):
            why.append("%s %s, not %s ±%s" % (key, fmt_vec(o.get(key)), fmt_vec(req[key]), tol))
    if "size_any_axis" in req and not size_sorted_close(o.get("size"), req["size_any_axis"], tol):
        why.append("size %s, not %s (any axis) ±%s" % (fmt_vec(o.get("size")), fmt_vec(req["size_any_axis"]), tol))
    for key in ("min", "max", "size"):
        if key + "_range" in req and not vec_in_ranges(o.get(key), req[key + "_range"]):
            why.append("%s %s, not in %s" % (key, fmt_vec(o.get(key)), show_ranges(req[key + "_range"])))
    # Batch 32D: the sizes sorted smallest first, each in its range (whichever way the object lies).
    if "size_sorted_range" in req and not vec_in_ranges(sorted(o["size"]) if o.get("size") else None, req["size_sorted_range"]):
        why.append("sizes %s (sorted), not in %s" % (fmt_vec(sorted(o["size"]) if o.get("size") else None),
                                                    show_ranges(req["size_sorted_range"])))
    if "min_wall" in req and not in_range(o.get("wall_min") if _num(o.get("wall_min")) else None, req["min_wall"]):
        why.append("thinnest wall %s, not %s" % (fmt_num(o["wall_min"]) if _num(o.get("wall_min")) else "not measured",
                                                 show_range(req["min_wall"])))
    if "printable" in req and bool(o.get("printable")) != req["printable"]:
        why.append("printable %s, not %s%s" % (o.get("printable", "not measured"), req["printable"],
                                               (" (%s)" % o["printable_why"]) if o.get("printable_why") else ""))
    for key in SCALAR_KEYS:
        if key in req:
            got = obj_value(o, key)
            want = req[key]
            ok = (got == want) if isinstance(want, (bool, str)) else in_range(got if _num(got) else None, want)
            if isinstance(want, str) and isinstance(got, str):
                ok = got.lower() == want.lower()
            if not ok:
                why.append("%s %s, not %s" % (key, "unknown" if got is None else fmt_num(got), show_range(want)))
    if "center" in req:
        c = box_center(o)
        if not vec_close(c, req["center"], tol):
            why.append("centre %s, not %s ±%s" % (fmt_vec(c), fmt_vec(req["center"]), tol))
    for freq in req.get("has_faces", []):
        fwhy = features_fail(o, freq)
        if fwhy:
            why.append(fwhy)
    if "name_matches" in req and not re.search(req["name_matches"], o.get("name") or "", re.I):
        why.append("name %r does not match %r" % (o.get("name"), req["name_matches"]))
    if "layer_matches" in req and not re.search(req["layer_matches"], o.get("layer") or "", re.I):
        why.append("layer %r does not match %r" % (o.get("layer"), req["layer_matches"]))
    why += arch_object_fails(o, req)  # batch 33E: plan area, aspect, module ... (evallib_arch.py)
    why += quality_object_fails(o, req)  # batch 34F: continuity, curvature, fairness, wall, draft ... (evallib_quality.py)
    why += sdf_object_fails(o, req)  # card 37C: sdf_deviation, sdf_parts (evallib_sdf.py)
    return why


def box_center(o):
    if not o.get("min") or not o.get("max"):
        return None
    return [(a + b) / 2 for a, b in zip(o["min"], o["max"])]


def _parallel(a, b, tol=1e-3):
    if not a or not b:
        return False
    la, lb = math.sqrt(sum(x * x for x in a)), math.sqrt(sum(x * x for x in b))
    if la < 1e-12 or lb < 1e-12:
        return False
    return abs(abs(sum(x * y for x, y in zip(a, b)) / (la * lb)) - 1) <= tol


def features(o):
    """A polysurface's faces as features (batch 31D): neighbouring cylinder (cone, sphere, torus) faces of the same radius
    and axis are one feature (a hole split at its seam is one hole), with their boxes joined. Planes stay one each."""
    faces = o.get("face_list")
    if faces is None:
        return None
    by_index = {f.get("index", i): f for i, f in enumerate(faces)}
    parent = {i: i for i in by_index}

    def root(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    for i, f in by_index.items():
        if f.get("type") == "plane" or not _num(f.get("radius")):
            continue
        for j in f.get("neighbours", []):
            g = by_index.get(j)
            if (g and g.get("type") == f.get("type") and _num(g.get("radius"))
                    and abs(g["radius"] - f["radius"]) <= 1e-3 * max(1, f["radius"])
                    and (_parallel(f.get("axis"), g.get("axis")) or f.get("axis") is None and g.get("axis") is None)):
                parent[root(j)] = root(i)
    groups = {}
    for i in by_index:
        groups.setdefault(root(i), []).append(by_index[i])
    out = []
    for fs in groups.values():
        boxes = [f["box"] for f in fs if f.get("box")]
        lo = [min(b["min"][k] for b in boxes) for k in range(3)] if boxes else None
        hi = [max(b["max"][k] for b in boxes) for k in range(3)] if boxes else None
        f0 = fs[0]
        feat = {"type": f0.get("type"), "radius": f0.get("radius"), "axis": f0.get("axis"), "normal": f0.get("normal"),
                "fillet": any(f.get("fillet") for f in fs), "area": sum(f.get("area", 0) for f in fs),
                "min": lo, "max": hi, "size": [h - l for l, h in zip(lo, hi)] if lo else None,
                "center": [(l + h) / 2 for l, h in zip(lo, hi)] if lo else None, "faces": len(fs)}
        for k in ("curvature", "surface", "radius_start", "radius_end"):  # batch 34F: a free-form face's curvature, a variable fillet's ends
            if k in f0:
                feat[k] = f0[k]
        out.append(feat)
    return out


def feature_fails(f, req):
    """What in one face requirement this feature does not meet (keys: type, radius, axis, normal, fillet, area, min, max,
    size, center with tol)."""
    tol = req.get("tol", 0.05)
    if "type" in req and (f.get("type") or "").lower() != req["type"].lower():
        return "type"
    if "radius" in req and not in_range(f.get("radius") if _num(f.get("radius")) else None, req["radius"]):
        return "radius"
    for key in ("axis", "normal"):
        if key in req and not _parallel(f.get(key), req[key]):
            return key
    if "fillet" in req and bool(f.get("fillet")) != req["fillet"]:
        return "fillet"
    if "area" in req and not in_range(f.get("area"), req["area"]):
        return "area"
    for key in ("min", "max", "size", "center"):
        if key in req and not vec_close(f.get(key), req[key], tol):
            return key
        if key + "_range" in req and not vec_in_ranges(f.get(key), req[key + "_range"]):  # batch 32D
            return key
    if "size_sorted_range" in req and not vec_in_ranges(sorted(f["size"]) if f.get("size") else None, req["size_sorted_range"]):
        return "size"
    # batch 33E: pitch, slope, facing (evallib_arch.py); batch 34F: curvature shape, smallest radius (evallib_quality.py)
    return arch_face_fails(f, req) or quality_face_fails(f, req)


def ring_fails(points, ring):
    """Points (feature or object centres) on a circle: {"center": [x, y, z|null], "radius": r|range, "even": true,
    "tol": t (distance), "tol_deg": a}. The circle lies across `axis` (default Z): coordinates along it are not used."""
    axis = ring.get("axis", [0, 0, 1])
    k = max(range(3), key=lambda i: abs(axis[i]))
    u, v = [i for i in range(3) if i != k]
    c = ring.get("center", [0, 0, 0])
    tol = ring.get("tol", 0.05)
    want_r = ring["radius"]
    if _num(want_r):
        want_r = {"value": want_r, "tol": tol}
    angles = []
    for p in points:
        r = math.hypot(p[u] - (c[u] or 0), p[v] - (c[v] or 0))
        if not in_range(r, want_r):
            return "a centre at %s is %s from %s, not %s" % (fmt_vec(p), fmt_num(r), fmt_vec(c), show_range(want_r))
        angles.append(math.degrees(math.atan2(p[v] - (c[v] or 0), p[u] - (c[u] or 0))) % 360)
    if ring.get("even") and len(angles) > 1:
        angles.sort()
        gaps = [b - a for a, b in zip(angles, angles[1:])] + [angles[0] + 360 - angles[-1]]
        step = 360.0 / len(angles)
        worst = max(abs(g - step) for g in gaps)
        if worst > ring.get("tol_deg", 0.5):
            return "not evenly spaced (gaps %s degrees)" % ", ".join(fmt_num(round(g, 2)) for g in gaps)
    if "first_angle" in ring and angles:
        a0 = ring["first_angle"] % 360
        if min(abs((a - a0 + 180) % 360 - 180) for a in angles) > ring.get("tol_deg", 0.5):
            return "none at %s degrees" % fmt_num(a0)
    return ""


def features_fail(o, freq):
    """One face requirement of an object: how many of its features meet it (count, default at least 1), and, with
    "ring", whether those lie evenly on a circle. Empty when met."""
    feats = features(o)
    label = freq.get("label") or describe_face_req(freq)
    if feats is None:
        return "%s: the snapshot has no face list (taken before batch 31D?)" % label
    match = [f for f in feats if not feature_fails(f, freq)]
    need = count_range(freq.get("count", [1, None]))
    if not in_range(len(match), need):
        near = ""
        same = [f for f in feats if f.get("type") == freq.get("type")] if "type" in freq else feats
        if same and len(match) < (need[0] or 0):
            near = "; %s: %s" % (freq.get("type", "faces"), ", ".join(
                "r %s at %s" % (fmt_num(f["radius"]) if _num(f.get("radius")) else "-", fmt_vec(f.get("center")))
                for f in same[:12]))
        return "%s x%s: %d found%s" % (label, show_range(need), len(match), near)
    if "ring" in freq and match:
        why = ring_fails([f["center"] for f in match], freq["ring"])
        if why:
            return "%s: %s" % (label, why)
    if "row" in freq and match:
        why = row_fails([f["center"] for f in match], freq["row"])
        if why:
            return "%s: %s" % (label, why)
    if "inset" in freq and match:
        why = inset_fails(o, match, freq["inset"])
        if why:
            return "%s: %s" % (label, why)
    return ""


def row_fails(points, row):
    """Batch 33: points (feature centres) in a straight row, `spacing` apart (a range or {value, tol}) from one to the
    next; `axis` "x" / "y" / "z" (optional) is the row's direction; `tol` how far a centre may lie off the row line."""
    if len(points) < 2:
        return "only %d in the row" % len(points)
    tol = row.get("tol", 0.05)
    if row.get("axis"):
        k = "xyz".index(row["axis"])
    else:
        k = max(range(3), key=lambda i: max(p[i] for p in points) - min(p[i] for p in points))
    pts = sorted(points, key=lambda p: p[k])
    for p in pts:
        for i in range(3):
            if i != k and abs(p[i] - pts[0][i]) > tol:
                return "a centre at %s is off the row along %s" % (fmt_vec(p), "xyz"[k])
    steps = [b[k] - a[k] for a, b in zip(pts, pts[1:])]
    want = row["spacing"]
    if _num(want):
        want = {"value": want, "tol": tol}
    if "spacing" in row and not all(in_range(d, want) for d in steps):
        return "spacing %s, not %s" % (", ".join(fmt_num(round(d, 3)) for d in steps), show_range(want))
    return ""


def inset_fails(o, feats, inset):
    """Batch 33: each feature's centre lies `x` from the nearer X side of its object's box and `y` from the nearer Y side
    (z likewise): corner holes "8 from the edges" on a plate of any size. Each value a range or {value, tol}."""
    if not o.get("min") or not o.get("max"):
        return "the object has no box"
    for f in feats:
        c = f.get("center")
        for k, ax in enumerate("xyz"):
            if ax not in inset or c is None:
                continue
            d = min(c[k] - o["min"][k], o["max"][k] - c[k])
            if not in_range(d, inset[ax]):
                return "a centre at %s is %s from the nearer %s side, not %s" % (fmt_vec(c), fmt_num(round(d, 3)),
                                                                                  ax.upper(), show_range(inset[ax]))
    return ""


def describe_face_req(freq):
    parts = [freq.get("type", "face")]
    if "radius" in freq:
        parts.append("r " + show_range(freq["radius"]))
    if "center" in freq:
        parts.append("at " + fmt_vec(freq["center"]))
    if freq.get("fillet"):
        parts.append("fillet")
    return " ".join(parts)


def fmt_num(v):
    if isinstance(v, float):
        return ("%.3f" % v).rstrip("0").rstrip(".")
    return str(v)


def fmt_vec(v):
    if v is None:
        return "?"
    return "[" + ", ".join("-" if x is None else fmt_num(x) for x in v) + "]"


def union_box(objs):
    mins = [o["min"] for o in objs if o.get("min")]
    maxs = [o["max"] for o in objs if o.get("max")]
    if not mins:
        return None
    lo = [min(m[i] for m in mins) for i in range(3)]
    hi = [max(m[i] for m in maxs) for i in range(3)]
    return {"min": lo, "max": hi, "size": [h - l for l, h in zip(lo, hi)]}


def count_range(want):
    if _num(want):
        return [want, want]
    return want


def judge(task, snap):
    """Each expected item: (name, passed, what differs). The task passes when every item does."""
    exp = task.get("expect", {})
    objs = [o for o in snap["objects"] if exp.get("count_hidden", True) or not o.get("hidden")]
    ignore = exp.get("ignore_kinds", [])
    if ignore:
        objs = [o for o in objs if not kind_matches(o.get("kind"), ignore)]
    items = []

    def item(name, ok, diff=""):
        items.append((name, bool(ok), diff))

    if "units" in exp:
        item("units", (snap.get("units") or "").lower() == exp["units"].lower(), "units %s" % snap.get("units"))
    if "count" in exp:
        r = count_range(exp["count"])
        item("object count %s" % show_range(r), in_range(len(objs), r), "%d objects" % len(objs))
    for k, want in exp.get("kinds", {}).items():
        n = sum(1 for o in objs if kind_matches(o.get("kind"), k))
        r = count_range(want)
        item("%s count %s" % (k, show_range(r)), in_range(n, r), "%d %s" % (n, k))
    if "bbox" in exp:
        want = exp["bbox"]
        b = union_box([o for o in objs if "kind" not in want or kind_matches(o.get("kind"), want["kind"])])
        tol = want.get("tol", 1)
        ok, diff = b is not None, []
        for key in ("min", "max", "size"):
            if key in want and b is not None and not vec_close(b[key], want[key], tol):
                ok = False
                diff.append("%s %s, not %s" % (key, fmt_vec(b[key]), fmt_vec(want[key])))
        if "size_any_axis" in want and b is not None and not size_sorted_close(b["size"], want["size_any_axis"], tol):
            ok = False
            diff.append("size %s, not %s (any axis)" % (fmt_vec(b["size"]), fmt_vec(want["size_any_axis"])))
        for key in ("min", "max", "size"):
            if key + "_range" in want and b is not None and not vec_in_ranges(b[key], want[key + "_range"]):
                ok = False
                diff.append("%s %s, not in %s" % (key, fmt_vec(b[key]), show_ranges(want[key + "_range"])))
        item("whole model box ±%s" % tol, ok, "; ".join(diff) if b else "no objects")
    used = set()
    for req in exp.get("objects", []):
        need = count_range(req.get("count", 1))
        label = req.get("label") or describe_req(req)
        found, nearest = [], None
        for o in objs:
            if o["id"] in used:
                continue
            why = object_fails(o, req)
            if not why:
                found.append(o["id"])
                if need[1] is not None and len(found) >= need[1] and not req.get("count_all"):
                    break
            elif nearest is None or len(why) < len(nearest[1]):
                nearest = (o["id"], why)
        if req.get("count_all"):
            ok = in_range(len(found), need)
        else:
            ok = len(found) >= need[0]
        used.update(found if ok else [])
        diff = "%d found" % len(found)
        if not ok and nearest:
            diff += "; nearest id %s: %s" % (nearest[0], "; ".join(nearest[1]))
        item("%s x%s" % (label, show_range(need)), ok, diff)
    for pat in exp.get("patterns", []):
        # Batch 31D: objects that meet a requirement lie evenly on a circle (chairs round a table, columns ...).
        sel = [o for o in objs if not object_fails(o, pat["objects"])]
        need = count_range(pat.get("count", [1, None]))
        label = pat.get("label") or "pattern of %s" % describe_req(pat["objects"])
        if not in_range(len(sel), need):
            item("%s x%s" % (label, show_range(need)), False, "%d found" % len(sel))
            continue
        why = ring_fails([box_center(o) for o in sel], pat["ring"])
        item("%s x%s on a circle r %s" % (label, show_range(need), show_range(pat["ring"]["radius"])), not why, why)
    # Batch 32D (docs/commands/ai_native_features.md, decision 5): open tasks judged by conditions, not one shape.
    for e in exp.get("each", []):
        # Every object meeting `of` meets `must` (and there are `count` of them, default at least 1).
        sel = [o for o in objs if not object_fails(o, e.get("of", {}))]
        need = count_range(e.get("count", [1, None]))
        label = e.get("label") or "each %s" % describe_req(e.get("of", {}))
        bad = [(o["id"], object_fails(o, e.get("must", {}))) for o in sel]
        bad = [b for b in bad if b[1]]
        diff = "%d found" % len(sel)
        if bad:
            diff += "; id %s: %s" % (bad[0][0], "; ".join(bad[0][1]))
        item("%s x%s" % (label, show_range(need)), in_range(len(sel), need) and not bad, diff)
    pairs = snap.get("pairs")
    for g in exp.get("gaps", []):
        # Pairs of objects (one meeting a, the other b) whose clearance meets the gap: distance range, state.
        label = g.get("label") or "gap %s between %s and %s" % (show_range(g.get("distance", [None, None])),
                                                               describe_req(g.get("a", {})), describe_req(g.get("b", {})))
        need = count_range(g.get("count", [1, None]))
        if pairs is None:
            item("%s x%s" % (label, show_range(need)), False, "the snapshot has no clearances (taken before batch 32D?)")
            continue
        A = [o for o in objs if not object_fails(o, g.get("a", {}))]
        B = [o for o in objs if not object_fails(o, g.get("b", {}))]
        good, seen, near = 0, set(), None
        for a in A:
            for b in B:
                key = tuple(sorted((a["id"], b["id"])))
                if a["id"] == b["id"] or key in seen:
                    continue
                seen.add(key)
                p = pairs.get("%s-%s" % key)
                if p is None:
                    continue
                ok = True
                if "distance" in g and not in_range(p.get("distance"), g["distance"]):
                    ok = False
                if "state" in g and p.get("state") not in (g["state"] if isinstance(g["state"], list) else [g["state"]]):
                    ok = False
                if ok:
                    good += 1
                elif near is None:
                    near = "ids %s-%s: %s, distance %s" % (key[0], key[1], p.get("state"),
                                                          fmt_num(p["distance"]) if _num(p.get("distance")) else "?")
        item("%s x%s" % (label, show_range(need)), in_range(good, need),
             "%d pairs meet it (of %d)%s" % (good, len(seen), "; e.g. " + near if near and not in_range(good, need) else ""))
    if exp.get("no_overlap"):
        # No two objects meeting `of` overlap by more than `volume` (touching is fine).
        nov = exp["no_overlap"] if isinstance(exp["no_overlap"], dict) else {}
        if pairs is None:
            item("no parts overlap", False, "the snapshot has no clearances (taken before batch 32D?)")
        else:
            sel = {o["id"] for o in objs if not object_fails(o, nov.get("of", {}))}
            limit = nov.get("volume", 1e-3)
            over = [(k, p) for k, p in pairs.items()
                    if {int(x) for x in k.split("-")} <= sel and p.get("state") == "intersect" and (p.get("overlap") or 0) > limit]
            item(nov.get("label", "no parts overlap"), not over,
                 "; ".join("ids %s overlap by %s" % (k, fmt_num(p.get("overlap") or 0)) for k, p in over[:4]))
    for a in exp.get("aisles", []):
        # Batch 33: a clear band runs along `axis` (no object meeting `of` reaches into it), `width` wide across, within
        # `within` on the other axis; every such object lies long side across the band and has a short side on its edge.
        tol = a.get("tol", 0.01)
        ax = {"x": 0, "y": 1}[a.get("axis", "x")]
        cross = 1 - ax
        sel = [o for o in objs if not object_fails(o, a.get("of", {})) and o.get("min") and o.get("max")]
        label = a.get("label") or "aisle %s wide along %s" % (show_range(a.get("width", [None, None])), a.get("axis", "x"))
        lo, hi = a.get("within", [min((o["min"][cross] for o in sel), default=0), max((o["max"][cross] for o in sel), default=0)])
        spans = sorted((o["min"][cross], o["max"][cross]) for o in sel)
        free, edge = [], lo
        for s0, s1 in spans:
            if s0 > edge + tol:
                free.append((edge, s0))
            edge = max(edge, s1)
        if hi > edge + tol:
            free.append((edge, hi))
        bands = [f for f in free if in_range(f[1] - f[0], a.get("width", [None, None]))]
        bad = []
        for o in sel:
            size = [o["max"][i] - o["min"][i] for i in range(2)]
            if size[cross] < size[ax] - tol:
                bad.append("id %s lies along the aisle" % o["id"])
                continue
            if not any(abs(o["max"][cross] - b0) <= tol or abs(o["min"][cross] - b1) <= tol for b0, b1 in bands):
                bad.append("id %s does not open onto an aisle" % o["id"])
        diff = "aisles %s" % (", ".join("%s..%s" % (fmt_num(b0), fmt_num(b1)) for b0, b1 in bands) or "none wide enough")
        if free and not bands:
            diff += " (widest clear band %s)" % fmt_num(max(f[1] - f[0] for f in free))
        if bad:
            diff += "; %d bays: %s" % (len(bad), "; ".join(bad[:3]))
        item(label, bool(sel) and bool(bands) and not bad, diff)
    arch_judge(exp, objs, snap, item)  # batch 33E: rooms, openings, storeys ... (evallib_arch.py)
    quality_judge(exp, objs, snap, item)  # batch 34F: panels, grooves, symmetry, the node graph (evallib_quality.py)
    change_judge(exp, snap, item)  # card 35D: what a one-sentence change did and did not move (evallib_change.py)
    image_judge(exp, task, snap, objs, item)  # card 35L-D: the layered plan and the model against the original (evallib_image.py)
    for name, want in exp.get("layers", {}).items():
        on = [o for o in objs if (o.get("layer") or "").lower() == name.lower()]
        if "objects" in want:
            r = count_range(want["objects"])
            item("layer %s objects %s" % (name, show_range(r)), in_range(len(on), r), "%d on it" % len(on))
        for key in ("locked", "visible"):
            if key in want:
                vals = {obj_value(o, "layer_" + key) for o in on}
                if not on:
                    item("layer %s %s=%s" % (name, key, want[key]), False, "no objects on it to read the layer from")
                elif None in vals:
                    item("layer %s %s=%s" % (name, key, want[key]), False,
                         "the control channel does not give the layer's %s state (needs batch 30C)" % key)
                else:
                    item("layer %s %s=%s" % (name, key, want[key]), vals == {want[key]}, "%s" % sorted(vals))
    for f in exp.get("files", []):
        seen = file_facts(f) if os.path.isfile(f["path"]) else snap.get("files", {}).get(os.path.basename(f["path"]))
        if not seen or seen["bytes"] < 0:
            item("file %s" % os.path.basename(f["path"]), False, "missing")
            continue
        ok = seen["bytes"] >= f.get("min_bytes", 1)
        diff = "%d bytes" % seen["bytes"]
        if ok and "contains" in f:
            ok = bool(seen.get("contains"))
            diff += "" if ok else "; no %r in it" % f["contains"]
        item("file %s" % os.path.basename(f["path"]), ok, diff)
    hist = "\n".join(snap.get("history", []))
    for tool in task.get("forbidden_tools", []):
        traces = TOOL_TRACES.get(tool, [re.escape("[AI] " + tool)])
        used_it = any(re.search(t, hist, re.M) for t in traces)
        item("did not use %s" % tool, not used_it, "used" if used_it else "")
    for tool in task.get("required_tools", []):
        traces = TOOL_TRACES.get(tool, [re.escape("[AI] " + tool)])
        used_it = any(re.search(t, hist, re.M) for t in traces)
        item("used %s" % tool, used_it, "" if used_it else "not used (the task asks for it)")
    if exp.get("no_command_waiting", True):
        item("no command left waiting", not snap.get("running"), "%s is still waiting" % snap.get("running"))
    passed = all(ok for _, ok, _ in items)
    return passed, items


def file_facts(f):
    """What a written file holds, for the judge now or later (the run's scratch folder may be gone by then)."""
    path = f["path"]
    if not os.path.isfile(path):
        return {"bytes": -1}
    facts = {"bytes": os.path.getsize(path)}
    if "contains" in f:
        with open(path, "rb") as fh:
            facts["contains"] = f["contains"].encode() in fh.read(1 << 20)
    return facts


def record_files(task, snap):
    """Keep the facts about a task's files in its snapshot (by file name), so check.py --all can judge them later."""
    snap["files"] = {os.path.basename(f["path"]): file_facts(f) for f in task.get("expect", {}).get("files", [])}
    return snap


def describe_req(req):
    parts = []
    if "kind" in req:
        parts.append(req["kind"] if isinstance(req["kind"], str) else "/".join(req["kind"]))
    for key in ("closed", "layer"):
        if key in req:
            parts.append("%s=%s" % (key, req[key]))
    if "size" in req:
        parts.append("size " + fmt_vec(req["size"]))
    if "size_any_axis" in req:
        parts.append("size~" + fmt_vec(req["size_any_axis"]))
    for key in ("volume", "faces"):
        if key in req:
            parts.append("%s %s" % (key, show_range(req[key])))
    return " ".join(parts) or "object"


def format_result(task, passed, items):
    out = ["%s %s [%s]" % ("PASS" if passed else "FAIL", task["id"], task["category"])]
    for name, ok, diff in items:
        out.append("  %s %s%s" % ("ok  " if ok else "FAIL", name, "" if ok or not diff else "  -- " + diff))
    return "\n".join(out)


# --------------------------------------------------------------------------------------------------------- tasks
def load_tasks(folder=TASKS):
    tasks = []
    for name in sorted(os.listdir(folder)):
        if name.endswith(".json"):
            with open(os.path.join(folder, name), encoding="utf-8") as f:
                t = json.load(f)
            t["_file"] = os.path.join(folder, name)
            tasks.append(t)
    return tasks


def load_task(path_or_id):
    if os.path.isfile(path_or_id):
        with open(path_or_id, encoding="utf-8") as f:
            t = json.load(f)
        t["_file"] = path_or_id
        return t
    for t in load_tasks():
        if t["id"] == path_or_id:
            return t
    raise SystemExit("No task %s (a file, or an id in %s)." % (path_or_id, TASKS))


def substitute(value, mapping):
    """{OUT} and the like in a task's prompt, setup or expected files."""
    if isinstance(value, str):
        for k, v in mapping.items():
            value = value.replace("{" + k + "}", v)
        return value
    if isinstance(value, list):
        return [substitute(v, mapping) for v in value]
    if isinstance(value, dict):
        return {k: substitute(v, mapping) for k, v in value.items()}
    return value


# --------------------------------------------------------------------------------------------- a test instance
def default_app():
    if os.name == "nt":
        return os.path.join(REPO, "build", "Sophicfire.exe")
    return os.path.join(REPO, "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire")


class Instance:
    """A DNURBS of its own: its own socket, a scratch settings folder and a scratch Claude Desktop config, so the
    user's DNURBS, its settings and their real Claude config are never touched."""

    def __init__(self, app, sock, scratch, tier="Modeling", headless=None):
        self.app, self.sock, self.scratch, self.tier = app, sock, scratch, tier
        # Card 60D (docs/commands/batch60_ai_reliability.md): headless, no window on screen (Qt's offscreen platform).
        # Every harness can choose it: headless=True here, or DNURBS_EVAL_HEADLESS=1 (what --headless of reference.py and
        # comp_tasks.py / curved_tasks.py set).
        self.headless = headless if headless is not None else os.environ.get("DNURBS_EVAL_HEADLESS") == "1"
        self.proc = None
        self.started_seconds = None

    def start(self, timeout=30):
        os.makedirs(os.path.join(self.scratch, "settings"), exist_ok=True)
        cfg = os.path.join(self.scratch, "claude_desktop_config.json")
        if not os.path.exists(cfg):
            with open(cfg, "w") as f:
                f.write("{}\n")
        env = dict(os.environ, DNURBS_CLAUDE_DESKTOP_CONFIG=cfg, DNURBS_SETTINGS_DIR=os.path.join(self.scratch, "settings"))
        self._write_tier(env)
        if os.path.exists(pipe_path(self.sock) if os.name == "nt" else self.sock):
            try:
                ask(self.sock, {"cmd": "state"}, timeout=2)
                raise SystemExit("Something already answers on %s; give another --socket." % self.sock)
            except (ConnectionRefusedError, FileNotFoundError, socket.timeout, OSError):
                pass
        args = [self.app, "--headless" if self.headless else "--control", "--control-socket", self.sock]
        if self.headless:  # its unsaved changes on quit go to the scratch folder, never the system's temporary one
            args += ["--recovery-dir", os.path.join(self.scratch, "recovery"), "--files", self.scratch]
            # 2026-12-24: with --files given, reading is kept to it too; the tasks read reference files from all over
            # this machine (the repository's examples, the reference images), so everything may be read, nothing more written.
            # (Card USD-IN: read_everywhere = False on the instance leaves reading to the scratch folder alone.)
            if getattr(self, "read_everywhere", True):
                args += ["--read-files", "/"]
        args += list(getattr(self, "extra_args", []))  # card 56D: e.g. a model to open at start
        env.update(getattr(self, "extra_env", {}))  # card 56D: e.g. DNURBS_STARTUP_TRACE=1
        # Card 56D: what it writes to stderr kept in a file when stderr_path is set (the start-up trace), else dropped.
        err = open(self.stderr_path, "w") if getattr(self, "stderr_path", None) else subprocess.DEVNULL
        t0 = time.time()
        self.proc = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL, stderr=err)
        end = time.time() + timeout
        while time.time() < end:
            try:
                if ask(self.sock, {"cmd": "state"}, timeout=2).get("ok"):
                    self.started_seconds = time.time() - t0
                    return self
            except (ConnectionRefusedError, FileNotFoundError, socket.timeout, OSError):
                pass
            time.sleep(0.3)
        self.stop()
        raise SystemExit("The test instance did not answer on %s." % self.sock)

    def _write_tier(self, env):
        # DNURBS keeps the MCP permission in its settings (Tools > MCP Permissions: key ai/mcpPermission); with
        # DNURBS_SETTINGS_DIR they are <dir>/Sophicfire/Sophicfire.ini. Set it before the start.
        # Card N-A (docs/commands/node_editor_gh.md): ai/askSeconds too: nobody sits at a test instance, so a question to
        # the user (save a node graph, open a file) is closed unanswered after 30 s (a test answers it with answer_question
        # before then) instead of keeping the call waiting for ever.
        keys = [("mcpPermission", self.tier), ("askSeconds", "30")]
        ini = os.path.join(env["DNURBS_SETTINGS_DIR"], "Sophicfire", "Sophicfire.ini")
        os.makedirs(os.path.dirname(ini), exist_ok=True)
        lines = open(ini, encoding="utf-8").read().splitlines() if os.path.exists(ini) else []
        out, section, done = [], None, False
        mine = ["%s=%s" % kv for kv in keys]
        for line in lines:
            if line.startswith("["):
                if section == "[ai]" and not done:
                    out += mine
                    done = True
                section = line.strip()
            if section == "[ai]" and any(line.startswith(k + "=") for k, _ in keys):
                if not done:
                    out += mine
                    done = True
                continue
            out.append(line)
        if not done:
            if section != "[ai]":
                out += ["", "[ai]"]
            out += mine
        with open(ini, "w", encoding="utf-8") as f:
            f.write("\n".join(out) + "\n")

    def quit(self, timeout=30):
        """Card 60D: a headless instance asked to quit: its answer ({"recovery": path or ""}), then waited for."""
        try:
            r = ask(self.sock, {"cmd": "quit"}, timeout=timeout)
        except (ConnectionRefusedError, FileNotFoundError, socket.timeout, OSError) as e:
            r = {"ok": False, "error": str(e)}
        if self.proc:
            try:
                self.proc.wait(timeout)
            except subprocess.TimeoutExpired:
                self.proc.kill()
            self.proc = None
        return r

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.proc = None


# ------------------------------------------------------------------------------------------------------ MCP client
class Mcp:
    """`DNURBS --mcp` on stdin / stdout, pointed at a test instance's socket."""

    def __init__(self, app, sock, scratch, client_answers=False):
        # A test's MCP client must reach its own instance, never the user's running Sophicfire: an empty socket would
        # let `--mcp` fall back to the usual control.sock (the user saw "dnurbs-eval-reference" connect, 2026-11-27).
        # (Windows: a pipe's name, no path; the user's own is named after their control.sock.)
        own = bool(sock) and (os.path.isabs(sock) or (os.name == "nt" and "control" not in sock.lower()))
        if not own:
            raise ValueError("evallib.Mcp needs the test instance's own socket path, not %r" % (sock,))
        cfg = os.path.join(scratch, "claude_desktop_config.json")
        env = dict(os.environ, DNURBS_CONTROL_SOCKET=sock, DNURBS_CLAUDE_DESKTOP_CONFIG=cfg,
                   DNURBS_SETTINGS_DIR=os.path.join(scratch, "settings"))
        # 2026-12-23 (docs/commands/mcp_tool_list.md): an AI client gets long answers made to fit (alike objects as one
        # row, a whole-model check's passing rows left out, a cut at 90 000 characters). These scripts read every row,
        # so they ask for the answers in full; client_answers=True gives what a client gets.
        if not client_answers:
            env["DNURBS_MCP_FULL_ANSWERS"] = "1"
        self.p = subprocess.Popen([app, "--mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, encoding="utf-8", env=env)
        self.n = 0
        r = self.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                    "clientInfo": {"name": "sophicfire-test", "version": "1"}})
        self.instructions = r.get("result", {}).get("instructions", "")
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}) + "\n")
        self.p.stdin.flush()

    def rpc(self, method, params, timeout=300):
        self.n += 1
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params}) + "\n")
        self.p.stdin.flush()
        # (Windows' select takes sockets only: there the answer is simply waited for.)
        ready = True if os.name == "nt" else select.select([self.p.stdout], [], [], timeout)[0]
        if not ready:
            return {"error": {"message": "no answer in %d s" % timeout}}
        line = self.p.stdout.readline()
        return json.loads(line) if line else {"error": {"message": "DNURBS --mcp ended"}}

    def call(self, tool, args=None):
        r = self.rpc("tools/call", {"name": tool, "arguments": args or {}})
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        return text, bool(res.get("isError")) or "error" in r

    def close(self):
        try:
            self.p.stdin.close()
            self.p.wait(5)
        except Exception:
            self.p.kill()


# Batch 33E (docs/commands/ai_native_intents.md): the architecture checks live in their own file, evallib_arch.py.
from evallib_arch import openings_of, arch_measure, arch_object_fails, arch_face_fails, arch_judge, ARCH_EXPECT_KEYS, ARCH_REQ_KEYS, ARCH_FACE_KEYS  # noqa: E402,F401
# Batch 34F (docs/commands/ai_freeform.md): surface quality, panels, grooves, symmetry and the node graph, evallib_quality.py.
from evallib_quality import quality_measure, quality_object_fails, quality_face_fails, quality_judge, QUALITY_EXPECT_KEYS, QUALITY_REQ_KEYS, QUALITY_FACE_KEYS  # noqa: E402,F401
# Card 37C (docs/commands/sdf.md): deviation from the SDF objects and their parts, evallib_sdf.py.
from evallib_sdf import sdf_measure, sdf_object_fails, SDF_REQ_KEYS  # noqa: E402,F401
# Card 35D (docs/commands/arch_objects_semantics.md): change tasks judged against the building read after the setup.
from evallib_change import change_measure, change_judge, CHANGE_EXPECT_KEYS, ASPECTS as CHANGE_ASPECTS  # noqa: E402,F401
from evallib_change import needs as change_needs, reading as change_reading, save_before as save_change_before, load_before as load_change_before  # noqa: E402,F401
# Card 35L-D (docs/commands/ai_modeling_logic.md): image tasks (build from a reference image, then change it).
from evallib_image import image_measure, image_judge, IMAGE_EXPECT_KEYS, IMAGES  # noqa: E402,F401
from evallib_image import needs as image_needs, change_judge as image_change_judge, shape_reading, before_path as image_before_path  # noqa: E402,F401
