# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The two tutorial books' covers, in Chinese and English (batch 58).

    python3 tools/tutorial_book/cover.py [--out build/tutorial_book]

Writes cover-<book>_<lang>.html and .pdf into OUT. The pictures are computed here, as line drawings in the books'
own grammar: black ink, fine lines, and one red element that means "this one" (the same red as the marks and step
numbers inside). The Sophicfire book: a stack of sections turning and narrowing as they rise, one section red. The
node book: a field of circles sized by their distance to one point, the point red (chapter 4's attractor).
"""
import argparse
import math
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import build_book  # noqa: E402  (the PDF printer)

INK = "#17191c"
RED = "#E8472B"
GREY = "#8a8f96"


STOPS = [(0.00, (43, 91, 255)), (0.30, (124, 58, 252)), (0.55, (255, 61, 127)), (0.78, (232, 71, 43)),
         (1.00, (255, 184, 48))]   # electric blue, violet, pink, the books' red, amber
PAPER = "#0d0e12"
LIGHT = "#eef0f4"


def ramp(t):
    """A colour along the cover's ramp, t in 0..1."""
    t = min(1.0, max(0.0, t))
    for (t0, c0), (t1, c1) in zip(STOPS, STOPS[1:]):
        if t <= t1:
            f = (t - t0) / (t1 - t0)
            return "#%02x%02x%02x" % tuple(round(a + (b - a) * f) for a, b in zip(c0, c1))
    return "#%02x%02x%02x" % STOPS[-1][1]


def iso(x, y, z):
    """An axonometric view from the south-west, a little above: x to the lower right, y to the upper right."""
    a = math.radians(30)
    return ((x - y) * math.cos(a), -(x + y) * math.sin(a) * 0.82 - z)


def svg(paths, w, h, pad=8):
    xs = [p[0] for d, _, _ in paths for p in d]
    ys = [p[1] for d, _, _ in paths for p in d]
    x0, y0, x1, y1 = min(xs) - pad, min(ys) - pad, max(xs) + pad, max(ys) + pad
    s = min(w / (x1 - x0), h / (y1 - y0))
    ox, oy = (w - (x1 - x0) * s) / 2 - x0 * s, (h - (y1 - y0) * s) / 2 - y0 * s
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %g %g" width="%gmm" height="%gmm">' % (w, h, w, h),
           '<defs><filter id="glow" x="-20%" y="-20%" width="140%" height="140%">'
           '<feGaussianBlur stdDeviation="1.6"/></filter></defs>']
    lines, glows = [], []
    for d, colour, width in paths:
        pts = " ".join("%.2f,%.2f" % (ox + x * s, oy + y * s) for x, y in d)
        tpl = ('<polyline points="%s" fill="none" stroke="%s" stroke-width="%g" stroke-linejoin="round" '
               'stroke-linecap="round"/>')
        lines.append(tpl % (pts, colour, width))
        glows.append(tpl % (pts, colour, width * 3.2))
    out.append('<g filter="url(#glow)" opacity=".55">%s</g>' % "".join(glows))
    out.append("<g>%s</g>" % "".join(lines))
    out.append("</svg>")
    return "\n".join(out)


