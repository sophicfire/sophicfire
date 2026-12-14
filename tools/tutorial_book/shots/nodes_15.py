# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 15 (subnets, My Nodes, tidying and checking a graph, the example library)."""
import time

CHAPTER = "nodes-15"
EYE = [-85, -215, 190]
TARGET = [60, 60, 10]

GRAPH = [
    {"name": "grid", "kind": "grid.square", "x": 0, "y": 0, "set": {"Size": 10, "Extent X": 12, "Extent Y": 12}},
    {"name": "att", "kind": "point", "x": 0, "y": 220, "set": {"X": 30, "Y": 80}},
    {"name": "d", "kind": "vec.distance", "x": 290, "y": 0},
    {"name": "b", "kind": "math.bounds", "x": 590, "y": 0},
    {"name": "h", "kind": "math.remap", "x": 850, "y": 0, "set": {"Target Start": 3, "Target End": 36}},
    {"name": "size", "kind": "slider", "x": 1150, "y": 180, "set": {"Min": 2, "Max": 10, "Value": 7}},
    {"name": "pl", "kind": "vec.plane.xy", "x": 1150, "y": 0},
    {"name": "rect", "kind": "curve.rect", "x": 1420, "y": 0, "set": {"Radius": 1}},
    {"name": "up", "kind": "vec.z", "x": 1420, "y": 260},
    {"name": "box", "kind": "sf.extrude", "x": 1700, "y": 0},
]
LINKS = ["grid.Points -> d.A [flatten]", "att.Point -> d.B", "d.Distance -> b.Numbers", "d.Distance -> h.Value",
         "b.Start -> h.Source Start", "b.End -> h.Source End", "grid.Points -> pl.Origin [flatten]", "pl.Plane -> rect.Plane",
         "size.Value -> rect.X Size", "size.Value -> rect.Y Size", "h.Result -> up.Factor", "rect.Rectangle -> box.Base",
         "up.Vector -> box.Direction"]


def shoot(s, views):
    # 1 the graph with comment frames
    s.build(GRAPH, LINKS, frames=[
        {"title": "Field" if s.lang == "en" else "场", "nodes": ["grid", "att", "d"],
         "text": "A grid and the point that drives it" if s.lang == "en" else "点阵和驱动它的点"},
        {"title": "Height" if s.lang == "en" else "高度", "nodes": ["b", "h"],
         "text": "Distance remapped to 3..36" if s.lang == "en" else "距离映射到 3..36"},
        {"title": "Blocks" if s.lang == "en" else "体块", "nodes": ["size", "pl", "rect", "up", "box"],
         "text": "A square on every point, pushed up" if s.lang == "en" else "每个点上一个方块，往上推"}])
    s.mcp("preview", ids=["grid"], on=False)
    s.graph("framed.png")
    if views:
        s.view("blocks.png")
    # 2 the height part packed into a subnet: one node with an input and an output
    s.mcp("subnet", ids=["b", "h"], name="Distance to Height" if s.lang == "en" else "距离变高度")
    s.check()
    s.graph("subnet.png")
    # 3 the subnet saved as a My Node (its own kind in the library)
    st = s.mcp("state")
    sub = [n for n in st.get("nodes", []) if str(n.get("kind", "")).startswith("subnet")]
    print("   kinds:", [n.get("kind") for n in st.get("nodes", [])])
    if sub:
        r = s.mcp("asset", id=sub[0]["id"], name="Distance to Height" if s.lang == "en" else "距离变高度")
        print("   asset:", str(r)[:200])
    s.editor("editor_subnet.png", select=[sub[0]["id"]] if sub else None, zoom=0.62)
    # 4 tidying: align, and the time each node takes (the slowest named)
    s.mcp("align", mode="tidy")
    prof = s.mcp("profile")
    print("   profile:", str(prof)[:300])
    s.graph("tidy.png")
    # 5 the example library
    s.run("NodeExamples", finish="Escape")
    time.sleep(1)
    try:
        s.window_shot("%s/examples.png" % CHAPTER, window="nodeExamples", width=1000)
    finally:
        s.ask({"cmd": "key", "key": "Escape"}, must=False)
