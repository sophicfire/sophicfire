#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58I: the explaining diagram of chapter 34 of the Sophicfire book (scripting and macros), in the grammar of
tools/tutorial_book/diagrams.py (whose Svg and Tile it uses): white masses, black outlines, red = what the text does,
black dashes = Sophicfire's own boundary.

    python3 tools/tutorial_book/shots/scripting_diagrams.py

Writes docs/tutorials/book/img/<lang>/scripting/diagram_ways.svg.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from diagrams import OUT, REPO, Svg, T, Tile, esc  # noqa: E402

TW, TH = 236, 262


def label(t, p, s, cls=""):
    t.items.append('<text x="%.1f" y="%.1f"%s>%s</text>' % (p[0], p[1], ' class="%s"' % cls if cls else "", esc(s)))


def page(t, x0, y0, lines, w=128):
    """A sheet of text: the lines the user writes."""
    h = 16 + 15 * len(lines)
    t.poly([(x0, y0), (x0 + w - 12, y0), (x0 + w, y0 + 12), (x0 + w, y0 + h), (x0, y0 + h)], "bt")
    t.line((x0 + w - 12, y0), (x0 + w - 12, y0 + 12), "thin")
    t.line((x0 + w - 12, y0 + 12), (x0 + w, y0 + 12), "thin")
    for k, s in enumerate(lines):
        label(t, (x0 + 8, y0 + 18 + k * 15), s, "step" if k == 0 else "")
    return h


def frame(t, x0, y0, x1, y1):
    """Sophicfire itself: a dashed boundary."""
    t.poly([(x0, y0), (x1, y0), (x1, y1), (x0, y1)], "dprev")


def ways(lang):
    cap = {"en": ["Kept in a panel; one command a line", "A .txt file you can hand on", "Computed inside: one undo step",
                  "Runs outside, sends command lines"],
           "zh": ["存在面板里，一行一个命令", "存成 .txt 文件，可以带走", "在里面算：整段一步撤销", "在外面跑，一行行发命令"]}[lang]
    svg = Svg(4 * TW, TH)
    titles = [("MACRO", "宏"), ("COMMAND FILE", "命令文件"), ("JAVASCRIPT", ""), ("PYTHON", "")]
    texts = [["# pavilion", "Box ...", "Cylinder ...", "Box ..."],
             ["# stair.txt", "Box ...", "SelLast", "Copy ..."],
             ["// posts", "for (i ...)", "  dn.box(...)"],
             ["import dnurbs", "for i in ...:", "  command(...)"]]
    for i, (en, zh) in enumerate(titles):
        t = Tile(svg, i, T(lang, en, zh) if zh else en, cap[i], TW, TH, 4, 1.0, oy=176)
        if i == 3:  # outside: the sheet left of Sophicfire's boundary, the arrow crossing it
            frame(t, t.ox - 34, 92, TW - 8, 208)
            h = page(t, 8, 10, texts[i], 118)
            t.fat((60, 10 + h + 4), (t.ox - 8, 122), 3.2, "ov-arrow")
        else:
            if i == 2:  # inside: the sheet within the boundary
                frame(t, 6, 4, TW - 8, 208)
            h = page(t, 16, 10, texts[i])
            t.fat((70, 10 + h + 4), (t.ox - 18, 118), 3.2, "ov-arrow")
        # what the lines make
        if i == 0:
            t.solid(-24, -18, 0, 48, 36, 3)
            for x, y in [(-20, -14), (16, -14), (-20, 10), (16, 10)]:
                t.solid(x, y, 3, 4, 4, 27)
            t.solid(-27, -21, 30, 54, 42, 4)
        elif i == 1:
            for k in range(5, -1, -1):  # the far (high) steps first
                t.solid(-14, 14 - 10 * k, 0, 28, 10, 7 * (k + 1))
        elif i == 2:
            cells = sorted(((a, b) for a in range(5) for b in range(5)), key=lambda c: c[0] + c[1])
            for a, b in cells:
                hgt = 6 + 40 * max(0.0, 1 - ((a - 2) ** 2 + (b - 2) ** 2) ** 0.5 / 2.6)
                t.solid(-30 + a * 13, -30 + b * 13, 0, 6, 6, hgt)
        else:
            # a quarter turn a step, rising: +x (low), +y, -x, -y (high); drawn far to near
            steps = {0: (2, -4, 24, 8), 1: (-4, 2, 8, 24), 2: (-26, -4, 24, 8), 3: (-4, -26, 8, 24)}
            for k in (3, 2, None, 0, 1):
                if k is None:
                    t.solid(-4, -4, 0, 8, 8, 60)  # the newel
                    continue
                x, y, w, d = steps[k]
                t.solid(x, y, 8 + 14 * k, w, d, 3)
        t.close()
    return svg


def main():
    for lang in ("en", "zh"):
        folder = os.path.join(OUT, lang, "scripting")
        os.makedirs(folder, exist_ok=True)
        path = os.path.join(folder, "diagram_ways.svg")
        with open(path, "w", encoding="utf-8") as f:
            f.write(ways(lang).text())
        print(os.path.relpath(path, REPO))


if __name__ == "__main__":
    main()
