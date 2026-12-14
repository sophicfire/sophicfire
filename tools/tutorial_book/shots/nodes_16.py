# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 16 (the environment pack: sun path, sun position and shadow, sunlight hours, sight lines)."""
CHAPTER = "nodes-16"
EYE = [-80, -150, 110]
TARGET = [0, 0, 8]

SITE = {"Latitude": 39.9, "Longitude": 116.4, "Time Zone": 8}


def shoot(s, views):
    # 1 the sun path over a year, one day in every 30
    s.build([
        {"name": "path", "kind": "native:Environment/sun.path", "set": dict(SITE, **{"Day Step": 30, "Radius": 40})},
    ], [])
    s.graph("path.png")
    if views:
        s.view("path_view.png")
    # 2 the sun at one hour, and the shadow of a block
    graph = [
        {"name": "path", "kind": "native:Environment/sun.path", "set": dict(SITE, **{"Day Step": 30, "Radius": 40})},
        {"name": "hour", "kind": "slider", "set": {"Min": 6, "Max": 18, "Value": 10}},
        {"name": "sun", "kind": "native:Environment/sun.position", "set": dict(SITE, **{"Month": 12, "Day": 21})},
        {"name": "house", "kind": "sf.center_box", "set": {"X": 6, "Y": 4, "Z": 6}},
        {"name": "up", "kind": "vector", "set": {"Z": 6}},
        {"name": "lift", "kind": "xf.move"},
        {"name": "shadow", "kind": "native:Environment/sun.shadow"},
    ]
    links = ["hour.Value -> sun.Hour", "house.Box -> lift.Geometry", "up.Vector -> lift.Motion", "lift.Geometry -> shadow.Geometry",
             "sun.Vector -> shadow.Sun"]
    s.build(graph, links)
    s.graph("shadow.png")
    if views:
        s.view("shadow_10.png")
        s.set("hour", "Value", 15)
        s.view("shadow_15.png")
        s.set("sun", "Month", 6)
        s.view("shadow_june.png")
    # 3 sunlight hours on the faces of a block among neighbours
    s.build([
        {"name": "path", "kind": "native:Environment/sun.path",
         "set": dict(SITE, **{"Day Step": 15, "Radius": 40, "Start Month": 12, "Start Day": 21, "End Month": 12, "End Day": 21})},
        {"name": "target", "kind": "mesh.box", "set": {"X": 12, "Y": 12, "Z": 18, "X Count": 6, "Y Count": 6, "Z Count": 9}},
        {"name": "o", "kind": "point", "set": {"Y": -22, "Z": 4}},
        {"name": "pl", "kind": "vec.plane.xy"},
        {"name": "block", "kind": "sf.center_box", "set": {"X": 18, "Y": 4, "Z": 4}},
        {"name": "hours", "kind": "native:Environment/sun.hours", "set": {"Hours Per Vector": 1}},
    ], ["o.Point -> pl.Origin", "pl.Plane -> block.Base", "path.Vectors -> hours.Sun", "target.Mesh -> hours.Mesh", "block.Box -> hours.Context"])
    s.mcp("preview", ids=["path", "target", "o"], on=False)
    s.graph("hours.png")
    if views:
        s.view("hours_view.png")
    # 4 sight lines from windows to a few targets past a wall
    s.build([
        {"name": "wx", "kind": "list.series", "set": {"Start": -20, "Step": 8, "Count": 6}},
        {"name": "win", "kind": "point", "set": {"Y": -20, "Z": 6}},
        {"name": "targets", "kind": "panel", "set": {"Data": ["-10,30,1", "5,34,1", "20,28,1"]}},
        {"name": "o", "kind": "point", "set": {"X": -10, "Y": 5, "Z": 10}},
        {"name": "pl", "kind": "vec.plane.xy"},
        {"name": "wall", "kind": "sf.center_box", "set": {"X": 10, "Y": 1, "Z": 10}},
        {"name": "sight", "kind": "native:Environment/view.lines"},
        {"name": "show", "kind": "panel"},
    ], ["wx.Series -> win.X", "win.Point -> sight.Points", "targets.Data -> sight.Targets", "o.Point -> pl.Origin", "pl.Plane -> wall.Base",
        "wall.Box -> sight.Obstacles", "sight.Percent -> show.Data"])
    s.mcp("preview", ids=["o"], on=False)
    s.graph("sight.png")
    if views:
        s.view("sight_view.png")
