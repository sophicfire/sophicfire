#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the Sculpt chapter (docs/tutorials/book/<lang>/sophicfire-sculpt.md): brush strokes on a
ball, made as real drags in the view, then a quad remesh.

    python3 tools/tutorial_book/shots/sculpt.py [--app PATH] [--lang zh|en] [--no-views]

Sculpted meshes are shot in the Balloon display (a light grey studio): Pen draws a mesh by its outline alone and the
strokes would not show.
"""
import math
import time

import own_lib

EYE, TARGET = [170, -205, 120], [0, 0, 2]
R = 40
DISPLAY = "Balloon"


def on_ball(lon, lat, r=R):
    """A point on the ball: longitude from +x towards +y, latitude up, in degrees."""
    a, b = math.radians(lon), math.radians(lat)
    return [round(r * math.cos(b) * math.cos(a), 2), round(r * math.cos(b) * math.sin(a), 2), round(r * math.sin(b), 2)]


def stroke(s, pts):
    s.drag(pts[0], pts[-1], path=pts[1:-1])
    time.sleep(0.2)


def line(lon0, lat0, lon1, lat1, n=8, r=R):
    return [on_ball(lon0 + (lon1 - lon0) * k / (n - 1), lat0 + (lat1 - lat0) * k / (n - 1), r) for k in range(n)]


def sculpt(s, obj, opts, strokes):
    s.select([obj])
    s.ask({"cmd": "run", "text": "Sculpt " + opts})
    s.wait_prompt()
    for st in strokes:
        stroke(s, st)
    s.ask({"cmd": "key", "key": "Enter"})
    time.sleep(0.5)
    s.run("SelNone")


def ball(s):
    s.clear()
    s.batch("Sphere 0,0,0 %d" % R, "SelLast", "VoxelRemesh Resolution=110 Output=Mesh DeleteInput=Yes Enter", "SelNone")
    return s.last_id()


def shoot_sculpt(s, views):
    s.camera(EYE, TARGET)
    if views:
        b = ball(s)
        s.shot("sculpt/ball.png", display=DISPLAY)
        # Clay: a brow ridge across the front, mirrored in X
        sculpt(s, b, "Brush=Clay Radius=9 Strength=70 Symmetry=Off", [line(-80, 12, -20, 12, 10), line(-80, 15, -20, 15, 10)])
        s.shot("sculpt/clay.png", display=DISPLAY)
        # Crease: a groove under it
        sculpt(s, b, "Brush=Crease Radius=5 Strength=70 Symmetry=Off", [line(-85, -8, -15, -8, 12)])
        s.shot("sculpt/crease.png", display=DISPLAY)
        # Inflate: a swelling at the side
        sculpt(s, b, "Brush=Inflate Radius=12 Strength=60 Symmetry=Off", [line(-10, -20, 10, -25, 6), line(-5, -15, 15, -30, 6)])
        s.shot("sculpt/inflate.png", display=DISPLAY)
        # Move: the top pulled up into a peak
        top = on_ball(-50, 60)
        s.select([b])
        s.ask({"cmd": "run", "text": "Sculpt Brush=Move Radius=22 Strength=100 Symmetry=Off"})
        s.wait_prompt()
        s.drag(top, [top[0], top[1], top[2] + 9])
        s.ask({"cmd": "key", "key": "Enter"})
        time.sleep(0.5)
        s.run("SelNone")
        s.shot("sculpt/move.png", display=DISPLAY)
        # Smooth: the groove softened at one end
        sculpt(s, b, "Brush=Smooth Radius=10 Strength=80 Symmetry=Off", [line(-30, -8, -15, -8, 5)])
        s.shot("sculpt/hero.png", display=DISPLAY)
        # a quad remesh of the result, drawn in Pen to show its quads
        s.select([b])
        s.batch("QuadRemesh TargetQuadCount=600 Output=SubD Enter", "SelNone")
        q = s.last_id()
        s.hide([b])
        s.shot("sculpt/quads.png")
        s.hide([q])
    s.clear()
    s.tab_shot("Sculpt", "sculpt_tab.png")
    b = ball(s)
    s.select([b])
    s.set_camera_now()
    s.ask({"cmd": "run", "text": "Sculpt Brush=Clay"})
    s.wait_prompt()
    time.sleep(0.8)
    s.window_shot("sculpt_window.png", width=1300)
    s.ask({"cmd": "key", "key": "Enter"})


if __name__ == "__main__":
    own_lib.main(shoot_sculpt, doc=__doc__.split("\n")[0])
