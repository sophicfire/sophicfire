#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-4: the diagrams of the Sophicfire book's chapters 25-33, in the same grammar as diagrams.py (white ground,
black outlines, red = what this step does, black dashes = the step before), one SVG per language under
docs/tutorials/book/img/<lang>/.

    python3 tools/tutorial_book/diagrams_58d4.py

Uses diagrams.py's Svg and Tile; only the Python standard library.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from diagrams import OUT, REPO, Svg, Tile, T, esc  # noqa: E402


# ------------------------------------------------------------------------------------------- chapter 29
def arch_steps(lang):
    """Mass, floors, building, style: what the architecture tools add, one thing a tile."""
    cap = {
        "en": ["A closed solid: only the form", "Floors cut where people stand", "Walls, windows, roof from the mass",
               "A style changes the treatment"],
        "zh": ["一个封闭实体：只有形", "在人站的高度切出楼板", "按体块长出墙、窗、屋顶", "换风格，换的是处理方式"],
    }[lang]
    names = [("MASS", "体块"), ("FLOORS", "楼层"), ("BUILDING", "建筑"), ("STYLE", "风格")]
    tw, th = 232, 270
    svg = Svg(4 * tw, th)
    W, D, H, S = 60, 40, 96, 4  # the mass and its storeys
    st = H / S
    for i, (en, zh) in enumerate(names):
        t = Tile(svg, i, T(lang, en, zh), cap[i], tw, th, 4, .95, oy=150)
        P = t.P
        if i == 0:
            t.solid(0, 0, 0, W, D, H)
            t.hidden(0, 0, 0, W, D, H)
            t.wire(0, 0, 0, W, D, H)
        elif i == 1:
            t.ghost(0, 0, 0, W, D, H, "prev")
            for k in range(S):
                t.solid(0, 0, k * st, W, D, 2.5)
                t.overlay(0, 0, k * st, W, D, 2.5)
        else:
            t.solid(0, 0, 0, W, D, H)
            t.hidden(0, 0, 0, W, D, H)
            # storeys and windows on the two faces seen
            for k in range(1, S):
                t.line(P(W, 0, k * st), P(W, D, k * st), "thin")
                t.line(P(0, D, k * st), P(W, D, k * st), "thin")
            cls = "wireop" if i == 2 else "ln"
            for k in range(S):
                z0 = k * st + 6
                if i == 3 and k == 0:
                    continue
                for j in range(4):
                    x0 = 5 + j * 14
                    t.poly([P(x0, D, z0), P(x0 + 8, D, z0), P(x0 + 8, D, z0 + 12), P(x0, D, z0 + 12)], cls)
                for j in range(3):
                    y0 = 5 + j * 12
                    t.poly([P(W, y0, z0), P(W, y0 + 7, z0), P(W, y0 + 7, z0 + 12), P(W, y0, z0 + 12)], cls)
            if i == 3:  # the style's moves: pilotis on the ground floor, a roof slab over the top
                for j in range(5):
                    x0 = 2 + j * 13.5
                    t.line(P(x0, D, 0), P(x0, D, st), "wireop")
                for j in range(4):
                    y0 = 2 + j * 12
                    t.line(P(W, y0, 0), P(W, y0, st), "wireop")
                t.solid(-4, -4, H, W + 8, D + 8, 3)
                t.overlay(-4, -4, H, W + 8, D + 8, 3)
        t.close()
    return svg


