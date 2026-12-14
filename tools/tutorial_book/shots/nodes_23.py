# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Node book chapter 23 (a few works by the author), from the author's own studies data/node_examples/course_wd_*.dnnodes,
tidied (see nodes_course.py), and a brick wall built here in plain nodes (the author's full brick wall uses a loop or a
script; this one teaches the idea: courses, a stagger, a brick at each place)."""
import nodes_course as C

CHAPTER = "nodes-23"
EYE = [-48, -84, 52]   # the chapter's camera: this offset (times a factor) from each example's middle, lens 50
TARGET = [0, 0, 0]
LENS = 50


def gyroid(kind="gyroid"):
    n, l = C.example("course_wd_01_gyroid_block")
    n, l = C.tidy(n, l, values={"gyroid": {"Type": kind}, "cell": {"Min": 5, "Max": 60, "Value": 20},
                                "thickness": {"Min": 0.2, "Max": 5, "Value": 2}, "resolution": {"Min": 16, "Max": 160, "Value": 120},
                                "centre": {"X": 0, "Y": 0, "Z": 20}})
    fr = [(["centre", "box_plane", "size", "cell", "thickness", "resolution", "gyroid"],
           ("Gyroid", "A gyroid sheet 2 thick, its cell 20, filling an 80 x 40 x 40 box"),
           ("螺旋曲面", "厚 2 的螺旋曲面，单元 20，填满 80 × 40 × 40 的盒子")),
          (["mesh", "smooth_steps", "smoothed", "finer"],
           ("Mesh", "Meshed, smoothed twice, subdivided once"), ("网格", "转成网格，平滑两次，细分一次"))]
    return n, l, fr, ["centre", "box_plane", "size", "mesh", "smoothed"]


def blob(blend=2.5):
    n, l = C.example("course_wd_03_charged_blob_frame")
    n, l = C.tidy(n, l, values={"blend": {"Min": 0, "Max": 8, "Value": blend}, "frame_w": {"Min": 0.05, "Max": 0.9, "Value": 0.3}})
    fr = [(["charges_at", "charge_planes", "charge_r", "blobs", "path_pts", "path", "path_r", "tube", "all_sdf", "blend", "blob"],
           ("Charges", "Three spheres of random size and a tube round a curve, melted into one with blend 2.5"),
           ("电荷", "三个大小随机的球和一根沿曲线的管，以 2.5 的融合量融成一体")),
          (["resolution", "blob_mesh", "cut_plane", "cut", "edge", "even"],
           ("Remesh", "Meshed, cut at the ground, remeshed into even triangles about 1.5 long"),
           ("重网格", "转成网格，在地面处切开，重排成约 1.5 长的均匀三角形")),
          (["frame_w", "framed", "smooth"],
           ("Frame", "The dual cells opened into frames, then smoothed"), ("框", "对偶格子开成框，再平滑"))]
    return n, l, fr, ["charges_at", "charge_planes", "blobs", "path_pts", "path", "tube", "blob_mesh", "cut", "even", "framed"]


def sections(count=46, seed=9):
    n, l = C.example("course_wd_04_random_plane_sections")
    n, l = C.tidy(n, l, values={"count": {"Min": 1, "Max": 120, "Value": count}, "directions": {"Seed": seed},
                                "radius": {"Min": 0.1, "Max": 2, "Value": 0.4}, "reach": {"Min": 1, "Max": 100, "Value": 75}})
    fr = [(["levels", "level_planes", "ellipses", "skin", "form"],
           ("Form", "A capped loft through three ellipses stands in for your form"),
           ("形体", "穿过三个椭圆的放样、加盖：代替你自己的形体")),
          (["centre", "centre_plane", "reach", "ball", "count", "directions", "normals", "cut_planes"],
           ("Planes", "46 random points in a ball; a plane through the centre square to the direction of each"),
           ("平面", "球里 46 个随机点；每个点的方向定一个过中心、与之垂直的平面")),
          (["sections", "radius", "pipes"],
           ("Sections", "The form cut by every plane, each section piped"), ("截面", "每个平面切开形体，截面做成圆管"))]
    return n, l, fr, ["levels", "level_planes", "ellipses", "skin", "form", "centre", "centre_plane", "ball", "directions",
                      "normals", "cut_planes", "sections"]


def ring(turns=6, thick=False):
    n, l = C.example("course_wd_05_twisted_fin_ring")
    add, links = [], []
    if thick:
        # Offset Surface refuses this band (it bends tighter than the thickness); its mesh thickened instead
        add = [{"name": "band_mesh", "kind": "mesh.from_brep", "set": {"Density": 2}},
               {"name": "thickness", "kind": "slider", "set": {"Min": 0.05, "Max": 1, "Value": 0.15}},
               {"name": "solid", "kind": "mesh.thicken", "set": {"Both Sides": True}}]
        links = ["ring.Surface -> band_mesh.Geometry", "band_mesh.Mesh -> solid.Mesh", "thickness.Value -> solid.Distance"]
    n, l = C.tidy(n, l, values={"turns": {"Min": 0, "Max": 12, "Value": turns}, "count": {"Min": 8, "Max": 200, "Value": 45}},
                  add=add, links_add=links)
    fr = [(["origin", "base", "radius", "inner", "ratio", "outer", "count", "inner_pts", "outer_pts", "fins"],
           ("Fins", "45 lines from a circle of radius 5 to one 8 times larger"),
           ("鳍", "45 条线，从半径 5 的圆连到大 8 倍的圆")),
          (["fin_mid", "up", "axis", "turn_plane", "turns", "turn_end", "angles", "turned", "wave", "wave_range", "size", "sized"],
           ("Twist", "Each line turned about its middle, 0 to 6 pi round the ring, and stretched 1 to 2 times by a sine"),
           ("扭转", "每条线绕自己的中点转，绕一圈共转 0 到 6π，并按正弦拉长 1 到 2 倍")),
          (["ring"] + (["band_mesh", "thickness", "solid"] if thick else []),
           ("Band", "Lofted through the lines as a closed band" + (", meshed and thickened" if thick else "")),
           ("带", "穿过这些线放样成一条闭合的带" + ("，转成网格并加厚" if thick else "")))]
    hide = ["origin", "inner", "outer", "inner_pts", "outer_pts", "fins", "fin_mid", "turned", "sized"]
    if thick:
        hide += ["ring", "band_mesh"]
    return n, l, fr, hide


def bricks(stagger="(x - 2*floor(x/2)) * a/2"):
    """A curved wall laid in courses: each course the wall's plan curve lifted by a course height, a brick every
    module along it, every other course moved on by half a module."""
    nodes = [
        {"name": "plan_pts", "kind": "point", "set": {"X": [0, 800, 1600, 2400], "Y": [0, 320, -220, 80], "Z": 0}},
        {"name": "plan", "kind": "curve.nurbs", "set": {"Degree": 3}},
        {"name": "length", "kind": "slider", "set": {"Min": 100, "Max": 400, "Value": 240}},
        {"name": "height", "kind": "slider", "set": {"Min": 30, "Max": 150, "Value": 53}},
        {"name": "depth", "kind": "slider", "set": {"Min": 50, "Max": 300, "Value": 115}},
        {"name": "joint", "kind": "slider", "set": {"Min": 0, "Max": 30, "Value": 10}},
        {"name": "module", "kind": "math.add"},
        {"name": "course", "kind": "math.add"},
        {"name": "courses", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 18}},
        {"name": "rows", "kind": "list.series", "set": {"Start": 0, "Step": 1}},
        {"name": "lift", "kind": "math.multiply"},
        {"name": "up", "kind": "vec.z"},
        {"name": "course_lines", "kind": "xf.move"},
        {"name": "per_course", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 9}},
        {"name": "stagger", "kind": "expression", "set": {"Expression": stagger}},
        {"name": "steps", "kind": "list.series"},
        {"name": "places", "kind": "crv.eval.length", "set": {"Normalized": False}},
        {"name": "upright", "kind": "vec.z"},
        {"name": "frames", "kind": "plane"},
        {"name": "half_l", "kind": "math.multiply", "set": {"B": 0.5}},
        {"name": "half_h", "kind": "math.multiply", "set": {"B": 0.5}},
        {"name": "half_d", "kind": "math.multiply", "set": {"B": 0.5}},
        {"name": "brick", "kind": "sf.center_box"},
    ]
    links = [
        "plan_pts.Point -> plan.Points",
        "length.Value -> module.A", "joint.Value -> module.B", "height.Value -> course.A", "joint.Value -> course.B",
        "courses.Value -> rows.Count", "rows.Series -> lift.A", "course.Result -> lift.B", "lift.Result -> up.Factor",
        "plan.Curve -> course_lines.Geometry", "up.Vector -> course_lines.Motion",
        "module.Result -> steps.Step", "per_course.Value -> steps.Count",
        "rows.Series -> stagger.x [graft]", "module.Result -> stagger.a",
        "stagger.Result -> steps.Start",
        "course_lines.Geometry -> places.Curve [graft]", "steps.Series -> places.Length",
        "places.Point -> frames.Origin", "places.Tangent -> frames.X Axis", "upright.Vector -> frames.Y Axis",
        "length.Value -> half_l.A", "height.Value -> half_h.A", "depth.Value -> half_d.A",
        "frames.Plane -> brick.Base", "half_l.Result -> brick.X", "half_h.Result -> brick.Y", "half_d.Result -> brick.Z",
    ]
    fr = [(["plan_pts", "plan"], ("Wall", "The wall's plan: a curve 2.6 m long"), ("墙", "墙的平面：一条约 2.6 米的曲线")),
          (["length", "height", "depth", "joint", "module", "course"],
           ("Brick", "A 240 x 53 x 115 brick and a 10 joint: a brick and its joint along the wall, a course up it"),
           ("砖", "240 × 53 × 115 的砖，10 的灰缝：沿墙一块砖加一道缝，往上一层砖加一道缝")),
          (["courses", "rows", "lift", "up", "course_lines"],
           ("Courses", "The plan curve lifted once per course: 18 courses"), ("层", "平面曲线每层抬高一次：18 层")),
          (["per_course", "stagger", "steps", "places"],
           ("Stagger", "A brick every module along each course; every other course starts half a module on"),
           ("错缝", "每层沿线每隔一个模数放一块砖；隔一层往前错半个模数")),
          (["upright", "frames", "half_l", "half_h", "half_d", "brick"],
           ("Bricks", "At each place a plane along the wall, standing up; a box the brick's size centred on it"),
           ("砖块", "每个位置一个顺着墙、立起来的平面；以它为中心放一块砖大小的盒子"))]
    return nodes, links, fr, ["plan_pts", "plan", "course_lines", "places", "frames"]


# (name, builder, the change shown as the variation, the middle the camera looks at, how far: 1 the chapter's offset)
EXAMPLES = [
    ("gyroid", gyroid, dict(kind="schwarz p"), [0, 0, 18], 1.9),
    ("blob", blob, dict(blend=6), [0, 0, 6], 0.75),
    ("sections", sections, dict(count=16), [0, 0, 0], 1.6),
    ("ring", ring, dict(turns=2), [0, 0, 0], 2.3),
    ("bricks", bricks, dict(stagger="(x - 4*floor(x/4)) * a/4"), [1150, 0, 380], 46),
]


def shoot(s, views, only=None):
    for name, fn, change, mid, far in EXAMPLES:
        if only and name not in only:
            continue
        eye = [m + far * e for m, e in zip(mid, EYE)]
        n, l, fr, hide = fn()
        C.build(s, n, l, fr, hide=hide)
        s.graph(name + ".png")
        if views:
            s.view(name + "_view.png", eye=eye, target=mid)
        n, l, fr, hide = fn(**change)
        C.build(s, n, l, fr, hide=hide)
        if views:
            s.view(name + "_change.png", eye=eye, target=mid)
