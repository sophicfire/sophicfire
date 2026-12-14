# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 22 (fabrication: ribs and unfolding), from the author's course graphs
data/node_examples/course_8_*.dnnodes and course_9_*.dnnodes, tidied (see nodes_course.py)."""
import nodes_course as C

CHAPTER = "nodes-22"
EYE = [-48, -84, 58]   # the chapter's camera: this offset from each example's middle, lens 50 (a layout further away)
TARGET = [0, 0, 0]
LENS = 50

FORM = (["levels", "level_planes", "ellipses", "skin", "shape"],
        ("Form", "A capped loft through three ellipses stands in for your solid"),
        ("形体", "穿过三个椭圆的放样、加盖：代替你自己的实体"))
FORM_HIDE = ["levels", "level_planes", "ellipses", "skin", "shape"]


def guides(count_a=14, count_b=6):
    n, l = C.example("course_8_01_egg_crate_guides")
    # one cut for both families: the two lists of frames merged into one list of planes
    n, l = C.tidy(n, l, drop=("ribs_b_cut", "ribs_b_face", "ribs_b_half", "ribs_b"),
                  rename={"ribs_a_cut": "sections", "ribs_a_face": "faces", "ribs_a_half": "half", "ribs_a": "ribs"},
                  values={"count_a": {"Min": 1, "Max": 40, "Value": count_a}, "count_b": {"Min": 1, "Max": 40, "Value": count_b},
                          "thickness": {"Min": 0.1, "Max": 3, "Value": 0.5}},
                  add=[{"name": "planes", "kind": "tree.merge"}],
                  links_drop=("frames_a.Frames -> sections.Plane",),
                  links_add=("frames_a.Frames -> planes.A", "frames_b.Frames -> planes.B", "planes.Tree -> sections.Plane"))
    fr = [FORM,
          (["guide_a_pts", "guide_a", "guide_b_pts", "guide_b", "count_a", "count_b", "frames_a", "frames_b", "planes"],
           ("Guides", "Two curves across the form; planes square to them at equal steps, both sets in one list"),
           ("导线", "两条横穿形体的曲线；沿它们等距取垂直的平面，两组并成一个列表")),
          (["sections", "faces", "thickness", "half", "ribs"],
           ("Ribs", "Each plane cuts a section; the section filled flat and thickened half the thickness to each side"),
           ("肋板", "每个平面切出一个截面；截面填成平面，两侧各加厚一半"))]
    return n, l, fr, FORM_HIDE + ["guide_a_pts", "guide_b_pts", "frames_a", "frames_b", "planes", "sections", "faces"]


def radial(spokes=20):
    n, l = C.example("course_8_04_radial_egg_crate")
    n, l = C.tidy(n, l, drop=("ribs_b_cut", "ribs_b_face", "ribs_b_half", "ribs_b"),
                  rename={"ribs_a_cut": "sections", "ribs_a_face": "faces", "ribs_a_half": "half", "ribs_a": "ribs"},
                  values={"spokes": {"Min": 3, "Max": 60, "Value": spokes}, "thickness": {"Min": 0.1, "Max": 3, "Value": 0.5}},
                  add=[{"name": "planes", "kind": "tree.merge"}],
                  links_drop=("spoke_planes.Geometry -> sections.Plane",),
                  links_add=("spoke_planes.Geometry -> planes.A", "ring_planes.Plane -> planes.B", "planes.Tree -> sections.Plane"))
    fr = [FORM,
          (["spokes", "axis_at", "spoke_angles", "half_turn", "base_plane", "spoke_planes", "levels_n", "level_z", "ring_pts",
            "ring_planes", "planes"],
           ("Planes", "A vertical plane turned about the axis 20 times over half a turn; 6 level planes for the rings"),
           ("平面", "一个竖直平面绕轴转半圈、分 20 次；另有 6 个水平面做环")),
          (["sections", "faces", "thickness", "half", "ribs"],
           ("Ribs", "As before: cut, fill, thicken"), ("肋板", "同上：切、填、加厚"))]
    return n, l, fr, FORM_HIDE + ["axis_at", "base_plane", "spoke_planes", "ring_pts", "ring_planes", "planes", "sections", "faces"]


def notches(width=0.6):
    n, l = C.example("course_8_07_egg_crate_notches")
    # the slotted outlines filled, so the slots show as gaps
    n, l = C.tidy(n, l, values={"thickness": {"Min": 0.1, "Max": 3, "Value": width}, "count_a": {"Value": 5},
                                "count_b": {"Value": 3}},
                  add=[{"name": "both", "kind": "tree.merge"}, {"name": "parts", "kind": "sf.boundary"}],
                  links_add=("slotted.Regions -> both.A [flatten]", "slotted.Others -> both.B [flatten]", "both.Tree -> parts.Curves [graft]"))
    fr = [FORM,
          (["guide_a_pts", "guide_a", "guide_b_pts", "guide_b", "count_a", "count_b", "frames_a", "frames_b", "cut_a", "cut_b"],
           ("Sections", "Two families of sections along two guide curves, kept apart"),
           ("截面", "沿两条导线切出的两组截面，分开放")),
          (["thickness", "slotted", "both", "parts"],
           ("Slots", "Region Slits cuts a slot, the board's thickness wide, into both ribs wherever two cross; the outlines filled"),
           ("插槽", "区域开槽：两块肋板相交处各开一条槽，宽度等于板厚；轮廓再填成面"))]
    return n, l, fr, FORM_HIDE + ["guide_a", "guide_b", "guide_a_pts", "guide_b_pts", "frames_a", "frames_b", "cut_a", "cut_b",
                                  "slotted", "both"]


def layout(sheet=120):
    n, l = C.example("course_8_08_egg_crate_unfold")
    n, l = C.tidy(n, l, values={"sheet": {"Min": 20, "Max": 300, "Value": sheet}, "gap": {"Min": 0, "Max": 5, "Value": 1}})
    fr = [FORM,
          (["guide_a_pts", "guide_a", "guide_b_pts", "guide_b", "count_a", "count_b", "frames_a", "frames_b", "cut_a", "cut_b"],
           ("Sections", "Two families of sections, as before"), ("截面", "两组截面，同上")),
          (["thickness", "slotted"], ("Slots", "Slots where they cross"), ("插槽", "相交处开槽")),
          (["both", "gap", "sheet", "laid_out"],
           ("Lay out", "Every slotted rib laid flat in rows no wider than the sheet, numbered"),
           ("排板", "每块开好槽的肋板平放，按行排，不超过板宽，并编号"))]
    return n, l, fr, FORM_HIDE + ["guide_a", "guide_b", "guide_a_pts", "guide_b_pts", "frames_a", "frames_b", "cut_a", "cut_b",
                                  "slotted", "both"]


def folded(height=1.5, unfold=False, sheet=60):
    n, l = C.example("course_9_02_folded_unfold_labels" if unfold else "course_9_01_folded_triangles")
    vals = {"height": {"Min": 0, "Max": 6, "Value": height}}
    if unfold:  # a smaller patch, 4 x 6 cells (48 units), so the numbers can be read
        vals["u_count"] = {"Value": 4}
        vals["v_count"] = {"Value": 6}
        vals["sheet"] = {"Min": 20, "Max": 300, "Value": sheet}
        vals["gap"] = {"Min": 0, "Max": 5, "Value": 0.5}
    n, l = C.tidy(n, l, values=vals)
    fr = [(["wave_x", "wave_y", "curve_x", "curve_y", "surface"],
           ("Surface", "A wavy curve swept along another stands in for your surface"),
           ("曲面", "一条波浪曲线沿另一条扫过：代替你自己的曲面")),
          (["u_count", "v_count", "cells", "v0", "v1", "v2", "tri_mid"],
           ("Triangles", "The surface's 12 x 20 cells, each split into two triangles: corner lists v0, v1, v2"),
           ("三角形", "曲面的 12 × 20 个格子，每格分成两个三角形：角点列表 v0、v1、v2")),
          (["attractor", "frequency", "wave", "height", "lift", "up", "base_mid", "raised", "pull", "ridge",
            "side_a", "side_b", "flap", "side_a_out", "side_b_out", "flap_a_pt", "flap_b_pt"],
           ("Fold", "A ridge point over each triangle, raised by an attractor wave; two flap points set out from its sides"),
           ("折", "每个三角形上一个脊点，按吸引点波浪抬高；两侧各外移一个翻边点")),
          (["face_a", "face_b", "flap_a", "flap_b", "unit_faces", "unit", "colours", "coloured"],
           ("Panels", "Two faces to the ridge and two flaps, joined into one folded unit, coloured by the wave"),
           ("板", "两个面到脊、两块翻边，合成一个折板单元，按波浪上色"))]
    hide = ["wave_x", "wave_y", "curve_x", "curve_y", "surface", "cells", "v0", "v1", "v2", "tri_mid", "attractor", "base_mid",
            "wave", "raised", "ridge", "side_a", "side_b", "side_a_out", "side_b_out", "flap_a_pt", "flap_b_pt", "face_a", "face_b",
            "flap_a", "flap_b", "unit"]
    if unfold:
        fr.append((["flat", "gap", "sheet", "laid_out"],
                   ("Unfold", "Each unit unrolled flat, then laid out in rows on the sheet, numbered U1, U2 ..."),
                   ("展开", "每个单元展开成平面，按行排到板上，编号 U1、U2……")))
        hide += ["flat", "coloured", "unit_faces"]
    return n, l, fr, hide


# (name, builder, the change shown as the variation, the middle the camera looks at, and the camera: "chapter" and how far
# (1: the chapter's offset), or "plan" and a height: the cutting sheets are drawn from above, as a cutting plan is;
# last, the middle of the variation where its sheet is another size)
EXAMPLES = [
    ("guides", guides, dict(count_a=20, count_b=9), [0, 0, 10], "chapter", 1),
    ("radial", radial, dict(spokes=10), [0, 0, 10], "chapter", 1),
    ("notches", notches, dict(width=2), [0, 0, 8], "chapter", 0.8),
    ("layout", layout, dict(sheet=180), [50, 60, 0], "plan", 430, [90, 45, 0]),
    ("folded", folded, dict(height=4), [20, 15, 0], "chapter", 1),
    ("unfold", lambda **k: folded(unfold=True, **k), dict(sheet=90), [30, 28, 0], "plan", 200, [45, 20, 0]),
]


def shoot(s, views, only=None):
    for name, fn, change, mid, cam, far, *mid2 in EXAMPLES:
        if only and name not in only:
            continue
        def at(m):
            return dict(eye=[v + far * e for v, e in zip(m, EYE)] if cam == "chapter" else [m[0], m[1] - 0.12 * far, far], target=m)
        n, l, fr, hide = fn()
        C.build(s, n, l, fr, hide=hide)
        s.graph(name + ".png")
        if views:
            s.view(name + "_view.png", **at(mid))
        n, l, fr, hide = fn(**change)
        C.build(s, n, l, fr, hide=hide)
        if views:
            s.view(name + "_change.png", **at(mid2[0] if mid2 else mid))
