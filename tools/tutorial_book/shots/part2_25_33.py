#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-4: the pictures of the Sophicfire book's chapters 25-33 (Jewelry, Terrain and OSM, Scale Tools, Form
languages, Architecture tools, Tracery/arches/mouldings, Diagrams, Nodes, MCP and AI), taken from Sophicfire itself.

    python3 tools/tutorial_book/shots/part2_25_33.py [--app PATH] [--only jewelry,terrain,...] [--lang zh|en] [--no-views]

It uses shoot.py's Shooter (a test instance of its own, one at a time, stopped by its process id) and follows its rules:
viewport pictures in the Perspective view, Pen display, grid and axes hidden, cropped 3:2, the same for both languages
(taken in the first language only); window pictures per language under img/<lang>/<chapter>/. One camera direction and
lens per chapter: view_fit() keeps them and only moves the eye along that direction so the objects fill the picture.
"""
import argparse
import math
import os
import sys
import subprocess
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import shoot  # noqa: E402
from shoot import IMG, REPO, Shooter, evallib, scale  # noqa: E402

CHAPTERS = ["jewelry", "terrain", "scale", "form", "arch", "ornament", "diagrams", "sfnodes", "ai"]


class Book(Shooter):
    def __init__(self, app, lang, scratch, views, attach=None):
        super().__init__(app, lang, scratch)
        if not attach:
            # the languages ticked in the Form language window when it opens (none of the paused domains among them)
            with open(os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini"), "a", encoding="utf-8") as f:
                f.write("\n[formStyles]\nticked=restrained-industrial, scifi-panelling, pierced-mass, dieter-rams\n")
        self.views = views
        self.scratch = scratch
        self.attach = attach
        if attach:  # an instance already running (while writing the shots): used as it is, not started or stopped
            self.sock = attach

    def __enter__(self):
        return self if self.attach else super().__enter__()

    def __exit__(self, *exc):
        if not self.attach:
            super().__exit__(*exc)

    # ------------------------------------------------------------------ helpers
    def clear(self):
        """Everything taken away, the hidden objects too, and the top construction plane back."""
        self.run("Show\nCPlane World Top\nSelNone")
        if self.ids():
            self.run("SelAll\nDelete")
        # objects on layers turned off (BuildingFromMass's floor areas) cannot be selected: their layers turned on first
        left = self.objects()
        if left:
            for path in sorted({o.get("layer_path", o.get("layer")) for o in left}):
                self.run("-Layer On \"%s\"" % path)
            self.run("SelAll\nDelete")

    def view_shot(self, name, eye, target, lens=50):
        """As shoot.py's, but the 900 x 600 crop centred in the viewport, so the target is in the picture's middle."""
        r = self.ask({"cmd": "ui"})
        vp = next((v["rect"] for v in r.get("viewports", []) if v["name"] == "Perspective"), [0, 0, 1146, 722])
        crop = [max(0, (vp[2] - 900) // 2), max(0, (vp[3] - 600) // 2), 900, 600]
        self.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": eye, "target": target, "lens": lens})
        r = self.ask({"cmd": "screenshot", "view": "Perspective", "display": "Pen", "crop": crop})
        path = os.path.join(IMG, name)
        self.save_png(r, path)
        scale(path, shoot.VIEW_W)
        print("  ", os.path.relpath(path, REPO))

    def box_of(self, ids=None, skip_layers=()):
        lo, hi = [1e30] * 3, [-1e30] * 3
        n = 0
        for o in self.objects():
            if o.get("hidden") or (ids is not None and o["id"] not in ids) or o.get("layer") in skip_layers:
                continue
            if "min" not in o:
                continue
            for k in range(3):
                lo[k] = min(lo[k], o["min"][k])
                hi[k] = max(hi[k], o["max"][k])
            n += 1
        if not n:
            raise SystemExit("nothing to look at")
        return lo, hi

    def view_fit(self, name, direction, lens=50, ids=None, pad=1.0, skip_layers=(), target_dz=0.0, box=None):
        """The chapter's direction and lens; the eye moved along it until the objects' box fills the 3:2 picture."""
        if not self.views:
            return
        lo, hi = box if box else self.box_of(ids, skip_layers)
        c = [(lo[k] + hi[k]) / 2 for k in range(3)]
        c[2] += target_dz * (hi[2] - lo[2])
        r = 0.5 * math.sqrt(sum((hi[k] - lo[k]) ** 2 for k in range(3))) or 1.0
        L = math.sqrt(sum(v * v for v in direction))
        # half the crop's height seen at this lens (36 mm film across the viewport's width) - a little room round it
        half = math.atan(18.0 / lens * (600.0 / 1146.0) * (1146.0 / 722.0) * (722.0 / 1146.0))
        d = r / math.sin(half) * 0.78 * pad
        eye = [c[k] + direction[k] / L * d for k in range(3)]
        self.view_shot(name, eye, c, lens)

    def interact(self, line, steps):
        """A command started, then answered step by step as it asks: ("obj", id), ("key", "Enter"), ("text", "..."),
        ("part", {"id": i, "face": f}); each sent once its prompt has stayed for half a second."""
        self.ask({"cmd": "run", "text": line})
        for kind, v in steps:
            last, same = None, 0
            for _ in range(600):
                st = self.ask({"cmd": "state"})
                if not st.get("running"):
                    break
                same = same + 1 if st.get("prompt") == last else 0
                last = st.get("prompt")
                if same >= 5:
                    break
                time.sleep(0.1)
            if kind == "obj":
                self.ask({"cmd": "give_object", "id": v})
            elif kind == "key":
                self.ask({"cmd": "key", "key": v})
            elif kind == "text":
                self.ask({"cmd": "type", "text": v})
                self.ask({"cmd": "key", "key": "Enter"})
            elif kind == "part":
                self.ask(dict(v, cmd="part"))
        evallib.wait_idle(self.sock, 300)
        st = self.ask({"cmd": "state"})
        if st.get("running"):
            print("   still waiting:", st.get("prompt"))
            self.ask({"cmd": "key", "key": "Escape"})

    def sel(self, ids):
        self.select(ids)

    def new_ids(self, before):
        return [i for i in self.ids() if i not in before]

    def lines(self, text):
        """Several command lines, each its own run (a command line's Enter does not close the one before)."""
        for line in text.strip().splitlines():
            self.run(line.strip())

    def tab_shot(self, tab, name, width=2000):
        self.ask({"cmd": "tab", "name": tab})
        time.sleep(0.4)
        self.window_shot(name, crop=[0, 0, 2 * self.ask({"cmd": "state"}).get("window", [1550, 980])[0], 112], width=width)
        print("   tab rect:", [b["rect"] for b in self.ask({"cmd": "ui"})["buttons"] if b.get("visible") and b.get("rect")
                                and b["rect"][1] < 60][:1])

    def front_window_shot(self, name, title_has=None, width=1100, crop=None):
        ws = self.ask({"cmd": "windows", "controls": False}).get("windows", [])
        w = next((x for x in ws if title_has is None or title_has.lower() in (x.get("title", "") + x.get("name", "")).lower()), None)
        if not w:
            print("   (no window for %s: %s)" % (name, [x.get("title") for x in ws]))
            return None
        self.window_shot(name, window=w.get("name") or w.get("title"), width=width, crop=crop)
        return w

    def close_windows(self):
        for w in self.ask({"cmd": "windows", "controls": False}).get("windows", []):
            self.ask({"cmd": "press", "window": w.get("name") or w.get("title"), "close": True}, must=False)
        self.ask({"cmd": "key", "key": "Escape"}, must=False)


# ==================================================================================== 25 Jewelry
J_DIR = [0.62, -0.95, 0.62]


def win_jewelry(s):
    s.tab_shot("Jewelry", "jewelry/jewelry_tab.png")
    s.clear()
    s.ask({"cmd": "run", "text": "JewelryStyle"})
    time.sleep(2.5)
    s.front_window_shot("jewelry/jewelry_window.png", "JewelryStyleWindow")
    s.close_windows()


def shoot_jewelry(s):
    D = J_DIR
    s.clear()
    # the twelve cuts, four to a row
    cuts = [("Round", 5, 5), ("Oval", 4, 6), ("Pear", 4, 6), ("Marquise", 3, 6), ("Heart", 5, 5), ("Princess", 5, 5),
            ("Cushion", 5, 5), ("Asscher", 5, 5), ("Emerald", 4, 6), ("Radiant", 4, 6), ("Baguette", 2.5, 5), ("Trillion", 5, 5)]
    for i, (c, w, l) in enumerate(cuts):
        s.run("Gem Cut=%s Size=%g Length=%g %g,%g,0" % (c, w, l, (i % 4) * 9, -(i // 4) * 9))
    s.run("SelNone")
    s.view_fit("jewelry/cuts.png", D, pad=0.95)
    # one stone set three ways: prongs, a bezel, and the cutter that makes its seat in a plate
    s.clear()
    s.run("Gem Cut=Round Size=6 0,0,0")
    g1 = s.ids()[-1]
    s.select([g1])
    s.run("Prongs Count=4 Diameter=0.8\nSelNone")
    s.view_fit("jewelry/prongs.png", D, pad=1.6)
    s.clear()
    s.run("Gem Cut=Round Size=6 0,0,0")
    g1 = s.ids()[-1]
    s.select([g1])
    s.run("Bezel Thickness=0.6 Lip=0.25\nSelNone")
    s.view_fit("jewelry/bezel.png", D, pad=1.6)
    s.clear()
    s.run("Box -7,-7,-3 7,7,0 3\nGem Cut=Round Size=6 0,0,0")
    plate, g1 = s.ids()[-2], s.ids()[-1]
    s.select([g1])
    s.run("GemCutter Clearance=0.05")
    cutter = s.ids()[-1]
    s.select([cutter])
    s.run("Move 0,0,0 0,0,8\nSelNone")
    s.view_fit("jewelry/cutter.png", D, pad=1.2)
    s.select([cutter])
    s.run("Move 0,0,0 0,0,-8\nSelNone")
    s.select([plate, cutter])
    s.run("BooleanDifference\nSelNone")
    s.select([g1])
    s.run("Move 0,0,0 0,0,9\nSelNone")
    s.view_fit("jewelry/seat.png", D, pad=1.2)
    # a ring from its parts: the size circle, the shank, a line of stones along its top
    s.clear()
    s.run("CPlane World Right\nRingSize Standard=US Size=7 0,0,0\nSelNone")
    s.view_fit("jewelry/ringsize.png", D, pad=1.25)
    s.run("SelAll\nRingShank Profile=D Width=3 Thickness=2\nSelNone")
    s.view_fit("jewelry/shank.png", D, pad=1.1)
    s.run("Arc 0,0,0 -5.33,9.23,0 -60\nSelLast\nGemsOnCurve Cut=Round Size=2 Gap=0.2\nCPlane World Top\nSelNone")
    s.view_fit("jewelry/gems_on_curve.png", D, pad=1.1)
    # a whole piece in one step, then the same piece made again bigger
    s.clear()
    s.run("JewelryPiece Type=solitaire RingSize=US:7 Centre=6.5 Metal=18KY\nSelNone")
    s.view_fit("jewelry/solitaire.png", D, pad=1.05)
    s.run("SelAll\nJewelryPiece Edit RingSize=US:9 Centre=8\nSelNone")
    s.view_fit("jewelry/solitaire_edit.png", D, pad=1.05)
    s.clear()
    s.run("JewelryPiece Type=halo RingSize=US:7 Centre=6.5 Metal=18KW\nSelNone")
    s.view_fit("jewelry/halo.png", D, pad=1.05)
    s.clear()
    s.run("JewelryStyle Style=art-deco Piece=Pendant\nSelNone")
    s.view_fit("jewelry/art_deco.png", D, pad=1.05)
    s.clear()
    s.run("NamePendant Scale=Jewelry Text=\"Mira\" Hand=Script Backing=Joined\nSelNone")
    s.view_fit("jewelry/name_pendant.png", D, pad=1.05)
    s.clear()
    s.run("Clasp Scale=Jewelry Type=Toggle State=Open\nSelNone")
    s.view_fit("jewelry/clasp.png", D, pad=1.05)
    # the opening picture: a halo ring beside a solitaire
    s.clear()
    s.run("JewelryPiece Type=halo RingSize=US:7 Centre=6.5 Metal=18KW\nSelNone")
    s.run("SelAll\nMove 0,0,0 -14,0,0\nSelNone")
    s.run("JewelryPiece Type=solitaire RingSize=US:6 Centre=5.5 Metal=18KY\nSelNone")
    s.run("SelNone")
    s.view_fit("jewelry/hero.png", D, pad=0.95)


# ==================================================================================== 26 Terrain and OSM
T_DIR = [0.75, -1.0, 0.5]

OSM = """<?xml version="1.0" encoding="UTF-8"?>
<osm version="0.6" generator="tutorial">
%s
</osm>
"""


def write_osm(path):
    """A small made-up neighbourhood (our own numbers, no real place): two streets, five blocks of houses, a pond, a park."""
    lat0, lon0 = 30.0, 120.0
    dlat, dlon = 1 / 111320.0, 1 / (111320.0 * math.cos(math.radians(lat0)))
    nodes, ways, nid, wid = [], [], [1], [1]

    def node(x, y):
        i = nid[0]
        nid[0] += 1
        nodes.append('<node id="%d" lat="%.7f" lon="%.7f"/>' % (i, lat0 + y * dlat, lon0 + x * dlon))
        return i

    def way(pts, tags, closed=True):
        ids = [node(x, y) for x, y in pts]
        if closed:
            ids.append(ids[0])
        i = wid[0]
        wid[0] += 1
        ways.append('<way id="%d">%s%s</way>' % (i, "".join('<nd ref="%d"/>' % n for n in ids),
                                                  "".join('<tag k="%s" v="%s"/>' % kv for kv in tags)))

    way([(-120, 0), (120, 0)], [("highway", "residential"), ("name", "First Street"), ("width", "8")], closed=False)
    way([(0, -100), (0, 110)], [("highway", "secondary"), ("name", "Long Road"), ("width", "12")], closed=False)
    blocks = [(-100, 14, 34, 22, 3), (-56, 14, 30, 26, 5), (16, 12, 24, 40, 9), (52, 14, 36, 22, 4), (-90, -50, 40, 30, 6)]
    for x, y, w, d, lv in blocks:
        way([(x, y), (x + w, y), (x + w, y + d), (x, y + d)], [("building", "yes"), ("building:levels", str(lv))])
    way([(30, -30), (60, -24), (78, -46), (62, -70), (34, -66), (22, -48)], [("natural", "water")])
    way([(18, -90), (100, -90), (100, -20), (18, -20)], [("leisure", "park")])
    with open(path, "w", encoding="utf-8") as f:
        f.write(OSM % "\n".join(nodes + ways))


def win_terrain(s):
    s.tab_shot("Terrain", "terrain/terrain_tab.png")


def shoot_terrain(s):
    D = T_DIR
    s.clear()
    s.run("Units Meters")
    # contours, each at its own height
    s.lines("""
        Ellipse 0,0,0 70,0,0 0,50,0
        Ellipse 4,3,7 58,3,7 4,41,7
        Ellipse 8,6,14 48,6,14 8,32,14
        Ellipse 12,9,21 38,9,21 12,24,21
        Ellipse 15,11,28 29,11,28 15,17,28
        SelNone
    """)
    contours = s.ids()
    s.view_fit("terrain/contours.png", D, pad=0.9)
    s.select(contours)
    s.run("TerrainFromContours Resolution=1\nSelNone")
    ground = s.new_ids(contours)[0]
    s.select(contours)
    s.run("Hide\nSelNone")  # the terrain alone: the curves lie in it
    s.view_fit("terrain/from_contours.png", D, pad=0.9)
    # a level pad for a house: a closed curve at the pad's height
    s.run("Rectangle -46,-26,6 -16,2,6\nSelNone")
    pad = s.ids()[-1]
    s.select([ground])
    s.interact("TerrainFlatten Transition=Slope Slope=30", [("obj", pad)])
    s.run("SelNone")
    s.view_fit("terrain/flatten.png", D, pad=0.9)
    s.run("Box -42,-22,6 -20,-2,6 7\nSelNone")
    s.view_fit("terrain/house.png", D, pad=0.9)
    # survey points
    s.clear()
    pts = [(0, 0, 2), (30, 0, 8), (60, 0, 4), (0, 25, 10), (30, 25, 22), (60, 25, 12), (0, 50, 6), (30, 50, 14), (60, 50, 24),
           (15, 12, 7), (45, 38, 18)]
    for p in pts:
        s.run("Point %g,%g,%g" % p)
    s.run("SelNone")
    H = [0.75, -1.0, 0.75]  # from a little higher: the slope behind the ridge is seen, not edge on
    s.view_fit("terrain/points.png", H, pad=1.12)
    s.run("SelAll\nTerrainFromPoints Resolution=1\nSelNone")
    s.run("SelPt\nHide\nSelNone")  # points lying in the ground show as half dots
    s.view_fit("terrain/from_points.png", H, pad=1.12)
    # a map file of our own
    s.clear()
    path = os.path.join(s.scratch, "site.osm")
    write_osm(path)
    s.run('ImportOSM Clip=None StoreyHeight=3 DefaultLevels=3 "%s"' % path)
    s.run("SelNone")
    s.view_fit("terrain/osm.png", D, pad=0.85)
    s.run("Units Millimeters Scale=No")


# ==================================================================================== 27 Scale Tools
S_DIR = [0.7, -1.0, 0.75]


def win_scale(s):
    s.tab_shot("Scale Tools", "scale/scale_tab.png")


def shoot_scale(s):
    D = S_DIR
    # PlaceAlong: stones round a ring (Jewelry), discs along a curve on a wall (Architecture)
    s.clear()
    s.run("Circle 0,0,0 10\nSelAll\nPlaceAlong Scale=Jewelry Size=2 Gap=0.3\nSelNone")
    s.view_fit("scale/place_jewelry.png", D, pad=1.0)
    # Dome at four scales: the same command, the scale's own rise and wall
    s.clear()
    s.run("Circle 0,0,0 10\nSelAll\nDome Scale=Jewelry\nSelNone")
    s.view_fit("scale/dome_jewelry.png", D, pad=1.1)
    # Lattice: a Voronoi plate (Jewelry) and a hex screen (Architecture)
    s.clear()
    s.run("Rectangle 0,0,0 30,20\nSelAll\nLattice Scale=Jewelry Pattern=Voronoi\nSelNone")
    s.view_fit("scale/lattice_jewelry.png", D, pad=1.0)
    s.clear()
    s.run("Rectangle 0,0,0 3000,2000\nSelAll\nLattice Scale=Architecture Pattern=Hex\nSelNone")
    s.view_fit("scale/lattice_arch.png", D, pad=1.0)
    # Ornament: milgrain round a ring's edge
    s.clear()
    s.run("Circle 0,0,0 9\nSelAll\nOrnament Scale=Jewelry\nSelNone")
    s.view_fit("scale/ornament.png", D, pad=1.1)
    # TextOn: letters raised on a plate
    s.clear()
    s.run("Box 0,0,0 30,10,0 2\nSelAll")
    s.interact("TextOn Scale=Jewelry Text=\"MIRA\" Height=5", [("text", "15,5,2")])
    s.run("SelNone")
    s.view_fit("scale/text_on.png", D, pad=1.0)
    # Hold: spider arms on a glass panel
    s.clear()
    s.run("Box 0,0,0 1500,1500,0 12\nSelAll\nHold Scale=Architecture Style=Prongs\nSelNone")
    s.view_fit("scale/hold.png", D, pad=1.0)
    # ScaleKeep: the big box doubled, the small part on top keeps its size
    s.clear()
    s.run("Box 0,0,0 10,10,0 10\nBox 4,4,10 6,6,10 3\nSelNone")
    s.view_fit("scale/keep_before.png", D, pad=1.4, box=([0, 0, 0], [20, 20, 23]))
    a, b = s.ids()[-2], s.ids()[-1]
    s.select([a, b])
    s.interact("ScaleKeep Scale=Product Factor=2", [("obj", b), ("key", "Enter")])
    s.run("SelNone")
    s.view_fit("scale/keep_after.png", D, pad=1.4, box=([0, 0, 0], [20, 20, 23]))
    # Hinge: a box lid on a box (Product)
    s.clear()
    s.run("Box 0,0,0 60,40,0 20\nBox 0,0,20.5 60,40,20.5 8\nSelAll")
    s.interact("Hinge Scale=Product Open=40", [("key", "Enter")])
    s.run("SelNone")
    s.view_fit("scale/hinge.png", D, pad=1.25)
    # Balance: a leaning block, its centre and plumb line
    s.clear()
    s.run("Box 0,0,0 100,100,0 300\nSelAll")
    s.interact("Balance Scale=Product Mode=Stand", [])
    s.run("SelNone")
    s.view_fit("scale/balance.png", D, pad=1.5)


# ==================================================================================== 28 Form languages
F_DIR = [0.75, -1.0, 0.7]


def shoot_form(s):
    D = F_DIR
    s.clear()
    s.run("Box 0,0,0 120,74,0 46\nSelNone")
    base = s.ids()[-1]
    s.view_fit("form/base.png", D, pad=1.0)
    for n in (2, 4):
        s.select([base])
        s.run("FormStyle Style=restrained-industrial Steps=%d Shape=Keep\nSelNone" % n)
        made = s.ids()[-1]
        s.select([base])
        s.run("Hide\nSelNone")
        s.view_fit("form/ri_steps%d.png" % n, D, pad=1.0)
        s.run("SelAll\nDelete\nShow\nSelNone")
        base = s.ids()[-1]
    s.select([base])
    s.run("FormStyle Style=restrained-industrial\nSelNone")
    s.view_fit("form/ri.png", D, pad=1.0)
    for name, box in [("pierced-mass", "Box 0,0,0 80,60,0 70"), ("scifi-panelling", "Box 0,0,0 160,60,0 40"),
                      ("dieter-rams", "Box 0,0,0 120,80,0 30"), ("serial-stack", "Box 0,0,0 60,60,0 30")]:
        s.clear()
        s.run(box + "\nSelAll\nFormStyle Style=%s\nSelNone" % name)
        s.view_fit("form/%s.png" % name, D, pad=1.5 if name == "serial-stack" else 1.0)
    # the hero: four languages side by side on the same block
    s.clear()
    for i, name in enumerate(["restrained-industrial", "scifi-panelling", "pierced-mass", "dieter-rams"]):
        s.run("Box %d,0,0 %d,74,0 46\nSelLast\nFormStyle Style=%s\nSelNone" % (i * 150, i * 150 + 120, name))
    s.view_fit("form/hero.png", D, pad=0.92)


def win_form(s):
    s.clear()
    s.run("Box 0,0,0 120,74,0 46\nSelAll")
    s.ask({"cmd": "run", "text": "FormStyle"})
    time.sleep(3)
    # the pictures and the table only: the list on the left names every language, the paused domains' too
    w = next((x for x in s.ask({"cmd": "windows"})["windows"] if x.get("name") == "FormStyleWindow"), None)
    if w:
        ww, wh = w["size"]
        # the right-hand side starts past the search field over the list (its width differs by language)
        search = next((c["rect"] for c in w.get("controls", []) if c.get("name") == "formStyleSearch"), [12, 40, 297, 21])
        left = search[0] + search[2] + 12
        s.front_window_shot("form/form_window.png", "FormStyleWindow", crop=[2 * left, 2 * 36, 2 * (ww - left), 2 * (wh - 36)])
    s.close_windows()


# ==================================================================================== 29 Architecture
A_DIR = [0.8, -1.0, 0.62]


def shoot_arch(s):
    D = A_DIR
    s.clear()
    # a leaning block, the building made from it
    s.run("Rectangle 0,0,0 30000,18000,0\nSelLast\nMassForm Ops=lean=12,toward=E,from=3 Height=31500 StoreyHeight=3500 DeleteInput=Yes\nSelNone")
    mass = s.ids()[-1]
    s.view_fit("arch/lean_mass.png", D, pad=1.2)
    s.select([mass])
    s.run("BuildingFromMass Structure=None\nSelNone")
    s.view_fit("arch/lean_building.png", D, pad=1.25, skip_layers=("Floor areas",))
    # a twisting tower mass
    s.clear()
    s.run("Rectangle 0,0,0 24000,24000,0\nSelLast\nMassForm Ops=twist=60;taper=0.7 Height=90000 DeleteInput=Yes\nSelNone")
    s.view_fit("arch/twist_mass.png", D, pad=1.25)
    # floors from a mass
    s.clear()
    s.run("Box 0,0,0 30000,20000,0 40000\nSelAll\nFloorsFromMass Levels=New First=4500 Typical=3600\nSelNone")
    s.run("SelAll\nSelNone")
    s.view_fit("arch/floors.png", D, pad=1.35)
    # a style on a plain mass
    s.clear()
    s.run("Box 0,0,0 24000,14000,0 12000\nSelAll\nArchStyle Style=modernist\nSelNone")
    s.view_fit("arch/modernist.png", D, pad=1.2)
    s.clear()
    s.run("Box 0,0,0 24000,14000,0 12000\nSelAll\nArchStyle Style=classical\nSelNone")
    s.view_fit("arch/classical.png", D, pad=1.0)
    # the style sheet: one mass in four styles, written as a picture by Sophicfire
    s.clear()
    out = os.path.join(IMG, "arch", "style_sheet.png")
    s.run("Box 0,0,0 20000,12000,0 9000\nSelAll\nArchStyleSheet Styles=classical,modernist,chinese-courtyard,beaux-arts Export=%s" % out)
    s.close_windows()
    if os.path.exists(out):
        scale(out, 1400)
    # structure on a dome
    s.clear()
    s.run("Circle 0,0,0 18000\nSelAll\nDome Scale=Architecture Profile=Low Shell=0\nSelNone")
    dome = s.ids()[-1]
    s.select([dome])
    s.run("StructureLayout System=steel_gridshell\nSelNone")
    s.view_fit("arch/structure.png", D, pad=1.0)
    # the hero: the leaning building and the modernist one side by side
    s.clear()
    s.run("Rectangle 0,0,0 30000,18000,0\nSelLast\nMassForm Ops=lean=12,toward=E,from=3 Height=31500 StoreyHeight=3500 DeleteInput=Yes")
    s.run("SelLast\nBuildingFromMass Structure=None\nSelNone")
    s.run("Box -34000,0,0 -10000,14000,0 12000\nSelLast\nArchStyle Style=modernist\nSelNone")
    s.view_fit("arch/hero.png", D, pad=1.1, skip_layers=("Floor areas",))


def win_arch(s):
    s.clear()
    s.ask({"cmd": "run", "text": "ArchitectureTools"})
    time.sleep(2.5)
    s.front_window_shot("arch/arch_window.png", "archLauncher")
    s.close_windows()


# ==================================================================================== 30 Tracery, arches, mouldings
O_DIR = [0.35, -0.75, 1.6]


def shoot_ornament(s):
    D = O_DIR
    s.clear()
    s.run("Tracery Example=Rosette 0,0,0\nSelNone")
    s.view_fit("ornament/rosette.png", D, pad=1.0)
    s.clear()
    s.run("Tracery Frame=Circle Motif=Foils Count=4 Cusps=Yes Size=100 BarWidth=6 0,0,0\nSelNone")
    s.view_fit("ornament/foils.png", D, pad=1.0)
    s.clear()
    s.run("Tracery Example=Window 0,0,0\nSelNone")
    s.view_fit("ornament/window.png", D, pad=1.0)
    s.clear()
    s.run("Tracery Example=Panel 0,0,0\nSelNone")
    s.run("TraceryField Symmetry=Wallpaper Group=P4m CountX=4 CountY=3 0,300,0\nSelNone")
    s.view_fit("ornament/field.png", D, pad=1.0)
    s.run("Circle 150,380,0 130\nSelLast\nTraceryCut Mode=Frame\nSelNone")
    s.view_fit("ornament/cut.png", D, pad=1.0)
    s.clear()
    s.run("Tracery Example=Panel 0,0,0\nTraceryField Symmetry=Wallpaper Group=P1 CountX=1 CountY=1 0,300,0\nCylinder 400,0,0 150 220\nSelLast\nTraceryMap Mode=Ring\nSelNone")
    s.view_fit("ornament/map.png", D, pad=1.0)
    s.clear()
    s.run("Tracery Example=Rosette 0,0,0\nSelNone")
    out = os.path.join(IMG, "ornament", "drawing.png")
    s.run("TraceryDrawing File=%s Width=2400" % out)  # the last tracery made
    if os.path.exists(out):
        scale(out, 1400)
    s.run("TracerySolid Method=Steps Steps=2 Height=6\nSelNone")
    s.view_fit("ornament/solid.png", [0.7, -1.0, 0.9], pad=1.0)
    s.clear()
    s.run("Arch Type=All Span=100 0,0\nSelNone")
    s.view_fit("ornament/arches.png", [0.0, -0.12, 1.0], pad=0.95)  # drawn flat on the construction plane
    s.clear()
    s.run("Volute Turns=3 Radius=80 Eye=10 0,0\nSelNone")
    s.view_fit("ornament/volute.png", D, pad=1.0)
    s.clear()
    # two sections side by side (Pen draws a swept moulding's smooth sides only in pieces: the sections are shown)
    s.run("Moulding Profile=cornice Module=10 0,0\nMoulding Profile=base Module=10 80,0\nSelNone")
    s.view_fit("ornament/moulding.png", D, pad=1.0)


# ==================================================================================== 31 Diagrams
def shoot_diagrams(s):
    s.clear()
    d = os.path.join(IMG, "diagrams")
    os.makedirs(d, exist_ok=True)
    s.run("Diagram Source=Example Export=%s" % os.path.join(d, "steps_example.png"))
    s.run("Box 0,0,0 30000,20000,0 24000\nBox 40000,0,0 60000,30000,0 15000\nSelAll")
    s.run("Diagram Source=Selection View=Axon Export=%s" % os.path.join(d, "axon.png"))
    s.run("SelAll\nDiagram Source=Selection View=Plan Export=%s" % os.path.join(d, "plan.png"))
    s.run("SelAll\nAnalysis Export=%s" % os.path.join(d, "analysis.png"))
    s.run("SelAll\nDiagramViews New=Axon Name=Massing Export=%s" % os.path.join(d, "view_axon.png"))
    for f in os.listdir(d):
        if f.endswith(".png"):
            scale(os.path.join(d, f), 1400)


def win_diagrams(s):
    s.clear()
    s.run("Box 0,0,0 30000,20000,0 24000\nBox 40000,0,0 60000,30000,0 15000\nSelAll")
    s.ask({"cmd": "run", "text": "Diagram"})
    time.sleep(3)
    s.front_window_shot("diagrams/diagram_window.png", "DiagramWindow")
    s.close_windows()


# ==================================================================================== 32 Nodes
def win_sfnodes(s):
    s.clear()
    s.nodes(op="open")
    s.nodes(op="minimap", on=False)
    r = s.ask({"cmd": "nodes", "op": "load", "path": os.path.join(REPO, "data", "node_examples", "arch_building_tower.dnnodes")},
              must=False)
    if not r.get("ok"):
        print("   load:", r)
    time.sleep(2.5)
    s.nodes(op="view", mode="all")
    time.sleep(0.5)
    s.window_shot("sfnodes/node_editor.png", window="nodeEditor", width=1300)
    left = [x["id"] for x in s.nodes(op="state")["nodes"]]
    if left:
        s.nodes(op="remove", ids=left)
    s.nodes(op="close")


# ==================================================================================== 33 MCP and AI
AI_DIR = [0.75, -1.0, 0.7]


TOWER_CODE = ("const floors = 12, h = 3600, w = 18000, d = 12000;\n"
              "for (let i = 0; i < floors; i++) {\n"
              "  const s = 1 - 0.35 * i / (floors - 1);\n"
              "  const x = (w - w * s) / 2, y = (d - d * s) / 2;\n"
              "  dn.box([x, y, i * h], [x + w * s, y + d * s, i * h + h - 400]);\n"
              "}\n"
              "return 'floors: ' + floors;")


def win_ai(s):
    s.clear()
    s.ask({"cmd": "code", "code": TOWER_CODE}, must=False)
    s.run("SelNone")
    s.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": [95000, -110000, 80000], "target": [9000, 6000, 20000],
           "lens": 50})
    # the AI row under the viewports, and the main window round it
    ui = s.ask({"cmd": "ui"})
    row = [e["rect"] for e in ui.get("toolRow", []) if e.get("rect")]
    y = row[0][1] if row else 783
    x1 = row[-1][0] + row[-1][2] if row else 700
    print("   AI row:", [(e["id"], e.get("rect")) for e in ui.get("toolRow", [])])
    s.window_shot("ai/ai_row.png", crop=[2 * 76, 2 * (y - 4), 2 * (x1 - 72), 2 * 40], width=1300)
    # the main window's lower part (the viewport's bottom, the AI row): the same size in both languages
    s.window_shot("ai/window.png")
    path = os.path.join(IMG, s.lang, "ai", "window.png")
    out = subprocess.run(["sips", "-g", "pixelWidth", "-g", "pixelHeight", path], capture_output=True, text=True).stdout
    pw, ph = [int(x.split(":")[1]) for x in out.strip().splitlines()[1:3]]
    top = 2 * (y - 260)
    # down to just under the AI row and the snaps: what lies below differs in height between the languages
    # and the left part only (the window's width differs too): a fixed size, so the rings sit alike in both
    subprocess.run(["sips", "-c", str(min(ph - top, 2 * (260 + 50))), str(min(pw, 2 * 760)), "--cropOffset", str(top), "1", path,
                    "--out", path], check=True, capture_output=True)
    scale(path, 1100)


def shoot_ai(s):
    s.clear()
    # a model made the way an AI client makes it: one run_code script, landed as commands it replays
    r = s.ask({"cmd": "code", "code": TOWER_CODE}, must=False)
    print("   code:", str(r)[:200])
    s.run("SelNone")
    s.view_fit("ai/code_tower.png", AI_DIR, pad=1.3)


def nothing(s):
    pass


# Each chapter: (its viewport pictures and the pictures Sophicfire writes itself, taken once; its window pictures, per language)
SHOOT = {"jewelry": (shoot_jewelry, win_jewelry), "terrain": (shoot_terrain, win_terrain), "scale": (shoot_scale, win_scale),
         "form": (shoot_form, win_form), "arch": (shoot_arch, win_arch), "ornament": (shoot_ornament, nothing),
         "diagrams": (shoot_diagrams, win_diagrams), "sfnodes": (nothing, win_sfnodes), "ai": (shoot_ai, win_ai)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    wt_app = os.path.join(REPO, "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire")
    main_build = os.path.join(REPO.split("/.claude/worktrees/")[0], "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire")
    ap.add_argument("--app", default=wt_app if os.path.exists(wt_app) else main_build)
    ap.add_argument("--only", default=",".join(CHAPTERS))
    ap.add_argument("--lang", choices=["zh", "en"])
    ap.add_argument("--no-views", action="store_true", help="only the window pictures")
    ap.add_argument("--no-windows", action="store_true", help="only the viewport pictures")
    ap.add_argument("--attach", help="use the test instance already answering on this socket")
    a = ap.parse_args()
    langs = [a.lang] if a.lang else ["en", "zh"]
    for lang in langs:
        views = lang == langs[0] and not a.no_views
        scratch = tempfile.mkdtemp(prefix="sf58d4_%s_" % lang)
        print("[%s] instance in %s" % (lang, scratch))
        with Book(a.app, lang, scratch, views, a.attach) as s:
            if not a.attach:
                s.clean_view()
            for ch in a.only.split(","):
                print("--", ch)
                s.clear()
                if views:
                    SHOOT[ch][0](s)
                    s.clear()
                if not a.no_windows:
                    SHOOT[ch][1](s)
                if os.environ.get("SF_HISTORY_DIR"):  # what the commands answered, kept for writing the chapter's text
                    h = s.ask({"cmd": "history", "lines": 4000})
                    with open(os.path.join(os.environ["SF_HISTORY_DIR"], "%s_%s.txt" % (ch, lang)), "w", encoding="utf-8") as f:
                        f.write("\n".join(h.get("lines", [])))


if __name__ == "__main__":
    main()
