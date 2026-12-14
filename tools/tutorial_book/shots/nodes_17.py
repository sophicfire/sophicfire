# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 17 (letting AI build graphs: build, explain, problems, params, data)."""
import json
import os
import tempfile

CHAPTER = "nodes-17"
EYE = [-70, -190, 170]
TARGET = [40, 40, 36]

# The graph an AI client sends in one call (nodes op=build), as printed in the chapter.
BUILD = {
    "nodes": [
        {"name": "floors", "kind": "slider", "x": 0, "y": 0, "set": {"Min": 4, "Max": 40, "Value": 18}},
        {"name": "twist", "kind": "slider", "x": 0, "y": 220, "set": {"Min": 0, "Max": 180, "Value": 90}},
        {"name": "levels", "kind": "list.range", "x": 330, "y": 0, "set": {"Start": 0, "End": 1}},
        {"name": "z", "kind": "math.multiply", "x": 600, "y": 0, "set": {"B": 72}},
        {"name": "angle", "kind": "math.multiply", "x": 600, "y": 200},
        {"name": "base", "kind": "point", "x": 330, "y": 200, "set": {"X": 40, "Y": 40}},
        {"name": "up", "kind": "vec.z", "x": 860, "y": 0},
        {"name": "lift", "kind": "xf.move", "x": 1120, "y": 0},
        {"name": "plane", "kind": "vec.plane.xy", "x": 1380, "y": 0},
        {"name": "slab", "kind": "curve.rect", "x": 1700, "y": 0, "set": {"X Size": 30, "Y Size": 18, "Radius": 3}},
        {"name": "turn", "kind": "xf.rotate", "x": 1960, "y": 0},
        {"name": "skin", "kind": "sf.loft", "x": 2220, "y": 0},
    ],
    "links": ["floors.Value -> levels.Count", "levels.Range -> z.A", "levels.Range -> angle.A", "twist.Value -> angle.B",
              "z.Result -> up.Factor", "base.Point -> lift.Geometry", "up.Vector -> lift.Motion", "lift.Geometry -> plane.Origin",
              "plane.Plane -> slab.Plane", "slab.Rectangle -> turn.Geometry", "angle.Result -> turn.Angle", "plane.Plane -> turn.Plane",
              "turn.Geometry -> skin.Curves"],
    "frames": [
        {"title": "Inputs", "nodes": ["floors", "twist"], "text": "How many floors, how far the top turns (degrees)"},
        {"title": "Floors", "nodes": ["levels", "z", "angle", "base", "up", "lift", "plane"], "text": "A plane for every floor, 0 to 72 high"},
        {"title": "Shape", "nodes": ["slab", "turn", "skin"], "text": "A rounded slab on each plane, turned, lofted"},
    ],
}


FRAMES_ZH = [("输入", "几层，顶部转多少度"), ("楼层", "每层一个平面，高 0 到 72"), ("形体", "每个平面上一块圆角板，转过，放样")]


def shoot(s, views):
    frames = BUILD["frames"]
    if s.lang == "zh":
        frames = [dict(f, title=t, text=x) for f, (t, x) in zip(frames, FRAMES_ZH)]
    r = s.build(BUILD["nodes"], BUILD["links"], frames=frames)
    # The answers the chapter quotes, kept beside the node places (NODEBOOK_POS, a scratch folder), not in the repo.
    out = os.path.join(os.environ.get("NODEBOOK_POS") or tempfile.gettempdir(), "nodes_17_answers")
    os.makedirs(out, exist_ok=True)
    s.mcp("preview", ids=["slab", "lift", "plane", "turn"], on=False)
    s.graph("built.png")
    if views:
        s.view("tower.png")
    s.editor("editor.png", zoom=0.55)
    # the AI reads the graph back, changes two named sliders, and asks for problems
    exp = s.mcp("explain")
    par = s.mcp("params", values={"floors": 30, "twist": 150})
    if views:
        s.view("tower_params.png")
    s.mcp("watch", id="skin", port="Surface")
    prob = s.mcp("problems")
    data = s.mcp("data", id="levels", port="Range", count=6)
    if s.lang == "en":
        for name, obj in [("build", r), ("explain", exp), ("params", par), ("problems", prob), ("data", data)]:
            with open(os.path.join(out, name + ".json"), "w") as f:
                json.dump(obj, f, indent=1, ensure_ascii=False)
    # a mistake: a link to an input that does not exist is refused, and nothing is changed
    bad = s.ask({"cmd": "nodes", "via": "mcp", "op": "build", "nodes": [{"name": "c", "kind": "crv.circle"}],
                 "links": ["floors.Value -> c.Size"]}, must=False)
    if s.lang == "en":
        with open(os.path.join(out, "refused.json"), "w") as f:
            json.dump(bad, f, indent=1, ensure_ascii=False)
