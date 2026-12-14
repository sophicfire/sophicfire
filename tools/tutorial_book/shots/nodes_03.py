# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 3 (points, vectors and planes)."""
CHAPTER = "nodes-03"
EYE = [120, -160, 130]
TARGET = [0, 0, 10]


def shoot(s, views):
    # 1 a point from three numbers, taken apart again
    s.build([
        {"name": "x", "kind": "slider", "set": {"Min": -30, "Max": 30, "Value": 20}},
        {"name": "y", "kind": "slider", "set": {"Min": -30, "Max": 30, "Value": 10}},
        {"name": "z", "kind": "slider", "set": {"Min": 0, "Max": 40, "Value": 25}},
        {"name": "p", "kind": "point"},
        {"name": "parts", "kind": "vec.deconstruct"},
    ], ["x.Value -> p.X", "y.Value -> p.Y", "z.Value -> p.Z", "p.Point -> parts.Point"])
    s.graph("point.png")
    # 2 points by angle, radius and height: a spiral
    s.build([
        {"name": "angles", "kind": "list.series", "set": {"Start": 0, "Step": 15, "Count": 49}},
        {"name": "heights", "kind": "list.series", "set": {"Start": 0, "Step": 0.8, "Count": 49}},
        {"name": "r", "kind": "slider", "set": {"Min": 5, "Max": 40, "Value": 25}},
        {"name": "spiral", "kind": "pt.cylindrical"},
        {"name": "curve", "kind": "crv.interp"},
    ], ["angles.Series -> spiral.Angle", "heights.Series -> spiral.Elevation", "r.Value -> spiral.Radius",
        "spiral.Point -> curve.Points"])
    s.graph("spiral.png")
    if views:
        s.view("spiral_view.png")
    # 3 vectors: one from two points, the same vector used to move a row of points, drawn as arrows
    s.build([
        {"name": "a", "kind": "point", "set": {"X": -30, "Y": -20}},
        {"name": "b", "kind": "point", "set": {"X": -20, "Y": -10, "Z": 25}},
        {"name": "v", "kind": "vec.2pt"},
        {"name": "xs", "kind": "list.series", "set": {"Start": -30, "Step": 10, "Count": 7}},
        {"name": "row", "kind": "point", "set": {"Y": 10}},
        {"name": "move", "kind": "xf.move"},
        {"name": "arrows", "kind": "disp.vector"},
    ], ["a.Point -> v.Start", "b.Point -> v.End", "xs.Series -> row.X", "row.Point -> move.Geometry", "v.Vector -> move.Motion",
        "row.Point -> arrows.Anchor", "v.Vector -> arrows.Vector"])
    s.graph("vector.png")
    if views:
        s.view("move.png")
    # 4 planes: a plane on every point of a circle, square to the curve; a small circle on each
    s.build([
        {"name": "ring", "kind": "crv.circle", "set": {"Radius": 30}},
        {"name": "n", "kind": "slider", "set": {"Min": 3, "Max": 40, "Value": 16}},
        {"name": "div", "kind": "crv.divide"},
        {"name": "frame", "kind": "vec.plane.normal"},
        {"name": "small", "kind": "crv.circle", "set": {"Radius": 6}},
        {"name": "skin", "kind": "sf.loft", "set": {"Closed": True}},
    ], ["ring.Circle -> div.Curve", "n.Value -> div.Count", "div.Points -> frame.Origin", "div.Tangents -> frame.Normal",
        "frame.Plane -> small.Plane", "small.Circle -> skin.Curves"])
    s.mcp("preview", ids=["skin"], on=False)
    s.graph("planes.png")
    if views:
        s.view("rings.png")
    s.mcp("preview", ids=["skin"], on=True)
    s.mcp("preview", ids=["small"], on=False)
    if views:
        s.view("torus.png")
    # 5 vector maths: the tangent crossed with Z points outwards; a short line along it from every point
    s.build([
        {"name": "ring", "kind": "crv.circle", "set": {"Radius": 30}},
        {"name": "div", "kind": "crv.divide", "set": {"Count": 24}},
        {"name": "up", "kind": "vec.z"},
        {"name": "out", "kind": "vec.cross"},
        {"name": "len", "kind": "slider", "set": {"Min": 0, "Max": 30, "Value": 14}},
        {"name": "hair", "kind": "crv.line.dir"},
        {"name": "ang", "kind": "vec.angle"},
    ], ["ring.Circle -> div.Curve", "div.Tangents -> out.A", "up.Vector -> out.B", "div.Points -> hair.Start",
        "out.Cross -> hair.Direction", "len.Value -> hair.Length", "div.Tangents -> ang.A", "out.Cross -> ang.B"])
    s.graph("cross.png")
    if views:
        s.view("hairs.png")