def tower():
    """Sections of a soft square (a superellipse), each a little smaller and turned a little more than the one below.
    Only the half of each section that faces the viewer is drawn (by its normal), plus the whole top one, so the
    stack reads as a solid; the two outlines are where the sections turn away."""
    n, rings, height, e = 480, 72, 330.0, 0.55
    view = (-1 / math.sqrt(2), -1 / math.sqrt(2))   # towards the viewer, on the ground plane
    red_k = round(rings * 0.382)

    def section(t):
        r = 44 * (1 - 0.30 * t) * (1 + 0.06 * math.sin(math.pi * t))
        turn = math.radians(95 * (3 * t * t - 2 * t * t * t))   # eased: still at the foot and at the top
        pts, nors = [], []
        for i in range(n):
            u = 2 * math.pi * i / n
            c, s = math.cos(u), math.sin(u)
            x, y = r * math.copysign(abs(c) ** e, c), r * math.copysign(abs(s) ** e, s)
            # the outward normal of the superellipse |x|^p + |y|^p = r^p, p = 2/e
            pe = 2 / e
            nx = math.copysign(abs(x) ** (pe - 1), x) if x else 0.0
            ny = math.copysign(abs(y) ** (pe - 1), y) if y else 0.0
            ct, st = math.cos(turn), math.sin(turn)
            pts.append((x * ct - y * st, x * st + y * ct))
            nors.append((nx * ct - ny * st, nx * st + ny * ct))
        return pts, nors

    paths, left, right = [], [], []
    for k in range(rings + 1):
        t = k / rings
        z = t * height
        pts, nors = section(t)
        facing = [nx * view[0] + ny * view[1] > 0 for nx, ny in nors]
        colour, width = (LIGHT, 1.1) if k == red_k else (ramp(t), 0.42)
        if k == rings:
            ring = [iso(x, y, z) for x, y in pts] + [iso(pts[0][0], pts[0][1], z)]
            paths.append((ring, ramp(1.0), 0.7))
        else:
            start = next(i for i in range(n) if facing[i] and not facing[i - 1])
            run = []
            for j in range(n + 1):
                i = (start + j) % n
                if facing[i]:
                    run.append(iso(pts[i][0], pts[i][1], z))
                elif run:
                    break
            paths.append((run, colour, width))
        # the outline: the turning points where facing changes
        turns = [iso(pts[i][0], pts[i][1], z) for i in range(n) if facing[i] != facing[i - 1]]
        if len(turns) >= 2:
            turns.sort(key=lambda p: p[0])
            left.append(turns[0])
            right.append(turns[-1])
    left.sort(key=lambda p: -p[1])
    right.sort(key=lambda p: -p[1])
    paths.append((left, LIGHT, 0.5))
    paths.append((right, LIGHT, 0.5))
    return paths


def iso_high(x, y, z):
    """The same view from higher up (the ground less foreshortened)."""
    a = math.radians(30)
    return ((x - y) * math.cos(a), -(x + y) * math.sin(a) * 1.45 - z)


def field():
    """A square field of circles lying on the ground; each one's radius grows with its distance to one point."""
    m, step = 19, 10.0
    ax, ay = 5.2 * step, 12.4 * step
    far = math.hypot(m * step, m * step)
    paths = []
    for i in range(m):
        for j in range(m):
            cx, cy = i * step, j * step
            d = math.hypot(cx - ax, cy - ay)
            r = 0.35 + 4.6 * (d / far) ** 0.9
            pts = [iso_high(cx + r * math.cos(2 * math.pi * q / 64), cy + r * math.sin(2 * math.pi * q / 64), 0)
                   for q in range(65)]
            paths.append((pts, ramp(1 - d / far * 1.25), 0.55))
    # the attractor: a red dot, and a red hair-line up from it
    dot = [iso_high(ax + 1.3 * math.cos(2 * math.pi * q / 32), ay + 1.3 * math.sin(2 * math.pi * q / 32), 0)
           for q in range(33)]
    for rr in (0.4, 0.8, 1.2):
        paths.append(([iso_high(ax + rr * math.cos(2 * math.pi * q / 32), ay + rr * math.sin(2 * math.pi * q / 32), 0)
                       for q in range(33)], LIGHT, 0.9))
    paths.append((dot, LIGHT, 1.0))
    paths.append(([iso_high(ax, ay, 0), iso_high(ax, ay, 46)], LIGHT, 0.6))
    return paths


def circle_pts(cx, cy, r, n=64, proj=None, z=0.0):
    if proj:
        return [proj(cx + r * math.cos(2 * math.pi * q / n), cy + r * math.sin(2 * math.pi * q / n), z) for q in range(n + 1)]
    return [(cx + r * math.cos(2 * math.pi * q / n), cy + r * math.sin(2 * math.pi * q / n)) for q in range(n + 1)]


