#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58K: the step diagrams of the node book's worked-example chapters 18 to 20, in the user's diagram grammar (white
ground, black outlines, red = what the step does, black dashes = the step before), written as SVG into
docs/tutorials/book/img/<lang>/nodes-NN/diagram.svg.

    python3 tools/tutorial_book/shots/diagrams_nodes_examples.py

Uses the pieces of diagrams_nodes.py (tiles, iso lines and curves) as they are.
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
from diagrams import OUT, REPO  # noqa: E402
from diagrams_nodes import tiles, iso_poly, iso_line, iso_curve, dot  # noqa: E402


def label(t, p, s, dx=0, dy=0):
    x, y = t.P(*p)
    t.items.append('<text x="%.1f" y="%.1f" class="big">%s</text>' % (x + dx, y + dy, s))


def lerp(a, b, f):
    return tuple(a[k] + (b[k] - a[k]) * f for k in range(3))


# ------------------------------------------------------------------ 18: a cell's corners
A, B, C, D = (-44, -10, 0), (6, -46, 4), (46, 8, 16), (-4, 44, 2)


def ch18(lang):
    caps = {"en": ["A, B, C, D, middle, normal", "Middle lifted, four triangles", "Half turned about A-D", "C dropped into A, B, D"],
            "zh": ["A、B、C、D，中点和法向", "中点抬起，连四个三角形", "半块绕 A-D 转动", "C 投到 A、B、D 的平面上"]}
    mid = lerp(lerp(A, C, 0.5), lerp(B, D, 0.5), 0.5)

    def draw(i, t):
        quad = [A, B, C, D]
        if i == 0:
            iso_poly(t, quad, "ln")
            for p, s, dx, dy in ((A, "A", -14, 4), (B, "B", 2, -6), (C, "C", 6, 4), (D, "D", -4, 16)):
                dot(t, p, 3, "ink")
                label(t, p, s, dx, dy)
            dot(t, mid, 4)
            iso_line(t, mid, (mid[0], mid[1], mid[2] + 34), "wireop")
        elif i == 1:
            iso_poly(t, quad, "dprev")
            top = (mid[0], mid[1], mid[2] + 44)
            for p in quad:
                iso_line(t, p, top, "wireop")
            iso_poly(t, quad, "wireop")
            dot(t, top, 4)
        elif i == 2:
            iso_poly(t, quad, "dprev")
            ab, dc = lerp(A, B, 0.5), lerp(D, C, 0.5)
            iso_line(t, A, D, "ln")
            # the half A, mid AB, mid DC, D turned about A-D: its far edge lifted
            ax = [D[k] - A[k] for k in range(3)]
            L = math.sqrt(sum(v * v for v in ax))
            u = [v / L for v in ax]

            def turn(p, ang=-1.0):
                v = [p[k] - A[k] for k in range(3)]
                c, s = math.cos(ang), math.sin(ang)
                d = sum(u[k] * v[k] for k in range(3))
                cr = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
                return tuple(A[k] + v[k] * c + cr[k] * s + u[k] * d * (1 - c) for k in range(3))
            iso_poly(t, [A, ab, dc, D], "dprev")
            iso_poly(t, [A, turn(ab), turn(dc), D], "wireop")
        else:
            flat_c = (C[0], C[1], 1)
            iso_poly(t, [A, B, D], "thin")
            iso_poly(t, quad, "dprev")
            iso_poly(t, [A, B, flat_c, D], "wireop")
            iso_line(t, C, flat_c, "wireop")
            dot(t, C, 3, "ink")
            dot(t, flat_c, 4)
            label(t, flat_c, "C'", 6, 12)
    return tiles(lang, [("CELL", "一格"), ("PYRAMID", "棱锥"), ("LOUVRE", "百叶"), ("FLAT", "压平")], caps, draw)


# ------------------------------------------------------------------ 19: the tower
LEVELS = [-46 + 16 * k for k in range(7)]


def ellipse(z, turn, a=30, b=18, n=40):
    c, s = math.cos(turn), math.sin(turn)
    return [((a * math.cos(2 * math.pi * k / n)) * c - (b * math.sin(2 * math.pi * k / n)) * s,
             (a * math.cos(2 * math.pi * k / n)) * s + (b * math.sin(2 * math.pi * k / n)) * c, z) for k in range(n + 1)]


