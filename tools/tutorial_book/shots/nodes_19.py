# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 19 (worked examples: towers and space structures), from the author's own parametric course (course
3-11, 3-3, 4-8; the product versions are data/node_examples/course_*.dnnodes)."""
from course_lib import SURFACE, SURFACE_LINKS, SURFACE_HIDE, SURFACE_FRAME, example, shrink

CHAPTER = "nodes-19"
# One direction for the chapter (from the south-west, above); each example its own distance.
DIRECTION = (-0.55, -0.72, 0.42)
LENS = 50


def cam(target, dist):
    return [target[0] + DIRECTION[0] * dist, target[1] + DIRECTION[1] * dist, target[2] + DIRECTION[2] * dist], target


TARGET = [42, 15, 0]
EYE = cam(TARGET, 178)[0]
TOWER_EYE, TOWER_TARGET = cam([0, 0, 38], 205)
TIES_EYE, TIES_TARGET = cam([15, 10, 2], 85)

HIDE = SURFACE_HIDE + ["surface"]


def tower(s, views):
    """3-11: floor plans turned as they rise, lofted; a diagrid on the skin, a slab on every floor, openings by a wave."""
    nodes = [
        {"name": "floors", "kind": "slider", "set": {"Min": 2, "Max": 60, "Value": 26}},
        {"name": "floor_height", "kind": "slider", "set": {"Min": 2, "Max": 6, "Value": 3}},
        {"name": "top_z", "kind": "math.multiply"},
        {"name": "levels_z", "kind": "list.range", "set": {"Start": 0}},
        {"name": "level_pts", "kind": "point", "set": {"X": 0, "Y": 0}},
        {"name": "level_planes", "kind": "vec.plane.xy"},
        {"name": "width", "kind": "slider", "set": {"Min": 2, "Max": 40, "Value": 12}},
        {"name": "depth", "kind": "slider", "set": {"Min": 2, "Max": 40, "Value": 8}},
        {"name": "plan", "kind": "curve.ellipse"},
        {"name": "twist", "kind": "slider", "set": {"Min": -3, "Max": 3, "Value": 1.1}},
        {"name": "turns", "kind": "list.range", "set": {"Start": 0}},
        {"name": "turned", "kind": "xf.rotate", "set": {"Radians": True}},
        {"name": "skin", "kind": "sf.loft"},
        {"name": "diag_u", "kind": "slider", "set": {"Min": 1, "Max": 60, "Value": 12}},
        {"name": "diag_v", "kind": "slider", "set": {"Min": 1, "Max": 60, "Value": 13}},
        {"name": "diagrid", "kind": "struct.diagrid"},
        {"name": "member", "kind": "slider", "set": {"Min": 0.05, "Max": 1, "Value": 0.15}},
        {"name": "members", "kind": "sf.pipe", "set": {"Caps": 1}},
        {"name": "slab_in", "kind": "slider", "set": {"Min": 0, "Max": 3, "Value": 0.5}},
        {"name": "slab_edge", "kind": "crv.offset"},
        {"name": "slab_face", "kind": "sf.boundary"},
        {"name": "slabs", "kind": "sf.extrude", "set": {"Direction": "0,0,0.3"}},
        {"name": "cells", "kind": "cells.corners", "set": {"Diamond": True, "U Count": 24, "V Count": 26}},
        {"name": "attractor", "kind": "point", "set": {"X": 14, "Y": -10, "Z": 30}},
        {"name": "wave", "kind": "attractor.value", "set": {"Range": 80, "Min": 0.05, "Max": 0.4, "Wave": 12}},
        {"name": "cell_size", "kind": "vec.distance"},
        {"name": "hole_r", "kind": "math.multiply"},
        {"name": "hole_plane", "kind": "vec.plane.normal"},
        {"name": "openings", "kind": "crv.circle"},
    ]
    links = ["floors.Value -> top_z.A", "floor_height.Value -> top_z.B", "top_z.Result -> levels_z.End",
             "floors.Value -> levels_z.Count", "levels_z.Range -> level_pts.Z", "level_pts.Point -> level_planes.Origin",
             "level_planes.Plane -> plan.Plane", "width.Value -> plan.Radius 1", "depth.Value -> plan.Radius 2",
             "twist.Value -> turns.End", "floors.Value -> turns.Count", "plan.Ellipse -> turned.Geometry",
             "turns.Range -> turned.Angle", "level_planes.Plane -> turned.Plane", "turned.Geometry -> skin.Curves",
             "skin.Surface -> diagrid.Surface", "diag_u.Value -> diagrid.U Count", "diag_v.Value -> diagrid.V Count",
             "diagrid.Diagonals -> members.Curve", "member.Value -> members.Radius",
             "turned.Geometry -> slab_edge.Curve", "slab_in.Value -> slab_edge.Distance", "level_planes.Plane -> slab_edge.Plane",
             "slab_edge.Curves -> slab_face.Curves [graft]", "slab_face.Surfaces -> slabs.Base",
             "skin.Surface -> cells.Surface", "cells.Mid -> wave.Point", "attractor.Point -> wave.Attractors",
             "cells.A -> cell_size.A", "cells.C -> cell_size.B", "cell_size.Distance -> hole_r.A", "wave.Value -> hole_r.B",
             "cells.Mid -> hole_plane.Origin", "cells.Normal -> hole_plane.Normal", "hole_plane.Plane -> openings.Plane",
             "hole_r.Result -> openings.Radius"]
    rows = [("Floors", "楼层", "A plane at every floor: 26 floors, 3 apart", "每层一个平面：26 层，层高 3",
             ["floors", "floor_height", "top_z", "levels_z", "level_pts", "level_planes"]),
            ("Plans", "平面", "An ellipse on each plane, turned more the higher it is (1.1 radians at the top)",
             "每个平面上一个椭圆，越高转得越多（顶层 1.1 弧度）", ["width", "depth", "plan", "twist", "turns", "turned"]),
            ("Skin", "表皮", "The plans lofted", "各层平面放样", ["skin"]),
            ("Diagrid", "斜交网格", "Diagonal members on the skin, piped", "表皮上的斜杆，做成圆管",
             ["diag_u", "diag_v", "diagrid", "member", "members"]),
            ("Slabs", "楼板", "Each plan offset 0.5 inward, filled, 0.3 thick", "每层轮廓向内偏 0.5，填面，厚 0.3",
             ["slab_in", "slab_edge", "slab_face", "slabs"]),
            ("Openings", "开洞", "A circle in each diamond of the skin; its size from an attractor wave",
             "表皮每个菱形格里一个圆；大小由吸引点的波决定",
             ["cells", "attractor", "wave", "cell_size", "hole_r", "hole_plane", "openings"])]
    example(s, views, "tower", nodes, links, rows, small=[],
            hide=["level_pts", "level_planes", "plan", "turned", "skin", "diagrid", "slab_edge", "slab_face", "cells", "attractor",
                  "wave"],
            parts=[[0, 1, 2], [3, 4], [5]], variation={"twist": {"Value": 2.6}, "depth": {"Value": 5}},
            eye=TOWER_EYE, target=TOWER_TARGET)


def truss(s, views):
    """3-3: a hexagonal structure on one surface, a two-layer space truss on a copy beside it."""
    nodes = SURFACE + [
        {"name": "u_count", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 10}},
        {"name": "v_count", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 16}},
        {"name": "hexagons", "kind": "cells.structure", "set": {"Pattern": "hexagon"}},
        {"name": "hex_pipes", "kind": "sf.pipe", "set": {"Caps": 1, "Radius": 0.2}},
        {"name": "aside", "kind": "xf.move", "set": {"Motion": "45,0,0"}},
        {"name": "truss_u", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 6}},
        {"name": "truss_v", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 10}},
        {"name": "depth", "kind": "slider", "set": {"Min": -5, "Max": 5, "Value": 2}},
        {"name": "truss", "kind": "struct.spacetruss"},
        {"name": "chords", "kind": "sf.pipe", "set": {"Caps": 1, "Radius": 0.2}},
        {"name": "chords_2", "kind": "sf.pipe", "set": {"Caps": 1, "Radius": 0.2}},
        {"name": "web", "kind": "sf.pipe", "set": {"Caps": 1, "Radius": 0.1}},
    ]
    links = SURFACE_LINKS + ["surface.Surface -> hexagons.Surface", "u_count.Value -> hexagons.U Count",
                             "v_count.Value -> hexagons.V Count", "hexagons.Lines -> hex_pipes.Curve",
                             "surface.Surface -> aside.Geometry", "aside.Geometry -> truss.Surface", "truss_u.Value -> truss.U Count",
                             "truss_v.Value -> truss.V Count", "depth.Value -> truss.Depth", "truss.Top -> chords.Curve",
                             "truss.Bottom -> chords_2.Curve", "truss.Web -> web.Curve"]
    rows = [SURFACE_FRAME,
            ("Hexagons", "六边形", "Pattern hexagon, 10 x 16, piped 0.2", "hexagon 图案，10 × 16，圆管 0.2",
             ["u_count", "v_count", "hexagons", "hex_pipes"]),
            ("Space truss", "空间桁架", "On a copy 45 to the side: two layers 2 apart, chords 0.2, web 0.1",
             "在挪开 45 的副本上：两层相距 2，弦杆 0.2，腹杆 0.1",
             ["aside", "truss_u", "truss_v", "depth", "truss", "chords", "chords_2", "web"])]
    example(s, views, "truss", nodes, links, rows, hide=HIDE + ["hexagons", "aside", "truss"],
            variation={"depth": {"Value": 4}, "truss_u": {"Value": 4}, "truss_v": {"Value": 7}, "u_count": {"Value": 6},
                       "v_count": {"Value": 10}})


def ties(s, views):
    """4-8: a diagrid on one surface; random cells drawn on a second surface above by their U, V, each panel corner tied
    to the nearest diagrid node."""
    nodes = SURFACE + [
        {"name": "lifted", "kind": "xf.move", "set": {"Motion": "0,0,3"}},
        {"name": "u_count", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 12}},
        {"name": "v_count", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 20}},
        {"name": "diagrid", "kind": "struct.diagrid"},
        {"name": "members", "kind": "sf.pipe", "set": {"Radius": 0.2}},
        {"name": "unit_at", "kind": "point", "set": {"X": 0.5, "Y": 0.5, "Z": 0}},
        {"name": "unit", "kind": "curve.rect", "set": {"X Size": 1, "Y Size": 1}},
        {"name": "count", "kind": "slider", "set": {"Min": 1, "Max": 200, "Value": 60}},
        {"name": "scatter", "kind": "pop.2d", "set": {"Seed": 1}},
        {"name": "cells_2d", "kind": "mesh.voronoi"},
        {"name": "corners", "kind": "curve.cpoints"},
        {"name": "uv", "kind": "vec.deconstruct"},
        {"name": "on_panel", "kind": "srf.eval"},
        {"name": "edge", "kind": "crv.polyline"},
        {"name": "soft", "kind": "curve.nurbs", "set": {"Degree": 3}},
        {"name": "both", "kind": "tree.merge"},
        {"name": "panel", "kind": "sf.loft"},
        {"name": "nearest", "kind": "vec.closest"},
        {"name": "tie_lines", "kind": "crv.line"},
        {"name": "tie_pipes", "kind": "sf.pipe", "set": {"Radius": 0.08}},
    ]
    links = SURFACE_LINKS + ["surface.Surface -> lifted.Geometry",
                             "surface.Surface -> diagrid.Surface", "u_count.Value -> diagrid.U Count",
                             "v_count.Value -> diagrid.V Count", "diagrid.Diagonals -> members.Curve",
                             "unit_at.Point -> unit.Plane", "unit.Rectangle -> scatter.Region", "count.Value -> scatter.Count",
                             "scatter.Population -> cells_2d.Points", "unit.Rectangle -> cells_2d.Boundary",
                             "cells_2d.Cells -> corners.Curve", "corners.Points -> uv.Point",
                             "lifted.Geometry -> on_panel.Surface", "uv.X -> on_panel.U", "uv.Y -> on_panel.V",
                             "on_panel.Point -> edge.Points", "on_panel.Point -> soft.Points", "edge.Polyline -> both.A",
                             "soft.Curve -> both.B", "both.Tree -> panel.Curves",
                             "on_panel.Point -> nearest.Point", "diagrid.Nodes -> nearest.Points",
                             "on_panel.Point -> tie_lines.Start", "nearest.Point -> tie_lines.End", "tie_lines.Line -> tie_pipes.Curve"]
    rows = [SURFACE_FRAME,
            ("Diagrid", "斜交网格", "12 x 20 diagonals, piped; its nodes are used below",
             "12 × 20 的斜杆，做成圆管；节点下面要用", ["u_count", "v_count", "diagrid", "members"]),
            ("Cells in U, V", "U、V 里的格子", "Voronoi cells of 60 random points in the unit square: their corners are U, V values",
             "单位正方形里 60 个随机点的泰森格：角点就是 U、V 值",
             ["unit_at", "unit", "count", "scatter", "cells_2d", "corners", "uv"]),
            ("Panels", "嵌板", "The corners found on the surface 3 above; a straight and a smooth outline lofted",
             "在抬高 3 的曲面上找到这些角点；直边轮廓和光滑轮廓放样",
             ["lifted", "on_panel", "edge", "soft", "both", "panel"]),
            ("Ties", "拉杆", "Each panel corner to the nearest diagrid node, piped 0.08", "每个嵌板角点连到最近的网格节点，圆管 0.08",
             ["nearest", "tie_lines", "tie_pipes"])]
    example(s, views, "ties", nodes, links, rows,
            hide=HIDE + ["lifted", "diagrid", "unit_at", "unit", "scatter", "cells_2d", "on_panel", "edge", "soft", "nearest",
                         "tie_lines", "corners", "uv"],
            parts=[[0, 1, 2], [3, 4]], variation={"scatter": {"Seed": 7}, "count": {"Value": 30}},
            eye=TIES_EYE, target=TIES_TARGET)


def shoot(s, views):
    tower(s, views)
    truss(s, views)
    ties(s, views)
    shrink(s)
