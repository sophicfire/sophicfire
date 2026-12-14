# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 20 (worked examples: meshes and subdivision), from the author's own parametric course (course 5-1,
5-7, 5-10, wd-2; the product versions are data/node_examples/course_*.dnnodes)."""
from course_lib import example, shrink

CHAPTER = "nodes-20"
DIRECTION = (-0.55, -0.72, 0.42)
LENS = 50


def cam(target, dist):
    return [target[0] + DIRECTION[0] * dist, target[1] + DIRECTION[1] * dist, target[2] + DIRECTION[2] * dist], target


TARGET = [0, 0, 4]
EYE = cam(TARGET, 95)[0]
ROW_EYE, ROW_TARGET = cam([18, 0, 5], 88)
CANOPY_EYE, CANOPY_TARGET = cam([0, 0, 3], 100)

BOX = [{"name": "box", "kind": "mesh.box", "set": {"X": 40, "Y": 30, "Z": 12, "X Count": 3, "Y Count": 2, "Z Count": 1,
                                                   "Plane": "-20,-15,0"}}]


def levels(s, views):
    """5-1: one pyramid smoothed by quad subdivision, levels 0 to 3 side by side."""
    nodes = [
        {"name": "pyramid", "kind": "mesh.pyramid", "set": {"Radius": 5, "Height": 10, "Sides": 6}},
        {"name": "places", "kind": "point", "set": {"X": "0;12;24;36", "Y": 0, "Z": 0}},
        {"name": "placed", "kind": "xf.move"},
        {"name": "smooth", "kind": "mesh.catmull_clark", "set": {"Level": "0;1;2;3"}},
    ]
    links = ["pyramid.Mesh -> placed.Geometry", "places.Point -> placed.Motion", "placed.Geometry -> smooth.Mesh"]
    rows = [("Pyramid", "棱锥", "Six sides, radius 5, 10 high, in one node", "六边，半径 5，高 10，一个节点", ["pyramid"]),
            ("Four copies", "四份", "Moved 12 apart", "间隔 12 排开", ["places", "placed"]),
            ("Subdivision", "细分", "Levels 0, 1, 2, 3: one per copy", "级数 0、1、2、3：每份一个", ["smooth"])]
    example(s, views, "levels", nodes, links, rows, small=[], hide=["pyramid", "places", "placed"],
            variation={"smooth": {"Crease Angle": 60}}, eye=ROW_EYE, target=ROW_TARGET)


def frame(s, views):
    """5-7: a box cage smoothed (quads, 3 levels), every face opened to a frame, thickened."""
    nodes = BOX + [
        {"name": "level", "kind": "slider", "set": {"Min": 0, "Max": 4, "Value": 3}},
        {"name": "smooth", "kind": "mesh.catmull_clark"},
        {"name": "opening", "kind": "slider", "set": {"Min": 0.05, "Max": 0.45, "Value": 0.2}},
        {"name": "window", "kind": "mesh.frame", "set": {"By Ratio": True, "Joints": "Node"}},
        {"name": "thickness", "kind": "slider", "set": {"Min": 0.05, "Max": 2, "Value": 0.3}},
        {"name": "thick", "kind": "mesh.thicken"},
    ]
    links = ["box.Mesh -> smooth.Mesh", "level.Value -> smooth.Level", "smooth.Mesh -> window.Mesh",
             "opening.Value -> window.Width", "window.Mesh -> thick.Mesh", "thickness.Value -> thick.Distance"]
    rows = [("Cage", "笼子", "A box 40 x 30 x 12, 3 x 2 x 1 faces", "40 × 30 × 12 的盒子，3 × 2 × 1 个面", ["box"]),
            ("Smooth", "光顺", "Quad subdivision, 3 levels", "四边形细分 3 级", ["level", "smooth"]),
            ("Frames", "开框", "Each face opened, a frame 0.2 of the face; Joints Node", "每个面开洞，框宽占面的 0.2；接头 Node",
             ["opening", "window"]),
            ("Thickness", "加厚", "0.3 thick", "厚 0.3", ["thickness", "thick"])]
    example(s, views, "frame", nodes, links, rows, small=[], hide=["box", "smooth", "window"],
            variation={"level": {"Value": 2}, "opening": {"Value": 0.32}})


def spikes(s, views):
    """5-10: a smooth triangle mesh with a spike on every face, its height from an attractor wave."""
    nodes = BOX + [
        {"name": "level", "kind": "slider", "set": {"Min": 0, "Max": 4, "Value": 3}},
        {"name": "smooth", "kind": "mesh.loop"},
        {"name": "faces", "kind": "mesh.face_props"},
        {"name": "attractor", "kind": "point", "set": {"X": 12, "Y": 21, "Z": 6}},
        {"name": "wavelength", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 9}},
        {"name": "wave", "kind": "attractor.value", "set": {"Range": 60, "Min": -1, "Max": 4}},
        {"name": "spikes", "kind": "mesh.stellate"},
    ]
    links = ["box.Mesh -> smooth.Mesh", "level.Value -> smooth.Level", "smooth.Mesh -> faces.Mesh",
             "faces.Centres -> wave.Point", "attractor.Point -> wave.Attractors", "wavelength.Value -> wave.Wave",
             "smooth.Mesh -> spikes.Mesh", "wave.Value -> spikes.Heights"]
    rows = [("Cage", "笼子", "The same box", "同一个盒子", ["box"]),
            ("Smooth", "光顺", "Triangle subdivision, 3 levels", "三角形细分 3 级", ["level", "smooth"]),
            ("Wave", "波", "At each face's centre: ripples 9 apart, from 4 at the attractor to -1",
             "每个面的中心：间距 9 的波纹，吸引点处 4，往外到 -1", ["faces", "attractor", "wavelength", "wave"]),
            ("Spikes", "尖刺", "A pyramid on every face, one height each", "每个面上一个棱锥，各有各的高", ["spikes"])]
    example(s, views, "spikes", nodes, links, rows, small=[], hide=["box", "smooth", "faces", "attractor", "wave"],
            variation={"wavelength": {"Value": 20}, "attractor": {"X": -20, "Y": -15, "Z": 12}})


def canopy(s, views):
    """wd-2: random circles merged into a plan, raised and meshed, inflated by physics with the edge held; the roof framed
    and smoothed; columns from every other point of the edge."""
    nodes = [
        {"name": "plan_box", "kind": "curve.rect", "set": {"X Size": 20, "Y Size": 40}},
        {"name": "count", "kind": "slider", "set": {"Min": 1, "Max": 60, "Value": 20}},
        {"name": "spots", "kind": "pop.2d", "set": {"Seed": 1}},
        {"name": "radii", "kind": "math.random", "set": {"Seed": 2, "Start": 3.2, "End": 5.9, "Count": 20}},
        {"name": "circles", "kind": "crv.circle"},
        {"name": "plan", "kind": "x.region_union"},
        {"name": "raised", "kind": "xf.move", "set": {"Motion": "0,0,3"}},
        {"name": "roof_face", "kind": "sf.boundary"},
        {"name": "roof_mesh", "kind": "mesh.from_brep", "set": {"Density": 0}},
        {"name": "roof_fine", "kind": "mesh.tri_remesh", "set": {"Length": 1.2, "Iterations": 10}},
        {"name": "springs", "kind": "phys.meshsprings", "set": {"Factor": 0.8, "Strength": 1}},
        {"name": "push", "kind": "phys.load", "set": {"Force": "0,0,0.14"}},
        {"name": "hold", "kind": "phys.anchor", "set": {"Strength": 10000}},
        {"name": "show", "kind": "phys.show"},
        {"name": "solver", "kind": "phys.solver"},
        {"name": "roof_loop", "kind": "mesh.loop", "set": {"Level": 1}},
        {"name": "frame_w", "kind": "slider", "set": {"Min": 0.05, "Max": 0.6, "Value": 0.3}},
        {"name": "roof_frame", "kind": "mesh.frame", "set": {"By Ratio": True, "Joints": "Node"}},
        {"name": "roof", "kind": "mesh.catmull_clark", "set": {"Level": 1}},
        {"name": "column_count", "kind": "slider", "set": {"Min": 2, "Max": 60, "Value": 14}},
        {"name": "column_tops", "kind": "crv.divide"},
        {"name": "every_other", "kind": "list.cull.pattern", "set": {"Pattern": "true;false"}},
        {"name": "feet", "kind": "xform.project"},
        {"name": "column_lines", "kind": "crv.line"},
        {"name": "columns", "kind": "sf.pipe", "set": {"Caps": 1, "Radius": 0.3}},
    ]
    links = ["plan_box.Rectangle -> spots.Region", "count.Value -> spots.Count", "count.Value -> radii.Count",
             "spots.Population -> circles.Plane", "radii.Numbers -> circles.Radius", "circles.Circle -> plan.Curves",
             "plan.Result -> raised.Geometry", "raised.Geometry -> roof_face.Curves", "roof_face.Surfaces -> roof_mesh.Geometry",
             "roof_mesh.Mesh -> roof_fine.Geometry", "roof_fine.Mesh -> springs.Mesh", "roof_fine.Mesh -> push.Points",
             "springs.Naked -> hold.Point", "roof_fine.Mesh -> show.Geometry", "springs.Goals -> solver.Goals [flatten]",
             "push.Goal -> solver.Goals 2 [flatten]", "hold.Goal -> solver.Goals 3 [flatten]", "show.Goal -> solver.Goals 4 [flatten]",
             "solver.Geometry -> roof_loop.Mesh", "roof_loop.Mesh -> roof_frame.Mesh", "frame_w.Value -> roof_frame.Width",
             "roof_frame.Mesh -> roof.Mesh", "raised.Geometry -> column_tops.Curve", "column_count.Value -> column_tops.Count",
             "column_tops.Points -> every_other.List", "every_other.List -> feet.Geometry", "every_other.List -> column_lines.Start",
             "feet.Geometry -> column_lines.End", "column_lines.Line -> columns.Curve"]
    rows = [("Plan", "平面", "20 random circles in a 20 x 40 box, radius 3.2 to 5.9, merged into one outline, raised 3",
             "20 x 40 范围里 20 个随机圆，半径 3.2 到 5.9，并成一条轮廓，抬高 3",
             ["plan_box", "count", "spots", "radii", "circles", "plan", "raised"]),
            ("Mesh", "网格", "Filled and meshed evenly, edges about 1.2", "填面，均匀网格化，边长约 1.2",
             ["roof_face", "roof_mesh", "roof_fine"]),
            ("Inflate", "充气", "Springs on the edges, a small push up on every point, the border held", "每条边是弹簧，每个点往上轻推，边界固定",
             ["springs", "push", "hold", "show", "solver"]),
            ("Roof", "屋面", "Smoothed, every face opened to a frame, smoothed again", "光顺，每个面开框，再光顺一次",
             ["roof_loop", "frame_w", "roof_frame", "roof"]),
            ("Columns", "柱子", "14 points on the edge, every other one dropped to the ground, piped", "边上 14 个点，隔一个取一个落到地面，做成圆管",
             ["column_count", "column_tops", "every_other", "feet", "column_lines", "columns"])]
    example(s, views, "canopy", nodes, links, rows, small=[],
            hide=["plan_box", "spots", "circles", "plan", "roof_face", "roof_mesh", "roof_fine", "show", "solver", "roof_loop",
                  "roof_frame", "column_tops", "every_other", "feet", "column_lines", "raised", "push", "hold", "springs"],
            parts=[[0, 1], [2], [3, 4]], variation={"spots": {"Seed": 5}, "frame_w": {"Value": 0.18}},
            eye=CANOPY_EYE, target=CANOPY_TARGET)


def shoot(s, views):
    levels(s, views)
    frame(s, views)
    spikes(s, views)
    canopy(s, views)
    shrink(s)
