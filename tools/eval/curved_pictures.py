#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59E-2 (docs/commands/batch59_curved_architecture.md "59E 给 AI" item 5): the curved-architecture scoring tasks'
reference pictures, drawn here from our own geometry (no photograph, no named building, nothing from the style
library's works): a shaded axonometric of quads, painter's order, written as SVG and turned into PNG by macOS's
qlmanage. The pictures are never committed: they go to the folder given (the scratchpad).

  curved_pictures.py OUTDIR            draws c59_01 ... c59_05 (OUTDIR/c59_0N.png)
"""
import math
import os
import random
import subprocess
import sys

SIZE = 800


def rot(p, a):
    c, s = math.cos(a), math.sin(a)
    return (p[0] * c - p[1] * s, p[0] * s + p[1] * c)


class Picture:
    """Quads in metres, z up; seen from the south-west above (axonometric), shaded by a light from the north-west."""

    def __init__(self, azimuth=-35, elevation=28):
        self.quads = []  # (points, colour, outline)
        self.under = []  # drawn first (the ground)
        self.lines = []
        self.az, self.el = math.radians(azimuth), math.radians(elevation)

    def quad(self, pts, colour="#e8e6e0", outline="#333"):
        self.quads.append((pts, colour, outline))

    def line(self, a, b, colour="#333", width=1.0):
        self.lines.append((a, b, colour, width))

    def view(self, p):
        x, y = rot((p[0], p[1]), self.az)
        # screen x, screen y (up), depth (larger: nearer the eye)
        return x, p[2] * math.cos(self.el) + y * math.sin(self.el), -y * math.cos(self.el) + p[2] * math.sin(self.el)

    def shade(self, pts, colour):
        a, b, c = pts[0], pts[1], pts[2]
        u = [b[i] - a[i] for i in range(3)]
        v = [c[i] - a[i] for i in range(3)]
        n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
        ln = math.sqrt(sum(x * x for x in n)) or 1
        n = [x / ln for x in n]
        light = (-0.45, 0.35, 0.82)
        k = abs(sum(n[i] * light[i] for i in range(3)))
        k = 0.55 + 0.45 * k
        r, g, bb = int(colour[1:3], 16), int(colour[3:5], 16), int(colour[5:7], 16)
        return "#%02x%02x%02x" % (int(r * k), int(g * k), int(bb * k))

    def svg(self, title):
        pts = [self.view(p) for q in self.quads + self.under for p in q[0]] + [self.view(p) for l in self.lines for p in l[:2]]
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
        s = 0.86 * SIZE / max(x1 - x0, y1 - y0)
        ox, oy = SIZE / 2 - s * (x0 + x1) / 2, SIZE / 2 + s * (y0 + y1) / 2 + 10

        def to(p):
            v = self.view(p)
            return "%.1f,%.1f" % (ox + s * v[0], oy - s * v[1])

        out = ['<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">' % (SIZE, SIZE, SIZE, SIZE),
               '<rect width="%d" height="%d" fill="#fbfbf8"/>' % (SIZE, SIZE)]
        order = self.under + sorted(self.quads, key=lambda q: sum(self.view(p)[2] for p in q[0]) / len(q[0]))
        for q, colour, outline in order:
            out.append('<polygon points="%s" fill="%s" stroke="%s" stroke-width="0.6" stroke-linejoin="round"/>' % (
                " ".join(to(p) for p in q), self.shade(q, colour), outline))
        for a, b, colour, width in self.lines:
            out.append('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="%s" stroke-width="%.1f"/>' % (
                *to(a).split(","), *to(b).split(","), colour, width))
        out.append('<text x="24" y="%d" font-family="Helvetica" font-size="18" fill="#555">%s</text>' % (SIZE - 24, title))
        out.append("</svg>")
        return "\n".join(out)


def ground(pic, w, d, margin=8):
    pic.under.append(([(-margin, -margin, -0.05), (w + margin, -margin, -0.05), (w + margin, d + margin, -0.05), (-margin, d + margin, -0.05)], "#f1f0ea", "#bbb"))


def flowing_centre():
    pic = Picture()
    L, D, H = 60.0, 35.0, 18.0
    ground(pic, L, D)
    nu, nv = 28, 20
    def p(i, j):
        t = i / nu  # along the length
        a = 2 * math.pi * j / nv
        # a section: a rounded rectangle-ish ellipse, lower and narrower toward both ends, swaying, lifted at one end
        rise = 0.55 + 0.45 * math.sin(math.pi * t) + 0.18 * math.sin(2 * math.pi * t)
        half_d = D / 2 * (0.55 + 0.45 * math.sin(math.pi * (0.1 + 0.8 * t)))
        sway = 4.0 * math.sin(math.pi * t * 1.2)
        ca, sa = math.cos(a), math.sin(a)
        e = 0.6
        y = D / 2 + sway + half_d * math.copysign(abs(ca) ** e, ca)
        z = max(0.0, H * rise * (0.5 + 0.5 * math.copysign(abs(sa) ** e, sa)))
        return (t * L, y, z)
    for i in range(nu):
        for j in range(nv):
            q = [p(i, j), p(i + 1, j), p(i + 1, j + 1), p(i, j + 1)]
            if all(v[2] <= 0.01 for v in q):
                continue
            pic.quad(q, "#e9e7e2", "#9a9892")
    # ribbon windows following the form: lines on the side seen
    return pic.svg("A flowing cultural centre (about 60 x 35 m, 18 m high)")


def twisted_tower():
    pic = Picture(elevation=18)
    W, H, n, turn = 30.0, 90.0, 30, math.radians(45)
    ground(pic, W, W, 14)
    r = 3.0
    def ring(k):
        z = H * k / n
        a = turn * k / n
        pts = []
        # a rounded square: corners rounded by r
        for cx, cy, a0 in ((W - r, W - r, 0), (r, W - r, 90), (r, r, 180), (W - r, r, 270)):
            for s in range(4):
                t = math.radians(a0 + 90 * s / 3)
                pts.append((cx + r * math.cos(t), cy + r * math.sin(t)))
        out = []
        for x, y in pts:
            dx, dy = rot((x - W / 2, y - W / 2), a)
            out.append((W / 2 + dx, W / 2 + dy, z))
        return out
    rings = [ring(k) for k in range(n + 1)]
    m = len(rings[0])
    for k in range(n):
        for i in range(m):
            q = [rings[k][i], rings[k][(i + 1) % m], rings[k + 1][(i + 1) % m], rings[k + 1][i]]
            pic.quad(q, "#dfe6ea" if k % 1 == 0 else "#dfe6ea", "#7d8a92")
    pic.quad(rings[n][:m // 2 + 1], "#e8e8e4")
    pic.quad([rings[n][0]] + rings[n][m // 2:], "#e8e8e4")
    return pic.svg("A residential tower: 30 x 30 m, 90 m, the plates turning 45 degrees in all")


def walkable_housing():
    pic = Picture(azimuth=-55, elevation=30)
    L, D = 24.0, 60.0  # x across, y the length rising to the north
    z0, z1 = 4.0, 9.0
    ground(pic, L, D)
    pic.quad([(0, 0, 0), (L, 0, 0), (L, 0, z0), (0, 0, z0)], "#eae6dc")  # south end
    pic.quad([(0, 0, 0), (0, D, 0), (0, D, z1), (0, 0, z0)], "#eae6dc")  # west side
    pic.quad([(L, 0, 0), (L, D, 0), (L, D, z1), (L, 0, z0)], "#eae6dc")  # east side
    pic.quad([(0, D, 0), (L, D, 0), (L, D, z1), (0, D, z1)], "#eae6dc")  # north end
    nseg = 12
    for k in range(nseg):  # the roof, a green walkable slope in bands
        y0, y1 = D * k / nseg, D * (k + 1) / nseg
        za, zb = z0 + (z1 - z0) * k / nseg, z0 + (z1 - z0) * (k + 1) / nseg
        pic.quad([(0, y0, za), (L, y0, za), (L, y1, zb), (0, y1, zb)], "#9fbf7a", "#6f8f55")
    for x in (0.4, L - 0.4):  # railings
        pic.line((x, 0, z0 + 1.1), (x, D, z1 + 1.1), "#333", 1.4)
        for k in range(0, 31):
            y = D * k / 30
            z = z0 + (z1 - z0) * k / 30
            pic.line((x, y, z), (x, y, z + 1.1), "#555", 0.6)
    for x in [2 + 4 * i for i in range(6)]:  # windows on the south end
        pic.quad([(x, -0.02, 1.0), (x + 2.4, -0.02, 1.0), (x + 2.4, -0.02, 3.2), (x, -0.02, 3.2)], "#7d93a3")
    return pic.svg("Housing 24 x 60 m: a roof to walk up (about 1:12), railings, rising north")


def crumpled_hall():
    pic = Picture(azimuth=-30, elevation=26)
    L, D, H = 50.0, 35.0, 16.0
    ground(pic, L, D)
    rnd = random.Random(7)
    nu, nv = 22, 16
    bumps = [(rnd.uniform(0, L), rnd.uniform(0, D), rnd.uniform(3, 7), rnd.uniform(-2.2, 2.6)) for _ in range(14)]
    def p(i, j):
        t, a = i / nu, 2 * math.pi * j / nv
        x = t * L
        ca, sa = math.cos(a), math.sin(a)
        y = D / 2 + D / 2 * 0.92 * math.copysign(abs(ca) ** 0.5, ca)
        z = max(0.0, H * (0.55 + 0.45 * math.copysign(abs(sa) ** 0.5, sa)) * (0.75 + 0.25 * math.sin(math.pi * t)))
        for bx, by, br, bh in bumps:
            d = math.hypot(x - bx, y - by)
            if d < br and z > 1:
                z += bh * (1 - d / br) ** 2
                y += 0.3 * bh * (1 - d / br) * math.copysign(1, y - D / 2)
        # a fold along a diagonal
        f = (x * 0.6 - y * 0.8) / 12.0
        z += 1.4 * abs(math.sin(f * math.pi)) if z > 1 else 0
        return (x, y, max(0.0, z))
    for i in range(nu):
        for j in range(nv):
            a, b, c, d = p(i, j), p(i + 1, j), p(i + 1, j + 1), p(i, j + 1)
            if all(v[2] <= 0.01 for v in (a, b, c, d)):
                continue
            pic.quad([a, b, c], "#c9ccd0", "#6c7075")
            pic.quad([a, c, d], "#c9ccd0", "#6c7075")
    return pic.svg("An exhibition hall about 50 x 35 m, 16 m: crumpled metal panels")


def pixel_housing():
    pic = Picture(azimuth=-30, elevation=24)
    cell = 5.0
    nx, ny, nz = 9, 3, 6
    ground(pic, nx * cell, ny * cell, 10)
    rnd = random.Random(3)
    cells = set()
    for i in range(nx):
        for j in range(ny):
            for k in range(nz):
                cells.add((i, j, k))
    for k in (2, 3):  # a hole through for the view
        for i in (4, 5):
            for j in range(ny):
                cells.discard((i, j, k))
    for k in range(nz):  # terraces stepping down to the south
        for j in range(ny):
            if j == 0 and k >= 3 or j == 1 and k >= 5:
                cells.discard((0 + 0, j, k)) if False else None
    for i in range(nx):
        for k in range(nz):
            if k >= 4:
                cells.discard((i, 0, k))
            if k >= 5:
                cells.discard((i, 1, k))
    for _ in range(4):
        cells.discard((rnd.randrange(nx), rnd.randrange(ny), rnd.randrange(1, nz)))
    pushed = {(1, 0, 1), (7, 0, 2), (3, 0, 3)}
    colours = {"hole": "#e8562a", "terrace": "#86b05a", "push": "#e8562a", "plain": "#f3f1ec", "rand": "#f0a830"}
    def colour(c):
        i, j, k = c
        if c in pushed:
            return colours["push"]
        if (i in (3, 6) and 2 <= k <= 3):
            return colours["hole"]
        if (j == 1 and k == 4) or (j == 2 and k == 5):
            return colours["terrace"]
        return colours["plain"] if rnd.random() > 0.08 else colours["rand"]
    def box(x0, y0, z0, s, col):
        x1, y1, z1 = x0 + s, y0 + s, z0 + s
        P = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0), (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]
        for f in ((0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7), (4, 5, 6, 7)):
            pic.quad([P[v] for v in f], col, "#555")
    for c in sorted(cells, key=lambda c: (c[2], -c[1], c[0])):
        i, j, k = c
        dy = -2.5 if c in pushed else 0
        box(i * cell, j * cell + dy, k * cell, cell, colour(c))
    return pic.svg("Pixel-stacked housing: 45 x 15 m, 30 m, 5 m cells, a view hole, terraces to the south")


DRAW = {"c59_01": flowing_centre, "c59_02": twisted_tower, "c59_03": walkable_housing, "c59_04": crumpled_hall, "c59_05": pixel_housing}


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for name, f in DRAW.items():
        svg = os.path.join(out, name + ".svg")
        with open(svg, "w", encoding="utf-8") as fh:
            fh.write(f())
        subprocess.run(["qlmanage", "-t", "-s", str(SIZE), "-o", out, svg], capture_output=True)
        png = os.path.join(out, name + ".png")
        if os.path.exists(svg + ".png"):
            os.replace(svg + ".png", png)
        print(png if os.path.exists(png) else "no picture: " + name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
