#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the Balloon chapter (docs/tutorials/book/<lang>/sophicfire-balloon.md): balloon tubes,
copies round a centre, a mirror, an in-between, colours, and an outline inflated.

    python3 tools/tutorial_book/shots/balloon.py [--app PATH] [--lang zh|en] [--no-views]

Shot in the Balloon display (the tab's own: a light studio grey, glossy balloons).
"""
import time

import own_lib

EYE, TARGET = [230, -280, 200], [0, 0, 18]
DISPLAY = "Balloon"


def shoot_balloon(s, views):
    s.camera(EYE, TARGET)
    if views:
        s.clear()
        # 1 one tube through a few points
        s.batch({"command": "BalloonTube Radius=5", "inputs": ["0,0,0", "20,0,25", "45,0,30", "60,0,10", "Enter"]}, "SelNone")
        s.shot("balloon/tube.png", display=DISPLAY)
        # 2 copies round the centre: a flower of petals
        s.batch("SelNone", {"command": "BalloonArray Mode=Polar Count=6 Axis=Z", "inputs": [{"objects": s.ids()}, "Enter"]}, "SelNone")
        s.shot("balloon/array.png", display=DISPLAY)
        # 3 colours
        tubes = [o["id"] for o in s.objects() if o.get("kind", o.get("type", "")).lower().startswith("subd")]
        sw = [1, 3, 5, 7, 9, 11]
        for i, t in enumerate(tubes):
            s.run("SelNone")
            s.batch({"command": "BalloonColor Color=%d" % sw[i % len(sw)], "inputs": [{"objects": [t]}, "Enter"]}, "SelNone")
        s.shot("balloon/color.png", display=DISPLAY)
        # 4 an outline inflated like a cushion
        s.clear()
        s.batch("Polygon NumSides=5 0,0,0 70,0,0", "SelLast", {"command": "Inflate Pressure=1.2", "inputs": ["Iterations=300", "Enter"]},
                "SelNone")
        s.shot("balloon/inflate.png", display=DISPLAY)
        # 5 two tubes and two in between
        s.clear()
        s.batch({"command": "BalloonTube Radius=4", "inputs": ["-50,-30,0", "0,-30,30", "50,-30,0", "Enter"]},
                {"command": "BalloonTube Radius=8", "inputs": ["-50,30,0", "0,30,8", "50,30,0", "Enter"]}, "SelNone")
        s.shot("balloon/tween_ends.png", display=DISPLAY)
        s.batch("SelNone", {"command": "BalloonTween Count=2", "inputs": [{"objects": [o["id"] for o in s.objects() if o.get("kind", o.get("type", "")).lower().startswith("subd")]}, "Enter"]}, "SelNone")
        s.shot("balloon/tween.png", display=DISPLAY)
        # 0 the opening picture: a small balloon dog of our own
        s.clear()
        s.batch({"command": "BalloonTube Radius=6", "inputs": ["-30,0,30", "0,0,32", "30,0,30", "Enter"]},
                {"command": "BalloonTube Radius=6", "inputs": ["30,0,30", "40,0,48", "52,0,50", "Enter"]},
                {"command": "BalloonTube Radius=4", "inputs": ["-26,-8,30", "-28,-10,0", "Enter"]},
                {"command": "BalloonTube Radius=4", "inputs": ["26,-8,30", "28,-10,0", "Enter"]},
                {"command": "BalloonTube Radius=4", "inputs": ["-26,8,30", "-28,10,0", "Enter"]},
                {"command": "BalloonTube Radius=4", "inputs": ["26,8,30", "28,10,0", "Enter"]},
                {"command": "BalloonTube Radius=3", "inputs": ["-30,0,30", "-42,0,44", "Enter"]},
                {"command": "BalloonTube Radius=4", "inputs": ["44,-6,52", "46,-10,64", "Enter"]},
                {"command": "BalloonTube Radius=4", "inputs": ["44,6,52", "46,10,64", "Enter"]}, "SelNone")
        s.batch("SelNone", {"command": "BalloonColor Color=1", "inputs": [{"objects": s.ids()}, "Enter"]}, "SelNone")
        s.shot("balloon/hero.png", display=DISPLAY)
    s.clear()
    s.tab_shot("Balloon", "balloon_tab.png")


if __name__ == "__main__":
    own_lib.main(shoot_balloon, doc=__doc__.split("\n")[0])
