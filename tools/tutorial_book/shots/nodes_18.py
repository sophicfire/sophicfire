# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 18 (worked examples: skins and panels), from the author's own parametric course (course 3-2,
3-5, 3-9, 3-10, 7-3, 7-6; the product versions are data/node_examples/course_*.dnnodes)."""
from course_lib import SURFACE, SURFACE_LINKS, SURFACE_HIDE, SURFACE_FRAME, example, shrink

CHAPTER = "nodes-18"
EYE = [-38, -62, 52]
TARGET = [20, 15, 0]
LENS = 50
# The same direction from further off, for two surfaces side by side (the second moved 45 along X).
WIDE_TARGET = [42, 15, 0]
WIDE_EYE = [42 - 58 * 1.75, 15 - 77 * 1.75, 52 * 1.75]

HIDE = SURFACE_HIDE + ["surface"]


def counts(u, v, umax=40, vmax=40):
    return [{"name": "u_count", "kind": "slider", "set": {"Min": 1, "Max": umax, "Value": u}},
            {"name": "v_count", "kind": "slider", "set": {"Min": 1, "Max": vmax, "Value": v}}]


def grid_diagrid(s, views):
    """3-2: the members of a pattern on a surface, piped."""
    nodes = SURFACE + counts(10, 16) + [
        {"name": "members", "kind": "cells.structure", "set": {"Pattern": "diamond"}},
        {"name": "radius", "kind": "slider", "set": {"Min": 0.05, "Max": 1, "Value": 0.2}},
        {"name": "pipes", "kind": "sf.pipe", "set": {"Caps": 1}},
    ]
    links = SURFACE_LINKS + ["surface.Surface -> members.Surface", "u_count.Value -> members.U Count",
                             "v_count.Value -> members.V Count", "members.Lines -> pipes.Curve", "radius.Value -> pipes.Radius"]
    rows = [SURFACE_FRAME,
            ("Members", "杆件", "Pattern: quad, diamond, triangle, hexagon or staggered", "图案：quad、diamond、triangle、hexagon、staggered",
             ["u_count", "v_count", "members"]),
            ("Pipes", "圆管", "Every member a pipe, radius 0.2", "每根杆做成圆管，半径 0.2", ["radius", "pipes"])]
    example(s, views, "diagrid", nodes, links, rows, hide=HIDE + ["members"],
            variation={"members": {"Pattern": "quad"}, "v_count": {"Value": 12}})


# A dome-like stand-in for 3-5 (two arches summed): hexagons made flat together keep their shape on a surface curved the
# same way in both directions; on the wavy one they narrow into strips.
DOME = [dict(SURFACE[0], set={"X": "0;10;20;30;40", "Y": 0, "Z": "0;7;9;7;0"}),
        dict(SURFACE[1], set={"X": 0, "Y": "0;10;20;30", "Z": "0;5;5;0"})] + SURFACE[2:]


def diamond_hexagon(s, views):
    """3-5: diamond panels on one surface; hexagons on a copy, made flat together."""
    nodes = DOME + counts(10, 10) + [
        {"name": "diamonds", "kind": "panel.diamond", "set": {"Make": 1}},
        {"name": "aside", "kind": "xf.move", "set": {"Motion": "45,0,0"}},
        {"name": "hexagons", "kind": "panel.hexagon", "set": {"Make": 0}},
        {"name": "flat", "kind": "panel.planarize", "set": {"Fix Borders": True}},
    ]
    links = SURFACE_LINKS + ["surface.Surface -> diamonds.Surface", "u_count.Value -> diamonds.U Count",
                             "v_count.Value -> diamonds.V Count", "surface.Surface -> aside.Geometry",
                             "aside.Geometry -> hexagons.Surface", "u_count.Value -> hexagons.U Count",
                             "v_count.Value -> hexagons.V Count", "hexagons.Panels -> flat.Panels"]
    rows = [SURFACE_FRAME,
            ("Cells", "格数", "Cells along U and V, for both", "U、V 方向的格数，两种嵌板共用", ["u_count", "v_count"]),
            ("Diamonds", "菱形", "Make 1: each diamond a surface", "做成 1：每个菱形一张曲面", ["diamonds"]),
            ("Hexagons", "六边形", "On a copy 45 to the side: outlines (Make 0), then made flat together",
             "在挪开 45 的副本上：先出轮廓（做成 0），再一起压平", ["aside", "hexagons", "flat"])]
    example(s, views, "panels", nodes, links, rows, hide=HIDE + ["aside", "hexagons"],
            variation={"u_count": {"Value": 6}, "v_count": {"Value": 6}}, eye=WIDE_EYE, target=WIDE_TARGET)


def pyramids(s, views):
    """3-9: each diamond's middle lifted along the normal (more near an attractor), four triangles drawn to it."""
    nodes = SURFACE + counts(10, 10) + [
        {"name": "cells", "kind": "cells.corners", "set": {"Diamond": True}},
        {"name": "attractor", "kind": "point", "set": {"X": 12, "Y": 18, "Z": 8}},
        {"name": "near", "kind": "attractor.value", "set": {"Range": 30, "Min": 0, "Max": 1}},
        {"name": "tallest", "kind": "slider", "set": {"Min": 0, "Max": 6, "Value": 3}},
        {"name": "height", "kind": "math.multiply"},
        {"name": "up", "kind": "vec.amplitude"},
        {"name": "apex", "kind": "xf.move"},
        {"name": "face_1", "kind": "sf.four_point"},
        {"name": "face_2", "kind": "sf.four_point"},
        {"name": "face_3", "kind": "sf.four_point"},
        {"name": "face_4", "kind": "sf.four_point"},
    ]
    links = SURFACE_LINKS + ["surface.Surface -> cells.Surface", "u_count.Value -> cells.U Count", "v_count.Value -> cells.V Count",
                             "cells.Mid -> near.Point", "attractor.Point -> near.Attractors", "near.Value -> height.A",
                             "tallest.Value -> height.B", "cells.Normal -> up.Vector", "height.Result -> up.Length",
                             "cells.Mid -> apex.Geometry", "up.Vector -> apex.Motion",
                             "cells.A -> face_1.A", "cells.B -> face_1.B", "apex.Geometry -> face_1.C",
                             "cells.B -> face_2.A", "cells.C -> face_2.B", "apex.Geometry -> face_2.C",
                             "cells.C -> face_3.A", "cells.D -> face_3.B", "apex.Geometry -> face_3.C",
                             "cells.D -> face_4.A", "cells.A -> face_4.B", "apex.Geometry -> face_4.C"]
    rows = [SURFACE_FRAME,
            ("Cells", "菱形格", "Each diamond's corners A, B, C, D, its middle and normal", "每个菱形的角 A、B、C、D，中点和法向",
             ["u_count", "v_count", "cells"]),
            ("Apex", "顶点", "1 at the attractor, 0 from 30 away, times the tallest: the middle lifted that far along the normal",
             "吸引点处 1，30 以外 0，乘以最高值：中点沿法向抬起这么高",
             ["attractor", "near", "tallest", "height", "up", "apex"]),
            ("Pyramids", "棱锥", "Four triangles: AB, BC, CD, DA to the apex", "四个三角形：AB、BC、CD、DA 连到顶点",
             ["face_1", "face_2", "face_3", "face_4"])]
    example(s, views, "pyramids", nodes, links, rows, hide=HIDE + ["cells", "attractor", "near", "apex"], parts=[[0, 1], [2, 3]],
            variation={"attractor": {"X": 34, "Y": 6}, "near": {"Min": -0.3}})


