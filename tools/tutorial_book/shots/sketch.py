#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the Sketch chapter (docs/tutorials/book/<lang>/sophicfire-sketch.md).

    python3 tools/tutorial_book/shots/sketch.py [--app PATH] [--lang zh|en] [--no-views]

One camera for the chapter: from the south-east, above, on a small house 8 x 6 m.
"""
import time

import own_lib

EYE, TARGET = [21000, -16000, 16000], [4000, 3000, 1300]


def house_box(s):
    """The first box: a rectangle on the ground pulled up 3 m."""
    s.clear()
    s.batch("SketchRectangle Pull=No 0,0,0 8000,6000", "SelNone")


def shoot_sketch(s, views):
    s.camera(EYE, TARGET)
    if views:
        # 1 a face, then a box
        house_box(s)
        s.shot("sketch/rect.png")
        s.batch({"command": "SketchPushPull", "inputs": [{"click": [4000, 3000, 0]}, "3000"]}, "SelNone")
        s.shot("sketch/pull.png")
        # 2 a line across the top splits it; its edge moved up makes a gable roof
        s.batch("SketchLine 0,3000,3000 8000,3000,3000 Enter", "SelNone")
        s.shot("sketch/line.png")
        s.batch({"command": "SketchMove", "inputs": [{"click": [4000, 3000, 3000]}, "4000,3000,4200"]}, "SelNone")
        s.shot("sketch/ridge.png")
        # 3 an offset on the front, pushed in: a porch; two window recesses
        s.batch({"command": "SketchHole", "inputs": [{"click": [3200, 0, 0]}, {"click": [4800, 0, 2400]}, "900"]}, "SelNone")
        s.shot("sketch/door.png")
        s.batch({"command": "SketchHole", "inputs": [{"click": [900, 0, 900]}, {"click": [2400, 0, 2200]}, "250"]},
                {"command": "SketchHole", "inputs": [{"click": [5600, 0, 900]}, {"click": [7100, 0, 2200]}, "250"]}, "SelNone")
        s.shot("sketch/windows.png")
        s.batch({"command": "SketchOffset", "inputs": [{"click": [8000, 3000, 1500]}, "600"]},
                {"command": "SketchPushPull", "inputs": [{"click": [8000, 3000, 1500]}, "-300"]}, "SelNone")
        s.shot("sketch/offset.png")
        # 4 paint, and the same house in the Sketch display
        s.batch({"command": "SketchPaint Color=GreyBlue", "inputs": [{"click": [6000, 1000, 3400]}, "Enter"]},
                {"command": "SketchPaint Color=Brick", "inputs": [{"click": [6000, 0, 500]}, "Enter"]},
                {"command": "SketchPaint Color=Sand", "inputs": [{"click": [8000, 1000, 400]}, "Enter"]}, "SelNone")
        s.shot("sketch/house_pen.png")
        s.shot("sketch/house_sketch.png", display="Sketch")
        # 5 the building tools: walls round an outline, windows and a door, a roof, a stair
        s.clear()
        s.batch("Polyline 0,0,0 8000,0,0 8000,6000,0 0,6000,0 0,0,0", "SelLast",
                "SketchWall Align=Left Thickness=200 Height=3000 Enter", "SelNone")
        outline = s.ids()[0]
        s.hide([outline])
        s.shot("sketch/walls.png")
        s.batch({"command": "SketchWindow Width=1500 Height=1400 Sill=900 Left=1000", "inputs": [{"click": [2000, 0, 1500]}, "Enter"]},
                {"command": "SketchWindow Width=1500 Height=1400 Sill=900 Left=5500", "inputs": [{"click": [6000, 0, 1500]}, "Enter"]},
                {"command": "SketchDoor Width=1000 Height=2200 Left=3500", "inputs": [{"click": [4000, 0, 1000]}, "Enter"]},
                "SelNone")
        s.shot("sketch/openings.png")
        before = s.ids()
        s.batch("Polyline 0,0,3000 8000,0,3000 8000,6000,3000 0,6000,3000 0,0,3000", "SelLast",
                {"command": "SketchRoof Type=Gable Pitch=40 Overhang=500", "inputs": ["Enter"]}, "SelNone")
        s.hide(s.new_ids(before)[:1])
        s.shot("sketch/hero.png")
    # the window pictures, in this language
    s.clear()
    s.tab_shot("Sketch", "sketch_tab.png")
    s.run("SketchMode On")
    s.batch("SketchRectangle Pull=Yes 0,0,0 8000,6000 3000", "SelNone")
    s.set_camera_now()
    s.ask({"cmd": "run", "text": "SketchRectangle"})
    time.sleep(0.8)
    s.window_shot("sketch_window.png", width=1300)
    s.ask({"cmd": "key", "key": "Escape"})
    s.run("SketchMode Off")


if __name__ == "__main__":
    own_lib.main(shoot_sketch, doc=__doc__.split("\n")[0])