# ------------------------------------------------------------------------------------------- chapter 33
def ai_method(lang):
    """The modelling method an AI client follows: a reference image, its relations, the masses, the details, then
    the commands that land it."""
    cap = {
        "en": ["Look at the reference", "Read proportions and axes", "Big masses first, checked",
               "Details on the clean base", "Land it as commands"],
        "zh": ["先看参考图", "读比例、轴线和关系", "先做大体块，量一量", "细节做在干净的底面上", "落成能重放的命令"],
    }[lang]
    names = [("IMAGE", "图"), ("RELATIONS", "关系"), ("MASSES", "体块"), ("DETAILS", "细节"), ("COMMANDS", "命令")]
    tw, th = 200, 250
    svg = Svg(5 * tw, th)
    for i, (en, zh) in enumerate(names):
        t = Tile(svg, i, T(lang, en, zh), cap[i], tw, th, 5, 1.0, oy=120)
        P = t.P
        cx, cy = t.ox, 95
        if i == 0:  # a picture: a frame, a ground line, a building's outline
            t.poly([(cx - 70, cy - 60), (cx + 70, cy - 60), (cx + 70, cy + 60), (cx - 70, cy + 60)], "ln")
            t.line((cx - 70, cy + 34), (cx + 70, cy + 34), "thin")
            t.poly([(cx - 46, cy + 34), (cx - 46, cy - 10), (cx - 6, cy - 10), (cx - 6, cy - 34), (cx + 30, cy - 34),
                    (cx + 30, cy + 34)], "bt")
            t.circle((cx + 50, cy - 40), 8, "thin")
        elif i == 1:  # the same outline in dashes, with its axes and its proportions in red
            t.poly([(cx - 46, cy + 34), (cx - 46, cy - 10), (cx - 6, cy - 10), (cx - 6, cy - 34), (cx + 30, cy - 34),
                    (cx + 30, cy + 34)], "dprev")
            t.line((cx - 46, cy + 48), (cx + 30, cy + 48), "wireop")
            t.line((cx + 44, cy + 34), (cx + 44, cy - 34), "wireop")
            t.line((cx + 12, cy - 50), (cx + 12, cy + 56), "guide")
            t.line((cx - 60, cy - 10), (cx + 40, cy - 10), "guide")
            for q in [(cx - 46, cy + 48), (cx + 30, cy + 48), (cx + 44, cy + 34), (cx + 44, cy - 34)]:
                t.circle(q, 2.4, "opdot")
            t.items.append('<text x="%.0f" y="%.0f" class="step">1 : 1.5</text>' % (cx - 22, cy + 64))
        elif i in (2, 3):
            t.oy = 150
            t.solid(-20, 0, 0, 40, 30, 44)
            t.solid(20, 0, 0, 36, 30, 68)
            if i == 2:
                t.overlay(-20, 0, 0, 40, 30, 44, "ov-op")
                t.overlay(20, 0, 0, 36, 30, 68, "ov-op")
            else:
                for k in range(3):
                    z0 = 8 + k * 19
                    for j in range(3):
                        x0 = 24 + j * 11
                        t.poly([P(x0, 30, z0), P(x0 + 6, 30, z0), P(x0 + 6, 30, z0 + 10), P(x0, 30, z0 + 10)], "wireop")
                for j in range(3):
                    x0 = -16 + j * 12
                    t.poly([P(x0, 30, 10), P(x0 + 7, 30, 10), P(x0 + 7, 30, 24), P(x0, 30, 24)], "wireop")
        else:  # a few command lines
            lines = ["Box 0,0,0 40,30,0 44", "Box 40,0,0 76,30,0 68", "DrawCut Face=side.south ...",
                     "check checks=[\"solid\"]"]
            for k, s in enumerate(lines):
                t.items.append('<text x="%.0f" y="%.0f">%s</text>' % (cx - 84, cy - 40 + 22 * k, esc(s)))
                t.line((cx - 92, cy - 52 + 22 * k), (cx - 92, cy - 36 + 22 * k), "wireop")
        t.close()
    # fat arrows between the tiles
    for i in range(4):
        x = (i + 1) * tw
        svg.add('<polygon points="%d,92 %d,92 %d,84 %d,98 %d,112 %d,104 %d,104" class="ink"/>'
                % (x - 12, x + 2, x + 2, x + 14, x + 2, x + 2, x - 12))
    return svg


def ai_tiers(lang):
    """The three permission tiers, each one holding the one before."""
    cap = {
        "en": ["Look: the scene, objects, faces, views", "Also run commands and change the model",
               "Also open, save, import, export (asked)"],
        "zh": ["只看：场景、物体、面、视图", "还能跑命令、改模型", "还能开、存、导入、导出（每次问你）"],
    }[lang]
    names = [("READ", "只读"), ("MODELING", "建模"), ("FULL", "完全")]
    tw, th = 300, 230
    svg = Svg(3 * tw, th)
    for i, (en, zh) in enumerate(names):
        t = Tile(svg, i, T(lang, en, zh), cap[i], tw, th, 3, 1.0)
        cx, cy = t.ox, 92
        for k in range(i + 1):
            r = 18 + 20 * k
            cls = "wireop" if k == i else "ln"
            t.poly([(cx - r * 1.6, cy - r), (cx + r * 1.6, cy - r), (cx + r * 1.6, cy + r), (cx - r * 1.6, cy + r)], cls)
        lab = ["read", "model", "files"] if lang == "en" else ["读", "建模", "文件"]
        for k in range(i + 1):
            r = 18 + 20 * k
            t.items.append('<text x="%.0f" y="%.0f" class="%s">%s</text>' % (cx - r * 1.6 + 6, cy - r + 13,
                                                                            "step" if k == i else "", esc(lab[k])))
        t.close()
    return svg


DIAGRAMS = [("diagram_arch_steps.svg", arch_steps), ("diagram_ai_method.svg", ai_method), ("diagram_ai_tiers.svg", ai_tiers)]


def main():
    for lang in ("en", "zh"):
        os.makedirs(os.path.join(OUT, lang), exist_ok=True)
        for name, fn in DIAGRAMS:
            path = os.path.join(OUT, lang, name)
            with open(path, "w", encoding="utf-8") as f:
                f.write(fn(lang).text())
            print(os.path.relpath(path, REPO))


if __name__ == "__main__":
    main()
