# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 7 (Yes/No values and logic)."""
CHAPTER = "nodes-07"
EYE = [-85, -215, 190]
TARGET = [60, 60, 0]

BASE = [
    {"name": "grid", "kind": "grid.square", "set": {"Size": 6, "Extent X": 20, "Extent Y": 20}},
    {"name": "ca", "kind": "point", "set": {"X": 50, "Y": 60}},
    {"name": "ra", "kind": "slider", "set": {"Min": 5, "Max": 80, "Value": 45}},
    {"name": "da", "kind": "vec.distance"},
    {"name": "ina", "kind": "maths.smaller"},
]
BASE_LINKS = ["grid.Points -> da.A [flatten]", "ca.Point -> da.B", "da.Distance -> ina.A", "ra.Value -> ina.B"]
SECOND = [
    {"name": "cb", "kind": "point", "set": {"X": 75, "Y": 70}},
    {"name": "rb", "kind": "slider", "set": {"Min": 5, "Max": 80, "Value": 35}},
    {"name": "db", "kind": "vec.distance"},
    {"name": "inb", "kind": "maths.smaller"},
]
SECOND_LINKS = ["grid.Points -> db.A [flatten]", "cb.Point -> db.B", "db.Distance -> inb.A", "rb.Value -> inb.B"]


def shoot(s, views):
    # 1 a comparison gives a Yes/No for every point
    s.build(BASE + [{"name": "show", "kind": "panel"}], BASE_LINKS + ["ina.Smaller -> show.Data"])
    s.graph("compare.png")
    # 2 Cull Pattern keeps the points where the pattern says Yes
    s.build(BASE + [{"name": "keep", "kind": "list.cull.pattern"}], BASE_LINKS + ["grid.Points -> keep.List [flatten]", "ina.Smaller -> keep.Pattern"])
    s.mcp("preview", ids=["grid"], on=False)
    s.graph("cull.png")
    if views:
        s.view("disc.png")
    # 3 And, Or, Not: inside A and not inside B makes a crescent
    s.build(BASE + SECOND + [
        {"name": "notb", "kind": "logic.not"},
        {"name": "both", "kind": "logic.and"},
        {"name": "keep", "kind": "list.cull.pattern"},
    ], BASE_LINKS + SECOND_LINKS + ["inb.Smaller -> notb.Value", "ina.Smaller -> both.A", "notb.Result -> both.B",
                                     "grid.Points -> keep.List [flatten]", "both.Result -> keep.Pattern"])
    s.mcp("preview", ids=["grid"], on=False)
    s.graph("andnot.png")
    if views:
        s.view("crescent.png")
    # 4 Dispatch: Yes to A, No to B; each side gets its own treatment
    s.build(BASE + [
        {"name": "split", "kind": "list.dispatch"},
        {"name": "pla", "kind": "vec.plane.xy"},
        {"name": "big", "kind": "crv.circle", "set": {"Radius": 2.6}},
        {"name": "plb", "kind": "vec.plane.xy"},
        {"name": "small", "kind": "curve.rect", "set": {"X Size": 1.6, "Y Size": 1.6}},
    ], BASE_LINKS + ["grid.Points -> split.List [flatten]", "ina.Smaller -> split.Pattern", "split.A -> pla.Origin",
                     "pla.Plane -> big.Plane", "split.B -> plb.Origin", "plb.Plane -> small.Plane"])
    s.mcp("preview", ids=["grid", "split"], on=False)
    s.graph("dispatch.png")
    if views:
        s.view("dispatch_view.png")
    # 5 Choose: an index picks one of several inputs
    s.build([
        {"name": "which", "kind": "slider", "set": {"Min": 0, "Max": 2, "Value": 1}},
        {"name": "pl", "kind": "point", "set": {"X": 60, "Y": 60}},
        {"name": "xy", "kind": "vec.plane.xy"},
        {"name": "c", "kind": "crv.circle", "set": {"Radius": 25}},
        {"name": "r", "kind": "curve.rect", "set": {"X Size": 50, "Y Size": 50}},
        {"name": "p", "kind": "curve.polygon", "set": {"Radius": 28, "Segments": 6}},
        {"name": "pick", "kind": "logic.filter"},
    ], ["pl.Point -> xy.Origin", "xy.Plane -> c.Plane", "xy.Plane -> r.Plane", "xy.Plane -> p.Plane", "which.Value -> pick.Index",
        "c.Circle -> pick.A", "r.Rectangle -> pick.B", "p.Polygon -> pick.C"])
    s.mcp("preview", ids=["c", "r", "p"], on=False)
    s.graph("choose.png")
