#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the Live chapter (docs/tutorials/book/<lang>/sophicfire-live.md): modifier stacks, fields,
cloners and reference copies.

    python3 tools/tutorial_book/shots/live.py [--app PATH] [--lang zh|en] [--no-views]
"""
import time

import own_lib

EYE, TARGET = [380, -470, 340], [0, 0, 60]


def tower(s):
    s.clear()
    s.batch("Box -20,-20,0 20,20,0 160", "SelNone")
    return s.last_id()


def shoot_live(s, views):
    s.camera(EYE, TARGET)
    if views:
        # 1 a stack: twist, then taper, then the twist changed
        t = tower(s)
        s.shot("live/box.png")
        s.select([t])
        s.batch("AddModifier Type=Twist Degrees=90", "SelNone")
        s.shot("live/twist.png")
        s.select([t])
        s.batch("AddModifier Type=Taper", "SelNone")
        s.shot("live/taper.png")
        s.select([t])
        s.batch("EditModifiers Layer=m1 Degrees=200", "SelNone")
        s.shot("live/edited.png")
        s.select([t])
        s.batch("EditModifiers Layer=m2 On=No", "SelNone")
        s.shot("live/off.png")
        # 2 a field masks the twist: only near the top, then a ramp up the height
        t = tower(s)
        s.select([t])
        s.batch("AddModifier Type=Twist Degrees=180", "SelNone")
        s.batch("AddField Type=Linear Start=0,0,0 End=0,0,160", "SelNone")
        f = s.last_id()
        s.select([t])
        s.batch("EditModifiers Layer=m1 Mask=#%d" % f, "SelNone")
        s.camera([418, -517, 400], [0, 0, 92])  # a little back: the field's points reach past the tower's top
        s.shot("live/field_ramp.png")
        s.hide([f])
        s.shot("live/field_ramp_clean.png")
        s.camera(EYE, TARGET)
        t = tower(s)
        s.select([t])
        s.batch("AddModifier Type=Twist Degrees=180", "SelNone")
        s.batch("AddField Type=Sphere Center=0,0,60 Radius=60 Falloff=30", "SelNone")
        f = s.last_id()
        s.select([t])
        s.batch("EditModifiers Layer=m1 Mask=#%d" % f, "SelNone")
        s.shot("live/field_sphere.png")
        s.hide([f])
        s.shot("live/field_sphere_clean.png")
        # 3 cloners: a grid of small blocks, then a ramp making them bigger to the right, then turned radial
        s.clear()
        s.batch("Box -74,-34,0 -66,-26,0 16", "SelLast", "Cloner Mode=Grid CountX=8 CountY=4 SpacingX=20 SpacingY=20", "SelNone")
        c = s.last_id()
        s.camera([371, -460, 291], [0, 0, 8])  # the same direction, the clones in the middle
        s.shot("live/clone_grid.png")
        s.batch("AddField Type=Linear Start=-70,0,0 End=70,0,0", "SelNone")
        lin = s.last_id()
        s.select([c])
        s.batch("EditCloner Add=Field Field=#%d ScaleFrom=0.4 ScaleTo=2" % lin, "SelNone")
        s.shot("live/clone_field.png")
        s.hide([lin])
        s.shot("live/clone_field_clean.png")
        s.select([c])
        s.batch("EditCloner Add=Random Seed=3 Rotation=0,0,45", "SelNone")
        s.shot("live/clone_random.png")
        s.camera(EYE, TARGET)
        # 4 reference copies: three copies share the base and the twist; the first changed, all follow
        t = tower(s)
        s.select([t])
        s.batch("AddModifier Type=Twist Degrees=90", "Copy Reference=Yes 0,0,0 -75,0,0 75,0,0 Enter", "SelNone")
        s.shot("live/refs.png")
        s.select([t])
        s.batch("EditModifiers Layer=m1 Degrees=240", "SelNone")
        s.shot("live/refs_follow.png")
        # 0 the opening picture: a twisted, tapered tower in a ring of blocks growing round it
        t = tower(s)
        s.select([t])
        s.batch("AddModifier Type=Twist Degrees=135", "AddModifier Type=Taper", "SelNone",
                "Box -5,-5,0 5,5,0 24", "SelLast", "Cloner Mode=Radial Count=18 Radius=95",
                "EditCloner Add=Index ScaleFrom=0.5 ScaleTo=1.8", "SelNone")
        s.shot("live/hero.png")
    # the window pictures, in this language: the Live tab, and the Properties panel's modifier list
    s.tab_shot("Live", "live_tab.png")
    t = tower(s)
    s.select([t])
    s.batch("AddModifier Type=Twist Degrees=135", "AddModifier Type=Taper")
    s.set_camera_now()
    s.run("EditModifiers")
    time.sleep(0.6)
    s.window_shot("live_window.png", width=1300)


if __name__ == "__main__":
    own_lib.main(shoot_live, doc=__doc__.split("\n")[0])
