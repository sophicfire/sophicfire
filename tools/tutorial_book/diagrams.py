#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58B (docs/commands/batch58_plan.md): the explaining diagrams of the tutorial, drawn in the user's architecture
diagram grammar and written as SVG files (one per language) into docs/tutorials/book/img/<lang>/.

    python3 tools/tutorial_book/diagrams.py

The grammar, as the tutorial uses it:
- white ground, masses drawn white on top, two very light greys on the sides, black 1.5 outlines;
- red (#E8472B) means one thing: what this step does (the cutter, the wire, the points just made); red dashes with a pale
  red fill: what this step takes away;
- black dashes: how it was one step before; grey fine dashes: hidden edges and guides;
- fat black arrows: the main move; each tile changes one thing; a number, a title and one sentence under every tile.
Only the Python standard library; the isometric projection is x to the lower right, y to the lower left, z up.
"""
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(REPO, "docs", "tutorials", "book", "img")

STYLE = """
text{font-family:Menlo,"SF Mono","PingFang SC",monospace;font-size:10px;fill:#4a4f57}
text.big{font-size:12px;fill:#17191c;font-weight:700;letter-spacing:.08em}
text.step{fill:#E8472B;font-size:10px;font-weight:600}
.ln{stroke:#17191c;fill:none;stroke-width:1.1;stroke-linecap:round;stroke-linejoin:round}
.thin{stroke:#17191c;fill:none;stroke-width:.6}
.ink{fill:#17191c}
.bt{fill:#fff;stroke:#17191c;stroke-width:1.5;stroke-linejoin:round}
.bl{fill:#eef0ee;stroke:#17191c;stroke-width:1.5;stroke-linejoin:round}
.br{fill:#d3d6d2;stroke:#17191c;stroke-width:1.5;stroke-linejoin:round}
.wireop{stroke:#E8472B;fill:none;stroke-width:1.8;stroke-linejoin:round}
.dprev{stroke:#17191c;fill:none;stroke-width:1.3;stroke-dasharray:5 3.5;stroke-linecap:round}
.dprev.h{stroke-width:.9;stroke-dasharray:2.5 3.5;opacity:.6}
.hid{stroke:#4a4f57;fill:none;stroke-width:.9;stroke-dasharray:3 3;opacity:.65}
.guide{stroke:#4a4f57;fill:none;stroke-width:.7;stroke-dasharray:2 3;opacity:.7}
.dcut{stroke:#E8472B;fill:none;stroke-width:1.6;stroke-dasharray:5 3.5;stroke-linecap:round}
.dcut.h{stroke-width:1;stroke-dasharray:2 3.5;opacity:.6}
.cutf{fill:#E8472B;fill-opacity:.08;stroke:none}.cutf.t{fill-opacity:.16}
.ov-op{fill:#E8472B;fill-opacity:.85;stroke:none}.ov-op.t{fill-opacity:.55}
.ov-arrow{fill:#E8472B;fill-opacity:.7;stroke:none}
.opdot{fill:#E8472B;stroke:none}
.lg{stroke:#17191c;stroke-width:.8}
"""


class Svg:
    def __init__(self, w, h):
        self.w, self.h, self.parts = w, h, []

    def add(self, s):
        self.parts.append(s)

    def text(self):
        return ('<?xml version="1.0" encoding="UTF-8"?>\n<!-- Copyright (c) 2026 Wendong Wang -->\n'
                '<!-- SPDX-License-Identifier: MPL-2.0 -->\n'
                '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d">\n<style>%s</style>\n'
                '<rect width="100%%" height="100%%" fill="#fff"/>\n%s\n</svg>\n' % (self.w, self.h, self.w, self.h, STYLE, "\n".join(self.parts)))


def pts(ps):
    return " ".join("%.1f,%.1f" % (p[0], p[1]) for p in ps)


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


class Tile:
    """One step: a group moved to its place, its picture scaled about its middle, its words along the bottom."""

    def __init__(self, svg, i, title, cap, tw, th, cols, sc=1.0, oy=None):
        self.svg = svg
        col, row = i % cols, i // cols
        self.tw, self.th = tw, th
        self.items = []
        self.words = []
        self.gx, self.gy = col * tw, row * th
        self.sc = sc
        self.ox, self.oy = tw / 2, (oy if oy is not None else round((th - 60) / 2 + 14))
        self.words.append('<text x="16" y="%d" class="step">%02d</text>' % (th - 38, i + 1))
        self.words.append('<text x="40" y="%d" class="big">%s</text>' % (th - 38, esc(title)))
        self.words.append('<text x="16" y="%d">%s</text>' % (th - 20, esc(cap)))

    def P(self, x, y, z):
        return (self.ox + 0.866 * (x - y), self.oy + 0.5 * (x + y) - z)

    def poly(self, ps, cls):
        self.items.append('<polygon points="%s" class="%s"/>' % (pts(ps), cls))

    def line(self, a, b, cls):
        self.items.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" class="%s"/>' % (a[0], a[1], b[0], b[1], cls))

    def circle(self, c, r, cls):
        self.items.append('<circle cx="%.1f" cy="%.1f" r="%.1f" class="%s"/>' % (c[0], c[1], r, cls))

    def path(self, d, cls):
        self.items.append('<path d="%s" class="%s"/>' % (d, cls))

    # ------------------------------------------------------------------ the grammar's pieces
    def faces(self, x, y, z, w, d, h):
        P = self.P
        return {"top": [P(x, y, z + h), P(x + w, y, z + h), P(x + w, y + d, z + h), P(x, y + d, z + h)],
                "lf": [P(x, y + d, z), P(x + w, y + d, z), P(x + w, y + d, z + h), P(x, y + d, z + h)],
                "rt": [P(x + w, y, z), P(x + w, y + d, z), P(x + w, y + d, z + h), P(x + w, y, z + h)]}

    def solid(self, x, y, z, w, d, h):
        f = self.faces(x, y, z, w, d, h)
        self.poly(f["lf"], "bl")
        self.poly(f["rt"], "br")
        self.poly(f["top"], "bt")

    def overlay(self, x, y, z, w, d, h, cls="ov-op"):
        f = self.faces(x, y, z, w, d, h)
        self.poly(f["lf"], cls)
        self.poly(f["rt"], cls)
        self.poly(f["top"], cls + " t")

    def corners(self, x, y, z, w, d, h):
        return [self.P(*q) for q in [(x, y, z), (x + w, y, z), (x + w, y + d, z), (x, y + d, z),
                                     (x, y, z + h), (x + w, y, z + h), (x + w, y + d, z + h), (x, y + d, z + h)]]

    def ghost(self, x, y, z, w, d, h, kind="prev"):
        if kind == "cut":
            f = self.faces(x, y, z, w, d, h)
            self.poly(f["lf"], "cutf")
            self.poly(f["rt"], "cutf")
            self.poly(f["top"], "cutf t")
        V = self.corners(x, y, z, w, d, h)
        c = "dcut" if kind == "cut" else "dprev"
        for a, b in [(0, 1), (0, 3), (0, 4)]:
            self.line(V[a], V[b], c + " h")
        for a, b in [(1, 2), (2, 3), (4, 5), (5, 6), (6, 7), (7, 4), (1, 5), (2, 6), (3, 7)]:
            self.line(V[a], V[b], c)

    def wire(self, x, y, z, w, d, h, cls="wireop"):
        V = self.corners(x, y, z, w, d, h)
        for a, b in [(1, 2), (2, 3), (4, 5), (5, 6), (6, 7), (7, 4), (1, 5), (2, 6), (3, 7)]:
            self.line(V[a], V[b], cls)

    def hidden(self, x, y, z, w, d, h):
        o = self.P(x, y, z)
        for q in [(x + w, y, z), (x, y + d, z), (x, y, z + h)]:
            self.line(o, self.P(*q), "hid")

    def drop(self, x, y, z):
        self.line(self.P(x, y, z), self.P(x, y, 0), "guide")

    def pocket(self, x, y, top, w, d, depth):
        """A pocket's inside seen from above: the floor and the two walls that face the viewer."""
        P = self.P
        z0 = top - depth
        self.poly([P(x, y, top), P(x, y + d, top), P(x, y + d, z0), P(x, y, z0)], "br")      # the wall at x (faces +x)
        self.poly([P(x, y, top), P(x + w, y, top), P(x + w, y, z0), P(x, y, z0)], "bl")      # the wall at y (faces +y)
        self.poly([P(x, y, z0), P(x + w, y, z0), P(x + w, y + d, z0), P(x, y + d, z0)], "bt")
        self.poly([P(x, y, top), P(x + w, y, top), P(x + w, y + d, top), P(x, y + d, top)], "thin")

    def fat(self, a, b, w=5, cls="ink"):
        dx, dy = b[0] - a[0], b[1] - a[1]
        L = math.hypot(dx, dy)
        ux, uy = dx / L, dy / L
        nx, ny = -uy, ux
        hl, hw = 13, w * 2.3
        e = (b[0] - ux * hl, b[1] - uy * hl)
        self.poly([(a[0] + nx * w, a[1] + ny * w), (e[0] + nx * w, e[1] + ny * w), (e[0] + nx * hw, e[1] + ny * hw), b,
                   (e[0] - nx * hw, e[1] - ny * hw), (e[0] - nx * w, e[1] - ny * w), (a[0] - nx * w, a[1] - ny * w)], cls)

    def close(self):
        s = self.sc
        inner = ('<g transform="translate(%.1f,%.1f) scale(%.3f) translate(%.1f,%.1f)">%s</g>'
                 % (self.tw / 2, (self.th - 60) / 2, s, -self.tw / 2, -(self.th - 60) / 2, "".join(self.items)))
        self.svg.add('<g transform="translate(%d,%d)">%s%s</g>' % (self.gx, self.gy, inner, "".join(self.words)))


# ==================================================================================== the diagrams
W, D, H = 80, 56, 34  # the block of every Cut diagram
CX, CY, CW, CD = 22, 16, 36, 24  # the cutter's outline on the top face


def T(lang, en, zh):
    return en if lang == "en" else "%s  %s" % (en, zh)


def cut_steps(lang):
    """Four steps of one cut: the face, the outline, the depth, the cut."""
    cap = {
        "en": ["Pick the face to draw on", "Draw the outline on it", "Give it a depth", "The cutter is taken away"],
        "zh": ["点一个面，刀就画在它上面", "在面上画出刀的轮廓", "给刀一个深度", "刀扫过的部分被切掉"],
    }[lang]
    svg = Svg(4 * 232, 250)
    tw, th = 232, 250
    t = Tile(svg, 0, T(lang, "FACE", "选面"), cap[0], tw, th, 4, .95)
    t.solid(0, 0, 0, W, D, H)
    t.hidden(0, 0, 0, W, D, H)
    t.poly(t.faces(0, 0, 0, W, D, H)["top"], "ov-op t")
    t.fat(t.P(40, 28, H + 46), t.P(40, 28, H + 6))
    t.close()
    t = Tile(svg, 1, T(lang, "DRAW", "画轮廓"), cap[1], tw, th, 4, .95)
    t.solid(0, 0, 0, W, D, H)
    t.hidden(0, 0, 0, W, D, H)
    P = t.P
    t.poly([P(CX, CY, H), P(CX + CW, CY, H), P(CX + CW, CY + CD, H), P(CX, CY + CD, H)], "wireop")
    for q in [(CX, CY), (CX + CW, CY + CD)]:
        t.circle(P(q[0], q[1], H), 2.6, "opdot")
    t.close()
    t = Tile(svg, 2, T(lang, "DEPTH", "给深度"), cap[2], tw, th, 4, .95)
    t.solid(0, 0, 0, W, D, H)
    t.hidden(0, 0, 0, W, D, H)
    t.overlay(CX, CY, H - 14, CW, CD, 16)
    t.wire(CX, CY, H - 14, CW, CD, 16)
    t.fat(t.P(CX + CW / 2, CY + CD / 2, H + 52), t.P(CX + CW / 2, CY + CD / 2, H + 6))
    t.close()
    t = Tile(svg, 3, T(lang, "CUT", "切掉"), cap[3], tw, th, 4, .95)
    t.solid(0, 0, 0, W, D, H)
    t.hidden(0, 0, 0, W, D, H)
    t.pocket(CX, CY, H, CW, CD, 14)
    t.ghost(CX, CY, H, CW, CD, 14, "cut")
    t.close()
    return svg


def cut_modes(lang):
    """The seven modes side by side, the same block and the same cutter, and a key to the colours."""
    cap = {
        "en": ["Block minus cutter", "Block plus cutter", "Only where both are", "Cut off as a piece of its own",
               "A plate pressed in, a gap round it", "Only lines on the face", "Only the cutter, nothing cut"],
        "zh": ["块减去刀", "块加上刀", "只留两者都有的部分", "切下来，成为单独的一块",
               "压进去一块板，四周留缝", "只在面上划出线", "只生成刀，不切"],
    }[lang]
    names = [("CUT", "切"), ("JOIN", "加"), ("INTERSECT", "交"), ("SLICE", "分块"), ("INSET", "内缩"), ("KNIFE", "划线"),
             ("MAKE", "只生成")]
    tw, th = 232, 232
    svg = Svg(4 * tw, 2 * th)
    for i, (en, zh) in enumerate(names):
        t = Tile(svg, i, T(lang, en, zh), cap[i], tw, th, 4, .9)
        P = t.P
        if en == "CUT":
            t.solid(0, 0, 0, W, D, H)
            t.hidden(0, 0, 0, W, D, H)
            t.pocket(CX, CY, H, CW, CD, 14)
            t.ghost(CX, CY, H, CW, CD, 14, "cut")
        elif en == "JOIN":
            t.solid(0, 0, 0, W, D, H)
            t.hidden(0, 0, 0, W, D, H)
            t.solid(CX, CY, H, CW, CD, 14)
            t.overlay(CX, CY, H, CW, CD, 14)
        elif en == "INTERSECT":
            t.ghost(0, 0, 0, W, D, H, "prev")
            t.solid(CX, CY, 0, CW, CD, H)
            t.overlay(CX, CY, 0, CW, CD, H, "ov-op")
        elif en == "SLICE":
            t.solid(0, 0, 0, W, D, H)
            t.hidden(0, 0, 0, W, D, H)
            t.pocket(CX, CY, H, CW, CD, 14)
            t.ghost(CX, CY, H - 14, CW, CD, 14, "prev")
            lift = 30
            for q in [(CX, CY + CD), (CX + CW, CY + CD), (CX + CW, CY)]:
                t.line(P(q[0], q[1], H - 14 + lift), P(q[0], q[1], H), "guide")
            t.solid(CX, CY, H - 14 + lift, CW, CD, 14)
            t.overlay(CX, CY, H - 14 + lift, CW, CD, 14)
        elif en == "INSET":
            t.solid(0, 0, 0, W, D, H)
            t.hidden(0, 0, 0, W, D, H)
            t.pocket(CX, CY, H, CW, CD, 5)
            g = 3
            t.solid(CX + g, CY + g, H - 5 - 0.01, CW - 2 * g, CD - 2 * g, 2.5)
            t.overlay(CX + g, CY + g, H - 5, CW - 2 * g, CD - 2 * g, 2.5)
        elif en == "KNIFE":
            t.solid(0, 0, 0, W, D, H)
            t.hidden(0, 0, 0, W, D, H)
            t.poly([P(CX, CY, H), P(CX + CW, CY, H), P(CX + CW, CY + CD, H), P(CX, CY + CD, H)], "wireop")
        elif en == "MAKE":
            t.ghost(0, 0, 0, W, D, H, "prev")
            t.solid(CX, CY, H - 14, CW, CD, 16)
            t.overlay(CX, CY, H - 14, CW, CD, 16)
        t.close()
    # the key, in the eighth place
    k = ["Red: what this mode does", "Red dashes: what it takes away", "Black dashes: the block as it was"] if lang == "en" else \
        ["红：这个模式做的事", "红虚线：被拿走的部分", "黑虚线：原来的块"]
    x0, y0 = 3 * tw + 22, th + 70
    svg.add('<rect x="%d" y="%d" width="16" height="11" class="ov-op"/>' % (x0, y0 - 9))
    svg.add('<text x="%d" y="%d">%s</text>' % (x0 + 24, y0, esc(k[0])))
    svg.add('<line x1="%d" y1="%d" x2="%d" y2="%d" class="dcut"/>' % (x0, y0 + 26, x0 + 16, y0 + 26))
    svg.add('<text x="%d" y="%d">%s</text>' % (x0 + 24, y0 + 30, esc(k[1])))
    svg.add('<line x1="%d" y1="%d" x2="%d" y2="%d" class="dprev"/>' % (x0, y0 + 56, x0 + 16, y0 + 56))
    svg.add('<text x="%d" y="%d">%s</text>' % (x0 + 24, y0 + 60, esc(k[2])))
    return svg


def node_steps(lang):
    """The first definition in plan: a radius makes a circle, a count puts points on it, a ball on every point, and a
    changed count moves them all."""
    cap = {
        "en": ["A number becomes a circle", "A count puts points on it", "A ball on every point",
               "Change one number: all follow"],
        "zh": ["一个数变成一个圆", "一个数量在圆上放点", "每个点上放一个球", "改一个数，后面全跟着变"],
    }[lang]
    tw, th = 232, 250
    svg = Svg(4 * tw, th)
    R = 62
    for i, (en, zh) in enumerate([("RADIUS", "半径"), ("DIVIDE", "等分"), ("BALLS", "放球"), ("CHANGE", "改数")]):
        t = Tile(svg, i, T(lang, en, zh), cap[i], tw, th, 4, 1.0)
        c = (t.ox, t.oy - 6)
        circ_cls = "wireop" if i == 0 else "ln"
        if i == 3:
            for k in range(12):
                a = 2 * math.pi * k / 12
                t.circle((c[0] + R * math.cos(a), c[1] + R * math.sin(a)), 7, "dprev h")
        t.circle(c, R, circ_cls)
        if i == 0:
            t.line(c, (c[0] + R, c[1]), "wireop")
            t.circle(c, 2.2, "ink")
        n = 24 if i == 3 else 12
        for k in range(n):
            a = 2 * math.pi * k / n
            p = (c[0] + R * math.cos(a), c[1] + R * math.sin(a))
            if i == 1:
                t.circle(p, 3, "opdot")
            elif i == 2:
                t.circle(p, 7, "bt")
                t.circle(p, 7, "ov-op t")
            elif i == 3:
                t.circle(p, 4.5, "bt")
                t.circle(p, 4.5, "ov-op t")
        t.close()
    return svg


def main():
    for lang in ("en", "zh"):
        os.makedirs(os.path.join(OUT, lang), exist_ok=True)
        for name, fn in [("diagram_cut_steps.svg", cut_steps), ("diagram_cut_modes.svg", cut_modes),
                         ("diagram_node_steps.svg", node_steps)]:
            path = os.path.join(OUT, lang, name)
            with open(path, "w", encoding="utf-8") as f:
                f.write(fn(lang).text())
            print(os.path.relpath(path, REPO))


if __name__ == "__main__":
    main()
