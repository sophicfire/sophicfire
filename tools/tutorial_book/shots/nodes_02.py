# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 2 (anatomy of a graph: data types, what a wire carries, conversions, wiring, node switches)."""
CHAPTER = "nodes-02"
EYE = [115, -150, 115]
TARGET = [12, 5, 12]


def shoot(s, views):
    # 1 the types: a number, two points, a line, its length as a number and as text, a Yes/No
    s.build([
        {"name": "x", "kind": "slider", "set": {"Min": 0, "Max": 50, "Value": 30}},
        {"name": "a", "kind": "point", "set": {"X": 0, "Y": 0, "Z": 0}},
        {"name": "b", "kind": "point", "set": {"Y": 20, "Z": 10}},
        {"name": "line", "kind": "crv.line"},
        {"name": "len", "kind": "crv.length"},
        {"name": "label", "kind": "text.number", "set": {"Decimals": 1}},
        {"name": "show", "kind": "panel"},
        {"name": "flag", "kind": "boolean", "set": {"Value": True}},
        {"name": "flip", "kind": "logic.not"},
    ], ["x.Value -> b.X", "a.Point -> line.Start", "b.Point -> line.End", "line.Line -> len.Curve",
        "len.Length -> label.Number", "label.Text -> show.Data", "flag.Value -> flip.Value"])
    s.graph("types.png")
    s.graph("node_point.png", ids=["b"], width=None)
    if views:
        s.view("line.png")
    # 2 a list on a wire: six numbers become six points and one polyline
    s.build([
        {"name": "xs", "kind": "list.series", "set": {"Start": 0, "Step": 8, "Count": 6}},
        {"name": "zs", "kind": "math.random", "set": {"Start": 0, "End": 20, "Count": 6, "Seed": 3}},
        {"name": "pt", "kind": "point", "set": {"Y": 10}},
        {"name": "poly", "kind": "crv.polyline"},
        {"name": "show", "kind": "panel"},
    ], ["xs.Series -> pt.X", "zs.Numbers -> pt.Z", "pt.Point -> poly.Points", "pt.Point -> show.Data"])
    s.graph("list_wire.png")
    if views:
        s.view("list.png")
    # 3 conversions: text into a point, a number into Yes/No and text; and one that does not convert
    s.build([
        {"name": "txt", "kind": "panel", "set": {"Data": "30,20,10"}},
        {"name": "o", "kind": "point"},
        {"name": "mid", "kind": "vec.mid"},
        {"name": "n", "kind": "number", "set": {"Value": 0}},
        {"name": "no", "kind": "logic.not"},
        {"name": "chars", "kind": "text.length"},
        {"name": "bad", "kind": "crv.length"},
    ], ["txt.Data -> mid.A", "o.Point -> mid.B", "n.Value -> no.Value", "n.Value -> chars.Text", "n.Value -> bad.Curve"],
        expect=("bad",))
    s.graph("convert.png")
    s.graph("error.png", ids=["bad"], width=None)
    # 4 wiring: one output into many inputs, many wires into one input, a reroute dot
    s.build([
        {"name": "r", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 20}},
        {"name": "half", "kind": "math.multiply", "set": {"B": 0.5}},
        {"name": "top", "kind": "point", "set": {"Z": 30}},
        {"name": "dot", "kind": "reroute"},
        {"name": "pl", "kind": "vec.plane.xy"},
        {"name": "c1", "kind": "crv.circle"},
        {"name": "c2", "kind": "crv.circle"},
        {"name": "loft", "kind": "sf.loft"},
    ], ["r.Value -> c1.Radius", "r.Value -> half.A", "half.Result -> c2.Radius", "top.Point -> dot.In", "dot.Out -> pl.Origin",
        "pl.Plane -> c2.Plane", "c1.Circle -> loft.Curves", "c2.Circle -> loft.Curves"])
    s.graph("wires.png")
    if views:
        s.view("loft.png")
    # 5 a node's switches: preview off, collapsed, frozen, bypassed
    s.mcp("preview", ids=["c1", "c2"], on=False)
    if views:
        s.view("loft_only.png")
    s.nodes(op="collapse", ids=[s.id("top"), s.id("dot")], on=True)
    s.mcp("freeze", ids=["loft"], on=True)
    s.mcp("bypass", ids=["half"], on=True)
    s.graph("switches.png")
