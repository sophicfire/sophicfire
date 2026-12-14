#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-1: the step diagrams of the node book, chapters 2 to 17, in the user's diagram grammar (white ground,
black outlines, red = what the step does, black dashes = the step before), written as SVG into
docs/tutorials/book/img/<lang>/nodes-NN/diagram.svg.

    python3 tools/tutorial_book/shots/diagrams_nodes.py

Uses the Svg and Tile pieces of tools/tutorial_book/diagrams.py as they are.
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from diagrams import OUT, REPO, Svg, Tile, T  # noqa: E402

TW, TH = 232, 250


def tiles(lang, names, caps, draw, sc=1.0):
    svg = Svg(4 * TW, TH)
    for i, (en, zh) in enumerate(names):
        t = Tile(svg, i, T(lang, en, zh), caps[lang][i], TW, TH, 4, sc)
        draw(i, t)
        t.close()
    return svg


# ------------------------------------------------------------------ small pieces drawn in a tile
def iso_poly(t, pts, cls):
    t.poly([t.P(*p) for p in pts], cls)


def iso_line(t, a, b, cls="ln"):
    t.line(t.P(*a), t.P(*b), cls)


def iso_curve(t, pts, cls="ln"):
    ps = [t.P(*p) for p in pts]
    t.path("M " + " L ".join("%.1f %.1f" % p for p in ps), cls)


def iso_circle(t, c, r, cls="ln", n=48):
    iso_curve(t, [(c[0] + r * math.cos(2 * math.pi * k / n), c[1] + r * math.sin(2 * math.pi * k / n), c[2]) for k in range(n + 1)], cls)


def dot(t, p, r=2.6, cls="opdot"):
    t.circle(t.P(*p), r, cls)


def ground(t, s=60):
    iso_poly(t, [(-s, -s, 0), (s, -s, 0), (s, s, 0), (-s, s, 0)], "thin")


def arrow(t, a, b, cls="wireop"):
    A, B = t.P(*a), t.P(*b)
    t.line(A, B, cls)
    dx, dy = B[0] - A[0], B[1] - A[1]
    L = math.hypot(dx, dy) or 1
    ux, uy = dx / L, dy / L
    for s in (1, -1):
        t.line(B, (B[0] - 8 * ux + s * 4 * uy, B[1] - 8 * uy - s * 4 * ux), cls)


# ------------------------------------------------------------------ one diagram per chapter
def ch02(lang):
    caps = {"en": ["A number makes a point", "Two points make a line", "A list makes a polyline", "Two curves make a surface"],
            "zh": ["一个数给出一个点", "两个点给出一条线", "一列点给出一条折线", "两条曲线给出一个面"]}

    def draw(i, t):
        ground(t)
        if i == 0:
            dot(t, (30, 20, 10), 4)
            iso_line(t, (30, 20, 10), (30, 20, 0), "guide")
        elif i == 1:
            dot(t, (-30, -20, 0), 3, "ink")
            dot(t, (30, 20, 10), 3, "ink")
            iso_line(t, (-30, -20, 0), (30, 20, 10), "wireop")
        elif i == 2:
            ps = [(-45 + 18 * k, 10, [5, 18, 3, 14, 22, 8][k]) for k in range(6)]
            iso_curve(t, ps, "wireop")
            for p in ps:
                dot(t, p, 2.6, "ink")
        else:
            iso_circle(t, (0, 0, 0), 40, "ln")
            iso_circle(t, (0, 0, 40), 20, "ln")
            for k in range(8):
                a = 2 * math.pi * k / 8
                iso_line(t, (40 * math.cos(a), 40 * math.sin(a), 0), (20 * math.cos(a), 20 * math.sin(a), 40), "wireop")
    return tiles(lang, [("POINT", "点"), ("LINE", "线"), ("LIST", "列表"), ("SURFACE", "面")], caps, draw)