def knot(c0=0.0, c1=0.6):
    """A (2,3) torus knot drawn as a ribbon of seven strands around its centre line."""
    def k(t):
        r = 2 + math.cos(3 * t)
        return (r * math.cos(2 * t), r * math.sin(2 * t), -math.sin(3 * t))
    n, paths = 900, []
    cen = [k(2 * math.pi * i / n) for i in range(n + 1)]
    for s_ in range(5):
        ph = math.pi * (s_ / 4 - 0.5)
        pts = []
        for i in range(n + 1):
            p0, p1 = cen[i], cen[(i + 1) % n]
            tx, ty, tz = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
            ln = math.sqrt(tx * tx + ty * ty + tz * tz) or 1
            tx, ty, tz = tx / ln, ty / ln, tz / ln
            # a normal: the radial direction in plan, made square to the tangent
            rx, ry, rz = p0[0], p0[1], 0.0
            d = rx * tx + ry * ty + rz * tz
            nx, ny, nz = rx - d * tx, ry - d * ty, rz - d * tz
            ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1
            nx, ny, nz = nx / ln, ny / ln, nz / ln
            bx, by, bz = ty * nz - tz * ny, tz * nx - tx * nz, tx * ny - ty * nx
            w = 0.30
            a = ph
            x = p0[0] + w * (nx * math.cos(a) + bx * math.sin(a))
            y = p0[1] + w * (ny * math.cos(a) + by * math.sin(a))
            z = p0[2] + w * (nz * math.cos(a) + bz * math.sin(a))
            pts.append(iso(x * 10, y * 10, z * 10))
        paths.append((pts, ramp(c0 + (c1 - c0) * s_ / 4), 0.34))
    return paths


def terrain(c0=0.15, c1=0.95):
    """Lines across a hilly ground, front to back, each hidden behind the ones in front (a skyline test)."""
    def h(x, y):
        return (9 * math.exp(-((x - 30) ** 2 + (y - 40) ** 2) / 260) + 6 * math.exp(-((x - 62) ** 2 + (y - 22) ** 2) / 180)
                + 1.6 * math.sin(x / 6.0) * math.cos(y / 7.5))
    cols, rows = 220, 34
    horizon = [1e9] * (cols + 1)
    paths = []
    for j in range(rows):
        y = j * 2.6
        run, out = [], []
        for i in range(cols + 1):
            x = i * 90.0 / cols
            sx, sy = x + y * 0.55, -y * 0.42 - h(x, y)
            if sy < horizon[i] - 0.05:
                horizon[i] = sy
                run.append((sx, sy))
            else:
                if len(run) > 1:
                    out.append(run)
                run = []
        if len(run) > 1:
            out.append(run)
        for r in out:
            paths.append((r, ramp(c0 + (c1 - c0) * j / rows), 0.3))
    return paths


def rosette(c0=0.55, c1=0.95):
    """Compass work: a circle, six circles through its centre, and their rings outwards (the sixfold rosette)."""
    paths = []
    R = 20.0
    paths.append((circle_pts(0, 0, R, 120), LIGHT, 0.45))
    for k_ in range(6):
        a = math.pi / 3 * k_
        paths.append((circle_pts(R * math.cos(a), R * math.sin(a), R, 120), ramp(c0 + (c1 - c0) * k_ / 5), 0.4))
    for k_ in range(6):
        a = math.pi / 3 * k_ + math.pi / 6
        paths.append((circle_pts(R * math.sqrt(3) * math.cos(a), R * math.sqrt(3) * math.sin(a), R, 120),
                      ramp(c0 + (c1 - c0) * (5 - k_) / 5), 0.28))
    paths.append((circle_pts(0, 0, 2 * R, 160), ramp(c1), 0.5))
    return paths


