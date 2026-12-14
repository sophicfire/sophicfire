# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 4 (attractors: distance drives size, height and turn)."""
CHAPTER = "nodes-04"
EYE = [-85, -215, 190]
TARGET = [60, 60, 0]

GRID = [
    {"name": "grid", "kind": "grid.square", "set": {"Size": 10, "Extent X": 12, "Extent Y": 12}},
    {"name": "att", "kind": "point", "set": {"X": 30, "Y": 80}},
    {"name": "d", "kind": "vec.distance"},
]
GRID_LINKS = ["grid.Points -> d.A [flatten]", "att.Point -> d.B"]
REMAP = [
    {"name": "b", "kind": "math.bounds"},
    {"name": "small", "kind": "slider", "set": {"Min": 0.2, "Max": 5, "Value": 0.8}},
    {"name": "big", "kind": "slider", "set": {"Min": 0.2, "Max": 5, "Value": 4.8}},
    {"name": "rm", "kind": "math.remap"},
]
REMAP_LINKS = ["d.Distance -> b.Numbers", "d.Distance -> rm.Value", "b.Start -> rm.Source Start", "b.End -> rm.Source End",
               "small.Value -> rm.Target Start", "big.Value -> rm.Target End"]
CIRCLES = [{"name": "pl", "kind": "vec.plane.xy"}, {"name": "c", "kind": "crv.circle"}]
CIRCLE_LINKS = ["grid.Points -> pl.Origin [flatten]", "pl.Plane -> c.Plane", "rm.Result -> c.Radius"]


def shoot(s, views):
    # 1 the grid and the attractor point
    s.build(GRID[:2], [])
    s.graph("grid.png")
    if views:
        s.view("grid_view.png")
    # 2 the distance from every point to the attractor
    s.build(GRID + [{"name": "show", "kind": "panel"}], GRID_LINKS + ["d.Distance -> show.Data"])
    s.graph("distance.png")
    # 3 distances remapped to radii: circles that grow away from the attractor
    s.build(GRID + REMAP + CIRCLES, GRID_LINKS + REMAP_LINKS + CIRCLE_LINKS)
    s.mcp("preview", ids=["grid"], on=False)
    s.graph("circles.png")
    if views:
        s.view("circles_view.png")
    # the attractor moved: everything follows
    s.set("att", "X", 100)
    s.set("att", "Y", 30)
    if views:
        s.view("circles_moved.png")
    # inverted: big near, small far (target swapped)
    s.set("att", "X", 30)
    s.set("att", "Y", 80)
    s.set("small", "Value", 4.8)
    s.set("big", "Value", 0.8)
    if views:
        s.view("circles_inverted.png")
    # 4 the same number as a height: the circles extruded
    s.build(GRID + REMAP + CIRCLES + [
        {"name": "k", "kind": "slider", "set": {"Min": 0, "Max": 10, "Value": 6}},
        {"name": "h", "kind": "math.multiply"},
        {"name": "up", "kind": "vec.z"},
        {"name": "ext", "kind": "sf.extrude"},
    ], GRID_LINKS + REMAP_LINKS + CIRCLE_LINKS + ["rm.Result -> h.A", "k.Value -> h.B", "h.Result -> up.Factor",
                                                 "c.Circle -> ext.Base", "up.Vector -> ext.Direction"])
    s.mcp("preview", ids=["grid", "c"], on=False)
    s.graph("height.png")
    if views:
        s.view("towers.png")
    # 5 several attractors: the Attractor node takes a list of them and gives a 0-1 value directly
    s.build([
        {"name": "grid", "kind": "grid.square", "set": {"Size": 10, "Extent X": 12, "Extent Y": 12}},
        {"name": "atts", "kind": "panel", "set": {"Data": ["20,90,0", "100,30,0", "70,110,0"]}},
        {"name": "range", "kind": "slider", "set": {"Min": 10, "Max": 120, "Value": 45}},
        {"name": "att", "kind": "attractor.value", "set": {"Min": 0.6, "Max": 4.8}},
        {"name": "pl", "kind": "vec.plane.xy"},
        {"name": "c", "kind": "crv.circle"},
    ], ["grid.Points -> att.Point [flatten]", "atts.Data -> att.Attractors", "range.Value -> att.Range",
        "grid.Points -> pl.Origin [flatten]", "pl.Plane -> c.Plane", "att.Value -> c.Radius"])
    s.mcp("preview", ids=["grid"], on=False)
    s.graph("many.png")
    if views:
        s.view("many_view.png")