def louvres(s, views):
    """3-10: half of each diamond made a panel and turned about its edge A-D."""
    nodes = SURFACE + counts(12, 24, 60, 80) + [
        {"name": "cells", "kind": "cells.corners", "set": {"Diamond": True}},
        {"name": "mid_ab", "kind": "vec.mid"},
        {"name": "mid_dc", "kind": "vec.mid"},
        {"name": "half", "kind": "sf.four_point"},
        {"name": "axis", "kind": "vec.2pt"},
        {"name": "angle", "kind": "slider", "set": {"Min": -90, "Max": 90, "Value": -55}},
        {"name": "louvre", "kind": "xf.rotate.axis"},
    ]
    links = SURFACE_LINKS + ["surface.Surface -> cells.Surface", "u_count.Value -> cells.U Count", "v_count.Value -> cells.V Count",
                             "cells.A -> mid_ab.A", "cells.B -> mid_ab.B", "cells.D -> mid_dc.A", "cells.C -> mid_dc.B",
                             "cells.A -> half.A", "mid_ab.Point -> half.B", "mid_dc.Point -> half.C", "cells.D -> half.D",
                             "cells.A -> axis.Start", "cells.D -> axis.End", "half.Surface -> louvre.Geometry",
                             "angle.Value -> louvre.Angle", "cells.A -> louvre.Center", "axis.Vector -> louvre.Axis"]
    rows = [SURFACE_FRAME,
            ("Cells", "菱形格", "Each diamond's corners A, B, C, D and its middle", "每个菱形的角 A、B、C、D 和中点",
             ["u_count", "v_count", "cells"]),
            ("Half", "半块", "A, the middle of AB, the middle of DC, D", "A、AB 中点、DC 中点、D", ["mid_ab", "mid_dc", "half"]),
            ("Turn", "转动", "Turned about the edge A-D, in degrees", "绕 A-D 边转动，单位是度", ["axis", "angle", "louvre"])]

    def by_attractor(s):
        s.build([{"name": "attractor", "kind": "point", "set": {"X": 8, "Y": 24, "Z": 0}},
                 {"name": "open", "kind": "attractor.value", "set": {"Range": 30, "Min": 0, "Max": -85}}],
                ["cells.Mid -> open.Point", "attractor.Point -> open.Attractors", "open.Value -> louvre.Angle"], clear=False)
        s.mcp("preview", ids=["attractor", "open"], on=False)
        s.graph("louvres_attractor.png", ids=["cells", "angle", "attractor", "open", "louvre", "axis", "half"])
    example(s, views, "louvres", nodes, links, rows, hide=HIDE + ["cells", "half", "mid_ab", "mid_dc"], variation=by_attractor,
            parts=[[0, 1], [2, 3]])


