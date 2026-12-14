#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-2: the step diagrams of the Sophicfire book, part one (chapters 1-13), in the user's diagram grammar (the
pieces of tools/tutorial_book/diagrams.py: white ground, black outlines, red = what the step does, black dashes = the
step before, red dashes = what is taken away). One SVG per language in docs/tutorials/book/img/<lang>/<chapter>/.

    python3 tools/tutorial_book/shots/basics_diagrams.py
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from diagrams import OUT, REPO, Svg, Tile, esc  # noqa: E402

TW, TH = 232, 250


def T(lang, en, zh):
    return en if lang == "en" else "%s  %s" % (en, zh)


def tiles(lang, names, caps, draw, cols=None, sc=0.95, th=TH):
    """A row (or rows) of tiles: names [(EN, 中文)], captions {"en": [...], "zh": [...]}, draw(t, i) fills tile i."""
    n = len(names)
    cols = cols or n
    rows = (n + cols - 1) // cols
    svg = Svg(cols * TW, rows * th)
    for i, (en, zh) in enumerate(names):
        t = Tile(svg, i, T(lang, en, zh), caps[lang][i], TW, th, cols, sc)
        draw(t, i)
        t.close()
    return svg


def plan(t, x, y):
    """A point of a plan drawing (x right, y up) in a tile, about its middle."""
    return (t.ox + x, t.oy - y)


def dot(t, p, cls="opdot", r=3):
    t.circle(p, r, cls)


def label(t, p, text, dx=6, dy=-6):
    t.items.append('<text x="%.1f" y="%.1f">%s</text>' % (p[0] + dx, p[1] + dy, esc(text)))


# ---------------------------------------------------------------------------------------------- 1 the command line
def d01(lang):
    names = [("NAME", "命令名"), ("CORNER", "第一个角"), ("CORNER", "对角"), ("HEIGHT", "高度")]
    caps = {"en": ["Type Box, press Return", "Answer: 0,0,0", "Answer: 40,30,0", "Answer: 20, and the box is made"],
            "zh": ["打 Box，回车", "回答：0,0,0", "回答：40,30,0", "回答：20，盒子就做好了"]}
    W, D, H = 64, 46, 32

    def draw(t, i):
        P = t.P
        if i == 0:
            t.items.append('<rect x="%.1f" y="%.1f" width="120" height="26" class="thin"/>' % (t.ox - 60, t.oy - 30))
            t.items.append('<text x="%.1f" y="%.1f" class="big">Box</text>' % (t.ox - 50, t.oy - 12))
            t.line((t.ox - 14, t.oy - 25), (t.ox - 14, t.oy - 9), "wireop")
            return
        base = [P(0, 0, 0), P(W, 0, 0), P(W, D, 0), P(0, D, 0)]
        if i == 1:
            t.poly(base, "dprev h")
            dot(t, P(0, 0, 0))
        elif i == 2:
            t.poly(base, "wireop")
            dot(t, P(0, 0, 0), "ink")
            dot(t, P(W, D, 0))
        else:
            t.solid(0, 0, 0, W, D, H)
            t.overlay(0, 0, 0, W, D, H, "ov-op")
            t.fat(P(W, D, 0), P(W, D, H + 2), 3)
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 2 snaps, coordinates
def d02(lang):
    names = [("END MID", "端点 中点"), ("CEN QUAD", "中心 四分点"), ("INT", "交点"), ("PERP", "垂足")]
    caps = {"en": ["Ends and middles of lines", "A circle's centre and quarters", "Where two curves cross",
                   "Square onto a curve"],
            "zh": ["线的两端和中间", "圆心和圆上的四个四分点", "两条线相交的地方", "垂直落到线上"]}

    def draw(t, i):
        a, b = plan(t, -70, -40), plan(t, 70, -40)
        c = plan(t, 0, 25)
        R = 32
        t.line(a, b, "ln")
        t.circle(c, R, "ln")
        if i == 0:
            for p in (a, b):
                t.items.append('<rect x="%.1f" y="%.1f" width="8" height="8" class="ov-op"/>' % (p[0] - 4, p[1] - 4))
            m = ((a[0] + b[0]) / 2, a[1])
            t.poly([(m[0], m[1] - 6), (m[0] - 6, m[1] + 4), (m[0] + 6, m[1] + 4)], "ov-op")
        elif i == 1:
            dot(t, c, "opdot", 4)
            for k in range(4):
                q = (c[0] + R * math.cos(k * math.pi / 2), c[1] - R * math.sin(k * math.pi / 2))
                t.poly([(q[0], q[1] - 5), (q[0] + 5, q[1]), (q[0], q[1] + 5), (q[0] - 5, q[1])], "ov-op")
        elif i == 2:
            l1, l2 = plan(t, -60, 50), plan(t, 60, -10)
            t.line(l1, l2, "ln")
            # where the line meets the circle
            dx, dy = l2[0] - l1[0], l2[1] - l1[1]
            fx, fy = l1[0] - c[0], l1[1] - c[1]
            A, B, C = dx * dx + dy * dy, 2 * (fx * dx + fy * dy), fx * fx + fy * fy - R * R
            disc = math.sqrt(max(B * B - 4 * A * C, 0))
            for s in (-1, 1):
                u = (-B + s * disc) / (2 * A)
                q = (l1[0] + u * dx, l1[1] + u * dy)
                t.line((q[0] - 5, q[1] - 5), (q[0] + 5, q[1] + 5), "wireop")
                t.line((q[0] - 5, q[1] + 5), (q[0] + 5, q[1] - 5), "wireop")
        else:
            p0 = plan(t, -10, 20)
            q = (p0[0], a[1])
            t.line(p0, q, "wireop")
            dot(t, p0, "ink")
            t.poly([(q[0], q[1] - 9), (q[0] + 9, q[1] - 9), (q[0] + 9, q[1])], "thin")
    return tiles(lang, names, caps, draw)


