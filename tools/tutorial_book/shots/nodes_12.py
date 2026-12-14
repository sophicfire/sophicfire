# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 12 (surfaces: making, reading, things on them, panels)."""
CHAPTER = "nodes-12"
EYE = [-70, -200, 170]
TARGET = [40, 30, 15]

LOFT = [
    {"name": "c1", "kind": "panel", "set": {"Data": ["0,0,0", "40,10,4", "80,0,0"]}},
    {"name": "c2", "kind": "panel", "set": {"Data": ["0,30,22", "40,30,30", "80,30,16"]}},
    {"name": "c3", "kind": "panel", "set": {"Data": ["0,60,6", "40,50,0", "80,60,8"]}},
    {"name": "k1", "kind": "crv.interp"}, {"name": "k2", "kind": "crv.interp"}, {"name": "k3", "kind": "crv.interp"},
    {"name": "loft", "kind": "sf.loft"},
]
LOFT_LINKS = ["c1.Data -> k1.Points", "c2.Data -> k2.Points", "c3.Data -> k3.Points", "k1.Curve -> loft.Curves",
              "k2.Curve -> loft.Curves", "k3.Curve -> loft.Curves"]


def shoot(s, views):
    # 1 a surface lofted through three curves
    s.build(LOFT, LOFT_LINKS)
    s.graph("loft.png")
    if views:
        s.view("loft_view.png")
    # 2 reading it: a point and its normal at U, V; iso curves
    s.build(LOFT + [
        {"name": "u", "kind": "slider", "set": {"Min": 0, "Max": 1, "Value": 0.3}},
        {"name": "v", "kind": "slider", "set": {"Min": 0, "Max": 1, "Value": 0.6}},
        {"name": "at", "kind": "srf.eval"},
        {"name": "long", "kind": "vec.amplitude", "set": {"Length": 18}},
        {"name": "arrow", "kind": "disp.vector", "set": {"Width": 4}},
        {"name": "ts", "kind": "list.range", "set": {"Start": 0, "End": 1, "Count": 9}},
        {"name": "iso", "kind": "srf.iso"},
    ], LOFT_LINKS + ["loft.Surface -> at.Surface", "u.Value -> at.U", "v.Value -> at.V", "at.Point -> arrow.Anchor",
                     "at.Normal -> long.Vector", "long.Vector -> arrow.Vector", "loft.Surface -> iso.Surface", "ts.Range -> iso.Parameter"])
    s.mcp("preview", ids=["k1", "k2", "k3", "c1", "c2", "c3"], on=False)
    s.graph("read.png")
    if views:
        s.view("read_view.png")
    # 3 a grid of points on it with their normals; a short post on each, its length from an attractor
    s.build(LOFT + [
        {"name": "div", "kind": "srf.divide", "set": {"U Count": 12, "V Count": 8}},
        {"name": "att", "kind": "point", "set": {"X": 20, "Y": 45, "Z": 20}},
        {"name": "d", "kind": "vec.distance"},
        {"name": "b", "kind": "math.bounds"},
        {"name": "len", "kind": "math.remap", "set": {"Target Start": 12, "Target End": 1}},
        {"name": "post", "kind": "crv.line.dir"},
        {"name": "pipe", "kind": "sf.pipe", "set": {"Radius": 0.6, "Caps": 1}},
    ], LOFT_LINKS + ["loft.Surface -> div.Surface", "div.Points -> d.A [flatten]", "att.Point -> d.B", "d.Distance -> b.Numbers",
                     "d.Distance -> len.Value", "b.Start -> len.Source Start", "b.End -> len.Source End",
                     "div.Points -> post.Start [flatten]", "div.Normals -> post.Direction [flatten]", "len.Result -> post.Length",
                     "post.Line -> pipe.Curve"])
    s.mcp("preview", ids=["k1", "k2", "k3", "c1", "c2", "c3", "div", "post"], on=False)
    s.graph("posts.png")
    if views:
        s.view("posts_view.png")
    # 4 panels: the surface cut into diamonds
    s.build(LOFT + [
        {"name": "u", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 10}},
        {"name": "v", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 7}},
        {"name": "dia", "kind": "panel.diamond"},
    ], LOFT_LINKS + ["loft.Surface -> dia.Surface", "u.Value -> dia.U Count", "v.Value -> dia.V Count"])
    s.mcp("preview", ids=["k1", "k2", "k3", "c1", "c2", "c3", "loft"], on=False)
    s.graph("panels.png")
    if views:
        s.view("panels_view.png")