def ch19(lang):
    caps = {"en": ["A plane at every floor", "An ellipse on each, turned", "Lofted into a skin", "A diagrid on the skin"],
            "zh": ["每层一个平面", "每层一个椭圆，转过", "放样成表皮", "表皮上的斜交网格"]}

    def draw(i, t):
        for k, z in enumerate(LEVELS):
            turn = 1.1 * k / (len(LEVELS) - 1)
            if i == 0:
                iso_poly(t, [(-28, -28, z), (28, -28, z), (28, 28, z), (-28, 28, z)], "wireop")
            elif i == 1:
                iso_poly(t, [(-28, -28, z), (28, -28, z), (28, 28, z), (-28, 28, z)], "guide")
                iso_curve(t, ellipse(z, turn), "wireop")
            else:
                iso_curve(t, ellipse(z, turn), "thin" if i == 3 else "ln")
        if i >= 2:
            n = 40
            for j in range(0, n, 5 if i == 2 else 10):
                line = []
                for k, z in enumerate(LEVELS):
                    turn = 1.1 * k / (len(LEVELS) - 1)
                    line.append(ellipse(z, turn)[j])
                iso_curve(t, line, "wireop" if i == 2 else "thin")
        if i == 3:
            n = 40
            for j0 in range(0, n, 5):
                for sgn in (1, -1):
                    line = []
                    for k, z in enumerate(LEVELS):
                        turn = 1.1 * k / (len(LEVELS) - 1)
                        line.append(ellipse(z, turn)[(j0 + sgn * k * 2) % n])
                    iso_curve(t, line, "wireop")
    return tiles(lang, [("FLOORS", "楼层"), ("PLANS", "平面"), ("SKIN", "表皮"), ("DIAGRID", "斜交网格")], caps, draw)


# ------------------------------------------------------------------ 20: cage to frame
def rounded(z, a, b, p=4, n=48):
    out = []
    for k in range(n + 1):
        th = 2 * math.pi * k / n
        c, s = math.cos(th), math.sin(th)
        out.append((a * math.copysign(abs(c) ** (2 / p), c), b * math.copysign(abs(s) ** (2 / p), s), z))
    return out


def ch20(lang):
    caps = {"en": ["A coarse cage", "Subdivided: smooth", "Every face a frame", "Thickened"],
            "zh": ["粗的笼子", "细分：光滑了", "每个面开框", "加厚"]}

    def draw(i, t):
        W, Dp, H = 40, 30, 24
        box = [(-W, -Dp, 0), (W, -Dp, 0), (W, Dp, 0), (-W, Dp, 0)]
        top = [(x, y, H) for x, y, _ in box]
        if i == 0:
            iso_poly(t, box, "ln")
            iso_poly(t, top, "ln")
            for a, b in zip(box, top):
                iso_line(t, a, b, "ln")
            for x in (-W / 3, W / 3):
                iso_line(t, (x, -Dp, H), (x, Dp, H), "thin")
                iso_line(t, (x, -Dp, 0), (x, -Dp, H), "thin")
            iso_line(t, (-W, 0, H), (W, 0, H), "thin")
        else:
            if i == 1:
                iso_poly(t, top, "dprev")
                iso_poly(t, box, "dprev")
            rings = [(2, 0.78), (6, 0.95), (12, 1.0), (18, 0.95), (22, 0.78)]
            cls = "wireop" if i == 1 else "thin"
            for z, f in rings:
                iso_curve(t, rounded(z, W * f, Dp * f), cls)
            if i >= 2:
                # the top: a grid of cells, each opened into a frame (red), thickened in the last step
                nx, ny = 4, 3
                for a in range(nx):
                    for b in range(ny):
                        x0, x1 = -W * 0.7 + 1.4 * W * a / nx, -W * 0.7 + 1.4 * W * (a + 1) / nx
                        y0, y1 = -Dp * 0.7 + 1.4 * Dp * b / ny, -Dp * 0.7 + 1.4 * Dp * (b + 1) / ny
                        iso_poly(t, [(x0, y0, H), (x1, y0, H), (x1, y1, H), (x0, y1, H)], "ln")
                        m = 0.22
                        ix0, ix1 = x0 + (x1 - x0) * m, x1 - (x1 - x0) * m
                        iy0, iy1 = y0 + (y1 - y0) * m, y1 - (y1 - y0) * m
                        hole = [(ix0, iy0, H), (ix1, iy0, H), (ix1, iy1, H), (ix0, iy1, H)]
                        iso_poly(t, hole, "wireop" if i == 2 else "ln")
                        if i == 3:
                            iso_poly(t, [(x, y, H + 4) for x, y, _ in hole], "wireop")
                            iso_poly(t, [(x0, y0, H + 4), (x1, y0, H + 4), (x1, y1, H + 4), (x0, y1, H + 4)], "wireop")
    return tiles(lang, [("CAGE", "笼子"), ("SMOOTH", "细分"), ("FRAMES", "开框"), ("THICKEN", "加厚")], caps, draw)


CHAPTERS = {"18": ch18, "19": ch19, "20": ch20}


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