def ch03(lang):
    caps = {"en": ["X, Y, Z give a point", "A vector: direction and length", "Every point moved by it", "A plane: a place and a facing"],
            "zh": ["X、Y、Z 给出一个点", "向量：方向加长度", "每个点都按它移动", "平面：一个位置加一个朝向"]}

    def draw(i, t):
        ground(t)
        if i == 0:
            p = (35, 20, 30)
            iso_line(t, (0, 0, 0), (35, 0, 0), "guide")
            iso_line(t, (35, 0, 0), (35, 20, 0), "guide")
            iso_line(t, (35, 20, 0), p, "guide")
            dot(t, p, 4)
        elif i == 1:
            dot(t, (-30, -10, 0), 3, "ink")
            arrow(t, (-30, -10, 0), (10, 20, 35))
        elif i == 2:
            for k in range(5):
                a = (-45 + 20 * k, 0, 0)
                b = (a[0] + 15, 15, 30)
                dot(t, a, 2.6, "dprev")
                arrow(t, a, b)
                dot(t, b, 2.6, "ink")
        else:
            iso_poly(t, [(-25, -25, 20), (25, -25, 20), (25, 25, 20), (-25, 25, 20)], "wireop")
            arrow(t, (0, 0, 20), (0, 0, 55), "wireop")
            dot(t, (0, 0, 20), 3, "ink")
    return tiles(lang, [("POINT", "点"), ("VECTOR", "向量"), ("MOVE", "移动"), ("PLANE", "平面")], caps, draw)


def ch04(lang):
    caps = {"en": ["A grid of points", "Each point's distance", "Distance as a radius", "Distance as a height"],
            "zh": ["一片点阵", "每个点到吸引点的距离", "距离变成半径", "距离变成高度"]}
    pts = [(-45 + 18 * a, -45 + 18 * b) for a in range(6) for b in range(6)]
    att = (-27, 27)

    def draw(i, t):
        for (x, y) in pts:
            d = math.hypot(x - att[0], y - att[1])
            if i == 0:
                dot(t, (x, y, 0), 2.2, "ink")
            elif i == 1:
                dot(t, (x, y, 0), 2.0, "ink")
                if (x + y) % 36 == 0:
                    iso_line(t, (att[0], att[1], 0), (x, y, 0), "wireop")
            elif i == 2:
                iso_circle(t, (x, y, 0), 1 + d / 14, "wireop", 20)
            else:
                h = 4 + d / 2.4
                iso_line(t, (x, y, 0), (x, y, h), "wireop")
                dot(t, (x, y, h), 1.8, "ink")
        dot(t, (att[0], att[1], 0), 4.2, "opdot")
    return tiles(lang, [("GRID", "点阵"), ("DISTANCE", "距离"), ("SIZE", "大小"), ("HEIGHT", "高度")], caps, draw)


def wave_tile(t, f, cls="wireop", prev=None):
    xs = [-55 + 2.5 * k for k in range(45)]
    if prev:
        iso_curve(t, [(x, 0, prev(x)) for x in xs], "dprev")
    iso_curve(t, [(x, 0, f(x)) for x in xs], cls)


def ch05(lang):
    caps = {"en": ["A row of numbers", "sin(x/a)*b for each", "Held at a level", "Rounded to steps"],
            "zh": ["一排数", "每个数算 sin(x/a)*b", "高过水平线就压平", "按台阶取整"]}
    w = lambda x: 20 + 16 * math.sin(x / 9)

    def draw(i, t):
        iso_line(t, (-55, 0, 0), (55, 0, 0), "thin")
        if i == 0:
            for k in range(12):
                dot(t, (-55 + 10 * k, 0, 0), 2.4)
        elif i == 1:
            wave_tile(t, w)
        elif i == 2:
            iso_line(t, (-55, 0, 26), (55, 0, 26), "guide")
            wave_tile(t, lambda x: min(w(x), 26), prev=w)
        else:
            wave_tile(t, lambda x: 8 * round(w(x) / 8), prev=w)
    return tiles(lang, [("SERIES", "数列"), ("EXPRESSION", "表达式"), ("CONDITION", "条件"), ("STEPS", "台阶")], caps, draw)


