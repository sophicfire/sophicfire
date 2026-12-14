#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the Bricks chapter (docs/tutorials/book/<lang>/sophicfire-bricks.md): a shape built in
bricks and in plates, and its build steps.

    python3 tools/tutorial_book/shots/bricks.py [--app PATH] [--lang zh|en] [--no-views]
"""
import time

import own_lib

EYE, TARGET = [255, -310, 235], [0, 0, 34]
DISPLAY = "Balloon"


def shape(s):
    """A small house of our own: a block with a pitched roof (a closed polysurface)."""
    s.clear()
    s.batch("Box -48,-32,0 48,32,0 40", "SelNone")
    box = s.last_id()
    s.batch("Polyline -56,-36,40 -56,36,40 -56,0,72 -56,-36,40 Enter", "SelNone")
    outline = s.last_id()
    s.select([outline])
    s.batch("ExtrudeCrv Solid=Yes 112", "SelNone")
    roof = s.last_id()
    s.select([outline])
    s.batch("Delete")
    s.select([box, roof])
    s.batch("BooleanUnion", "SelNone")
    house = s.last_id()
    # the bricks take the form's display colour (matched to the nearest brick colour): a warm red layer
    s.batch({"command": "-Layer New Walls #b4493a", "inputs": ["Enter"]})
    s.select([house])
    s.batch("ChangeLayer Walls", "SelNone")
    return house


def shoot_bricks(s, views):
    s.camera(EYE, TARGET)
    if views:
        src = shape(s)
        s.shot("bricks/shape.png")
        s.select([src])
        s.batch("Bricks Mode=Bricks Units=Real Enter", "SelNone")
        s.hide([src])
        s.shot("bricks/bricks.png", display=DISPLAY)
        s.shot("bricks/hero.png", display=DISPLAY)
        # the build steps: step 3 with the layers below as ghosts
        s.ask({"cmd": "run", "text": "BricksSteps Ghost=Yes"})
        s.wait_prompt()
        s.ask({"cmd": "key", "key": "Enter"})
        time.sleep(0.4)
        s.ask({"cmd": "key", "key": "Enter"})
        time.sleep(0.4)
        s.shot("bricks/steps.png", display=DISPLAY)
        s.ask({"cmd": "key", "key": "Escape"})
        time.sleep(0.4)
        # the same shape in plates
        src = shape(s)
        s.select([src])
        s.batch("Bricks Mode=Plates Units=Real Enter", "SelNone")
        s.hide([src])
        s.shot("bricks/plates.png", display=DISPLAY)
    s.clear()
    s.tab_shot("Bricks", "bricks_tab.png")


if __name__ == "__main__":
    own_lib.main(shoot_bricks, doc=__doc__.split("\n")[0])
