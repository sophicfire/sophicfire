#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58L: the opening diagrams of the node book's chapters 21 to 23 (form finding, fabrication, works), in the
user's diagram grammar (white ground, black outlines, red = what the step does, black dashes = the step before), written
as SVG into docs/tutorials/book/img/<lang>/nodes-NN/diagram.svg.

    python3 tools/tutorial_book/shots/diagrams_nodes_58l.py

Uses the pieces of diagrams_nodes.py (and through it diagrams.py) as they are.
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
from diagrams import OUT, REPO  # noqa: E402
from diagrams_nodes import arrow, dot, ground, iso_curve, iso_line, iso_poly, tiles  # noqa: E402


def cat(x, span=90.0, sag=34.0):
    """a hanging chain's height at x (-span/2 .. span/2), 0 at the ends, -sag in the middle"""
    a = span / 2
    c = 0.45 * span
    return -sag * (math.cosh(a / c) - math.cosh(x / c)) / (math.cosh(a / c) - 1)


def ch21(lang):
    caps = {"en": ["Springs: each link keeps its length", "Anchors hold the ends; a load pulls every point",
                   "The solver moves the points again and again", "At rest: a hanging chain; flipped, an arch"],
            "zh": ["弹簧：每一节保持长度", "锚点固定两端，载荷拉每一个点", "求解器一遍遍挪动各点", "停下来：悬链；翻过来：拱"]}
    xs = [-45 + 9 * k for k in range(11)]

    def draw(i, t):
        ground(t)
        if i == 0:
            ps = [(x, 0, 30) for x in xs]
            for a, b in zip(ps, ps[1:]):
                iso_line(t, a, b, "wireop")
            for p in ps:
                dot(t, p, 2.2, "ink")
        elif i == 1:
            ps = [(x, 0, 30) for x in xs]
            iso_curve(t, ps, "ln")
            for p in ps[1:-1]:
                arrow(t, p, (p[0], 0, p[2] - 14))
            for p in (ps[0], ps[-1]):
                iso_line(t, p, (p[0], 0, 0), "thin")
                dot(t, p, 4, "opdot")
        elif i == 2:
            for f, cls in ((0.0, "dprev h"), (0.35, "dprev"), (0.7, "dprev")):
                iso_curve(t, [(x, 0, 30 + f * cat(x)) for x in xs], cls)
            iso_curve(t, [(x, 0, 30 + cat(x)) for x in xs], "wireop")
        else:
            iso_curve(t, [(x, 0, 30 + cat(x)) for x in xs], "ln")
            iso_curve(t, [(x, 0, 30 - cat(x)) for x in xs], "wireop")
            for x in (xs[0], xs[-1]):
                dot(t, (x, 0, 30), 3.4, "ink")
    names = [("SPRINGS", "弹簧"), ("GOALS", "目标"), ("SOLVE", "求解"), ("FORM", "找到的形")]
    return tiles(lang, names, caps, draw)


def ellipse_pts(cx, cy, z, a, b, n=40):
    return [(cx + a * math.cos(2 * math.pi * k / n), cy + b * math.sin(2 * math.pi * k / n), z) for k in range(n + 1)]