def numline(t, y, lo, hi, marks=(), span=None, ticks=()):
    t.line((20, y), (212, y), "ln")
    for v in range(0, 101, 20):
        x = 20 + v * 1.92
        t.line((x, y - 3), (x, y + 3), "ln")
        t.items.append('<text x="%.1f" y="%d" text-anchor="middle">%d</text>' % (x, y + 15, v))
    if span:
        t.line((20 + span[0] * 1.92, y), (20 + span[1] * 1.92, y), "wireop")
    for v in ticks:
        t.circle((20 + v * 1.92, y), 3, "opdot")


def ch06(lang):
    caps = {"en": ["A domain: from 20 to 60", "Range: 8 numbers in it", "Remap: 0..100 onto 20..60", "A gradient over the domain"],
            "zh": ["区间：从 20 到 60", "Range：在里面取 8 个数", "Remap：把 0..100 换到 20..60", "沿区间铺一条渐变"]}

    def draw(i, t):
        if i == 0:
            numline(t, 100, 0, 100, span=(20, 60))
        elif i == 1:
            numline(t, 100, 0, 100, span=(20, 60), ticks=[20 + 40 * k / 7 for k in range(8)])
        elif i == 2:
            numline(t, 60, 0, 100, span=(0, 100))
            numline(t, 140, 0, 100, span=(20, 60))
            for k in range(5):
                a, b = 20 + k * 25 * 1.92, 20 + (20 + k * 10) * 1.92
                t.line((a, 64), (b, 136), "guide")
        else:
            for k in range(8):
                g = 245 - k * 24
                t.items.append('<rect x="%.1f" y="80" width="21" height="30" fill="rgb(%d,%d,%d)" stroke="#17191c" stroke-width=".6"/>'
                               % (20 + 20 * 1.92 + k * 9.6, g, g, g) if False else
                               '<rect x="%.1f" y="80" width="9.6" height="30" fill="#E8472B" fill-opacity="%.2f" stroke="none"/>'
                               % (20 + (20 + k * 5) * 1.92, 0.1 + 0.11 * k))
            numline(t, 130, 0, 100, span=(20, 60))
    return tiles(lang, [("DOMAIN", "区间"), ("RANGE", "取数"), ("REMAP", "映射"), ("GRADIENT", "渐变")], caps, draw)


def ch07(lang):
    caps = {"en": ["Inside A: Yes or No", "Keep only the Yes", "Inside A and not inside B", "Yes to A, No to B"],
            "zh": ["在圆 A 里面：是或否", "只留下“是”", "在 A 里面而且不在 B 里面", "“是”去 A，“否”去 B"]}
    pts = [(-45 + 10 * a, -45 + 10 * b) for a in range(10) for b in range(10)]
    A, RA, B, RB = (-8, -4), 34, (14, 8), 24

    def draw(i, t):
        iso_circle(t, (A[0], A[1], 0), RA, "dprev" if i else "ln")
        if i == 2:
            iso_circle(t, (B[0], B[1], 0), RB, "dprev")
        for (x, y) in pts:
            ina = math.hypot(x - A[0], y - A[1]) < RA
            inb = math.hypot(x - B[0], y - B[1]) < RB
            keep = ina and not inb if i == 2 else ina
            if i == 0:
                dot(t, (x, y, 0), 2.2, "opdot" if ina else "ink")
            elif i in (1, 2):
                if keep:
                    dot(t, (x, y, 0), 2.4, "opdot")
            else:
                if ina:
                    iso_circle(t, (x, y, 0), 3.4, "wireop", 16)
                else:
                    iso_poly(t, [(x - 1.6, y - 1.6, 0), (x + 1.6, y - 1.6, 0), (x + 1.6, y + 1.6, 0), (x - 1.6, y + 1.6, 0)], "ln")
    return tiles(lang, [("COMPARE", "比较"), ("CULL", "剔除"), ("AND NOT", "与、非"), ("DISPATCH", "分流")], caps, draw)


SPLINE = [(-55, -10, 0), (-25, 15, 10), (5, -15, 22), (30, 12, 12), (55, -5, 0)]


