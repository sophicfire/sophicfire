#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the base-surface chapter (docs/tutorials/book/<lang>/sophicfire-base-surface.md):
SectionCage, FormHandle, ConformTo and FitBase on a pebble-like shell 2 m long.

    python3 tools/tutorial_book/shots/base_surface.py [--app PATH] [--lang zh|en] [--no-views]
"""
import time

import own_lib

EYE, TARGET = [3900, -3500, 3000], [1050, 0, 180]
# Five stations along x; each half section from the top centre round to the bottom centre (across, up).
TABLE = ("0:0,260;180,240;260,120;180,10;0,0/300:0,400;330,370;440,180;330,15;0,0/900:0,460;420,430;520,200;390,15;0,0/"
         "1500:0,430;390,400;480,190;360,15;0,0/2000:0,260;200,240;280,120;190,10;0,0")
CAGE = "SectionCage Axis=X Crease=shoulder@p1:soft Table=" + TABLE


def cage(s):
    s.clear()
    s.batch(CAGE, "SelNone")
    return s.last_id()


def details(s):
    """Three rings and two seams drawn flat above the shell, then put onto it."""
    before = s.ids()
    s.batch("Circle 600,0,800 90", "Circle 1000,0,800 90", "Circle 1400,0,800 90",
            "InterpCrv 150,-230,900 1000,-330,900 1850,-200,900 Enter",
            "InterpCrv 150,230,900 1000,330,900 1850,200,900 Enter", "SelNone")
    return s.new_ids(before)


def shoot_base(s, views):
    s.camera(EYE, TARGET)
    if views:
        # 1 the cage from the table
        c = cage(s)
        s.shot("base/cage.png")
        # 2 handles: one section swollen, the whole bowed, tapered and twisted
        s.select([c])
        s.batch("FormHandle At=1000 Falloff=700 Scale=1.25,1.35", "SelNone")
        s.shot("base/handle_section.png")
        c = cage(s)
        s.select([c])
        s.batch("FormHandle Bow=0,0,220", "SelNone")
        s.shot("base/handle_bow.png")
        c = cage(s)
        s.select([c])
        s.batch("FormHandle Taper=0.6 Twist=30", "SelNone")
        s.shot("base/handle_twist.png")
        # 3 details onto the base, and the base changed under them
        c = cage(s)
        d = details(s)
        s.shot("base/details_flat.png")
        s.select(d)
        s.batch("ConformTo Guide=#%d Method=Direction Direction=0,0,-1 Height=Snap Offset=8" % c, "SelNone")
        s.shot("base/details_on.png")
        s.select([c])
        s.batch("FormHandle At=1000 Falloff=700 Scale=1.25,1.35", "SelNone")
        s.shot("base/hero.png")
        s.select([c])
        s.batch("FormHandle Bow=0,0,220", "SelNone")
        s.shot("base/details_follow.png")
        # 4 the cage fitted to a reference as a whole
        c = cage(s)
        s.batch("Ellipsoid 1100,0,300 2300,0,300 1100,380,300 1100,0,620", "SelNone")
        ref = s.last_id()
        # Card 58H: the reference see-through (Ghosted), so the cage inside it reads whole rather than as pieces
        # poking out of an opaque ellipsoid.
        s.select([ref])
        s.batch("SetObjectDisplayMode Mode=Ghosted", "SelNone")
        s.shot("base/fit_before.png")
        s.select([c])
        s.batch("FitBase Target=%d KeepMirror=Yes" % ref, "SelNone")
        s.hide([ref])
        s.shot("base/fit_after.png")
    # the window picture, in this language: the Live tab's base-surface buttons
    s.clear()
    s.tab_shot("Live", "base_tab.png")


if __name__ == "__main__":
    own_lib.main(shoot_base, doc=__doc__.split("\n")[0])