def ch22(lang):
    caps = {"en": ["A solid cut by planes", "Each section filled and thickened: a rib",
                   "Slots where two ribs cross", "Every rib laid flat and numbered"],
            "zh": ["平面切开一个实体", "每个截面填平、加厚：一块肋板", "两块肋板相交处开槽", "每块肋板平放并编号"]}

    def form(t, cls="ln"):
        for z, a, b in ((0, 40, 24), (22, 46, 28), (40, 28, 16)):
            iso_curve(t, ellipse_pts(0, 0, z, a, b), cls)

    def draw(i, t):
        ground(t)
        if i == 0:
            form(t, "dprev h")
            for x in (-24, -8, 8, 24):
                iso_poly(t, [(x, -34, -2), (x, 34, -2), (x, 34, 46), (x, -34, 46)], "wireop")
        elif i == 1:
            form(t, "dprev h")
            for x in (-24, -8, 8, 24):
                h = 40 * math.sqrt(max(0.0, 1 - (x / 46.0) ** 2))
                w = 26 * math.sqrt(max(0.0, 1 - (x / 46.0) ** 2))
                iso_poly(t, [(x, -w, 0), (x, w, 0), (x, w * 0.6, h), (x, -w * 0.6, h)], "ln" if x != 8 else "wireop")
        elif i == 2:
            iso_poly(t, [(-30, 0, 0), (30, 0, 0), (30, 0, 30), (-30, 0, 30)], "ln")
            iso_poly(t, [(0, -24, 0), (0, 24, 0), (0, 24, 30), (0, -24, 30)], "ln")
            iso_line(t, (0, 0, 30), (0, 0, 15), "wireop")
            iso_line(t, (0, 0, 0), (0, 0, 15), "wireop")
            dot(t, (0, 0, 15), 3)
        else:
            for k, (x, y) in enumerate(((-40, -30), (-5, -30), (30, -30), (-40, 10), (-5, 10), (30, 10))):
                iso_poly(t, [(x, y, 0), (x + 28, y, 0), (x + 24, y + 22, 0), (x + 4, y + 22, 0)], "wireop" if k == 2 else "ln")
                dot(t, (x + 14, y + 10, 0), 1.8, "ink")
    names = [("CUT", "切"), ("RIBS", "肋板"), ("SLOTS", "插槽"), ("LAY OUT", "排板")]
    return tiles(lang, names, caps, draw)


def ch23(lang):
    caps = {"en": ["A field in space: a gyroid", "Charges melted into a blob, opened to a frame",
                   "A form cut by planes in random directions", "Courses of bricks on a curved wall"],
            "zh": ["空间里的场：螺旋曲面", "电荷融成一团，再开成框", "随机方向的平面切开一个形体", "弯墙上一层层的砖"]}

    def draw(i, t):
        ground(t)
        if i == 0:
            for k in range(5):
                z = 6 + 9 * k
                iso_curve(t, [(-40 + 2 * j, 20 * math.sin((j + 5 * k) * 0.31) * 0.6, z) for j in range(41)],
                          "wireop" if k == 2 else "ln")
        elif i == 1:
            for c, r in (((-18, 0, 18), 16), ((14, 6, 22), 20), ((0, -14, 10), 12)):
                iso_curve(t, [(c[0] + r * math.cos(a / 20 * 2 * math.pi), c[1], c[2] + r * math.sin(a / 20 * 2 * math.pi)) for a in range(21)],
                          "dprev")
            iso_curve(t, [(-34 + 70 * j / 40, 0, 14 + 20 * math.sin(math.pi * j / 40) + 4 * math.sin(j)) for j in range(41)], "wireop")
        elif i == 2:
            iso_curve(t, ellipse_pts(0, 0, 20, 34, 22), "dprev h")
            for a in (0.2, 1.1, 2.0, 2.7):
                c, s_ = math.cos(a), math.sin(a)
                iso_poly(t, [(-34 * c, -34 * s_, 4), (34 * c, 34 * s_, 4), (34 * c, 34 * s_, 38), (-34 * c, -34 * s_, 38)],
                         "wireop" if a == 1.1 else "thin")
        else:
            for row in range(6):
                z = 4 + 7 * row
                off = 0.5 if row % 2 else 0.0
                for k in range(5):
                    a0 = (k + off) * 0.42 - 1.0
                    a1 = a0 + 0.36
                    p = [(48 * math.sin(a), 30 * math.cos(a) - 30, z) for a in (a0, a1)]
                    iso_poly(t, [p[0], p[1], (p[1][0], p[1][1], z + 5), (p[0][0], p[0][1], z + 5)], "wireop" if row == 3 and k == 2 else "ln")
    names = [("FIELD", "场"), ("BLOB", "融合"), ("SECTIONS", "截面"), ("BRICKS", "砖")]
    return tiles(lang, names, caps, draw)


CHAPTERS = {"21": ch21, "22": ch22, "23": ch23}


def main():
    for lang in ("en", "zh"):
        for num, fn in CHAPTERS.items():
            d = os.path.join(OUT, lang, "nodes-" + num)
            os.makedirs(d, exist_ok=True)
            path = os.path.join(d, "diagram.svg")
            with open(path, "w", encoding="utf-8") as f:
                f.write(fn(lang).text())
            print(os.path.relpath(path, REPO))


if __name__ == "__main__":
    main()