def spline_pts(n=60):
    out = []
    for k in range(n + 1):
        s = k / n * (len(SPLINE) - 1)
        i = min(int(s), len(SPLINE) - 2)
        f = s - i
        p0, p1 = SPLINE[max(i - 1, 0)], SPLINE[i]
        p2, p3 = SPLINE[i + 1], SPLINE[min(i + 2, len(SPLINE) - 1)]
        out.append(tuple(0.5 * (2 * p1[j] + (-p0[j] + p2[j]) * f + (2 * p0[j] - 5 * p1[j] + 4 * p2[j] - p3[j]) * f * f
                                + (-p0[j] + 3 * p1[j] - 3 * p2[j] + p3[j]) * f ** 3) for j in range(3)))
    return out


def ch08(lang):
    caps = {"en": ["Shapes from numbers", "A point part of the way", "Points every few units", "Offsets of one outline"],
            "zh": ["用数做出形状", "曲线上某个比例处的点", "每隔一段放一个点", "一条轮廓的几圈偏移"]}
    sp = spline_pts()

    def draw(i, t):
        if i == 0:
            iso_circle(t, (-30, -20, 0), 16, "wireop")
            iso_poly(t, [(10, -10, 0), (40, -10, 0), (40, 10, 0), (10, 10, 0)], "wireop")
            iso_poly(t, [(-20 + 15 * math.cos(math.pi * k / 3), 30 + 15 * math.sin(math.pi * k / 3), 0) for k in range(6)], "wireop")
        elif i == 1:
            iso_curve(t, sp, "ln")
            p = sp[21]
            dot(t, p, 4)
            q = sp[22]
            arrow(t, p, (p[0] + 6 * (q[0] - p[0]), p[1] + 6 * (q[1] - p[1]), p[2] + 6 * (q[2] - p[2])))
        elif i == 2:
            iso_curve(t, sp, "ln")
            for k in range(0, 61, 6):
                dot(t, sp[k], 2.8)
        else:
            iso_poly(t, [(-30, -18, 0), (30, -18, 0), (30, 18, 0), (-30, 18, 0)], "dprev")
            for d in (6, 12, 18):
                iso_poly(t, [(-30 - d, -18 - d, 0), (30 + d, -18 - d, 0), (30 + d, 18 + d, 0), (-30 - d, 18 + d, 0)], "wireop")
    return tiles(lang, [("MAKE", "做曲线"), ("READ", "读曲线"), ("DIVIDE", "等分"), ("OFFSET", "偏移")], caps, draw)


def ch09(lang):
    caps = {"en": ["8 against 5: the last repeats", "Every with every", "The same count: a ladder", "A whole list: one run"],
            "zh": ["8 对 5：短的重复最后一项", "每一项对每一项", "数量一样：一架梯子", "要整个列表：只跑一次"]}

    def draw(i, t):
        A = [(-50 + 14 * k, -25, 0) for k in range(8)]
        B = [(-50 + 14 * k, 25, 0) for k in range(5)]
        if i in (0, 1, 3):
            for p in A:
                dot(t, p, 2.6, "ink")
        if i in (0, 1):
            for p in B:
                dot(t, p, 2.6, "ink")
        if i == 0:
            for k, a in enumerate(A):
                b = B[min(k, 4)]
                iso_line(t, a, b, "wireop" if k >= 4 else "ln")
        elif i == 1:
            for a in A:
                for b in B:
                    iso_line(t, a, b, "wireop")
        elif i == 2:
            for k in range(8):
                a, b = (-50 + 14 * k, -25, 4 * math.sin(k)), (-50 + 14 * k, 25, 6 + 4 * math.cos(k))
                iso_line(t, a, b, "wireop")
                dot(t, a, 2, "ink")
                dot(t, b, 2, "ink")
        else:
            iso_curve(t, A, "wireop")
    return tiles(lang, [("LONGEST", "最长列表"), ("CROSS", "交叉"), ("LADDER", "梯子"), ("WHOLE", "整列")], caps, draw)


