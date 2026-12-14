#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the explaining diagrams of chapters 16-24 of the Sophicfire book, in the same grammar as
tools/tutorial_book/diagrams.py (whose Svg and Tile they use): white masses, black outlines, red = what this step does,
black dashes = one step before.

    python3 tools/tutorial_book/shots/diagrams_part2b.py

Writes docs/tutorials/book/img/<lang>/diagram_live_stack.svg, diagram_base_steps.svg, diagram_sdf_ops.svg and
diagram_gen_flow.svg.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from diagrams import OUT, REPO, Svg, T, Tile, esc  # noqa: E402

TW, TH = 232, 250


def label(t, p, s, cls=""):
    t.items.append('<text x="%.1f" y="%.1f"%s>%s</text>' % (p[0], p[1], ' class="%s"' % cls if cls else "", esc(s)))


def live_stack(lang):
    """The base and the layers on it; one layer changed, the layers above it worked out again."""
    cap = {"en": ["The object keeps its base", "Layers stack on top of it", "Change one; those above rerun",
                  "Switch one off: it stays, unused"],
           "zh": ["物体留着底子", "修改一层层叠上去", "改一层：它和上面的层重算", "关掉一层：它还在，只是不起作用"]}[lang]
    names = {"en": ["base", "m1 Twist", "m2 Taper"], "zh": ["底子", "m1 扭转", "m2 锥化"]}[lang]
    svg = Svg(4 * TW, TH)
    for i, (en, zh) in enumerate([("BASE", "底子"), ("STACK", "堆栈"), ("EDIT", "改一层"), ("OFF", "关掉")]):
        t = Tile(svg, i, T(lang, en, zh), cap[i], TW, TH, 4, 1.0, oy=150)
        layers = 1 if i == 0 else 3
        for k in range(layers):
            z = k * 34
            if i == 2 and k == 2:
                t.solid(-40, -30, z, 80, 60, 12)
                t.ghost(-40, -30, z, 80, 60, 12)
            elif i == 3 and k == 2:
                t.ghost(-40, -30, z, 80, 60, 12)
            else:
                t.solid(-40, -30, z, 80, 60, 12)
            if i == 2 and k == 1:
                t.overlay(-40, -30, z, 80, 60, 12)
            if i == 3 and k == 2:
                t.wire(-40, -30, z, 80, 60, 12, "dprev")
            q = t.P(40, -30, z + 6)
            label(t, (q[0] + 14, q[1]), names[k])
        if i >= 1:
            t.fat(t.P(-60, 30, 0), t.P(-60, 30, 86), 3)
        t.close()
    return svg


def base_steps(lang):
    """Base surface first: sections, the cage through them, a handle that moves a stretch, details laid on top."""
    cap = {"en": ["A few sections along the length", "One cage, lofted through them", "A handle moves a stretch",
                  "Details laid on, they follow"],
           "zh": ["沿长度方向几个截面", "一个笼子穿过它们", "手柄推动一段", "细节贴在上面，跟着走"]}[lang]
    svg = Svg(4 * TW, TH)
    xs = [-70, -35, 0, 35, 70]
    hs = [18, 30, 34, 30, 18]
    ws = [22, 34, 38, 34, 22]
    for i, (en, zh) in enumerate([("SECTIONS", "截面"), ("CAGE", "笼子"), ("HANDLE", "手柄"), ("DETAILS", "细节")]):
        t = Tile(svg, i, T(lang, en, zh), cap[i], TW, TH, 4, 1.0, oy=130)
        P = t.P
        sc = [1, 1, 1.3, 1, 1] if i >= 2 else [1] * 5
        if i >= 1:
            # the cage: rings joined lengthwise
            rings = [[P(x, -w * s, 0), P(x, w * s, 0), P(x, w * s, h * s), P(x, -w * s, h * s)]
                     for x, w, h, s in zip(xs, ws, hs, sc)]
            for a, b in zip(rings, rings[1:]):
                for k in range(4):
                    t.line(a[k], b[k], "ln")
            if i == 2:
                for x, w, h in zip(xs[1:4], ws[1:4], hs[1:4]):
                    t.poly([P(x, -w, 0), P(x, w, 0), P(x, w, h), P(x, -w, h)], "dprev")
        for k, (x, w, h, s) in enumerate(zip(xs, ws, hs, sc)):
            cls = "wireop" if (i == 0 or (i == 2 and k == 2)) else "ln"
            t.poly([P(x, -w * s, 0), P(x, w * s, 0), P(x, w * s, h * s), P(x, -w * s, h * s)], cls)
        if i == 2:
            t.fat(P(0, 0, 44 * 1.3 + 40), P(0, 0, 44 * 1.3 + 6), 3, "ov-arrow")
        if i == 3:
            for x, top in ((-35, 30), (0, 34 * 1.3), (35, 30)):
                t.circle(P(x, 0, top), 6, "wireop")
                t.line(P(x, 0, top + 40), P(x, 0, top + 8), "guide")
        t.close()
    return svg