def hyperboloid(c0=0.0, c1=0.6):
    """Straight lines between two circles, each line skipping ahead: a hyperboloid made only of rulings."""
    paths, n, skip, R, H = [], 48, 15, 18.0, 46.0
    for i in range(n):
        a0 = 2 * math.pi * i / n
        a1 = 2 * math.pi * (i + skip) / n
        paths.append(([iso(R * math.cos(a0), R * math.sin(a0), 0), iso(R * math.cos(a1), R * math.sin(a1), H)],
                      ramp(c0 + (c1 - c0) * i / n), 0.3))
        a1 = 2 * math.pi * (i - skip) / n
        paths.append(([iso(R * math.cos(a0), R * math.sin(a0), 0), iso(R * math.cos(a1), R * math.sin(a1), H)],
                      ramp(c1 - (c1 - c0) * i / n), 0.22))
    for z, c in ((0, c0), (H, c1)):
        paths.append(([iso(R * math.cos(2 * math.pi * q / 120), R * math.sin(2 * math.pi * q / 120), z) for q in range(121)],
                      LIGHT, 0.45))
    return paths


def saddle(c0=0.1, c1=0.7):
    """A saddle surface as its two families of lines."""
    paths, n = [], 16
    def z(x, y):
        return (x * x - y * y) / 40.0
    for i in range(n + 1):
        u = -20 + 40 * i / n
        paths.append(([iso_high(u, v, z(u, v)) for v in [-20 + 40 * q / 40 for q in range(41)]], ramp(c0 + (c1 - c0) * i / n), 0.32))
        paths.append(([iso_high(v, u, z(v, u)) for v in [-20 + 40 * q / 40 for q in range(41)]], ramp(c1 - (c1 - c0) * i / n), 0.32))
    return paths


def phyllo(c0=0.3, c1=1.0):
    """Points by the golden angle, each a small circle growing outwards (chapter 14's sunflower)."""
    paths, n = [], 260
    ga = math.pi * (3 - math.sqrt(5))
    for i in range(1, n):
        r = 1.6 * math.sqrt(i)
        a = i * ga
        paths.append((circle_pts(r * math.cos(a), r * math.sin(a), 0.25 + 0.0042 * i, 20), ramp(c0 + (c1 - c0) * i / n), 0.3))
    return paths


def graph():
    """A small node graph: boxes with ports, joined by curved wires."""
    boxes = [(0, 8, 18, 10), (0, 30, 18, 10), (32, 16, 20, 14), (66, 4, 18, 10), (66, 30, 18, 12)]
    paths = []
    for x, y, w, h in boxes:
        rr = 1.6
        pts = []
        for cx, cy, a0 in ((x + w - rr, y + rr, -90), (x + w - rr, y + h - rr, 0), (x + rr, y + h - rr, 90), (x + rr, y + rr, 180)):
            pts += [(cx + rr * math.cos(math.radians(a0 + d)), cy + rr * math.sin(math.radians(a0 + d))) for d in range(0, 91, 15)]
        pts.append(pts[0])
        paths.append((pts, LIGHT, 0.35))
        paths.append(([(x + 2.4, y + 3.2), (x + w * 0.62, y + 3.2)], LIGHT, 0.3))
    def wire(a, b, c):
        (x0, y0), (x1, y1) = a, b
        pts = []
        for q in range(41):
            t = q / 40
            dx = (x1 - x0) * 0.5
            px = (1 - t) ** 3 * x0 + 3 * (1 - t) ** 2 * t * (x0 + dx) + 3 * (1 - t) * t * t * (x1 - dx) + t ** 3 * x1
            py = (1 - t) ** 3 * y0 + 3 * (1 - t) ** 2 * t * y0 + 3 * (1 - t) * t * t * y1 + t ** 3 * y1
            pts.append((px, py))
        paths.append((pts, ramp(c), 0.55))
    wire((18, 13), (32, 20), 0.2)
    wire((18, 35), (32, 26), 0.45)
    wire((52, 21), (66, 9), 0.7)
    wire((52, 25), (66, 36), 0.9)
    for x, y in ((18, 13), (18, 35), (32, 20), (32, 26), (52, 21), (52, 25), (66, 9), (66, 36)):
        paths.append((circle_pts(x, y, 0.9, 16), LIGHT, 0.4))
    return paths


