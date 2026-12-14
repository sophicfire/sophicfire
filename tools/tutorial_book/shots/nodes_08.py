# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 8 (curves: making, reading, dividing, changing, and using them)."""
CHAPTER = "nodes-08"
EYE = [-60, -190, 160]
TARGET = [50, 30, 10]


def shoot(s, views):
    # 1 curves made from numbers and points
    s.build([
        {"name": "o1", "kind": "point", "set": {"X": 0}},
        {"name": "o2", "kind": "point", "set": {"X": 40}},
        {"name": "o3", "kind": "point", "set": {"X": 80}},
        {"name": "p1", "kind": "vec.plane.xy"},
        {"name": "p2", "kind": "vec.plane.xy"},
        {"name": "p3", "kind": "vec.plane.xy"},
        {"name": "o4", "kind": "point", "set": {"X": 120}},
        {"name": "p4", "kind": "vec.plane.xy"},
        {"name": "circle", "kind": "crv.circle", "set": {"Radius": 14}},
        {"name": "rect", "kind": "curve.rect", "set": {"X Size": 26, "Y Size": 18, "Radius": 3}},
        {"name": "hex", "kind": "curve.polygon", "set": {"Radius": 15, "Segments": 6}},
        {"name": "arc", "kind": "curve.arc", "set": {"Radius": 14, "Start Angle": 0, "End Angle": 3.1416}},
        {"name": "pts", "kind": "panel", "set": {"Data": ["0,50,0", "20,62,8", "40,48,16", "60,66,8", "80,52,0"]}},
        {"name": "through", "kind": "crv.interp"},
        {"name": "poly", "kind": "crv.polyline"},
    ], ["o1.Point -> p1.Origin", "o2.Point -> p2.Origin", "o3.Point -> p3.Origin", "p1.Plane -> circle.Plane", "p2.Plane -> rect.Plane",
        "p3.Plane -> hex.Plane", "o4.Point -> p4.Origin", "p4.Plane -> arc.Plane", "pts.Data -> through.Points", "pts.Data -> poly.Points"])
    s.graph("make.png")
    if views:
        s.view("make_view.png")
    # 2 reading a curve: length, ends, a point part of the way along, the closest point to another point
    s.build([
        {"name": "pts", "kind": "panel", "set": {"Data": ["0,0,0", "25,20,10", "50,-5,20", "80,15,10", "100,0,0"]}},
        {"name": "crv", "kind": "crv.interp"},
        {"name": "len", "kind": "crv.length"},
        {"name": "ends", "kind": "crv.ends"},
        {"name": "t", "kind": "slider", "set": {"Min": 0, "Max": 1, "Value": 0.35}},
        {"name": "at", "kind": "crv.eval.length", "set": {"Normalized": True}},
        {"name": "q", "kind": "point", "set": {"X": 60, "Y": 40}},
        {"name": "near", "kind": "crv.closest"},
        {"name": "reach", "kind": "crv.line"},
    ], ["pts.Data -> crv.Points", "crv.Curve -> len.Curve", "crv.Curve -> ends.Curve", "crv.Curve -> at.Curve", "t.Value -> at.Length",
        "q.Point -> near.Point", "crv.Curve -> near.Curve", "q.Point -> reach.Start", "near.Point -> reach.End"])
    s.graph("read.png")
    if views:
        s.view("read_view.png")
    # 3 dividing: by count and by length
    s.build([
        {"name": "pts", "kind": "panel", "set": {"Data": ["0,0,0", "25,20,10", "50,-5,20", "80,15,10", "100,0,0"]}},
        {"name": "crv", "kind": "crv.interp"},
        {"name": "n", "kind": "slider", "set": {"Min": 2, "Max": 40, "Value": 12}},
        {"name": "bycount", "kind": "crv.divide"},
        {"name": "step", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 7}},
        {"name": "bylen", "kind": "crv.divide.length"},
        {"name": "pl", "kind": "vec.plane.normal"},
        {"name": "ring", "kind": "crv.circle", "set": {"Radius": 3}},
    ], ["pts.Data -> crv.Points", "crv.Curve -> bycount.Curve", "n.Value -> bycount.Count", "crv.Curve -> bylen.Curve",
        "step.Value -> bylen.Length", "bylen.Points -> pl.Origin", "bylen.Tangents -> pl.Normal", "pl.Plane -> ring.Plane"])
    s.graph("divide.png")
    if views:
        s.view("divide_view.png")
    # 4 changing curves: offsets of a rounded rectangle, several distances at once
    s.build([
        {"name": "rect", "kind": "curve.rect", "set": {"X Size": 60, "Y Size": 36, "Radius": 6}},
        {"name": "d", "kind": "list.series", "set": {"Start": 3, "Step": 3, "Count": 5}},
        {"name": "off", "kind": "crv.offset"},
    ], ["rect.Rectangle -> off.Curve", "d.Series -> off.Distance"])
    s.graph("offset.png")
    if views:
        s.view("offset_view.png", target=[0, 0, 0], eye=[-60, -120, 110])
    # 5 from curve to surface and solid: a pipe along the curve, a hexagon extruded
    s.build([
        {"name": "pts", "kind": "panel", "set": {"Data": ["0,0,0", "25,20,10", "50,-5,20", "80,15,10", "100,0,0"]}},
        {"name": "crv", "kind": "crv.interp"},
        {"name": "r", "kind": "slider", "set": {"Min": 0.5, "Max": 8, "Value": 3}},
        {"name": "pipe", "kind": "sf.pipe", "set": {"Caps": 1}},
        {"name": "hex", "kind": "curve.polygon", "set": {"Radius": 10, "Segments": 6}},
        {"name": "o", "kind": "point", "set": {"X": 50, "Y": 45}},
        {"name": "xy", "kind": "vec.plane.xy"},
        {"name": "up", "kind": "vec.z", "set": {"Factor": 25}},
        {"name": "prism", "kind": "sf.extrude"},
    ], ["pts.Data -> crv.Points", "crv.Curve -> pipe.Curve", "r.Value -> pipe.Radius", "o.Point -> xy.Origin", "xy.Plane -> hex.Plane",
        "hex.Polygon -> prism.Base", "up.Vector -> prism.Direction"])
    s.graph("solid.png")
    if views:
        s.view("solid_view.png")
