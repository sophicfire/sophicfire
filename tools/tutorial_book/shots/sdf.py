#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the SDF chapter (docs/tutorials/book/<lang>/sophicfire-sdf.md): parts joined, blended and
cut, a part's blend changed, an SDF worked into a plain box (SDFRegion), and the result made NURBS.

    python3 tools/tutorial_book/shots/sdf.py [--app PATH] [--lang zh|en] [--no-views]

SDF objects are shot in the Balloon display (a light grey studio): a blend has no edge for Pen to draw. The NURBS copy
is shown in Pen, to show its patches.
"""
import time

import own_lib

EYE, TARGET = [150, -182, 136], [0, 0, 22]
DISPLAY = "Balloon"


def shoot_sdf(s, views):
    s.camera(EYE, TARGET)
    if views:
        s.clear()
        s.batch("SDFNew Shape=Box 0,0,20 40", "SelNone")
        o = s.last_id()
        s.shot("sdf/box.png", display=DISPLAY)
        s.select([o])
        s.batch("SDFAdd Shape=Sphere Op=Union Blend=0 0,0,42 17", "SelNone")
        s.shot("sdf/union.png", display=DISPLAY)
        s.select([o])
        s.batch("SDFEdit Part=1 Blend=10 Enter", "SelNone")
        s.shot("sdf/blend.png", display=DISPLAY)
        s.select([o])
        s.batch("SDFAdd Shape=Sphere Op=Subtract Blend=4 20,-20,40 15", "SelNone")
        s.shot("sdf/subtract.png", display=DISPLAY)
        s.select([o])
        s.batch("SDFAdd Shape=Torus Op=Union Blend=3 0,0,0 26", "SelNone")
        s.shot("sdf/torus.png", display=DISPLAY)
        s.shot("sdf/hero.png", display=DISPLAY)
        # the NURBS copy beside it
        s.select([o])
        s.batch("SDFToNURBS Keep=None Quads=500 Enter", "SelNone")
        n = s.last_id()
        s.hide([o])
        s.shot("sdf/nurbs.png")
        s.hide([n])
        # SdfRegion: a plain box with a ball worked into its top, only where the ball is
        s.clear()
        s.batch("Box -40,-30,0 40,30,0 16", "SelNone")
        box = s.last_id()
        s.batch("SDFNew Shape=Sphere 0,0,16 12", "SelNone")
        ball = s.last_id()
        s.shot("sdf/region_before.png", display=DISPLAY)
        s.select([box, ball])  # the object to change and the SDF object, both selected first
        s.batch("SDFRegion Blend=4 MaxDepth=14 Enter", "SelNone")
        s.hide([ball])
        s.shot("sdf/region.png", display=DISPLAY)
    s.clear()
    s.tab_shot("SDF", "sdf_tab.png")


if __name__ == "__main__":
    own_lib.main(shoot_sdf, doc=__doc__.split("\n")[0])
