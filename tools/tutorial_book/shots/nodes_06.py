# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 6 (domains and colour)."""
CHAPTER = "nodes-06"
EYE = [-85, -215, 190]
TARGET = [60, 60, 10]


def shoot(s, views):
    # 1 a domain and the numbers in it: Range divides 20..60 into steps; Domain gives its start, end, length, middle
    s.build([
        {"name": "lo", "kind": "slider", "set": {"Min": 0, "Max": 50, "Value": 20}},
        {"name": "hi", "kind": "slider", "set": {"Min": 20, "Max": 100, "Value": 60}},
        {"name": "dom", "kind": "math.domain"},
        {"name": "n", "kind": "slider", "set": {"Min": 1, "Max": 20, "Value": 8}},
        {"name": "steps", "kind": "list.range"},
        {"name": "show", "kind": "panel"},
    ], ["lo.Value -> dom.A", "hi.Value -> dom.B", "lo.Value -> steps.Start", "hi.Value -> steps.End", "n.Value -> steps.Count",
        "steps.Range -> show.Data"])
    s.graph("domain.png")
    # 2 the same domain as radii: concentric circles
    s.build([
        {"name": "lo", "kind": "slider", "set": {"Min": 0, "Max": 50, "Value": 20}},
        {"name": "hi", "kind": "slider", "set": {"Min": 20, "Max": 100, "Value": 60}},
        {"name": "n", "kind": "slider", "set": {"Min": 1, "Max": 20, "Value": 8}},
        {"name": "steps", "kind": "list.range"},
        {"name": "centre", "kind": "point", "set": {"X": 60, "Y": 60}},
        {"name": "pl", "kind": "vec.plane.xy"},
        {"name": "rings", "kind": "crv.circle"},
    ], ["lo.Value -> steps.Start", "hi.Value -> steps.End", "n.Value -> steps.Count", "centre.Point -> pl.Origin",
        "pl.Plane -> rings.Plane", "steps.Range -> rings.Radius"])
    s.graph("rings.png")
    if views:
        s.view("rings_view.png")
    # 3 a colour from numbers, and a gradient across a domain
    s.build([
        {"name": "h", "kind": "slider", "set": {"Min": 0, "Max": 1, "Value": 0.55}},
        {"name": "hsv", "kind": "colour.hsv", "set": {"Alpha": 1, "Saturation": 0.7, "Value": 0.9}},
        {"name": "sw", "kind": "colour.swatch"},
        {"name": "t", "kind": "list.range", "set": {"Start": 0, "End": 1, "Count": 6}},
        {"name": "grad", "kind": "colour.gradient", "set": {"Lower Limit": 0, "Upper Limit": 1}},
        {"name": "show", "kind": "panel"},
    ], ["h.Value -> hsv.Hue", "hsv.Colour -> sw.Colour", "t.Range -> grad.Parameter", "grad.Colour -> show.Data"])
    s.graph("colour.png")
    # 4 towers coloured by their height: the height's own domain is the gradient's
    s.build([
        {"name": "grid", "kind": "grid.square", "set": {"Size": 10, "Extent X": 12, "Extent Y": 12}},
        {"name": "att", "kind": "point", "set": {"X": 30, "Y": 80}},
        {"name": "d", "kind": "vec.distance"},
        {"name": "b", "kind": "math.bounds"},
        {"name": "h", "kind": "math.remap", "set": {"Target Start": 4, "Target End": 40}},
        {"name": "rect", "kind": "curve.rect", "set": {"X Size": 7, "Y Size": 7}},
        {"name": "pl", "kind": "vec.plane.xy"},
        {"name": "up", "kind": "vec.z"},
        {"name": "box", "kind": "sf.extrude"},
        {"name": "grad", "kind": "colour.gradient"},
        {"name": "paint", "kind": "disp.custom_preview"},
    ], ["grid.Points -> d.A [flatten]", "att.Point -> d.B", "d.Distance -> b.Numbers", "d.Distance -> h.Value",
        "b.Start -> h.Source Start", "b.End -> h.Source End", "grid.Points -> pl.Origin [flatten]", "pl.Plane -> rect.Plane",
        "h.Result -> up.Factor", "rect.Rectangle -> box.Base", "up.Vector -> box.Direction", "h.Result -> grad.Parameter",
        "box.Extrusion -> paint.Geometry", "grad.Colour -> paint.Colour"])
    s.set("grad", "Lower Limit", 4)
    s.set("grad", "Upper Limit", 40)
    s.mcp("preview", ids=["grid", "rect", "box"], on=False)
    s.graph("towers.png")
    if views:
        s.view("towers_colour.png")