def flat_quads(s, views):
    """7-3: each quad made flat (C dropped into the plane of A, B, D), then C slid toward B by an attractor wave."""
    nodes = SURFACE + counts(10, 12) + [
        {"name": "cells", "kind": "cells.corners"},
        {"name": "plane", "kind": "pl.3pt"},
        {"name": "c_flat", "kind": "xform.project"},
        {"name": "attractor", "kind": "point", "set": {"X": 14, "Y": 12, "Z": 0}},
        {"name": "wavelength", "kind": "slider", "set": {"Min": 1, "Max": 20, "Value": 8}},
        {"name": "wave", "kind": "attractor.value", "set": {"Range": 40, "Min": 0.5, "Max": 1}},
        {"name": "c_in", "kind": "xf.scale"},
        {"name": "panel", "kind": "sf.four_point"},
    ]
    links = SURFACE_LINKS + ["surface.Surface -> cells.Surface", "u_count.Value -> cells.U Count", "v_count.Value -> cells.V Count",
                             "cells.A -> plane.A", "cells.B -> plane.B", "cells.D -> plane.C", "cells.C -> c_flat.Geometry",
                             "plane.Plane -> c_flat.Plane", "cells.Mid -> wave.Point", "attractor.Point -> wave.Attractors",
                             "wavelength.Value -> wave.Wave", "c_flat.Geometry -> c_in.Geometry", "cells.B -> c_in.Center",
                             "wave.Value -> c_in.Factor", "cells.A -> panel.A", "cells.B -> panel.B", "c_in.Geometry -> panel.C",
                             "cells.D -> panel.D"]
    rows = [SURFACE_FRAME,
            ("Cells", "四边格", "Each quad's corners A, B, C, D", "每格的四个角 A、B、C、D", ["u_count", "v_count", "cells"]),
            ("Flat", "压平", "C dropped into the plane through A, B and D", "把 C 投到过 A、B、D 的平面上", ["plane", "c_flat"]),
            ("Wave", "波", "Ripples 8 apart, 1 to 0.5: C slides toward B", "间距 8 的波纹，1 到 0.5：C 向 B 滑", ["attractor", "wavelength", "wave", "c_in"]),
            ("Panels", "嵌板", "A flat four-point panel", "平的四点嵌板", ["panel"])]
    example(s, views, "flat_quads", nodes, links, rows, hide=HIDE + ["cells", "c_flat", "c_in", "attractor", "wave"], parts=[[0, 1, 2], [3, 4]],
            variation={"wavelength": {"Value": 14}, "wave": {"Min": 0.2}, "attractor": {"X": 36, "Y": 4}})


