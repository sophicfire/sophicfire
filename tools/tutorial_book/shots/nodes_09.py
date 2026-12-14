# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 9 (what a list is, and how lists are matched)."""
CHAPTER = "nodes-09"
EYE = [-40, -170, 140]
TARGET = [35, 20, 0]

ROWS = [
    {"name": "xa", "kind": "list.series", "set": {"Start": 0, "Step": 10, "Count": 8}},
    {"name": "a", "kind": "point", "set": {"Y": 0}},
    {"name": "xb", "kind": "list.series", "set": {"Start": 0, "Step": 10, "Count": 5}},
    {"name": "b", "kind": "point", "set": {"Y": 40}},
]
ROWS_LINKS = ["xa.Series -> a.X", "xb.Series -> b.X"]


def shoot(s, views):
    # 1 a list: items counted from 0, one picked by its index
    s.build([
        {"name": "xa", "kind": "list.series", "set": {"Start": 0, "Step": 10, "Count": 8}},
        {"name": "a", "kind": "point", "set": {"Y": 0}},
        {"name": "count", "kind": "list.length"},
        {"name": "i", "kind": "slider", "set": {"Min": 0, "Max": 7, "Value": 3}},
        {"name": "pick", "kind": "list.item"},
        {"name": "pl", "kind": "vec.plane.xy"},
        {"name": "mark", "kind": "crv.circle", "set": {"Radius": 3}},
        {"name": "show", "kind": "panel"},
    ], ["xa.Series -> a.X", "a.Point -> count.List", "a.Point -> pick.List", "i.Value -> pick.Index", "pick.Item -> pl.Origin",
        "pl.Plane -> mark.Plane", "a.Point -> show.Data"])
    s.graph("list.png")
    if views:
        s.view("item.png")
    # 2 two lists into one node: 8 and 5 points make 8 lines, the last of the short list used again
    s.build(ROWS + [{"name": "ln", "kind": "crv.line"}], ROWS_LINKS + ["a.Point -> ln.Start", "b.Point -> ln.End"])
    s.graph("longest.png")
    if views:
        s.view("longest_view.png")
    # 3 every with every: Cross Reference
    s.build(ROWS + [{"name": "x", "kind": "list.cross"}, {"name": "ln", "kind": "crv.line"}],
            ROWS_LINKS + ["a.Point -> x.A", "b.Point -> x.B", "x.A -> ln.Start", "x.B -> ln.End"])
    s.graph("cross.png")
    if views:
        s.view("cross_view.png")
    # 4 the same count on both sides: a ladder between two curves
    s.build([
        {"name": "pa", "kind": "panel", "set": {"Data": ["0,0,0", "30,8,6", "70,-4,0"]}},
        {"name": "pb", "kind": "panel", "set": {"Data": ["0,40,10", "35,30,20", "70,44,8"]}},
        {"name": "ca", "kind": "crv.interp"},
        {"name": "cb", "kind": "crv.interp"},
        {"name": "n", "kind": "slider", "set": {"Min": 2, "Max": 40, "Value": 16}},
        {"name": "da", "kind": "crv.divide"},
        {"name": "db", "kind": "crv.divide"},
        {"name": "rung", "kind": "crv.line"},
    ], ["pa.Data -> ca.Points", "pb.Data -> cb.Points", "ca.Curve -> da.Curve", "cb.Curve -> db.Curve", "n.Value -> da.Count",
        "n.Value -> db.Count", "da.Points -> rung.Start", "db.Points -> rung.End"])
    s.graph("ladder.png")
    if views:
        s.view("ladder_view.png")
    # 5 an input that takes the whole list runs once: Polyline against Line
    s.build(ROWS + [{"name": "poly", "kind": "crv.polyline"}, {"name": "len", "kind": "crv.length"}],
            ROWS_LINKS + ["a.Point -> poly.Points", "poly.Polyline -> len.Curve"])
    s.graph("whole.png")