def ch10(lang):
    caps = {"en": ["Series: start and step", "Range: n numbers in a domain", "Random: same seed, same list", "Seen in their order"],
            "zh": ["Series：起点加步长", "Range：区间里取 n 个", "Random：种子一样，列表一样", "按顺序看它们"]}
    import random
    rnd = random.Random(4)
    R = [(rnd.uniform(-50, 50), rnd.uniform(-50, 50), 0) for _ in range(12)]

    def draw(i, t):
        if i == 0:
            numline(t, 100, 0, 100, ticks=[0, 15, 30, 45, 60, 75, 90])
        elif i == 1:
            numline(t, 100, 0, 100, span=(0, 100), ticks=[0, 25, 50, 75, 100])
        elif i == 2:
            ground(t)
            for p in R:
                dot(t, p, 2.8)
        else:
            ground(t)
            for a, b in zip(R, R[1:]):
                arrow(t, a, b)
            for k, p in enumerate(R):
                dot(t, p, 2.4, "ink")
    return tiles(lang, [("SERIES", "数列"), ("RANGE", "范围"), ("RANDOM", "随机"), ("ORDER", "顺序")], caps, draw)


def ch11(lang):
    caps = {"en": ["Sorted by a key", "Shifted by one", "Woven: A, B, A, B", "Cut into parts"],
            "zh": ["按一个键排序", "错开一位", "交织：A、B、A、B", "切成几段"]}
    import random
    rnd = random.Random(9)
    R = [(rnd.uniform(-50, 50), rnd.uniform(-50, 50), 0) for _ in range(12)]

    def draw(i, t):
        A = [(-50 + 12 * k, -22, 0) for k in range(9)]
        B = [(-50 + 12 * k, 22, 8) for k in range(9)]
        if i == 0:
            S = sorted(R, key=lambda p: math.hypot(p[0] + 60, p[1] + 60))
            iso_curve(t, R, "dprev h")
            iso_curve(t, S, "wireop")
            for p in R:
                dot(t, p, 2.2, "ink")
        elif i in (1, 2):
            for p in A + B:
                dot(t, p, 2.2, "ink")
            if i == 1:
                for a, b in zip(A, B[1:]):
                    iso_line(t, a, b, "wireop")
                for a, b in zip(A, B):
                    iso_line(t, a, b, "dprev h")
            else:
                W = [p for ab in zip(A, B) for p in ab]
                iso_curve(t, W, "wireop")
        else:
            for row in range(3):
                ps = [(-50 + 12 * k, -30 + 30 * row, 0) for k in range(9)]
                iso_curve(t, ps, "wireop")
                for p in ps:
                    dot(t, p, 2, "ink")
    return tiles(lang, [("SORT", "排序"), ("SHIFT", "错位"), ("WEAVE", "交织"), ("PARTITION", "分段")], caps, draw)


def surf(u, v):
    return (-50 + 100 * u, -40 + 80 * v, 14 * math.sin(math.pi * v) + 6 * math.sin(2 * math.pi * u))


def ch12(lang):
    caps = {"en": ["Three curves", "Lofted into a surface", "U, V: a point and its normal", "Posts along the normals"],
            "zh": ["三条曲线", "放样成一个面", "U、V：一个点和它的法向", "沿法向立杆"]}

    def draw(i, t):
        n = 24
        for v in (0, 0.5, 1):
            iso_curve(t, [surf(k / n, v) for k in range(n + 1)], "wireop" if i == 0 else "ln")
        if i >= 1:
            for k in range(0, n + 1, 4):
                iso_curve(t, [surf(k / n, j / 12) for j in range(13)], "wireop" if i == 1 else "thin")
        if i == 2:
            p = surf(0.3, 0.6)
            dot(t, p, 4)
            arrow(t, p, (p[0], p[1] - 4, p[2] + 26))
        if i == 3:
            for a in range(0, 7):
                for b in range(0, 5):
                    p = surf(a / 6, b / 4)
                    h = 6 + 10 * (1 - math.hypot(a / 6 - 0.2, b / 4 - 0.7))
                    iso_line(t, p, (p[0], p[1] - 2, p[2] + h), "wireop")
    return tiles(lang, [("CURVES", "曲线"), ("LOFT", "放样"), ("EVALUATE", "取点"), ("POSTS", "立杆")], caps, draw)