def d02_coords(lang):
    names = [("ABSOLUTE", "绝对"), ("RELATIVE", "相对"), ("POLAR", "极坐标")]
    caps = {"en": ["60,0: measured from the origin", "r0,30: from the last point", "r20<135: a length and an angle"],
            "zh": ["60,0：从原点量", "r0,30：从上一个点量", "r20<135：长度和角度"]}

    def draw(t, i):
        o = plan(t, -60, -40)
        p1 = plan(t, 30, -40)
        p2 = plan(t, 30, 5)
        p3 = (p2[0] - 30 * math.cos(math.radians(45)) * 1.0, p2[1] - 30 * math.sin(math.radians(45)))
        t.line((o[0] - 10, o[1]), (o[0] + 120, o[1]), "guide")
        t.line((o[0], o[1] + 10), (o[0], o[1] - 110), "guide")
        dot(t, o, "ink")
        label(t, o, "0,0", -18, 14)
        if i == 0:
            t.line(o, p1, "wireop")
            dot(t, p1)
        elif i == 1:
            t.line(o, p1, "dprev")
            t.line(p1, p2, "wireop")
            dot(t, p2)
        else:
            t.line(o, p1, "dprev")
            t.line(p1, p2, "dprev")
            t.line(p2, p3, "wireop")
            t.line(p2, (p2[0] + 30, p2[1]), "guide")
            t.path("M %.1f %.1f A 16 16 0 0 0 %.1f %.1f" % (p2[0] + 16, p2[1], p2[0] - 11.3, p2[1] - 11.3), "thin")
            label(t, p2, "135°", 8, -14)
            dot(t, p3)
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 3 window and crossing
def d03(lang):
    names = [("WINDOW", "框选"), ("CROSSING", "交叉选")]
    caps = {"en": ["Left to right: only what is wholly inside", "Drag right to left: all it touches"],
            "zh": ["从左往右拖：整个在框里的才选中", "从右往左拖：碰到的都选中"]}

    def draw(t, i):
        boxes = [(-80, -30, 34, 34), (-20, -10, 34, 34), (40, 10, 34, 34)]
        sel = [True, False, False] if i == 0 else [True, True, False]
        for k, (x, y, w, h) in enumerate(boxes):
            a, b = plan(t, x, y), plan(t, x + w, y + h)
            pts = [a, (b[0], a[1]), b, (a[0], b[1])]
            t.poly(pts, "bt")
            if sel[k]:
                t.poly(pts, "ov-op t")
        a, b = plan(t, -90, -40), plan(t, 0, 30)
        rect = [a, (b[0], a[1]), b, (a[0], b[1])]
        t.poly(rect, "wireop" if i == 0 else "dcut")
        start, end = (a, b) if i == 0 else (b, a)
        t.fat((start[0] + (6 if i == 0 else -6), start[1]), (end[0] + (-6 if i == 0 else 6), end[1]), 2.2)
    svg = tiles(lang, names, caps, draw)
    return svg


