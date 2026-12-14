#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the Generative chapter (docs/tutorials/book/<lang>/sophicfire-generative.md): a line grown
by differential growth (stopped at two moments), a wavy ribbon on a curve
(and on the grown line), a folded shell over two centre lines, a surface divided at equal distances, flat panels, and membranes. Lines are shot in Pen, the surfaces in the Balloon
display (a light grey studio).

    python3 tools/tutorial_book/shots/generative.py [--app PATH] [--lang zh|en] [--no-views]
"""
import time

import own_lib

EYE, TARGET = [0.1, -1, 700], [0, 0, 0]     # from above for the grown lines
EYE3, TARGET3 = [300, -360, 260], [0, 0, 14]  # the ribbons and the shell
DISPLAY = "Balloon"  # surfaces; the grown lines stay in Pen


def grow(s, curve, seconds, opts=""):
    s.select([curve])
    s.ask({"cmd": "run", "text": "DiffGrowth " + opts})
    s.wait_prompt()
    time.sleep(seconds)
    s.ask({"cmd": "key", "key": "Enter"})
    time.sleep(0.6)
    s.run("SelNone")


def ribbon(s, curve, opts):
    s.run("SelNone")
    s.batch({"command": "GrowthRibbon " + opts, "inputs": [{"object": {"id": curve}}, "Enter"]}, "SelNone")


def mouse(s, action, at, to=None):
    q = {"cmd": "view", "name": "Perspective", "action": action, "at": at}
    if to:
        q["to"] = to
    s.ask(q)


def membrane(s, ids, opts):
    """Membrane started on objects, its remembered options set; left waiting for the mouse."""
    s.select(ids)
    s.ask({"cmd": "run", "text": "Membrane Density=8 Elasticity=40 EdgeTightness=0 MinNeck=20 HoleSize=70 Output=SubD Thickness=0 "
                                 "KeepObject=No " + opts}, must=False)


def done(s):
    s.ask({"cmd": "key", "key": "Return"})
    time.sleep(0.6)
    s.run("SelNone")


def shoot_membrane(s):
    # a tent: two masts lifted by their arrows, then two holes and straighter edges
    s.clear()
    s.camera([-120, -230, 130], [76, 50, 18])
    s.batch("MeshPlane XFaces=8 YFaces=5 0,0,0 160,100,0", "SelNone")
    s.shot("generative/membrane_base.png", display="Shaded")
    membrane(s, [s.last_id()], "Tool=Anchor 40,40,0 120,60,0 80,0,0 80,100,0")
    mouse(s, "drag", [40, 40, 7], [40, 40, 67])
    mouse(s, "drag", [120, 60, 7], [120, 60, 57])
    s.shot("generative/membrane_anchors.png", display="Shaded")
    done(s)
    s.shot("generative/membrane_tent.png", display=DISPLAY)
    membrane(s, [s.last_id()], "EdgeTightness=30 Tool=Hole 70,30,0 90,70,0")
    done(s)
    s.shot("generative/membrane_holes.png", display=DISPLAY)
    # two sheets made one through holes
    s.clear()
    s.camera([-110, -210, 120], [60, 50, 26])
    s.batch("MeshPlane XFaces=7 YFaces=7 0,0,0 120,120,0", "MeshPlane XFaces=7 YFaces=7 0,0,55 120,120,55", "SelNone")
    membrane(s, s.ids(), "HoleSize=90 Tool=Hole 42,42,0 42,42,55 77,77,0 77,77,55 Tool=Bridge 35,42,0 35,42,55 70,77,0 70,77,55")
    done(s)
    s.shot("generative/membrane_tubes.png", display=DISPLAY)
    # running smoothly on from a curved wall
    s.clear()
    s.camera([270, -250, 190], [72, 50, 14])
    s.batch("InterpCrv 150,-10,0 165,50,0 150,110,0 Enter", "InterpCrv 100,10,45 112,50,45 100,90,45 Enter", "SelAll", "Loft Enter", "SelNone")
    wall = s.last_id()
    s.hide([i for i in s.ids() if i != wall])
    s.batch("MeshPlane XFaces=5 YFaces=5 -20,0,45 100,100,45", "SelNone")
    membrane(s, [s.last_id()], "Tool=Attach 100,50,45")
    mouse(s, "click", [112, 50, 45])
    done(s)
    s.shot("generative/membrane_wall.png", display=DISPLAY)


def shoot_generative(s, views):
    if views:
        s.camera(EYE, TARGET)
        s.clear()
        s.batch("Circle 0,0,0 30", "SelNone")
        c = s.last_id()
        s.shot("generative/circle.png")
        grow(s, c, 8, "InsertDistance=4 RepulsionRadius=14 MaxPoints=500 Seed=2")
        s.hide([c])
        s.shot("generative/grow_short.png")
        g = s.ids()[-1]
        # the grown line made into a wavy wall (the opening picture)
        s.camera(EYE3, TARGET3)
        ribbon(s, g, "Height=14 WaveAmplitude=3 Wavelength=24 Wave2Amplitude=1 Wavelength2=9")
        s.shot("generative/hero.png", display=DISPLAY)
        s.camera(EYE, TARGET)
        s.clear()
        s.batch("Circle 0,0,0 30", "SelNone")
        c = s.last_id()
        grow(s, c, 12, "InsertDistance=4 RepulsionRadius=14 MaxPoints=1200 Seed=2")
        s.hide([c])
        s.fit([s.ids()[-1]])
        s.shot("generative/grow_long.png")
        # a ribbon on a plain circle
        s.camera(EYE3, TARGET3)
        s.clear()
        s.batch("Circle 0,0,0 70", "SelNone")
        c = s.last_id()
        ribbon(s, c, "Height=40 WaveAmplitude=12 Wavelength=70 Wave2Amplitude=4 Wavelength2=22")
        s.shot("generative/ribbon.png", display=DISPLAY)
        # a folded shell over two crossing centre lines
        s.clear()
        s.batch("Line -120,0,0 120,0,0", "Line 0,-90,0 0,90,0", "SelAll",
                {"command": "FoldedShell Width=50 Folds=8 Segments=18 Iterations=300", "inputs": ["Enter"]}, "SelNone")
        s.shot("generative/folded_lines.png")
        s.shot("generative/folded.png", display=DISPLAY)
        # a rolling surface divided at equal distances
        s.clear()
        s.batch("InterpCrv -100,-70,0 -40,-70,45 30,-70,10 100,-70,50 Enter", "InterpCrv -100,0,35 -40,0,-10 30,0,50 100,0,5 Enter",
                "InterpCrv -100,70,5 -40,70,50 30,70,0 100,70,40 Enter", "SelAll", "Loft Enter", "SelNone")
        srf = s.ids()[-1]
        s.hide([i for i in s.ids() if i != srf])
        s.fit([srf])
        s.shot("generative/equal_base.png", display=DISPLAY)
        base = "Smooth=0 Edges=No KeepObject=No "
        for name, opts, display in (("equal_lines", "Output=Lines Spacing=8", "Shaded"), ("equal_strips", "Output=Strips Colors=2 BandWidth=100 Thickness=0 Spacing=8", "Shaded"),
                                    ("equal_relief", "Output=Relief Profile=Round BandWidth=60 Thickness=0 Height=2 Spacing=7", DISPLAY)):
            s.select([srf])
            s.run("EqualDistance " + base + opts + " -60,-40,20 65,-20,20 10,55,10 Enter")
            s.run("SelNone")
            s.shot("generative/%s.png" % name, display=display)
            s.run("Undo")
        s.camera([60, -420, 330], [110, 0, 0])
        for name, color, lst in (("flat_gap", "Gap", "No"), ("flat_type", "Type", "No"), ("flat_list", "Type", "Yes")):
            s.select([srf])
            s.run("FlatPanels Types=8 ColorBy=%s List=%s KeepObject=No UCount=24 VCount=16 Gap=0.5 Thickness=0.6 Frame=No CoverStrips=No Fixings=No Enter" % (color, lst))
            s.run("SelNone")
            s.fit([i for i in s.ids() if i != srf]) if lst == "No" else s.camera([160, -20, 220], [165, 10, 0])
            s.shot("generative/%s.png" % name, display="Shaded")
            s.run("Undo")
        s.select([srf])
        s.run("FlatPanels Types=12 ColorBy=Type List=No KeepObject=No UCount=16 VCount=11 Gap=0.6 Thickness=0.5 Frame=Yes CoverStrips=Yes Lining=Yes EdgeBand=Yes Fixings=Yes Enter")
        s.run("SelNone")
        for name, eye, at in (("flat_frame", [-30, -140, 75], [12, -36, 25]), ("flat_back", [40, -130, -60], [30, -40, 20])):
            s.camera(eye, at)
            s.shot("generative/%s.png" % name, display="Shaded")
        s.run("Undo")
        shoot_membrane(s)
    s.clear()
    s.tab_shot("Generative", "generative_tab.png")


if __name__ == "__main__":
    own_lib.main(shoot_generative, doc=__doc__.split("\n")[0])
