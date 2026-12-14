#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the code-generator chapter (docs/tutorials/book/<lang>/sophicfire-generators.md): a small
generator of our own (a tower of turning slabs), run, run again with other values, and the Generator Sliders panel.

    python3 tools/tutorial_book/shots/generators.py [--app PATH] [--lang zh|en] [--no-views]

Saving a generator needs the Full permission: this instance is started with it (its own scratch settings).
"""
import os
import time

import own_lib

EYE, TARGET = [247, -302, 230], [0, 0, 66]  # far enough for the tallest tower (132)
STACK = r"""// @generator Stack
// @param floors integer 14 min=2 max=40 step=1 how many slabs
// @param size number 30 min=10 max=80 step=1 width of the lowest slab
// @param floor number 6 min=3 max=20 step=0.5 height from slab to slab
// @param turn number 5 min=-30 max=30 step=0.5 degrees each slab turns past the one below
// @param taper number 0.97 min=0.85 max=1.1 step=0.01 each slab's width over the one below
let w = params.size;
for (const i of dn.range(params.floors)) {
  const z = i * params.floor;
  const b = dn.box({center: [0, 0, z + params.floor * 0.35], size: [w, w, params.floor * 0.7]});
  dn.rotate(b, i * params.turn, {center: [0, 0, 0], axis: [0, 0, 1]});
  w *= params.taper;
}
"""


def run_again(s, **values):
    first = s.ids()[0]
    s.batch("RunGenerator Id=%d " % first + " ".join("%s=%s" % kv for kv in values.items()), "SelNone")


def shoot_generators(s, views):
    s.camera(EYE, TARGET)
    s.clear()
    s.call("run_code", generator="Stack", about="a tower of turning slabs", code=STACK)
    s.run("SelNone")
    if views:
        s.shot("gen/first.png")
        run_again(s, turn=12)
        s.shot("gen/turn.png")
        run_again(s, floors=22, taper=0.94)
        s.shot("gen/taper.png")
        run_again(s, floors=16, turn=-8, taper=1.03, size=24)
        s.shot("gen/flare.png")
        run_again(s, floors=24, turn=7.5, taper=0.96, size=34, floor=5)
        s.camera([237, -288, 217], [0, 0, 62])
        s.shot("gen/hero.png")
        s.camera(EYE, TARGET)
    # the panel, in this language: a run selected, the Generator Sliders panel brought forward
    s.select([s.ids()[0]])
    s.run("GeneratorSliders")
    time.sleep(0.6)
    path = os.path.join(own_lib.IMG, s.lang, "gen_sliders.png")
    s.ask({"cmd": "genslider_ui", "action": "shot", "path": path})
    # just the part with the sliders (the panel is tall and mostly empty below them)
    import subprocess
    subprocess.run(["sips", "-c", "560", "560", "--cropOffset", "1", "1", path, "--out", path], check=True, capture_output=True)
    print("  ", os.path.relpath(path, own_lib.REPO))
    s.set_camera_now()
    s.window_shot("gen_window.png", width=1300)
    s.tab_shot("Live", "gen_tab.png")


if __name__ == "__main__":
    own_lib.main(shoot_generators, tier="Full", doc=__doc__.split("\n")[0])
