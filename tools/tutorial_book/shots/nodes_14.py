# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 14 (script nodes: JavaScript, dn geometry, list inputs, Python, saving a kind)."""
import time

CHAPTER = "nodes-14"
EYE = [-70, -110, 90]
TARGET = [0, 0, 18]

RING = ("pts = [];\n"
        "for (let i = 0; i < 2 * n; i++) {\n"
        "  const a = Math.PI * i / n;\n"
        "  const d = i % 2 ? r / 2 : r;\n"
        "  const c = Math.cos(a), s = Math.sin(a);\n"
        "  pts.push([d * c, d * s, 0]);\n"
        "}\n")
TOWER = ("rings = [];\n"
         "for (let i = 0; i < n; i++) {\n"
         "  const r = 12 + 4 * Math.sin(i * 0.8);\n"
         "  rings.push(dn.circle([0, 0, i * 6], r));\n"
         "}\n"
         "skin = dn.loft(rings);\n"
         "print('rings: ' + rings.length);\n")
ORDER = ("let cx = 0, cy = 0;\n"
         "for (const p of pts) {\n"
         "  cx += p[0] / pts.length;\n"
         "  cy += p[1] / pts.length;\n"
         "}\n"
         "const ang = (p) => Math.atan2(p[1] - cy, p[0] - cx);\n"
         "loop = pts.slice().sort((a, b) => ang(a) - ang(b));\n")
SEEDS = ("import math\n"
         "pts = []\n"
         "golden = math.pi * (3 - math.sqrt(5))\n"
         "for i in range(n):\n"
         "    r = 2.2 * math.sqrt(i)\n"
         "    x = r * math.cos(i * golden)\n"
         "    y = r * math.sin(i * golden)\n"
         "    pts.append((x, y, 0))\n")


def js(name, inputs, outputs, code):
    return {"name": name, "kind": "script.js", "props": {"script.inputs": inputs, "script.outputs": outputs, "script.code": code}}


def shoot(s, views):
    # 1 a JavaScript node: the corners of a star
    s.build([
        {"name": "n", "kind": "slider", "set": {"Min": 3, "Max": 20, "Value": 6}},
        {"name": "r", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 24}},
        js("ring", "n:Integer;r:Number", "pts:Point", RING),
        {"name": "outline", "kind": "crv.polyline", "set": {"Closed": True}},
    ], ["n.Value -> ring.n", "r.Value -> ring.r", "ring.pts -> outline.Points"])
    s.graph("ring.png")
    if views:
        s.view("ring_view.png", eye=[-70, -110, 72], target=[0, 0, 0])
    # 2 geometry from dn: rings and a loft through them
    s.build([
        {"name": "n", "kind": "slider", "set": {"Min": 2, "Max": 30, "Value": 9}},
        js("tower", "n:Integer", "rings:Geometry;skin:Geometry", TOWER),
    ], ["n.Value -> tower.n"])
    s.graph("tower.png")
    if views:
        s.view("tower_view.png", eye=[-88, -138, 116], target=[0, 0, 26])
    # 3 a list input: the whole list at once, sorted round its middle
    s.build([
        {"name": "pts", "kind": "panel", "set": {"Data": ["20,0,0", "0,24,0", "-16,-6,0", "12,-18,0", "-4,18,0", "-20,10,0"]}},
        {"name": "zig", "kind": "crv.polyline", "set": {"Closed": True}},
        js("order", "pts:Point:list", "loop:Point", ORDER),
        {"name": "lift", "kind": "xf.move"},
        {"name": "up", "kind": "vec.z", "set": {"Factor": 20}},
        {"name": "tidy", "kind": "crv.polyline", "set": {"Closed": True}},
    ], ["pts.Data -> zig.Points", "pts.Data -> order.pts", "order.loop -> lift.Geometry", "up.Vector -> lift.Motion", "lift.Geometry -> tidy.Points"])
    s.graph("listinput.png")
    if views:
        s.view("order_view.png")
    # 4 a Python node: points in a sunflower pattern (code set on the node by the user's side of the channel)
    s.build([
        {"name": "m", "kind": "slider", "set": {"Min": 10, "Max": 400, "Value": 220}, "x": 0, "y": 0},
        {"name": "py", "kind": "script", "x": 270, "y": 0},
        {"name": "dots", "kind": "crv.circle", "set": {"Radius": 0.8}, "x": 810, "y": 0},
        {"name": "pl", "kind": "vec.plane.xy", "x": 540, "y": 0},
    ], [])
    s.nodes(op="script", id=s.id("py"), code=SEEDS, inputs="n:Integer", outputs="pts:Point")
    s.mcp("connect", **{"from": "m", "out": "Value", "to": "py", "in": "n"})
    s.mcp("connect", **{"from": "py", "out": "pts", "to": "pl", "in": "Origin"})
    s.mcp("connect", **{"from": "pl", "out": "Plane", "to": "dots", "in": "Plane"})
    time.sleep(3)
    s.check()
    s.graph("python.png")
    if views:
        s.view("sunflower.png", eye=[-40, -115, 200], target=[0, -4, 0])
    # 5 the star saved as a kind of its own, then used like any node
    r = s.mcp("savekind", name="Star Points", description="the 2n corners of an n-pointed star, tips at radius r", language="javascript",
              inputs="n:Integer;r:Number", outputs="pts:Point", code=RING)
    s.build([
        {"name": "n", "kind": "slider", "set": {"Min": 3, "Max": 20, "Value": 5}},
        {"name": "radii", "kind": "list.series", "set": {"Start": 8, "Step": 8, "Count": 4}},
        {"name": "ring", "kind": r["kind"]},
        {"name": "outline", "kind": "crv.polyline", "set": {"Closed": True}},
    ], ["n.Value -> ring.n", "radii.Series -> ring.r [graft]", "ring.pts -> outline.Points"])
    s.graph("mynode.png")
    if views:
        s.view("mynode_view.png", eye=[-70, -110, 72], target=[0, 0, 0])