def fit(paths, box):
    """Paths scaled and centred into a box (x, y, w, h) in millimetres on the page."""
    xs = [p[0] for d, _, _ in paths for p in d]
    ys = [p[1] for d, _, _ in paths for p in d]
    x0, y0, x1, y1 = min(xs), min(ys), max(xs), max(ys)
    bx, by, bw, bh = box
    s = min(bw / (x1 - x0), bh / (y1 - y0))
    ox, oy = bx + (bw - (x1 - x0) * s) / 2 - x0 * s, by + (bh - (y1 - y0) * s) / 2 - y0 * s
    return [([(ox + x * s, oy + y * s) for x, y in d], c, w) for d, c, w in paths]


GRID = {"left": 18.0, "top": 30.0, "width": 174.0, "height": 158.0, "cols": 3, "rows": 3, "gutter": 4.0}


def cell_box(col, row, cs=1, rs=1):
    g = GRID
    cw = (g["width"] - (g["cols"] - 1) * g["gutter"]) / g["cols"]
    rh = (g["height"] - (g["rows"] - 1) * g["gutter"]) / g["rows"]
    x = g["left"] + col * (cw + g["gutter"])
    y = g["top"] + row * (rh + g["gutter"])
    return x, y, cs * cw + (cs - 1) * g["gutter"], rs * rh + (rs - 1) * g["gutter"]


def page_art(cells, lang):
    """One SVG over the page: a 3 x 3 grid of framed cells under the top rule, each with a numbered caption and its
    drawing fitted inside (drawn twice: a soft glow, then the line)."""
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 210 297" width="210mm" height="297mm" class="page-art">',
           '<defs><filter id="glow" x="-10%" y="-10%" width="120%" height="120%"><feGaussianBlur stdDeviation="1.2"/>'
           '</filter></defs>']
    frames, lines, glows = [], [], []
    tpl = ('<polyline points="%s" fill="none" stroke="%s" stroke-width="%g" stroke-linejoin="round" '
           'stroke-linecap="round"/>')
    for n_, (fn, (col, row, cs, rs), label) in enumerate(sorted(cells, key=lambda c: (c[1][1], c[1][0])), 1):
        x, y, w, h = cell_box(col, row, cs, rs)
        frames.append('<rect x="%.2f" y="%.2f" width="%.2f" height="%.2f" fill="#ffffff" fill-opacity=".03" '
                      'stroke="#eef0f4" stroke-opacity=".2" stroke-width=".18"/>' % (x, y, w, h))
        for cx, cy, dx, dy in ((x, y, 1, 1), (x + w, y, -1, 1), (x, y + h, 1, -1), (x + w, y + h, -1, -1)):
            frames.append('<polyline points="%.2f,%.2f %.2f,%.2f %.2f,%.2f" fill="none" stroke="#eef0f4" '
                          'stroke-opacity=".75" stroke-width=".25"/>' % (cx + 2.4 * dx, cy, cx, cy, cx, cy + 2.4 * dy))
        frames.append('<text x="%.2f" y="%.2f" font-family="SF Mono, Menlo, PingFang SC, monospace" font-size="2.1" '
                      'letter-spacing=".3" fill="#eef0f4" fill-opacity=".8">%02d  %s</text>' % (x + 3.2, y + 5.4, n_, label[lang]))
        pad = 7.0
        for d, colour, width in fit(fn(), (x + pad, y + pad + 2.5, w - 2 * pad, h - 2 * pad - 2.5)):
            pts = " ".join("%.2f,%.2f" % (px, py) for px, py in d)
            lines.append(tpl % (pts, colour, width))
            glows.append(tpl % (pts, colour, width * 3.0))
    out.append("".join(frames))
    out.append('<g filter="url(#glow)" opacity=".55">%s</g>' % "".join(glows))
    out.append("<g>%s</g></svg>" % "".join(lines))
    return "\n".join(out)