# ---------------------------------------------------------------------------------------------- 4 Curve and InterpCrv
def d04(lang):
    names = [("POINTS", "五个点"), ("CURVE", "控制点曲线"), ("INTERPCRV", "内插曲线")]
    caps = {"en": ["The same five points", "Curve: they pull it, it passes near", "InterpCrv: it passes through each"],
            "zh": ["同样五个点", "Curve：点拉着线，线从附近过", "InterpCrv：线穿过每一个点"]}
    P5 = [(-80, -30), (-40, 30), (0, -30), (40, 30), (80, -30)]

    def bez(ps, n=60):
        # a uniform cubic B-spline through clamped ends (the look of Curve)
        q = [ps[0], ps[0]] + ps + [ps[-1], ps[-1]]
        out = []
        for s in range(len(q) - 3):
            for k in range(n // 4 + 1):
                u = k / (n // 4)
                b0, b1, b2, b3 = (1 - u) ** 3 / 6, (3 * u ** 3 - 6 * u ** 2 + 4) / 6, (-3 * u ** 3 + 3 * u ** 2 + 3 * u + 1) / 6, u ** 3 / 6
                out.append(tuple(b0 * q[s][j] + b1 * q[s + 1][j] + b2 * q[s + 2][j] + b3 * q[s + 3][j] for j in range(2)))
        return out

    def cat(ps, n=16):
        q = [ps[0]] + ps + [ps[-1]]
        out = []
        for s in range(1, len(q) - 2):
            for k in range(n + 1):
                u = k / n
                out.append(tuple(0.5 * ((2 * q[s][j]) + (-q[s - 1][j] + q[s + 1][j]) * u + (2 * q[s - 1][j] - 5 * q[s][j] + 4 * q[s + 1][j] - q[s + 2][j]) * u * u
                                        + (-q[s - 1][j] + 3 * q[s][j] - 3 * q[s + 1][j] + q[s + 2][j]) * u ** 3) for j in range(2)))
        return out

    def draw(t, i):
        pts = [plan(t, x, y) for x, y in P5]
        if i == 1:
            t.path("M " + " L ".join("%.1f %.1f" % p for p in pts), "dprev h")
            t.path("M " + " L ".join("%.1f %.1f" % plan(t, *p) for p in bez(P5)), "wireop")
        elif i == 2:
            t.path("M " + " L ".join("%.1f %.1f" % plan(t, *p) for p in cat(P5)), "wireop")
        for p in pts:
            dot(t, p, "ink", 3)
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 5 surfaces from curves
def d05(lang):
    names = [("EXTRUDE", "挤出"), ("LOFT", "放样"), ("REVOLVE", "旋转"), ("SWEEP", "扫掠")]
    caps = {"en": ["One curve pushed straight", "A surface through several curves", "A profile turned round an axis",
                   "A section run along a rail"],
            "zh": ["一条线沿直线推出去", "一张面穿过几条线", "一条轮廓绕轴转一圈", "截面沿着路径走"]}

    def ring(t, cx, cy, z, r, n=48):
        return [t.P(cx + r * math.cos(2 * math.pi * k / n), cy + r * math.sin(2 * math.pi * k / n), z) for k in range(n)]

    def draw(t, i):
        P = t.P
        if i == 0:
            wave = [P(-40 + k * 2, 10 * math.sin(k / 40 * 2 * math.pi), 0) for k in range(41)]
            top = [(p[0], p[1] - 50) for p in wave]
            t.poly(wave + top[::-1], "ov-op t")
            t.path("M " + " L ".join("%.1f %.1f" % p for p in wave), "ln")
            t.path("M " + " L ".join("%.1f %.1f" % p for p in top), "wireop")
            t.line(wave[0], top[0], "wireop")
            t.line(wave[-1], top[-1], "wireop")
            t.fat(P(0, 0, 8), P(0, 0, 44), 3)
        elif i == 1:
            rs = [(0, 34), (34, 46), (66, 22), (90, 32)]
            for z, r in rs:
                t.poly(ring(t, 0, 0, z - 45, r), "ln")
            for k in (0, 12, 24, 36):
                a = 2 * math.pi * k / 48
                t.path("M " + " L ".join("%.1f %.1f" % P(r * math.cos(a), r * math.sin(a), z - 45) for z, r in rs), "wireop")
        elif i == 2:
            t.line(P(0, 0, -40), P(0, 0, 50), "guide")
            prof = [(30, -30), (30, -26), (34, -5), (40, 20)]
            t.path("M " + " L ".join("%.1f %.1f" % P(x, 0, z) for x, z in prof), "ln")
            for x, z in prof[1:]:
                t.poly(ring(t, 0, 0, z, x), "wireop")
            t.poly(ring(t, 0, 0, -30, 30), "dprev h")
        else:
            rail = [P(-70 + k * 3.5, 26 * math.sin(k / 40 * math.pi * 1.5), k * 1.6 - 32) for k in range(41)]
            t.path("M " + " L ".join("%.1f %.1f" % p for p in rail), "ln")
            for k in (0, 10, 20, 30, 40):
                c = rail[k]
                t.items.append('<ellipse cx="%.1f" cy="%.1f" rx="9" ry="16" class="%s"/>' % (c[0], c[1], "ln" if k == 0 else "wireop"))
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 6 Booleans
def d06(lang):
    names = [("BEFORE", "原来"), ("UNION", "并"), ("DIFFERENCE", "差"), ("INTERSECTION", "交")]
    caps = {"en": ["A block and a post through it", "Both become one solid", "The post taken out of the block",
                   "Only where both are"],
            "zh": ["一个块，一根柱子穿过它", "两个合成一个实体", "从块里减去柱子", "只留两者都占的地方"]}
    W, D, H = 60, 44, 30

    def draw(t, i):
        if i == 0:
            t.solid(0, 0, 0, W, D, H)
            t.solid(40, 28, -8, 24, 24, H + 16)
            t.overlay(40, 28, -8, 24, 24, H + 16, "ov-op")
        elif i == 1:
            t.solid(0, 0, 0, W, D, H)
            t.solid(40, 28, -8, 24, 24, H + 16)
            t.overlay(0, 0, 0, W, D, H, "ov-op t")
            t.overlay(40, 28, -8, 24, 24, H + 16, "ov-op t")
        elif i == 2:
            t.solid(0, 0, 0, W, D, H)
            t.pocket(40, 28, H, 20, 16, H)
            t.ghost(40, 28, -8, 24, 24, H + 16, "cut")
        else:
            t.ghost(0, 0, 0, W, D, H, "prev")
            t.solid(40, 28, 0, 20, 16, H)
            t.overlay(40, 28, 0, 20, 16, H, "ov-op")
    return tiles(lang, names, caps, draw, sc=0.9)


# ---------------------------------------------------------------------------------------------- 7 SubD
def d07(lang):
    names = [("CAGE", "笼子"), ("SMOOTH", "光顺"), ("EXTRUDE", "挤出面"), ("CREASE", "折边")]
    caps = {"en": ["A box of a few faces: the cage", "Drawn smooth from the cage",
                   "A face pulled: the form follows", "A crease keeps an edge sharp"],
            "zh": ["几块面的盒子：控制笼", "光顺显示：笼子拉出的曲面", "拉出一块面：形跟着走", "折边让一条边保持锐利"]}

    def blob(t, cx, cy, rx, ry, cls):
        t.items.append('<ellipse cx="%.1f" cy="%.1f" rx="%.1f" ry="%.1f" class="%s"/>' % (cx, cy, rx, ry, cls))

    def draw(t, i):
        W = 60
        if i == 0:
            t.solid(0, 0, 0, W, W, 40)
            for k in (20, 40):
                t.line(t.P(k, 0, 40), t.P(k, W, 40), "thin")
                t.line(t.P(0, k, 40), t.P(W, k, 40), "thin")
            return
        c = t.P(30, 30, 20)
        if i >= 1:
            t.wire(0, 0, 0, W, W, 40, "dprev h")
            blob(t, c[0], c[1], 48, 36, "bt")
        if i >= 2:
            top = t.P(30, 30, 75)
            t.path("M %.1f %.1f C %.1f %.1f %.1f %.1f %.1f %.1f" % (c[0] - 26, c[1] - 26, c[0] - 14, c[1] - 30, top[0] - 14, top[1] + 6, top[0], top[1]), "wireop")
            t.path("M %.1f %.1f C %.1f %.1f %.1f %.1f %.1f %.1f" % (c[0] + 26, c[1] - 26, c[0] + 14, c[1] - 30, top[0] + 14, top[1] + 6, top[0], top[1]), "wireop")
            t.fat((c[0], c[1] - 36), (top[0], top[1] + 14), 2.4)
        if i == 3:
            t.path("M %.1f %.1f L %.1f %.1f L %.1f %.1f" % (c[0] - 48, c[1] + 4, c[0], c[1] + 30, c[0] + 48, c[1] + 4), "wireop")
            blob(t, c[0], c[1], 48, 36, "dprev h")
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 8 three kinds of shape
def d08(lang):
    names = [("NURBS", "NURBS"), ("MESH", "网格"), ("SUBD", "SubD")]
    caps = {"en": ["Exact curves and surfaces", "Flat faces only: for print and exchange",
                   "A cage of faces, drawn smooth"],
            "zh": ["精确的曲线和曲面", "全是平的小面：轻，适合打印和交换", "一圈面做笼子，显示成光顺"]}

    def draw(t, i):
        c = (t.ox, t.oy - 4)
        R = 56
        if i == 0:
            t.circle(c, R, "bt")
            for k in (-2, -1, 1, 2):
                t.items.append('<ellipse cx="%.1f" cy="%.1f" rx="%.1f" ry="%.1f" class="thin"/>' % (c[0], c[1] + k * 22, R * math.sqrt(1 - (k * 22 / R) ** 2), 6))
            t.circle(c, R, "wireop")
        elif i == 1:
            n = 10
            ps = [(c[0] + R * math.cos(2 * math.pi * k / n), c[1] + R * math.sin(2 * math.pi * k / n)) for k in range(n)]
            t.poly(ps, "bt")
            for k in range(n):
                t.line(c, ps[k], "thin")
            t.poly(ps, "wireop")
        else:
            s = R * 0.78
            sq = [(c[0] - s, c[1] - s), (c[0] + s, c[1] - s), (c[0] + s, c[1] + s), (c[0] - s, c[1] + s)]
            t.poly(sq, "dprev h")
            t.circle(c, R * 0.92, "bt")
            t.circle(c, R * 0.92, "wireop")
            for p in sq:
                dot(t, p, "ink", 2.5)
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 9 transforms
def d09(lang):
    names = [("MOVE", "移动"), ("ROTATE", "旋转"), ("SCALE", "缩放"), ("MIRROR", "镜像")]
    caps = {"en": ["From a point to a point", "Round a centre, by an angle", "From an origin, by a factor",
                   "A copy across a line"],
            "zh": ["从一点到另一点", "绕一个中心，转一个角度", "从一个基点，按倍数", "沿一条线翻过去复制"]}

    def sq(t, x, y, w, h, rot=0.0, cls="bt"):
        cx, cy = x + w / 2, y + h / 2
        ps = []
        for (px, py) in [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]:
            dx, dy = px - cx, py - cy
            a = math.radians(rot)
            ps.append(plan(t, cx + dx * math.cos(a) - dy * math.sin(a), cy + dx * math.sin(a) + dy * math.cos(a)))
        t.poly(ps, cls)
        return ps

    def draw(t, i):
        if i == 0:
            sq(t, -70, -20, 40, 30, cls="dprev")
            sq(t, 20, 10, 40, 30)
            sq(t, 20, 10, 40, 30, cls="ov-op t")
            t.fat(plan(t, -45, -5), plan(t, 35, 25), 2.4)
        elif i == 1:
            sq(t, -20, -20, 60, 30, cls="dprev")
            ps = sq(t, -20, -20, 60, 30, 35)
            t.poly(ps, "ov-op t")
            dot(t, plan(t, 10, -5), "ink")
        elif i == 2:
            sq(t, -60, -40, 50, 40, cls="dprev")
            t.poly([plan(t, -60, -40), plan(t, 30, -40), plan(t, 30, 32), plan(t, -60, 32)], "bt")
            t.poly([plan(t, -60, -40), plan(t, 30, -40), plan(t, 30, 32), plan(t, -60, 32)], "ov-op t")
            dot(t, plan(t, -60, -40), "ink")
        else:
            t.line(plan(t, 0, -60), plan(t, 0, 60), "guide")
            t.poly([plan(t, -70, -30), plan(t, -20, -30), plan(t, -20, 20), plan(t, -50, 30)], "bt")
            t.poly([plan(t, 70, -30), plan(t, 20, -30), plan(t, 20, 20), plan(t, 50, 30)], "bt")
            t.poly([plan(t, 70, -30), plan(t, 20, -30), plan(t, 20, 20), plan(t, 50, 30)], "ov-op t")
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 10 layer, group, block
def d10(lang):
    names = [("LAYER", "图层"), ("GROUP", "组"), ("BLOCK", "块")]
    caps = {"en": ["A shelf: shown, locked, coloured together", "Picked as one, still separate objects",
                   "One definition, many placed copies"],
            "zh": ["一层架子：一起显示、锁定、上色", "一点全选中，仍是各自的物体", "一个定义，放很多份"]}

    def draw(t, i):
        if i == 0:
            for k, cls in enumerate(("bt", "bt", "bt")):
                y = 40 - k * 34
                t.poly([plan(t, -70, y), plan(t, 70, y), plan(t, 70, y - 24), plan(t, -70, y - 24)], cls)
            t.poly([plan(t, -70, 6), plan(t, 70, 6), plan(t, 70, -18), plan(t, -70, -18)], "ov-op t")
            for k in range(3):
                t.circle(plan(t, -50 + k * 30, -6), 7, "ln")
        elif i == 1:
            for k in range(3):
                t.poly([plan(t, -60 + k * 42, -20), plan(t, -30 + k * 42, -20), plan(t, -30 + k * 42, 20), plan(t, -60 + k * 42, 20)], "bt")
            t.poly([plan(t, -70, -30), plan(t, 64, -30), plan(t, 64, 30), plan(t, -70, 30)], "dcut")
            dot(t, plan(t, -45, 0))
        else:
            t.poly([plan(t, -80, 10), plan(t, -50, 10), plan(t, -50, 40), plan(t, -80, 40)], "wireop")
            for k in range(3):
                x = -20 + k * 34
                t.poly([plan(t, x, -40), plan(t, x + 24, -40), plan(t, x + 24, -16), plan(t, x, -16)], "bt")
                t.line(plan(t, -50, 25), plan(t, x + 12, -16), "guide")
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 11 Make2D
def d11(lang):
    names = [("SOLID", "实体"), ("LOOK", "看的方向"), ("LINES", "平面线")]
    caps = {"en": ["A part in 3D", "A view picked: front, top, side ...", "Its outlines, flat"],
            "zh": ["一个三维零件", "选一个方向：前、顶、侧……", "它的轮廓变成平面线，可以标尺寸"]}

    def draw(t, i):
        if i == 0:
            t.solid(-10, 0, 0, 60, 30, 8)
            t.solid(-10, 0, 8, 8, 30, 32)
        elif i == 1:
            t.solid(-10, 0, 0, 60, 30, 8)
            t.solid(-10, 0, 8, 8, 30, 32)
            t.fat(t.P(20, 90, 20), t.P(20, 36, 20), 3, "ov-arrow")
        else:
            pts = [(-60, -30), (40, -30), (40, -14), (-44, -14), (-44, 34), (-60, 34)]
            t.poly([plan(t, x, y) for x, y in pts], "wireop")
            t.line(plan(t, -60, -44), plan(t, 40, -44), "thin")
            label(t, plan(t, -16, -44), "100", 0, -3)
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 12 what to look at
def d12(lang):
    names = [("MEASURE", "量"), ("CHECK", "查"), ("LOOK", "看")]
    caps = {"en": ["Lengths, areas, volumes: numbers", "Closed, valid, clean? Edges and errors",
                   "Is it smooth? Stripes and colours"],
            "zh": ["长度、面积、体积：数字", "闭合吗？有效吗？边和错误", "顺不顺？条纹和颜色"]}

    def draw(t, i):
        if i == 0:
            t.solid(-30, -20, 0, 60, 40, 30)
            t.line(t.P(-30, 24, 0), t.P(30, 24, 0), "wireop")
            label(t, t.P(0, 30, 0), "60", -6, 16)
        elif i == 1:
            t.solid(-30, -20, 0, 60, 40, 30)
            f = t.faces(-30, -20, 0, 60, 40, 30)["top"]
            t.poly(f, "dcut")
        else:
            for k in range(7):
                x0 = -60 + k * 18
                t.path("M %.1f %.1f C %.1f %.1f %.1f %.1f %.1f %.1f" % (t.ox + x0, t.oy + 30, t.ox + x0 + 10, t.oy, t.ox + x0 - 6, t.oy - 30, t.ox + x0 + 8, t.oy - 60),
                       "wireop" if k % 2 else "ln")
    return tiles(lang, names, caps, draw)


# ---------------------------------------------------------------------------------------------- 13 files
def d13(lang):
    names = [("3DM", "3dm 文件"), ("MESH", "网格文件"), ("OTHERS", "其他")]
    caps = {"en": ["Sophicfire's own: everything kept", "STL, OBJ, glTF: shapes as triangles",
                   "Pictures, drawings, scenes: one way out"],
            "zh": ["自己的格式：什么都留着", "STL、OBJ、glTF：形变成三角面", "图片、图纸、场景：只出不进"]}

    def draw(t, i):
        t.poly([plan(t, -40, -50), plan(t, 30, -50), plan(t, 30, 40), plan(t, 10, 60), plan(t, -40, 60)], "bt")
        t.line(plan(t, 10, 60), plan(t, 10, 40), "thin")
        t.line(plan(t, 10, 40), plan(t, 30, 40), "thin")
        if i == 0:
            t.circle(plan(t, -5, 5), 18, "wireop")
            t.line(plan(t, -23, 5), plan(t, 13, 5), "wireop")
        elif i == 1:
            ps = [plan(t, -25, -25), plan(t, 15, -25), plan(t, -5, 25)]
            t.poly(ps, "wireop")
            t.line(plan(t, -5, 25), plan(t, -5, -25), "wireop")
        else:
            t.poly([plan(t, -28, -30), plan(t, 18, -30), plan(t, 18, 20), plan(t, -28, 20)], "wireop")
            t.line(plan(t, -28, -30), plan(t, -5, 0), "wireop")
            t.line(plan(t, -5, 0), plan(t, 18, -30), "wireop")
        t.fat(plan(t, 40, 5), plan(t, 78, 5), 3, "ov-arrow")
    return tiles(lang, names, caps, draw)


DIAGRAMS = [("sf01", "diagram_box.svg", d01), ("sf02", "diagram_snaps.svg", d02), ("sf02", "diagram_coords.svg", d02_coords),
            ("sf03", "diagram_window.svg", d03), ("sf04", "diagram_curve.svg", d04), ("sf05", "diagram_surfaces.svg", d05),
            ("sf06", "diagram_booleans.svg", d06), ("sf07", "diagram_subd.svg", d07), ("sf08", "diagram_kinds.svg", d08),
            ("sf09", "diagram_transforms.svg", d09), ("sf10", "diagram_layers.svg", d10), ("sf11", "diagram_make2d.svg", d11),
            ("sf12", "diagram_analysis.svg", d12), ("sf13", "diagram_files.svg", d13)]


def main():
    for lang in ("en", "zh"):
        for ch, name, fn in DIAGRAMS:
            d = os.path.join(OUT, lang, ch)
            os.makedirs(d, exist_ok=True)
            path = os.path.join(d, name)
            with open(path, "w", encoding="utf-8") as f:
                f.write(fn(lang).text())
            print(os.path.relpath(path, REPO))


if __name__ == "__main__":
    main()
