# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Talk to DNURBS from a plugin's command (docs/commands/plugins.md).

DNURBS runs a plugin command's script with python3 and this module on its import path. The script and DNURBS talk over
a private channel of this run only (two pipes: requests on file 3, answers on file 4); nothing else can reach it.
Standard library only. What the script may do is set by the plugin's tier (plugin.json "tier"): a call beyond it raises
RefusedError.

    import dnurbs_plugin as dn

    a = dn.ask_point("First corner")
    n = dn.ask_number("How many points", default=20, minimum=1, integer=True)
    ids = dn.add_points([(0, 0, 0), (1, 2, 3)])
    print("made", len(ids), "points")   # print goes to the command line

The whole run is one undo step. Escape in DNURBS stops it, and then nothing it did is kept; so does an exception, or
cancel().

Points are (x, y, z) tuples (lists of 2 or 3 numbers are taken too). Objects are named by their id, a number.
"""
import json
import os
import sys

__all__ = [
    "DnurbsError", "RefusedError", "args", "plugin_id", "tier", "info", "scene", "selection", "get", "select",
    "add", "add_many", "add_point", "add_points", "add_line", "add_polyline", "add_circle", "add_curve", "add_surface",
    "add_mesh", "replace", "delete", "set_attributes", "command", "ask_point", "ask_number", "ask_text", "ask_objects",
    "read_file", "write_file", "cancel", "call",
]


class DnurbsError(RuntimeError):
    """DNURBS could not do what was asked (the message says why)."""


class RefusedError(DnurbsError):
    """The call is beyond the plugin's tier, or the user did not allow it."""


#: The words given after the command's name when it was started with them (set as the run starts).
args = []
#: The plugin's id and tier ("read", "modeling" or "full").
plugin_id = os.environ.get("DNURBS_PLUGIN_ID", "")
tier = os.environ.get("DNURBS_PLUGIN_TIER", "")

_requests = None
_answers = None
_next_id = 0


class _Printer:
    """sys.stdout while the script runs: each line printed goes to DNURBS's command line, in order with the calls."""

    def __init__(self):
        self._buffer = ""
        self.encoding = "utf-8"

    def write(self, text):
        self._buffer += str(text)
        while "\n" in self._buffer:
            line, self._buffer = self._buffer.split("\n", 1)
            _send({"call": "print", "args": {"text": line}})
        return len(text)

    def flush(self):
        if self._buffer:
            _send({"call": "print", "args": {"text": self._buffer}})
            self._buffer = ""

    def isatty(self):
        return False


def _start():
    """Called by DNURBS before the plugin's script runs: opens the channel and sends print to the command line."""
    global _requests, _answers, args
    if _requests is not None:
        return
    args = list(sys.argv[4:])  # DNURBS runs: python3 -c <start> <helper folder> <plugin folder> <script> <words...>
    _requests = os.fdopen(3, "w", encoding="utf-8", buffering=1)
    _answers = os.fdopen(4, "r", encoding="utf-8")
    sys.stdout = _Printer()


def _send(message):
    if _requests is None:
        raise DnurbsError("dnurbs_plugin works only inside a plugin command run by DNURBS")
    _requests.write(json.dumps(message) + "\n")
    _requests.flush()


def call(name, **arguments):
    """Makes one call of the plugin API and gives its result (a dict). Raises RefusedError or DnurbsError."""
    global _next_id
    if isinstance(sys.stdout, _Printer):
        sys.stdout.flush()
    _next_id += 1
    _send({"id": _next_id, "call": name, "args": arguments})
    line = _answers.readline()
    if not line:
        raise SystemExit(3)  # DNURBS stopped the run
    answer = json.loads(line)
    if not answer.get("ok"):
        if answer.get("refused"):
            raise RefusedError(answer.get("error", "refused"))
        raise DnurbsError(answer.get("error", "failed"))
    return answer.get("result") or {}


def _point(p):
    if p is None:
        return None
    p = [float(v) for v in p]
    if len(p) == 2:
        p.append(0.0)
    if len(p) != 3:
        raise ValueError("a point is (x, y, z)")
    return p


def _attrs(layer=None, name=None, color=None):
    out = {}
    if layer is not None:
        out["layer"] = layer
    if name is not None:
        out["name"] = name
    if color is not None:
        out["color"] = list(color)
    return out


# ---- reading (any tier)

def info():
    """DNURBS's version, the plugin, its tier, the model's units and tolerance, the construction plane."""
    return call("info")


def scene(selected_only=False):
    """The objects: a list of dicts with id, kind, name, layer, selected, hidden, locked, bbox."""
    return call("scene", selected_only=selected_only)["objects"]


def selection(kinds=None):
    """The ids of the selected objects (only these kinds when given: "curve", "surface", "mesh" ...)."""
    return call("selection", kinds=kinds or [])["ids"]


def get(object_id, geometry=True):
    """One object: its summary and (unless geometry=False) its geometry as a dict (see add)."""
    return call("object", id=object_id, geometry=geometry)


def select(ids, add=False):
    """Selects these objects (the others are deselected unless add=True)."""
    return call("select", ids=list(ids), add=add)["count"]


# ---- asking the user (any tier). Each shows its prompt on DNURBS's command line and waits for the answer.