def backdrop(kind):
    """The page behind the drawings: a fine grid (the modelling book) or a dot grid (the node book), fading out,
    and a few large faint circles, so the ground is never one flat colour."""
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 210 297" width="210mm" height="297mm" class="backdrop">',
           '<defs><radialGradient id="fade" cx="50%" cy="38%" r="70%"><stop offset="0" stop-color="#fff" stop-opacity="1"/>'
           '<stop offset="1" stop-color="#fff" stop-opacity="0"/></radialGradient>'
           '<mask id="m"><rect width="210" height="297" fill="url(#fade)"/></mask></defs><g mask="url(#m)">']
    if kind == "grid":
        for i in range(0, 211, 6):
            out.append('<line x1="%d" y1="0" x2="%d" y2="297" stroke="#fff" stroke-opacity="%s" stroke-width=".12"/>'
                       % (i, i, ".10" if i % 30 == 0 else ".05"))
        for j in range(0, 298, 6):
            out.append('<line x1="0" y1="%d" x2="210" y2="%d" stroke="#fff" stroke-opacity="%s" stroke-width=".12"/>'
                       % (j, j, ".10" if j % 30 == 0 else ".05"))
    else:
        for i in range(3, 211, 5):
            for j in range(3, 298, 5):
                out.append('<circle cx="%d" cy="%d" r=".28" fill="#fff" fill-opacity=".14"/>' % (i, j))
    out.append("</g>")
    out.append("</svg>")
    return "\n".join(out)



BOOKS = {
    "sophicfire": {
        "art": [(tower, (1, 0, 1, 3), {"zh": "截面 · 扭转", "en": "SECTIONS · TWIST"}),
                (knot, (0, 0, 1, 1), {"zh": "环面纽结", "en": "TORUS KNOT"}),
                (rosette, (0, 1, 1, 1), {"zh": "尺规作图", "en": "COMPASS"}),
                (terrain, (0, 2, 1, 1), {"zh": "地形", "en": "TERRAIN"}),
                (hyperboloid, (2, 0, 1, 1), {"zh": "直纹面", "en": "RULED SURFACE"}),
                (saddle, (2, 1, 1, 1), {"zh": "曲面", "en": "SURFACE"}),
                (phyllo, (2, 2, 1, 1), {"zh": "生成", "en": "GENERATIVE"})],
        "back": "grid",
        "bg": "radial-gradient(ellipse 75% 50% at 50% 36%, rgba(120,70,255,.30), rgba(0,0,0,0) 70%), linear-gradient(165deg, #1d2463 0%, #2a1d63 45%, #4a1747 100%)",
        "zh": {"title": ["Sophicfire", "教程"], "sub": "从界面到用 AI 建模", "count": "三十四章",
               "edition": "中文版", "kind": "建模软件教程", "author": "王文栋　著"},
        "en": {"title": ["Sophicfire", "A Guide"], "sub": "From the interface to modelling with AI", "count": "34 chapters",
               "edition": "English edition", "kind": "A modelling guide", "author": "Wendong Wang"},
    },
    "nodes": {
        "art": [(field, (0, 0, 2, 2), {"zh": "吸引子：距离驱动大小", "en": "ATTRACTOR · DISTANCE TO SIZE"}),
                (graph, (2, 0, 1, 1), {"zh": "节点图", "en": "NODE GRAPH"}),
                (phyllo, (2, 1, 1, 1), {"zh": "黄金角", "en": "GOLDEN ANGLE"}),
                (knot, (2, 2, 1, 1), {"zh": "曲线", "en": "CURVES"}),
                (saddle, (0, 2, 1, 1), {"zh": "曲面", "en": "SURFACES"}),
                (terrain, (1, 2, 1, 1), {"zh": "数值场", "en": "FIELDS"})],
        "back": "dots",
        "bg": "radial-gradient(ellipse 75% 50% at 50% 38%, rgba(255,90,120,.22), rgba(0,0,0,0) 70%), linear-gradient(165deg, #0e3a4a 0%, #172a66 50%, #31195e 100%)",
        "zh": {"title": ["节点", "教程"], "sub": "用节点图建模：从一个点到 AI", "count": "二十三章 · 附节点索引",
               "edition": "中文版", "kind": "Sophicfire 节点编辑器", "author": "王文栋　著"},
        "en": {"title": ["Nodes", "A Guide"], "sub": "Modelling with node graphs, from one point to AI",
               "count": "23 chapters · node index", "edition": "English edition", "kind": "The Sophicfire node editor", "author": "Wendong Wang"},
    },
}

