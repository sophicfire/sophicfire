# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 11 (managing lists: sort, shift, part, weave)."""
CHAPTER = "nodes-11"
EYE = [-40, -170, 150]
TARGET = [40, 25, 5]

RANDOM = [
    {"name": "rx", "kind": "math.random", "set": {"Start": 0, "End": 80, "Count": 30, "Seed": 1}},
    {"name": "ry", "kind": "math.random", "set": {"Start": 0, "End": 60, "Count": 30, "Seed": 2}},
    {"name": "pts", "kind": "point"},
]
RANDOM_LINKS = ["rx.Numbers -> pts.X", "ry.Numbers -> pts.Y"]
TWO = [
    {"name": "pa", "kind": "panel", "set": {"Data": ["0,0,0", "30,8,6", "70,-4,0"]}},
    {"name": "pb", "kind": "panel", "set": {"Data": ["0,40,10", "35,30,20", "70,44,8"]}},
    {"name": "ca", "kind": "crv.interp"},
    {"name": "cb", "kind": "crv.interp"},
    {"name": "da", "kind": "crv.divide", "set": {"Count": 14}},
    {"name": "db", "kind": "crv.divide", "set": {"Count": 14}},
]
TWO_LINKS = ["pa.Data -> ca.Points", "pb.Data -> cb.Points", "ca.Curve -> da.Curve", "cb.Curve -> db.Curve"]


def shoot(s, views):
    # 1 sort: points ordered by their distance to a corner, then joined in that order
    s.build(RANDOM + [
        {"name": "corner", "kind": "point"},
        {"name": "d", "kind": "vec.distance"},
        {"name": "sort", "kind": "list.sort"},
        {"name": "path", "kind": "crv.polyline"},
    ], RANDOM_LINKS + ["pts.Point -> d.A", "corner.Point -> d.B", "d.Distance -> sort.Keys", "pts.Point -> sort.Values",
                       "sort.Values -> path.Points"])
    s.graph("sort.png")
    if views:
        s.view("sorted.png")
    s.build(RANDOM + [{"name": "path", "kind": "crv.polyline"}], RANDOM_LINKS + ["pts.Point -> path.Points"])
    if views:
        s.view("unsorted.png")
    # 2 shift: the second list moved along by one, so every rung leans
    s.build(TWO + [
        {"name": "k", "kind": "slider", "set": {"Min": -5, "Max": 5, "Value": 1}},
        {"name": "shift", "kind": "list.shift", "set": {"Wrap": False}},
        {"name": "rung", "kind": "crv.line"},
    ], TWO_LINKS + ["db.Points -> shift.List", "k.Value -> shift.Shift", "da.Points -> rung.Start", "shift.List -> rung.End"])
    s.graph("shift.png")
    if views:
        s.view("shifted.png")
    # 3 weave: the two lists taken in turn make a zigzag
    s.build(TWO + [
        {"name": "w", "kind": "list.weave", "set": {"Pattern": [0, 1]}},
        {"name": "zig", "kind": "crv.polyline"},
    ], TWO_LINKS + ["da.Points -> w.A", "db.Points -> w.B", "w.List -> zig.Points"])
    s.graph("weave.png")
    if views:
        s.view("zigzag.png")
    # 4 a part of a list, every other item, items left out by index
    s.build(TWO[:1] + [TWO[2], {"name": "da", "kind": "crv.divide", "set": {"Count": 20}},
                       {"name": "mid", "kind": "list.sub", "set": {"Start": 5, "End": 15}},
                       {"name": "every", "kind": "list.cull.pattern", "set": {"Pattern": [True, False]}},
                       {"name": "drop", "kind": "list.cull.index", "set": {"Indices": [0, 3]}},
                       {"name": "pl", "kind": "vec.plane.xy"},
                       {"name": "ring", "kind": "crv.circle", "set": {"Radius": 2}}],
            ["pa.Data -> ca.Points", "ca.Curve -> da.Curve", "da.Points -> mid.List", "mid.List -> every.List", "every.List -> drop.List",
             "drop.List -> pl.Origin", "pl.Plane -> ring.Plane"])
    s.graph("parts.png")
    if views:
        s.view("parts_view.png")
    # 5 partition: a long list cut into rows of the same size (each row becomes a branch)
    s.build([
        {"name": "grid", "kind": "grid.square", "set": {"Size": 8, "Extent X": 9, "Extent Y": 5}},
        {"name": "size", "kind": "slider", "set": {"Min": 2, "Max": 20, "Value": 6}},
        {"name": "rows", "kind": "sets.partition"},
        {"name": "line", "kind": "crv.polyline"},
    ], ["grid.Points -> rows.List [flatten]", "size.Value -> rows.Size", "rows.Chunks -> line.Points"])
    s.mcp("preview", ids=["grid"], on=False)
    s.graph("partition.png")
    if views:
        s.view("partition_view.png")