def sdf_ops(lang):
    """Two parts, four ways: a hard union, a blended union, a subtraction, an intersection (side views)."""
    cap = {"en": ["Union: both, hard seam", "Union with Blend: a smooth neck", "Subtract: the ball taken away",
                  "Intersect: only where both are"],
           "zh": ["并：两个都要，接缝是硬的", "带 Blend 的并：圆滑地连起来", "减：把球挖掉", "交：只留两者都有的部分"]}[lang]
    svg = Svg(4 * TW, TH)
    for i, (en, zh) in enumerate([("UNION", "并"), ("BLEND", "圆滑并"), ("SUBTRACT", "减"), ("INTERSECT", "交")]):
        t = Tile(svg, i, T(lang, en, zh), cap[i], TW, TH, 4, 1.0)
        cx, cy = t.ox, t.oy + 10
        box = "M%.1f,%.1f h100 v-70 h-100 z" % (cx - 50, cy + 35)
        bx, by, r = cx, cy - 35, 30
        def rel(d):
            # a path written about the tile's middle: every "x,y" pair moved by (cx, cy)
            return re.sub(r"(-?[0-9.]+),(-?[0-9.]+)", lambda m: "%.1f,%.1f" % (cx + float(m.group(1)), cy + float(m.group(2))), d)
        if i == 0:
            t.path(rel("M-50,35 L-50,-35 L-30,-35 A30 30 0 1 1 30,-35 L50,-35 L50,35 Z"), "bt")
            t.path(rel("M-30,-35 L30,-35"), "dprev h")
        elif i == 1:
            t.path(rel("M-50,35 L-50,-35 L-44,-35 C-34,-35 -30,-42 -26,-50 A30 30 0 0 1 26,-50 C30,-42 34,-35 44,-35 "
                       "L50,-35 L50,35 Z"), "bt")
            t.path(rel("M-44,-35 C-34,-35 -30,-42 -26,-50 M44,-35 C34,-35 30,-42 26,-50"), "wireop")
            t.path(rel("M-50,-35 L50,-35"), "dprev h")
        elif i == 2:
            t.path(rel("M-50,35 L-50,-35 L-30,-35 A30 30 0 0 0 30,-35 L50,-35 L50,35 Z"), "bt")
            t.circle((bx, by), r, "dcut")
        else:
            t.path(rel("M-30,-35 A30 30 0 0 1 30,-35 Z"), "bt")
            t.path(box, "dprev h")
            t.circle((bx, by), r, "dprev h")
            t.line((cx - 30, cy - 35), (cx + 30, cy - 35), "wireop")
        t.close()
    return svg


def gen_flow(lang):
    """A generator: code with parameters, run into objects; run again with other numbers, the old objects replaced."""
    cap = {"en": ["Code names its parameters", "Run: the code makes objects", "Other numbers: the run is replaced"],
           "zh": ["代码写明它的参数", "运行：代码生成物体", "换数字：这一次运行被替换"]}[lang]
    svg = Svg(3 * TW + 60, TH)
    for i, (en, zh) in enumerate([("CODE", "代码"), ("RUN", "运行"), ("AGAIN", "再运行")]):
        t = Tile(svg, i, T(lang, en, zh), cap[i], TW + 20, TH, 3, 1.0, oy=150)
        P = t.P
        if i == 0:
            x0, y0 = t.ox - 80, 40
            t.poly([(x0, y0), (x0 + 160, y0), (x0 + 160, y0 + 132), (x0, y0 + 132)], "bt")
            for k, s in enumerate(["@generator Stack", "@param floors 14", "@param turn 5", "@param taper 0.97", "",
                                   "for i in floors:", "  box, rotate i*turn"]):
                cls = "step" if s.startswith("@param") else ""
                label(t, (x0 + 10, y0 + 18 + k * 16), s, cls)
        else:
            n, turn = (6, 8) if i == 1 else (8, 16)
            w = 46.0
            for k in range(n):
                z = k * 13
                t.solid(-w / 2, -w / 2, z, w, w, 8)
                w *= 0.93
            if i == 2:
                w = 46.0
                for k in range(6):
                    t.wire(-w / 2, -w / 2, k * 13, w, w, 8, "dprev")
                    w *= 0.93
                t.poly([P(-12, -12, n * 13), P(12, -12, n * 13), P(12, 12, n * 13), P(-12, 12, n * 13)], "ov-op t")
        t.close()
    return svg


def main():
    for lang in ("en", "zh"):
        os.makedirs(os.path.join(OUT, lang), exist_ok=True)
        for name, fn in [("diagram_live_stack.svg", live_stack), ("diagram_base_steps.svg", base_steps),
                         ("diagram_sdf_ops.svg", sdf_ops), ("diagram_gen_flow.svg", gen_flow)]:
            path = os.path.join(OUT, lang, name)
            with open(path, "w", encoding="utf-8") as f:
                f.write(fn(lang).text())
            print(os.path.relpath(path, REPO))


if __name__ == "__main__":
    main()
