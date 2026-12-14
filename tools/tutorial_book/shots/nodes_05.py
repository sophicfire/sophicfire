# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 5 (maths, expressions and conditions)."""
CHAPTER = "nodes-05"
EYE = [-80, -200, 170]
TARGET = [60, 60, 5]

FIELD = [
    {"name": "grid", "kind": "grid.square", "set": {"Size": 6, "Extent X": 20, "Extent Y": 20}},
    {"name": "xyz", "kind": "vec.deconstruct"},
    {"name": "a", "kind": "slider", "set": {"Min": 5, "Max": 60, "Value": 18}},
    {"name": "b", "kind": "slider", "set": {"Min": 0, "Max": 30, "Value": 12}},
    {"name": "wave", "kind": "expression", "set": {"Expression": "sin(x/a)*cos(y/a)*b"}},
]
FIELD_LINKS = ["grid.Points -> xyz.Point", "xyz.X -> wave.x", "xyz.Y -> wave.y", "a.Value -> wave.a", "b.Value -> wave.b"]


def shoot(s, views):
    # 1 operators: a list of numbers times one number, plus another
    s.build([
        {"name": "n", "kind": "list.series", "set": {"Start": 1, "Step": 1, "Count": 6}},
        {"name": "k", "kind": "slider", "set": {"Min": 0, "Max": 10, "Value": 2.5}},
        {"name": "times", "kind": "math.multiply"},
        {"name": "plus", "kind": "math.add", "set": {"B": 100}},
        {"name": "show", "kind": "panel"},
    ], ["n.Series -> times.A", "k.Value -> times.B", "times.Result -> plus.A", "plus.Result -> show.Data"])
    s.graph("operators.png")
    # 2 one expression instead of a chain: a wave through a row of points
    s.build([
        {"name": "x", "kind": "list.series", "set": {"Start": 0, "Step": 2, "Count": 60}},
        {"name": "a", "kind": "slider", "set": {"Min": 2, "Max": 40, "Value": 12}},
        {"name": "b", "kind": "slider", "set": {"Min": 0, "Max": 30, "Value": 10}},
        {"name": "wave", "kind": "expression", "set": {"Expression": "sin(x/a)*b"}},
        {"name": "pt", "kind": "point", "set": {"Y": 60}},
        {"name": "curve", "kind": "crv.interp"},
    ], ["x.Series -> wave.x", "a.Value -> wave.a", "b.Value -> wave.b", "x.Series -> pt.X", "wave.Result -> pt.Z", "pt.Point -> curve.Points"])
    s.graph("expression.png")
    if views:
        s.view("wave_line.png")
    # 3 two variables: a wavy field; each row of the grid becomes a curve
    s.build(FIELD + [{"name": "pt", "kind": "point"}, {"name": "rows", "kind": "crv.interp"}],
            FIELD_LINKS + ["xyz.X -> pt.X", "xyz.Y -> pt.Y", "wave.Result -> pt.Z", "pt.Point -> rows.Points"])
    s.mcp("preview", ids=["grid"], on=False)
    s.graph("field.png")
    if views:
        s.view("field_view.png")
    # 4 a condition: above a level, the height is held at the level (Larger Than + Gate)
    s.build(FIELD + [
        {"name": "level", "kind": "slider", "set": {"Min": -12, "Max": 12, "Value": 4}},
        {"name": "above", "kind": "maths.larger"},
        {"name": "gate", "kind": "logic.gate"},
        {"name": "pt", "kind": "point"},
        {"name": "rows", "kind": "crv.interp"},
    ], FIELD_LINKS + ["wave.Result -> above.A", "level.Value -> above.B", "above.Larger -> gate.Switch", "level.Value -> gate.If Yes",
                      "wave.Result -> gate.If No", "xyz.X -> pt.X", "xyz.Y -> pt.Y", "gate.Result -> pt.Z", "pt.Point -> rows.Points"])
    s.mcp("preview", ids=["grid", "pt"], on=False)
    s.graph("condition.png")
    if views:
        s.view("clipped.png")
    # 5 rounding to steps: terraces
    s.build(FIELD + [
        {"name": "step", "kind": "slider", "set": {"Min": 0.5, "Max": 10, "Value": 3}},
        {"name": "snap", "kind": "numbers.round_to"},
        {"name": "pt", "kind": "point"},
        {"name": "rows", "kind": "crv.polyline"},
    ], FIELD_LINKS + ["wave.Result -> snap.Number", "step.Value -> snap.Multiple", "xyz.X -> pt.X", "xyz.Y -> pt.Y",
                      "snap.Number -> pt.Z", "pt.Point -> rows.Points"])
    s.mcp("preview", ids=["grid", "pt"], on=False)
    s.graph("steps.png")
    if views:
        s.view("terraces.png")