def ch13(lang):
    caps = {"en": ["5 X against 4 Y: one row", "Y grafted: 4 branches of 5", "One curve per branch", "Flipped: 5 branches of 4"],
            "zh": ["5 个 X 对 4 个 Y：只有一排", "嫁接 Y：4 枝，每枝 5 个", "每一枝一条曲线", "翻转：5 枝，每枝 4 个"]}

    def draw(i, t):
        X = [-48 + 24 * k for k in range(5)]
        Y = [-36 + 24 * k for k in range(4)]
        if i == 0:
            for k, x in enumerate(X):
                dot(t, (x, Y[min(k, 3)], 0), 2.8)
            for x in X:
                for y in Y:
                    dot(t, (x, y, 0), 1.2, "ink")
        else:
            for y in Y:
                for x in X:
                    dot(t, (x, y, 0), 2.4, "ink")
            if i == 1:
                for y in Y:
                    iso_poly(t, [(-56, y - 5, 0), (56, y - 5, 0), (56, y + 5, 0), (-56, y + 5, 0)], "wireop")
            elif i == 2:
                for y in Y:
                    iso_curve(t, [(x, y, 0) for x in X], "wireop")
            else:
                for x in X:
                    iso_curve(t, [(x, y, 0) for y in Y], "wireop")
                for y in Y:
                    iso_curve(t, [(x, y, 0) for x in X], "dprev h")
    return tiles(lang, [("LIST", "列表"), ("GRAFT", "嫁接"), ("PER BRANCH", "每枝一次"), ("FLIP", "翻转")], caps, draw)


def box2d(t, x, y, w, h, cls="ln", label=None):
    t.items.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="4" class="%s"/>' % (x, y, w, h, cls))
    if label:
        t.items.append('<text x="%.1f" y="%.1f" text-anchor="middle">%s</text>' % (x + w / 2, y + h / 2 + 3.5, label))


def ch14(lang):
    caps = {"en": ["Inputs are variables", "The code runs", "Same-named variable out", "Saved: a node of its own"],
            "zh": ["输入就是变量", "代码运行", "同名变量就是输出", "存成一种自己的节点"]}

    def draw(i, t):
        box2d(t, 30, 40, 50, 22, "wireop" if i == 0 else "ln", "n")
        box2d(t, 30, 90, 50, 22, "wireop" if i == 0 else "ln", "r")
        box2d(t, 96, 50, 60, 70, "wireop" if i == 1 else ("wireop" if i == 3 else "ln"), "{ js }")
        box2d(t, 172, 66, 44, 22, "wireop" if i == 2 else "ln", "pts")
        t.line((80, 51), (96, 70), "thin")
        t.line((80, 101), (96, 100), "thin")
        t.line((156, 77), (172, 77), "thin")
        if i == 3:
            t.items.append('<rect x="22" y="30" width="200" height="100" rx="8" class="dprev"/>')
        for k in range(10):
            a = 2 * math.pi * k / 10
            t.circle((126 + 26 * math.cos(a), 170 + 11 * math.sin(a)), 2.2, "opdot" if i >= 2 else "ink")
    return tiles(lang, [("IN", "输入"), ("RUN", "运行"), ("OUT", "输出"), ("SAVE", "存种类")], caps, draw)


def ch15(lang):
    caps = {"en": ["Frames say what each part does", "A part packed into one node", "Saved in My Nodes", "Tidied, timed, checked"],
            "zh": ["注释框写出每一段做什么", "一段打包成一个节点", "存进“我的节点”", "排整齐、看用时、查问题"]}
    nodes = [(20, 40), (20, 100), (80, 40), (140, 40), (140, 100), (190, 70)]

    def draw(i, t):
        for k, (x, y) in enumerate(nodes):
            box2d(t, x, y, 34, 22, "dprev h" if (i in (1, 2) and k in (2, 3)) else "ln")
        if i == 0:
            t.items.append('<rect x="12" y="30" width="112" height="44" rx="6" class="wireop"/>')
            t.items.append('<rect x="130" y="30" width="100" height="102" rx="6" class="wireop"/>')
        if i in (1, 2):
            box2d(t, 72, 32, 110, 38, "wireop", "f(x)")
        if i == 2:
            box2d(t, 140, 150, 80, 30, "wireop", "My Nodes")
            t.line((150, 70), (175, 150), "wireop")
        if i == 3:
            for k in range(5):
                t.items.append('<rect x="%d" y="%d" width="12" height="%d" class="ov-op"/>' % (50 + 28 * k, 190 - 6 * k, 4 + 6 * k))
    return tiles(lang, [("FRAMES", "注释框"), ("SUBNET", "子网"), ("MY NODES", "我的节点"), ("CHECK", "检查")], caps, draw)