def round_holes(s, views):
    """7-6: flat panels (each cell's outline dropped into the plane through A, B, D) with a round hole sized by an attractor."""
    nodes = SURFACE + counts(10, 12) + [
        {"name": "cells", "kind": "cells.corners"},
        {"name": "plane", "kind": "pl.3pt"},
        {"name": "outline", "kind": "xform.project"},
        {"name": "centre", "kind": "xform.project"},
        {"name": "hole_plane", "kind": "pl.3pt"},
        {"name": "attractor", "kind": "point", "set": {"X": 30, "Y": 20, "Z": 0}},
        {"name": "size", "kind": "attractor.value", "set": {"Range": 30, "Min": 0.25, "Max": 1.1}},
        {"name": "hole", "kind": "crv.circle"},
        {"name": "pair", "kind": "tree.merge"},
        {"name": "panel", "kind": "sf.boundary"},
    ]
    links = SURFACE_LINKS + ["surface.Surface -> cells.Surface", "u_count.Value -> cells.U Count", "v_count.Value -> cells.V Count",
                             "cells.A -> plane.A", "cells.B -> plane.B", "cells.D -> plane.C",
                             "cells.Cells -> outline.Geometry", "plane.Plane -> outline.Plane",
                             "cells.Mid -> centre.Geometry", "plane.Plane -> centre.Plane",
                             "centre.Geometry -> hole_plane.A", "cells.B -> hole_plane.B", "cells.D -> hole_plane.C",
                             "cells.Mid -> size.Point", "attractor.Point -> size.Attractors",
                             "hole_plane.Plane -> hole.Plane", "size.Value -> hole.Radius",
                             "outline.Geometry -> pair.A [graft]", "hole.Circle -> pair.B [graft]", "pair.Tree -> panel.Curves"]
    rows = [SURFACE_FRAME,
            ("Cells", "四边格", "Corners, middle and outline of each quad", "每格的角、中点和轮廓", ["u_count", "v_count", "cells"]),
            ("Flat", "压平", "The outline and the middle dropped into the plane through A, B, D", "轮廓和中点投到过 A、B、D 的平面上",
             ["plane", "outline", "centre", "hole_plane"]),
            ("Hole", "圆孔", "Radius 1.1 near the attractor, 0.25 from 30 away", "吸引点附近半径 1.1，30 以外 0.25",
             ["attractor", "size", "hole"]),
            ("Panels", "嵌板", "Each outline with its hole, one branch each, filled", "每个轮廓带上它的孔，各占一支，填成面",
             ["pair", "panel"])]
    example(s, views, "holes", nodes, links, rows, hide=HIDE + ["cells", "outline", "centre", "hole", "attractor", "size"], parts=[[0, 1, 2], [3, 4]],
            variation={"size": {"Min": 1.1, "Max": 0.25}})


def shoot(s, views):
    grid_diagrid(s, views)
    diamond_hexagon(s, views)
    pyramids(s, views)
    louvres(s, views)
    flat_quads(s, views)
    round_holes(s, views)
    shrink(s)
