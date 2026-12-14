# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 21 (form finding: hanging, tension, inflation), from the author's course graphs
data/node_examples/course_6b_*.dnnodes, tidied (see nodes_course.py)."""
import nodes_course as C

CHAPTER = "nodes-21"
EYE = [-40, -76, 42]   # the chapter's camera: this offset from each example's middle (the views below), lens 50
TARGET = [0, 0, 0]
LENS = 50

SOLVE = (("Solve", "The solver moves the points until every goal is as met as it can be"),
         ("求解", "求解器挪动各点，直到每个目标都尽量满足"))


def chain(load=-0.2):
    n, l = C.example("course_6b_01_catenary_line")
    n, l = C.tidy(n, l, drop=("ends_b", "hold_b"),
                  rename={"chain_a": "start", "chain_b": "end", "chain": "line", "count": "links", "links_line": "polyline",
                          "ends": "ends", "hold_a": "hold", "force": "force", "weight": "weight"},
                  values={"ends": {"Index": [0, -1]}, "load": {"Min": -1, "Max": 1, "Value": load}, "links": {"Min": 4, "Max": 100},
                          "chain_a": {"X": -20}, "chain_b": {"X": 20}},
                  links_drop=("springs.Goal -> solver.Goals 4", "hold.Goal -> solver.Goals 2"),
                  links_add=("hold.Goal -> solver.Goals 2", "springs.Goal -> solver.Goals 3"))
    fr = [(["start", "end", "line", "links", "points", "polyline", "segments"],
           ("Chain", "A 40 long line cut into 30 links at 31 points"), ("链", "一条 40 长的线，在 31 个点处切成 30 节")),
          (["ends", "hold", "load", "force", "weight", "springs"],
           ("Goals", "The two ends held; a load on every point; every link a spring that keeps its length"),
           ("目标", "两端固定；每个点上一个载荷；每一节是一根保持长度的弹簧")),
          (["solver"],) + SOLVE]
    return n, l, fr, ["line", "points", "polyline", "segments", "ends"]


def net(load=-0.6):
    n, l = C.example("course_6b_04_surface_mesh_catenary")
    # Mesh Springs' Corners of a triangulated mesh are only two (a diagonal adds an edge at the other two): the four
    # corners are read off the surface instead, at U, V = 0 and 1.
    n, l = C.tidy(n, l, drop=("sheet_at", "sheet_plane", "show", "length_ratio", "corners"),
                  rename={"sheet_mesh": "coarse"},
                  values={"load": {"Min": -2, "Max": 2, "Value": load}, "springs": {"Factor": 1, "Strength": 10},
                          "sheet": {"Width": 30, "Height": 30}},
                  add=[{"name": "corners", "kind": "srf.eval", "set": {"U": [0, 1, 0, 1], "V": [0, 0, 1, 1]}}],
                  links_add=("sheet.Surface -> corners.Surface", "corners.Point -> hold.Point"))
    fr = [(["sheet", "coarse", "fine", "corners"],
           ("Mesh", "A 30 x 30 surface meshed, its triangles split three times; its four corners at U, V = 0 and 1"),
           ("网格", "30 × 30 的曲面转成网格，三角形拆分三次；U、V 取 0 和 1 得到四个角")),
          (["springs", "load", "force", "weight", "hold"],
           ("Goals", "Every edge a spring, a load on every vertex, the four corners held"),
           ("目标", "每条边一根弹簧，每个顶点一个载荷，四个角固定")),
          (["solver"],) + SOLVE]
    return n, l, fr, ["sheet", "coarse", "fine", "springs", "corners"]


def voronoi(count=200, load=0.05):
    n, l = C.example("course_6b_06_voronoi_catenary")
    n, l = C.tidy(n, l, drop=("depth",),
                  rename={"width": "size", "scatter": "scatter"},
                  values={"count": {"Min": 10, "Max": 400, "Value": count}, "load": {"Min": -0.2, "Max": 0.2, "Value": load},
                          "middle": {"X": 0, "Y": 0},
                          "radius": {"Min": 0.05, "Max": 1, "Value": 0.2}, "width": {"Min": 10, "Max": 80, "Value": 30}},
                  links_add=("size.Value -> region.Y Size",))
    fr = [(["middle", "size", "region", "count", "scatter", "cells", "segments"],
           ("Voronoi net", "Random points in a 30 x 30 square, their Voronoi cells cut into single edges"),
           ("泰森网", "30 × 30 方形里的随机点，它们的泰森多边形炸开成一条条边")),
          (["corners", "load", "force", "weight", "hold", "springs"],
           ("Goals", "Every edge a spring, a load on every cell corner, the square's four corners held"),
           ("目标", "每条边一根弹簧，每个格子角点一个载荷，方形的四个角固定")),
          (["solver", "radius", "tubes"],
           ("Solve and pipe", "The found net, piped"), ("求解并做管", "找到的网做成圆管"))]
    return n, l, fr, ["middle", "region", "scatter", "cells", "segments", "corners", "solver"]


def tension(top=10):
    n, l = C.example("course_6b_08_tension_relaxation_quads")
    n, l = C.tidy(n, l, drop=("show",),
                  values={"rings": {"Radius": [10, top]}, "length_ratio": {"Min": 0, "Max": 1, "Value": 0}})
    fr = [(["rings_at", "ring_planes", "rings", "tube", "tube_mesh", "fine", "welded"],
           ("Mesh", "An open tube between two rings 20 apart, meshed, quad-subdivided twice, welded"),
           ("网格", "两个相距 20 的圆之间的开口管，转成网格，四边形细分两次，焊接")),
          (["length_ratio", "springs", "hold"],
           ("Goals", "Every edge a spring that wants length 0 (pure tension); the open edges held"),
           ("目标", "每条边一根想缩到 0 长的弹簧（纯拉力）；开口的边固定")),
          (["solver"],) + SOLVE]
    return n, l, fr, ["rings", "tube", "tube_mesh", "fine", "welded", "springs", "rings_at"]


def inflate(pressure=0.05):
    n, l = C.example("course_6b_09_mesh_inflation")
    n, l = C.tidy(n, l, drop=("sheet_at", "sheet_plane", "show"),
                  values={"pressure": {"Min": 0, "Max": 0.3, "Value": pressure}})
    fr = [(["sheet", "sheet_mesh", "fine", "welded"],
           ("Mesh", "A 30 x 20 sheet meshed, quad-subdivided three times, welded"),
           ("网格", "30 × 20 的板转成网格，四边形细分三次，焊接")),
          (["pressure", "inflate", "springs", "hold"],
           ("Goals", "Pressure on every face, every edge a spring, the open edge held"),
           ("目标", "每个面上有压力，每条边一根弹簧，开口的边固定")),
          (["solver"],) + SOLVE]
    return n, l, fr, ["sheet", "sheet_mesh", "fine", "welded", "springs"]


def membrane(high=8):
    # The course file's anchors run 0..30 x 0..20 while the sheet is centred on the origin: two corners then snap to the
    # same anchor and the sheet folds into a strip. Here the anchors sit over the sheet's corners. And as in net(), Mesh
    # Springs' Corners of the triangulated mesh are only two: the four corners are read off the surface.
    n, l = C.example("course_6b_10_mesh_membrane")
    n, l = C.tidy(n, l, drop=("sheet_at", "sheet_plane", "show", "down_r"),
                  values={"gravity": {"Min": -1, "Max": 1, "Value": -0.1}, "tension": {"Min": 1, "Max": 100, "Value": 10},
                          "anchor_a": {"X": [-15, 15], "Y": -10, "Z": [high, 0]},
                          "anchor_b": {"X": [-15, 15], "Y": 10, "Z": [0, high]}},
                  add=[{"name": "corners", "kind": "srf.eval", "set": {"U": [0, 1, 0, 1], "V": [0, 0, 1, 1]}}],
                  links_drop=("springs.Corners -> snap.Point",),
                  links_add=("down.Vector -> weight.Force", "sheet.Surface -> corners.Surface", "corners.Point -> snap.Point"))
    fr = [(["sheet", "sheet_mesh", "fine", "welded"],
           ("Mesh", "A 30 x 20 sheet meshed, its triangles split three times, welded"),
           ("网格", "30 × 20 的板转成网格，三角形拆分三次，焊接")),
          (["gravity", "down", "weight", "spacing", "tension", "springs", "corners", "anchor_a", "anchor_b", "anchor_lines", "anchor_pts", "snap"],
           ("Goals", "Gravity on every point; every edge a spring that wants half its length; each corner pulled to the nearest end of two anchor lines (two ends high, two low)"),
           ("目标", "每个点上有重力；每条边一根想缩到一半长的弹簧；每个角拉向两条锚线最近的端点（两端高、两端低）")),
          (["solver"],) + SOLVE]
    return n, l, fr, ["sheet", "sheet_mesh", "fine", "welded", "anchor_pts", "springs", "corners"]


EXAMPLES = [  # (name, builder, the change shown as the variation, the middle the camera looks at, how far back when not 1)
    ("chain", chain, dict(load=0.2), [0, 0, 0]),
    ("net", net, dict(load=0.6), [0, 0, 0]),
    ("voronoi", voronoi, dict(count=60), [0, 0, 7], 1.25),
    ("tension", tension, dict(top=4), [0, 0, 10]),
    ("inflate", inflate, dict(pressure=0.2), [0, 0, 3]),
    ("membrane", membrane, dict(high=16), [0, 0, 3]),
]


def shoot(s, views, only=None):
    for name, fn, change, mid, *far in EXAMPLES:
        eye = [m + (far[0] if far else 1) * e for m, e in zip(mid, EYE)]
        if only and name not in only:
            continue
        n, l, fr, hide = fn()
        C.build(s, n, l, fr, hide=hide)
        s.graph(name + ".png")
        if views:
            s.view(name + "_view.png", eye=eye, target=mid)
        n, l, fr, hide = fn(**change)
        C.build(s, n, l, fr, hide=hide)
        if views:
            s.view(name + "_change.png", eye=eye, target=mid)