def ch16(lang):
    caps = {"en": ["Day arcs through the year", "The sun at one hour", "The shadow it casts", "Hours of sun on each face"],
            "zh": ["一年里每天太阳走的弧", "某一时刻的太阳", "它投下的影子", "每个面晒到几小时"]}

    def draw(i, t):
        if i:
            iso_circle(t, (0, 0, 0), 55, "thin")
        if i == 0:  # seen from the south: one arc a day, low in winter, high in summer
            for d in range(5):
                r, h = 62 + 6 * d, 24 + 14 * d
                t.path("M " + " L ".join("%.1f %.1f" % (t.ox + r * math.cos(a), t.oy + 30 - h * math.sin(a))
                                         for a in [math.pi * k / 30 for k in range(31)]), "wireop")
            t.line((t.ox - 100, t.oy + 30), (t.ox + 100, t.oy + 30), "ln")
            return
        if i >= 1:
            t.solid(-8, -8, 0, 16, 16, 24)
            sun = (40, -30, 50)
            if i == 1:
                arrow(t, sun, (8, -8, 24))
                dot(t, sun, 5)
            if i == 2:
                iso_poly(t, [(-8, 8, 0), (8, 8, 0), (8, -8, 0), (-22, 22, 0), (-38, 38, 0), (-22, 38, 0), (-8, 8, 0)], "ov-op t")
                iso_poly(t, [(-8, 8, 0), (8, -8, 0), (-14, 30, 0), (-30, 46, 0)], "wireop")
            if i == 3:
                f = t.faces(-8, -8, 0, 16, 16, 24)
                t.poly(f["rt"], "ov-op")
                t.poly(f["top"], "ov-op t")
    return tiles(lang, [("SUN PATH", "日照路径"), ("POSITION", "太阳位置"), ("SHADOW", "阴影"), ("HOURS", "日照时数")], caps, draw)


def ch17(lang):
    caps = {"en": ["Ask in plain words", "One build call", "Explain and check", "Change the named sliders"],
            "zh": ["用平常的话提要求", "一次 build 调用", "讲解、查问题", "改有名字的滑块"]}

    def draw(i, t):
        if i == 0:
            box2d(t, 20, 50, 190, 60, "wireop", "a twisting tower, 18 floors" if lang == "en" else "一座扭转的塔，18 层")
        else:
            for k, (x, y) in enumerate([(20, 40), (20, 100), (80, 70), (140, 70), (190, 70)]):
                box2d(t, x, y, 34, 22, "wireop" if i == 1 else "ln")
            for a, b in [((54, 51), (80, 80)), ((54, 111), (80, 82)), ((114, 81), (140, 81)), ((174, 81), (190, 81))]:
                t.line(a, b, "wireop" if i == 1 else "thin")
            if i == 2:
                t.items.append('<rect x="12" y="30" width="216" height="104" rx="6" class="wireop"/>')
            if i == 3:
                box2d(t, 20, 40, 34, 22, "wireop", "18→30")
        for k in range(8 if i < 3 else 12):
            y = 220 - 6 * k
            t.line((170, y), (210, y), "ln")
    return tiles(lang, [("ASK", "提要求"), ("BUILD", "搭图"), ("EXPLAIN", "讲解"), ("PARAMS", "改参数")], caps, draw)


CHAPTERS = {"02": ch02, "03": ch03, "04": ch04, "05": ch05, "06": ch06, "07": ch07, "08": ch08, "09": ch09, "10": ch10,
            "11": ch11, "12": ch12, "13": ch13, "14": ch14, "15": ch15, "16": ch16, "17": ch17}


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
