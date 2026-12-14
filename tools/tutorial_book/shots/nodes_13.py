# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 13 (data trees: branches, per-branch runs, graft and flatten, matching, flip)."""
CHAPTER = "nodes-13"
EYE = [-40, -150, 120]
TARGET = [25, 15, 0]

GRID = [
    {"name": "xs", "kind": "list.series", "set": {"Start": 0, "Step": 12, "Count": 5}},
    {"name": "ys", "kind": "list.series", "set": {"Start": 0, "Step": 10, "Count": 4}},
    {"name": "pt", "kind": "point"},
]
GRID_LINKS = ["xs.Series -> pt.X", "ys.Series -> pt.Y [graft]"]


def shoot(s, views):
    # 1 without a graft: 5 against 4, item by item, five points on a slant
    s.build(GRID + [{"name": "show", "kind": "panel"}], ["xs.Series -> pt.X", "ys.Series -> pt.Y", "pt.Point -> show.Data"])
    s.graph("plain.png")
    if views:
        s.view("plain_view.png")
    # 2 Y grafted: every Y in a branch of its own, each meeting all of X: 4 branches of 5 points
    s.build(GRID + [{"name": "show", "kind": "panel"}, {"name": "stats", "kind": "tree.stats"}],
            GRID_LINKS + ["pt.Point -> show.Data", "pt.Point -> stats.Tree"])
    s.graph("grafted.png")
    if views:
        s.view("grid_view.png")
    # 3 a node that wants a whole list runs once per branch: four curves
    s.build(GRID + [{"name": "rows", "kind": "crv.interp"}], GRID_LINKS + ["pt.Point -> rows.Points"])
    s.graph("rows.png")
    if views:
        s.view("rows_view.png")
    # 4 Flip Matrix turns rows into columns; Flatten makes one list again
    s.build(GRID + [
        {"name": "flip", "kind": "tree.flip"},
        {"name": "cols", "kind": "crv.interp"},
        {"name": "flat", "kind": "tree.flatten"},
        {"name": "count", "kind": "list.length"},
        {"name": "one", "kind": "crv.polyline"},
    ], GRID_LINKS + ["pt.Point -> flip.Tree", "flip.Tree -> cols.Points", "pt.Point -> flat.Tree", "flat.Tree -> count.List",
                     "flat.Tree -> one.Points"])
    s.mcp("preview", ids=["one"], on=False)
    s.graph("flip.png")
    if views:
        s.view("cols_view.png")
    s.mcp("preview", ids=["cols"], on=False)
    s.mcp("preview", ids=["one"], on=True)
    if views:
        s.view("flat_view.png")
    # 5 trees grow on their own: Divide Curve on four curves gives four branches; lofting them back
    s.build(GRID + [
        {"name": "rows", "kind": "crv.interp"},
        {"name": "div", "kind": "crv.divide", "set": {"Count": 10}},
        {"name": "lift", "kind": "expression", "set": {"Expression": "sin(x/7)*cos(y/6)*6"}},
        {"name": "xyz", "kind": "vec.deconstruct"},
        {"name": "up", "kind": "vec.z"},
        {"name": "mv", "kind": "xf.move"},
        {"name": "flip", "kind": "tree.flip"},
        {"name": "wave", "kind": "crv.interp"},
    ], GRID_LINKS + ["pt.Point -> rows.Points", "rows.Curve -> div.Curve", "div.Points -> xyz.Point", "xyz.X -> lift.x", "xyz.Y -> lift.y",
                     "lift.Result -> up.Factor", "div.Points -> mv.Geometry", "up.Vector -> mv.Motion", "mv.Geometry -> flip.Tree",
                     "flip.Tree -> wave.Points"])
    s.mcp("preview", ids=["pt", "div"], on=False)
    s.graph("grow.png")
    if views:
        s.view("grow_view.png")
