# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 10 (making lists, and seeing what is in them)."""
CHAPTER = "nodes-10"
EYE = [-40, -150, 150]
TARGET = [40, 30, 5]


def shoot(s, views):
    # 1 four ways to make numbers: Series, Range, Random, and text cut at commas
    s.build([
        {"name": "series", "kind": "list.series", "set": {"Start": 0, "Step": 5, "Count": 6}},
        {"name": "range", "kind": "list.range", "set": {"Start": 0, "End": 1, "Count": 4}},
        {"name": "random", "kind": "math.random", "set": {"Start": 0, "End": 100, "Count": 5, "Seed": 7}},
        {"name": "typed", "kind": "panel", "set": {"Data": "3,1,4,1,5"}},
        {"name": "cut", "kind": "text.split", "set": {"Separator": ","}},
        {"name": "s1", "kind": "panel"}, {"name": "s2", "kind": "panel"}, {"name": "s3", "kind": "panel"}, {"name": "s4", "kind": "panel"},
    ], ["series.Series -> s1.Data", "range.Range -> s2.Data", "random.Numbers -> s3.Data", "typed.Data -> cut.Text", "cut.Parts -> s4.Data"])
    s.graph("make.png")
    # 2 random points in a box, numbered in their order
    s.build([
        {"name": "n", "kind": "slider", "set": {"Min": 1, "Max": 60, "Value": 25}},
        {"name": "rx", "kind": "math.random", "set": {"Start": 0, "End": 80, "Seed": 1}},
        {"name": "ry", "kind": "math.random", "set": {"Start": 0, "End": 60, "Seed": 2}},
        {"name": "rz", "kind": "math.random", "set": {"Start": 0, "End": 20, "Seed": 3}},
        {"name": "pts", "kind": "point"},
        {"name": "tags", "kind": "disp.point_list", "set": {"Size": 2.5}},
    ], ["n.Value -> rx.Count", "n.Value -> ry.Count", "n.Value -> rz.Count", "rx.Numbers -> pts.X", "ry.Numbers -> pts.Y",
        "rz.Numbers -> pts.Z", "pts.Point -> tags.Points"])
    s.graph("random.png")
    if views:
        s.view("numbered.png")
    # 3 the order drawn as arrows; the same seed always gives the same points
    s.build([
        {"name": "n", "kind": "slider", "set": {"Min": 1, "Max": 60, "Value": 25}},
        {"name": "rx", "kind": "math.random", "set": {"Start": 0, "End": 80, "Seed": 1}},
        {"name": "ry", "kind": "math.random", "set": {"Start": 0, "End": 60, "Seed": 2}},
        {"name": "rz", "kind": "math.random", "set": {"Start": 0, "End": 20, "Seed": 3}},
        {"name": "pts", "kind": "point"},
        {"name": "order", "kind": "disp.point_order"},
    ], ["n.Value -> rx.Count", "n.Value -> ry.Count", "n.Value -> rz.Count", "rx.Numbers -> pts.X", "ry.Numbers -> pts.Y",
        "rz.Numbers -> pts.Z", "pts.Point -> order.Points"])
    if views:
        s.view("order.png")
    # 4 seeing a list: a Panel, the footer's count, and a watch bubble pinned on a port
    s.mcp("watch", id="rx", port="Numbers")
    s.build([{"name": "count", "kind": "list.length"}, {"name": "show", "kind": "panel"}],
            ["pts.Point -> count.List", "pts.Point -> show.Data"], clear=False)
    s.graph("seeing.png")
    s.editor("editor_watch.png", select=[s.id("pts")], zoom=0.62)
    # 5 lists repeated and doubled
    s.build([
        {"name": "abc", "kind": "panel", "set": {"Data": ["A", "B", "C"]}},
        {"name": "rep", "kind": "list.repeat", "set": {"Length": 7}},
        {"name": "dup", "kind": "list.duplicate", "set": {"Times": 2, "Keep Order": True}},
        {"name": "s1", "kind": "panel"}, {"name": "s2", "kind": "panel"},
    ], ["abc.Data -> rep.List", "abc.Data -> dup.List", "rep.List -> s1.Data", "dup.List -> s2.Data"])
    s.graph("repeat.png")