CSS = """
@page { size: 210mm 297mm; margin: 0; }
* { box-sizing: border-box; margin: 0; padding: 0; }
html, body { width: 210mm; height: 297mm; color: %(light)s; }
body { font-family: "Avenir Next", "PingFang SC", "Helvetica Neue", sans-serif; -webkit-font-smoothing: antialiased; }
.sheet { position: relative; width: 210mm; height: 297mm; overflow: hidden; }
.top { position: absolute; left: 18mm; right: 18mm; top: 16mm; display: flex; justify-content: space-between;
       font-size: 7.6pt; letter-spacing: .22em; text-transform: uppercase; color: %(light)s; }
.top .mark { display: inline-block; width: 2.4mm; height: 2.4mm; background: %(red)s; margin-right: 2.6mm;
             vertical-align: -.2mm; }
.top .right { color: #9aa0aa; }
.rule { position: absolute; left: 18mm; right: 18mm; top: 22mm; border-top: .2mm solid rgba(238,240,244,.35); }
.backdrop, .page-art { position: absolute; left: 0; top: 0; }
.top, .rule, .title, .foot { z-index: 2; }
.title { position: absolute; left: 18mm; right: 18mm; bottom: 31mm; }
.title h1 { font-family: "Iowan Old Style", "Songti SC", Georgia, serif; font-weight: 600; font-size: 58pt;
            line-height: 1.02; letter-spacing: -.01em; color: #fff; }
.title h1 .second { font-weight: 400; color: #ff5470; }
:lang(zh) .title h1 { font-size: 60pt; line-height: 1.08; letter-spacing: .02em; }
.title .sub { margin-top: 6mm; font-size: 12.5pt; color: #c3c8d0; letter-spacing: .01em; }
:lang(zh) .title .sub { letter-spacing: .06em; }
.title .author { margin-top: 2.4mm; font-size: 10pt; color: #8f96a1; letter-spacing: .08em; }
.foot { position: absolute; left: 18mm; right: 18mm; bottom: 16mm; display: flex; justify-content: space-between;
        border-top: .2mm solid rgba(238,240,244,.35); padding-top: 3mm; font-size: 7.6pt; letter-spacing: .14em;
        text-transform: uppercase; color: #9aa0aa; }
.foot .count { color: %(light)s; }
""" % {"paper": PAPER, "light": LIGHT, "red": RED}


def cover_html(book, lang):
    b = BOOKS[book]
    t = b[lang]
    art = page_art(b["art"], lang)
    back = backdrop(b["back"])
    return """<!DOCTYPE html>
<html lang="%(lang)s"><head><meta charset="utf-8"><title>%(t0)s %(t1)s</title><style>%(css)s</style></head>
<body><div class="sheet" style="background: %(bg)s">
<div class="top"><span><span class="mark"></span>Sophicfire</span><span class="right">%(kind)s</span></div>
<div class="rule"></div>
%(back)s
%(art)s
<div class="title"><h1>%(t0)s<br><span class="second">%(t1)s</span></h1><p class="sub">%(sub)s</p><p class="author">%(author)s</p></div>
<div class="foot"><span class="count">%(count)s</span><span>%(edition)s · 2026</span></div>
</div></body></html>
""" % {"lang": lang, "css": CSS, "art": art, "t0": t["title"][0], "t1": t["title"][1], "sub": t["sub"],
       "count": t["count"], "edition": t["edition"], "kind": t["kind"], "author": t["author"], "bg": b["bg"], "back": back}


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=os.path.join(REPO, "build", "tutorial_book"))
    ap.add_argument("--no-pdf", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    exe = None if a.no_pdf else build_book.printer(a.out)
    for book in BOOKS:
        for lang in ("zh", "en"):
            html = os.path.join(a.out, "cover-%s_%s.html" % (book, lang))
            with open(html, "w", encoding="utf-8") as f:
                f.write(cover_html(book, lang))
            if exe:
                pdf = html[:-5] + ".pdf"
                subprocess.run([exe, html, pdf, "0", "0", "0", "0"], check=True)
                print(pdf)


if __name__ == "__main__":
    main()