def ask_point(prompt="Point", default=None):
    """A point picked in a viewport or typed (x,y,z); Enter gives the default (None when there is none)."""
    p = call("ask_point", prompt=prompt, default=_point(default))["point"]
    return tuple(p) if p is not None else None


def ask_number(prompt="Number", default=None, minimum=None, maximum=None, integer=False):
    """A number typed; Enter gives the default (None when there is none)."""
    n = call("ask_number", prompt=prompt, default=default, minimum=minimum, maximum=maximum, integer=integer)["number"]
    if n is not None and integer:
        n = int(n)
    return n


def ask_text(prompt="Text", default=None):
    """A line of text typed; Enter gives the default (None when there is none)."""
    return call("ask_text", prompt=prompt, default=default)["text"]


def ask_objects(prompt="Select objects", kinds=None, many=True, preselected=True, required=True):
    """Objects selected in the viewports, then Enter: their ids. Objects selected already are taken at once
    (preselected=False to ask anyway)."""
    return call("ask_objects", prompt=prompt, kinds=kinds or [], many=many, preselected=preselected,
                required=required)["ids"]


# ---- changing the model (tier modeling or full)

def add(geometry, layer=None, name=None, color=None):
    """Adds one object; its id. `geometry` is a dict: {"type": "point", "point": p}, {"type": "points", "points": [...]},
    {"type": "line", "from": a, "to": b}, {"type": "polyline", "points": [...], "closed": False},
    {"type": "circle", "center": c, "radius": r, "normal": n}, {"type": "curve", "degree": 3, "points": [...],
    "weights": [...], "knots": [...]}, {"type": "surface", "degree": [3, 3], "count": [nu, nv], "points": [...]},
    {"type": "mesh", "vertices": [...], "faces": [[0, 1, 2], ...]} or {"type": "3dm", "data": base64}."""
    return add_many([dict(geometry=geometry, **_attrs(layer, name, color))])[0]


def add_many(objects):
    """Adds several objects at once (each a dict with "geometry" and maybe "layer", "name", "color"); their ids. If one
    cannot be made, none is added."""
    return call("add", objects=list(objects))["ids"]


def add_point(p, **attrs):
    return add({"type": "point", "point": _point(p)}, **attrs)


def add_points(points, cloud=False, **attrs):
    """One point object per point (their ids), or one point cloud when cloud=True (its id in a list)."""
    pts = [_point(p) for p in points]
    if cloud:
        return [add({"type": "points", "points": pts}, **attrs)]
    return add_many([dict(geometry={"type": "point", "point": p}, **_attrs(**attrs)) for p in pts])


def add_line(a, b, **attrs):
    return add({"type": "line", "from": _point(a), "to": _point(b)}, **attrs)


def add_polyline(points, closed=False, **attrs):
    return add({"type": "polyline", "points": [_point(p) for p in points], "closed": closed}, **attrs)


def add_circle(center, radius, normal=(0, 0, 1), **attrs):
    return add({"type": "circle", "center": _point(center), "radius": float(radius), "normal": _point(normal)}, **attrs)


def add_curve(points, degree=3, weights=None, knots=None, **attrs):
    g = {"type": "curve", "degree": degree, "points": [_point(p) for p in points]}
    if weights is not None:
        g["weights"] = list(weights)
    if knots is not None:
        g["knots"] = list(knots)
    return add(g, **attrs)


def add_surface(rows, degree=(3, 3), **attrs):
    """A NURBS surface from its control points as rows (u) of points (v)."""
    rows = [[_point(p) for p in row] for row in rows]
    g = {"type": "surface", "degree": list(degree), "count": [len(rows), len(rows[0]) if rows else 0],
         "points": [p for row in rows for p in row]}
    return add(g, **attrs)


def add_mesh(vertices, faces, **attrs):
    return add({"type": "mesh", "vertices": [_point(v) for v in vertices], "faces": [list(f) for f in faces]}, **attrs)


def replace(object_id, geometry):
    """Puts new geometry in an object (it keeps its id, layer and name)."""
    call("replace", id=object_id, geometry=geometry)


def delete(ids):
    """Deletes objects (locked ones are left); how many went."""
    if isinstance(ids, (int, float)):
        ids = [ids]
    return call("delete", ids=list(ids))["count"]


def set_attributes(object_id, layer=None, name=None, color=None):
    call("set_attributes", id=object_id, **_attrs(layer, name, color))


def command(line, select=None):
    """Runs a DNURBS command as typed ("Circle 0,0,0 5"); its words go to it one by one and Enter is pressed when they
    run out. `select`: object ids selected first. Gives {"added", "changed", "removed", "messages"}. Commands that
    open or save files need the full tier, and DNURBS asks the user first."""
    a = {"line": line}
    if select is not None:
        a["select"] = list(select)
    return call("command", **a)


# ---- files (tier full; DNURBS asks the user each time)

def read_file(path):
    return call("read_file", path=os.path.abspath(path))["text"]


def write_file(path, text):
    return call("write_file", path=os.path.abspath(path), text=text)["bytes"]


def cancel(message="cancelled"):
    """Ends the run as cancelled: nothing it did is kept, and the message is shown."""
    if isinstance(sys.stdout, _Printer):
        sys.stdout.flush()
    _send({"call": "cancel", "args": {"message": str(message)}})
    raise SystemExit(2)
