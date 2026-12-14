#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-2: the pictures of the Sophicfire book, part one (chapters 1-13, sophicfire-01-interface ... sophicfire-13-files).

    python3 tools/tutorial_book/shots/basics.py [--app PATH] [--only 4] [--lang zh|en] [--no-views] [--attach SOCKET]

The shared rules of tools/tutorial_book/shoot.py hold: a test instance per language (its own socket in /tmp, scratch
settings with the UI language, a scratch Claude Desktop config), stopped by its own process id; viewport pictures in Pen,
grid and axes hidden, one camera direction per chapter, 3:2, 1200 x 800, the same picture for both languages, saved to
img/<chapter>/; window pictures from the instance in that language, saved to img/<lang>/<chapter>/.

Unlike the sample chapters, each viewport picture is framed on what it shows: the camera keeps the chapter's direction
and lens and backs off to fit the objects' bounding box (frame()). Window pictures that carry red rings get their ring
positions from the window itself (the "ui" request gives every button's rectangle); they are printed as `mark` lines and
written to img/<lang>/<chapter>/marks.txt for the chapter's source.
"""
import argparse
import math
import os
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import shoot  # noqa: E402
from shoot import IMG, REPO, evallib, scale  # noqa: E402

WIN_W = 1300  # window pictures' width after scaling
VIEW_CROP = [70, 40, 900, 600]  # the maximised Perspective view, 3:2, in points (the axes icon at its lower left left out)


def pad_top(path, px):
    """White added above a picture (sips pads both ends evenly: pad twice, then cut the bottom off); returns the
    pixels added at the top."""
    h, w = [int(v) for v in subprocess.run(["sips", "-g", "pixelHeight", "-g", "pixelWidth", path], check=True,
                                           capture_output=True, text=True).stdout.split()[-3::2]]
    subprocess.run(["sips", "-p", str(h + 2 * px), str(w), "--padColor", "FFFFFF", path, "--out", path], check=True,
                   capture_output=True)
    subprocess.run(["sips", "-c", str(h + px), str(w), "--cropOffset", "1", "0", path, "--out", path], check=True,
                   capture_output=True)
    return px - 1


class S(shoot.Shooter):
    """A Shooter on its own socket (sf58d2_...), or attached to an instance already running (--attach)."""

    def __init__(self, app, lang, scratch, attach=None):
        self.lang = lang
        self.marks = {}
        if attach:
            self.sock, self.inst = attach, None
            return
        super().__init__(app, lang, scratch)
        self.sock = "/tmp/sf58d2_%s_%d.sock" % (lang, os.getpid())
        self.inst = evallib.Instance(app, self.sock, scratch)

    def __enter__(self):
        if self.inst:
            self.inst.start(90)
        return self

    def __exit__(self, *exc):
        if self.inst:
            super().__exit__(*exc)

    # ---------------------------------------------------------------- commands
    def lines(self, text):
        """Several command lines, one at a time (each waits for the last)."""
        for line in text.strip().splitlines():
            line = line.strip()
            if line:
                self.run(line)

    def new_ids(self, before):
        return [i for i in self.ids() if i not in before]

    def part(self, **kw):
        kw["cmd"] = "part"
        return self.ask(kw)

    def give(self, oid):
        return self.ask({"cmd": "give_object", "id": oid})

    def key(self, k):
        self.ask({"cmd": "key", "key": k})
        self.idle()

    def type(self, text):
        self.ask({"cmd": "type", "text": text})
        self.ask({"cmd": "key", "key": "Enter"})
        self.idle()

    def start(self, text):
        """A command started and left waiting for picks (no Enter or Escape sent for it)."""
        self.ask({"cmd": "run", "text": text})
        self.idle()

    def idle(self, seconds=60):
        end = time.time() + seconds
        last, same = None, 0
        while time.time() < end:
            st = self.ask({"cmd": "state"})
            if not st.get("playing") and not st.get("running"):
                return st
            same = same + 1 if st.get("prompt") == last else 0
            last = st.get("prompt")
            if same >= 6:
                return st
            time.sleep(0.1)
        return st

    def said(self, n=3):
        return self.ask({"cmd": "history"}).get("lines", [])[-n:]

    # ---------------------------------------------------------------- pictures
    def frame(self, name, direction, k=None, lens=50, ids=None, center=None, display="Pen", views=True, fill=0.8):
        """The Perspective view turned to `direction` (from the objects' middle towards the eye) and backed off until the
        corners of the objects' bounding box fit in `fill` of the picture (k, if given, sets the distance to k times the
        box's half diagonal instead), then shot."""
        if not views:
            return
        objs = [o for o in self.objects() if (ids is None or o["id"] in ids) and o.get("min")]
        lo = [min(o["min"][i] for o in objs) for i in range(3)]
        hi = [max(o["max"][i] for o in objs) for i in range(3)]
        c = center or [(lo[i] + hi[i]) / 2 for i in range(3)]
        n = math.sqrt(sum(d * d for d in direction))
        f = [d / n for d in direction]                      # towards the eye
        z = (0, 1, 0) if abs(f[2]) > 0.99 else (0, 0, 1)    # straight down: the picture's up is +Y
        rx = [z[1] * f[2] - z[2] * f[1], z[2] * f[0] - z[0] * f[2], z[0] * f[1] - z[1] * f[0]]
        rn = math.sqrt(sum(v * v for v in rx))
        rx = [v / rn for v in rx]
        up = [f[1] * rx[2] - f[2] * rx[1], f[2] * rx[0] - f[0] * rx[2], f[0] * rx[1] - f[1] * rx[0]]
        if k is not None:
            r = max(0.5 * math.sqrt(sum((hi[i] - lo[i]) ** 2 for i in range(3))), 1.0)
            dist = r * k
        else:
            # lens 50 is a 46.8 degree diagonal over the view (1011 x 722 points): the crop's half width and height as tangents
            focal = math.hypot(505.5, 361) / math.tan(math.radians(46.793 / 2)) * 50 / lens
            th, tv = 450 * fill / focal, 300 * fill / focal
            dist = 1.0
            for q in [(x, y, zz) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for zz in (lo[2], hi[2])]:
                rel = [q[i] - c[i] for i in range(3)]
                along = sum(rel[i] * f[i] for i in range(3))
                dist = max(dist, along + abs(sum(rel[i] * rx[i] for i in range(3))) / th,
                           along + abs(sum(rel[i] * up[i] for i in range(3))) / tv)
        eye = [c[i] + f[i] * dist for i in range(3)]
        self.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": eye, "target": c, "lens": lens})
        r = self.ask({"cmd": "screenshot", "view": "Perspective", "display": display, "crop": VIEW_CROP})
        path = os.path.join(IMG, name)
        self.save_png(r, path)
        scale(path, shoot.VIEW_W)
        print("  ", os.path.relpath(path, REPO))

    def ui(self):
        return self.ask({"cmd": "ui"})

    def max1(self):
        """The Perspective view alone (MaxViewport flips between one view and four: run only when four are shown)."""
        shown = lambda: [v["name"] for v in self.ui()["viewports"] if v["name"] in ("Top", "Perspective", "Front", "Right")]
        if len(shown()) > 1:
            self.run("4View")
            self.run("MaxViewport")
        if shown() != ["Perspective"]:
            raise SystemExit("MaxViewport left %s" % shown())

    def win(self, name, crop=None, width=WIN_W, marks=(), window=None, pad=0):
        """A window picture (crop in points), saved to img/<lang>/name; marks: (x, y, r, n) in points of the window,
        turned into the picture's pixels and kept for the chapter's source."""
        req = {"cmd": "screenshot"}
        if window:
            req["window"] = window
        r = self.ask(req)
        k = r.get("scale", 2)
        path = os.path.join(IMG, self.lang, name)
        self.save_png(r, path)
        x0 = y0 = 0
        w, h = r["size"][0], r["size"][1]
        if crop:
            x0, y0, cw, ch = [round(v * k) for v in crop]
            w, h = min(cw, w - x0), min(ch, h - y0)
            subprocess.run(["sips", "-c", str(h), str(w), "--cropOffset", str(max(1, y0)), str(max(1, x0)), path, "--out", path],
                           check=True, capture_output=True)
        f = 1.0
        if width and w > width:
            scale(path, width)
            f = width / w
        top = pad_top(path, pad) if pad else 0  # white above a strip, so the rings' badges stay on the picture
        rows = []
        for (x, y, rad, n) in marks:
            rows.append("mark %d,%d,%d %s" % (round((x * k - x0) * f), round((y * k - y0) * f) + top, max(12, round(rad * k * f)), n))
        self.marks[name] = rows
        out = os.path.join(IMG, self.lang, os.path.dirname(name), "marks.txt")
        with open(out, "a", encoding="utf-8") as fh:
            fh.write("%s\n%s\n" % (name, "\n".join(rows)))
        print("  ", os.path.relpath(path, REPO), " ".join(rows))

    def button(self, label, ui=None):
        """A shown button's rectangle by its (English) label or command id."""
        for b in (ui or self.ui())["buttons"]:
            if b.get("visible") and b.get("rect") and (b.get("label") == label or b.get("left") == label):
                return b["rect"]
        raise SystemExit("No shown button %r" % label)

    def ring(self, rect, n, pad=4):
        x, y, w, h = rect
        return (x + w / 2, y + h / 2, max(w, h) / 2 + pad, str(n))

    def tab_strip(self, chapter, tab, labels, name="tab.png"):
        """The toolbar tab `tab` shown and its two rows (tab names, buttons) shot full width: ring 1 on the tab's name,
        2, 3 ... on the buttons named."""
        self.ask({"cmd": "tab", "name": tab})
        time.sleep(0.3)
        u = self.ui()
        st = self.ask({"cmd": "state"})
        x, y, w, h = [t["rect"] for t in u["tabs"] if t["current"]][0]
        win_w = st.get("window", [1415, 980])[0]
        marks = [(x + w / 2, y + h / 2, 22, "1")]
        for j, lab in enumerate(labels):
            marks.append(self.ring(self.button(lab, u), j + 2))
        # only as wide as the tab's name and its buttons need, so the buttons print large enough to tell apart
        right = max([x + w] + [b["rect"][0] + b["rect"][2] for b in u["buttons"]
                               if b.get("visible") and b.get("rect") and b["rect"][1] < 60])
        self.win("%s/%s" % (chapter, name), crop=[0, 0, min(win_w, max(700, right + 14)), 58], marks=marks, pad=24)

    def status_strip(self, name, first, last):
        """The status bar from one of its parts to another (their object names; None: the bar's end)."""
        st = self.ask({"cmd": "state"})
        W, H = st.get("window", [1415, 980])
        at = {e["name"]: e["rect"] for e in self.ui()["statusBar"] if e.get("rect")}
        x0 = max(0, at[first][0] - 6) if first else 0
        x1 = min(W, at[last][0] + at[last][2] + 6) if last else W
        self.win(name, crop=[x0, H - 30, x1 - x0, 30])


# ==================================================================================== chapters
CHAPTERS = {}


def chapter(n):
    def put(fn):
        CHAPTERS[n] = fn
        return fn
    return put


def reset(s):
    s.clear()
    s.run("SelNone")
    if not getattr(s, "gumball_off", False):  # once: no gumball on selected objects, no grid, no axes
        s.run("Gumball Enabled=No")
        s.run("Grid ShowGrid=No ShowAxes=No Apply=All")
        s.gumball_off = True


DIR1 = (1.0, -1.15, 0.8)  # chapter 1's camera direction: from the south-east, above


def typed(s, text):
    """Typed into the command line as a person would, then Return."""
    s.ask({"cmd": "type", "text": text})
    s.ask({"cmd": "key", "key": "Enter"})
    time.sleep(0.5)
    s.idle()


@chapter(1)
def ch01(s, views):
    """The interface: the window and its parts, the command line, a toolbar tab, the sidebar, panels, the status bar."""
    reset(s)
    s.run("Box 0,0,0 40,30,0 20")
    s.run("4ViewZoom")
    s.run("Layer")
    s.run("SelAll")
    typed(s, "What")
    time.sleep(0.4)
    st = s.ask({"cmd": "state"})
    W, H = st.get("window", [1415, 980])
    u = s.ui()
    top = {v["name"]: v["rect"] for v in u["viewports"]}["Top"]
    marks = [
        (W * 0.45, 13, 26, "1"),                                   # toolbar tabs
        (300, 41, 26, "2"),                                        # the tab's buttons
        (38, 300, 34, "3"),                                        # the sidebar
        (top[0] + top[2] / 2, top[1] + top[3] / 2, 60, "4"),       # the viewports
        (40, H - 136, 30, "5"),                                    # the command line
        (W - 150, 200, 60, "6"),                                   # the panels
        (W - 22, 300, 22, "7"),                                    # the panels' column of icons
        (600, H - 13, 24, "8"),                                    # the status bar
        (150, H - 196, 24, "9"),                                   # the AI row
    ]
    s.win("sf01/window.png", marks=marks)
    # the command line: Box typed, its first prompt with its options
    reset(s)
    typed(s, "Box")
    s.win("sf01/cmd_prompt.png", crop=[0, H - 72, 460, 34], width=None)
    for t in ("0,0,0", "40,30,0", "20"):
        typed(s, t)
    time.sleep(0.4)
    s.win("sf01/adjust.png", crop=[W - 258, H - 152, 258, 74], width=None)
    s.run("SelNone")
    s.max1()
    s.frame("sf01/box.png", DIR1, views=views)
    s.run("4View")
    s.tab_strip("sf01", "Standard", ["New", "Undo", "Zoom Extents", "4View", "Layer"])
    sb = [b for b in s.ui()["buttons"] if b.get("visible") and b.get("rect") and b["rect"][0] < 80 and b["rect"][1] > 60]
    by = max(b["rect"][1] + b["rect"][3] for b in sb)
    s.win("sf01/sidebar.png", crop=[0, 60, 80, by - 50], width=None,
          marks=[s.ring(s.button("Box"), 1), s.ring(s.button("Circle"), 2), s.ring(s.button("Move"), 3)])
    s.run("SelAll")
    s.run("Properties")
    time.sleep(0.5)
    s.win("sf01/panel_properties.png", crop=[W - 330, 56, 330, 560], width=None, marks=[(W - 263, 74, 16, "1"), (W - 113, 161, 18, "2"), (W - 274, 431, 16, "3")])
    s.run("SelNone")
    s.run("Layer")
    s.status_strip("sf01/statusbar.png", None, "osnapButton")
    s.status_strip("sf01/statusbar2.png", "smartTrackButton", None)
    s.max1()


def picks(s, command, parts=(), objects=(), finish=True):
    """A command started, given faces / edges (id, kind, index) and whole objects by id, then Return."""
    s.ask({"cmd": "run", "text": command})
    time.sleep(0.6)
    for (oid, kind, i) in parts:
        s.ask({"cmd": "part", "id": oid, kind: i})
    for oid in objects:
        s.give(oid)
    if finish:
        s.ask({"cmd": "key", "key": "Enter"})
        time.sleep(0.5)
        s.idle()


def edges_named(s, oid, test):
    return [e["index"] for e in s.ask({"cmd": "edges", "id": oid})["edges"] if test(e["name"])]


def faces_named(s, oid, test):
    return [f["index"] for f in s.ask({"cmd": "faces", "id": oid})["faces"] if test(f.get("name", ""))]


def table(s):
    """The little table of chapter 2: four legs and a top, 80 x 50 x 40."""
    s.run("Box 5,5,0 10,10,0 36")
    s.run("SelLast")
    s.run("Array 2 2 1 65 35 Enter")
    s.run("Box 0,0,36 80,50,36 4")
    s.run("SelNone")


DIR2 = (1.0, -1.25, 0.75)


@chapter(2)
def ch02(s, views):
    """Views, construction planes, snaps."""
    reset(s)
    table(s)
    s.run("4ViewZoom")
    time.sleep(0.3)
    u = s.ui()
    vps = {v["name"]: v["rect"] for v in u["viewports"]}
    marks = []
    for n, name in enumerate(["Top", "Perspective", "Front", "Right"], 1):
        x, y, w, h = vps[name]
        marks.append((x + 40, y + 12, 22, str(n)))
    s.win("sf02/window4.png", marks=marks)
    s.tab_strip("sf02", "Set View", ["Zoom extents", "Top view", "SetView,World Perspective", "NamedView"], "tab_setview.png")
    s.tab_strip("sf02", "Viewport Layout", ["4View", "Maximize/restore viewport"], "tab_layout.png")
    s.tab_strip("sf02", "Display", ["Wireframe viewport", "Shaded viewport", "Technical viewport", "Pen viewport"], "tab_display.png")
    s.tab_strip("sf02", "CPlanes", ["Set CPlane origin", "Set CPlane:vertical", "Set CPlane by 3 points", "Set CPlane World Top"], "tab_cplanes.png")
    st = s.ask({"cmd": "state"})
    W, H = st.get("window", [1415, 980])
    s.win("sf02/osnaps.png", crop=[78, H - 165, 770, 24], width=None)
    s.status_strip("sf02/status.png", "unitsButton", "gumballButton")
    s.max1()
    if views:
        s.frame("sf02/table.png", DIR2)
        for m in ("Wireframe", "Shaded", "Ghosted", "XRay", "Technical", "Pen", "Arctic", "Artistic"):
            s.frame("sf02/mode_%s.png" % m.lower(), DIR2, display=m)
    # a construction plane stood up on the table's back edge, a rectangle drawn on it
    s.run("CPlane Vertical 0,50,40 80,50,40")
    s.run("Rectangle 10,0 70,30")
    s.run("Circle 40,15 10")
    s.run("CPlane World Top")
    s.run("SelNone")
    s.frame("sf02/cplane_vertical.png", DIR2, views=views)
    # coordinates: absolute, relative, polar
    reset(s)
    s.run("Polyline 0,0,0 r60,0 r0,30 r-20,0 r20<135 Close")
    s.run("SelNone")
    s.frame("sf02/coords.png", (0.0, -0.001, 1.0), lens=50, views=views)


DIR3 = (0.9, -1.3, 0.9)


def shelf(s):
    """Chapter 3's mixed set: three boxes, two balls, three rings, on two layers."""
    s.lines("""
        Box 0,0,0 20,20,0 20
        Box 30,0,0 50,20,0 30
        Box 60,0,0 80,20,0 15
        Sphere 10,45,10 10
        Sphere 40,45,10 10
        Circle 70,45,0 10
        Circle 70,45,8 7
        Circle 70,45,16 4
    """)
    s.run("SelNone")


@chapter(3)
def ch03(s, views):
    """Selecting and visibility."""
    reset(s)
    s.max1()
    shelf(s)
    ids = s.ids()
    s.frame("sf03/set.png", DIR3, views=views)
    s.select([ids[1]])
    s.frame("sf03/click.png", DIR3, views=views, ids=ids)
    s.run("SelNone")
    s.run("SelCrv")
    s.frame("sf03/selcrv.png", DIR3, views=views, ids=ids)
    s.run("Invert")
    s.frame("sf03/invert.png", DIR3, views=views, ids=ids)
    s.run("SelNone")
    s.select(ids[0:3])
    s.run("Hide")
    s.frame("sf03/hide.png", DIR3, views=views, ids=ids)
    s.run("Show")
    s.run("SelNone")
    s.select([ids[3], ids[4]])
    s.run("Isolate")
    s.frame("sf03/isolate.png", DIR3, views=views, ids=ids)
    s.run("Unisolate")
    s.run("SelNone")
    s.select(ids[5:8])
    s.run("Lock")
    s.run("SelAll")
    s.frame("sf03/lock.png", DIR3, views=views, ids=ids)
    s.run("SelNone")
    s.run("Unlock")
    s.run("SelNone")
    s.run("4View")
    s.tab_strip("sf03", "Select", ["SelAll", "Select none", "Select last created objects", "Select by layer", "Select curves", "Selection filter"])
    s.tab_strip("sf03", "Visibility", ["Hide objects", "Show objects", "Isolate objects", "Lock objects"], "tab_visibility.png")
    s.max1()


DIR4 = (0.55, -1.0, 1.25)


@chapter(4)
def ch04(s, views):
    """Curves: drawing, editing, curves from objects."""
    reset(s)
    s.max1()
    # drawing: one of each, in a row
    s.lines("""
        Line 0,0,0 30,0,0
        Polyline 40,0,0 50,20,0 60,0,0 70,20,0 Enter
        Rectangle 80,0,0 110,20,0
        Circle 130,10,0 10
        Arc 160,0,0 170,0,0 180
        Ellipse 195,10,0 210,10,0 195,17,0
        Polygon NumSides=6 235,10,0 245,10,0
        InterpCrv 0,40,0 15,60,0 30,40,0 45,60,0 60,40,0 Enter
        Curve 80,40,0 95,60,0 110,40,0 125,60,0 140,40,0 Enter
        Helix Turns=4 175,50,0 175,50,30 10
    """)
    s.run("SelNone")
    s.frame("sf04/draw_all.png", (0.25, -1.0, 2.2), views=views)
    # Curve against InterpCrv: the same five points, control points shown
    reset(s)
    s.run("InterpCrv 0,0,0 15,20,0 30,0,0 45,20,0 60,0,0 Enter")
    a = s.ids()[-1]
    s.run("Curve 0,40,0 15,60,0 30,40,0 45,60,0 60,40,0 Enter")
    b = s.ids()[-1]
    s.lines("""
        Point 0,40,0
        Point 15,60,0
        Point 30,40,0
        Point 45,60,0
        Point 60,40,0
        Point 0,0,0
        Point 15,20,0
        Point 30,0,0
        Point 45,20,0
        Point 60,0,0
    """)
    s.run("SelNone")
    s.frame("sf04/interp_vs_curve.png", (0, -0.001, 1), views=views)
    # editing: a plate outline from a rectangle and a circle
    reset(s)
    s.run("Rectangle 0,0,0 80,50,0")
    s.run("Circle 80,50,0 20")
    s.run("SelNone")
    s.frame("sf04/edit_1.png", (0, -0.001, 1), views=views)
    s.run("SelAll")
    s.run("CurveBoolean DeleteInput=Yes 40,25,0 75,45,0 90,60,0 Enter")
    s.run("SelNone")
    s.frame("sf04/edit_2.png", (0, -0.001, 1), views=views)
    s.run("SelAll")
    s.run("FilletCorners 6")
    s.run("SelNone")
    s.frame("sf04/edit_3.png", (0, -0.001, 1), views=views)
    s.run("SelAll")
    s.run("Offset 5 40,25,0")
    s.run("SelNone")
    s.frame("sf04/edit_4.png", (0, -0.001, 1), views=views)
    # rebuild: a wavy InterpCrv with many points made simpler
    reset(s)
    s.run("InterpCrv 0,0,0 10,8,0 20,-3,0 30,9,0 40,-2,0 50,10,0 60,0,0 70,6,0 80,0,0 Enter")
    s.run("SelAll")
    s.run("PointsOn")
    s.frame("sf04/rebuild_1.png", (0, -0.001, 1), views=views)
    s.run("PointsOff")
    s.run("SelAll")
    s.run("Rebuild PointCount=6 Degree=3 Enter")
    s.run("SelAll")
    s.run("PointsOn")
    s.frame("sf04/rebuild_2.png", (0, -0.001, 1), views=views)
    s.run("PointsOff")
    # curves from objects: a sphere's contours, a box's section, the edges where two solids meet
    reset(s)
    s.run("Sphere 0,0,20 20")
    s.run("SelAll")
    s.run("Contour 0,0,0 0,0,1 5")
    s.run("SelNone")
    s.frame("sf04/contour.png", DIR4, views=views)
    reset(s)
    s.run("Box -20,-20,0 20,20,0 30")
    box = s.ids()[-1]
    s.run("Cylinder 20,20,-5 15 40")
    s.run("SelAll")
    s.run("Intersect")
    s.run("SelNone")
    s.frame("sf04/intersect.png", DIR4, views=views)
    s.tab_strip("sf04", "Curve Tools", ["Fillet curves", "Offset curve", "Rebuild curve", "Curve Boolean", "Project curves or control points"])


DIR5 = (1.0, -1.2, 0.8)


@chapter(5)
def ch05(s, views):
    """Surfaces: from curves, editing, a first look at analysis."""
    reset(s)
    s.max1()
    # extrude: a wave curve straight up
    s.run("InterpCrv 0,0,0 20,10,0 40,-10,0 60,10,0 80,0,0 Enter")
    s.run("SelNone")
    s.frame("sf05/extrude_1.png", DIR5, views=views)
    s.run("SelAll")
    s.run("ExtrudeCrv 30")
    s.run("SelNone")
    s.frame("sf05/extrude_2.png", DIR5, views=views)
    # loft: a vase through four circles
    reset(s)
    s.lines("""
        Circle 0,0,0 15
        Circle 0,0,20 22
        Circle 0,0,45 10
        Circle 0,0,60 14
    """)
    s.run("SelNone")
    s.frame("sf05/loft_1.png", DIR5, views=views)
    s.run("SelAll")
    s.run("Loft Enter")
    s.run("SelNone")
    s.frame("sf05/loft_2.png", DIR5, views=views)
    # revolve: a cup's profile round the Z axis
    reset(s)
    s.run("Polyline 0,0,0 30,0,0 30,0,4 Enter")
    s.run("InterpCrv 30,0,4 34,0,25 40,0,50 Enter")
    s.run("SelAll")
    s.run("Join")
    s.run("SelNone")
    s.frame("sf05/revolve_1.png", DIR5, views=views)
    s.run("SelAll")
    s.run("Revolve 0,0,0 0,0,10 360")
    s.run("SelNone")
    s.run("SelCrv")  # the profile hidden: it lies on the cup, a second line beside its outline
    s.run("Hide")
    s.frame("sf05/revolve_2.png", DIR5, views=views)
    s.run("Show")
    # sweep1: a circle along a curved rail
    reset(s)
    s.run("InterpCrv 0,0,0 30,20,10 60,0,20 90,20,30 Enter")
    rail = s.ids()[-1]
    s.run("CPlane Vertical 0,0,0 -20,30,0")
    s.run("Circle 0,0 6")
    sec = s.ids()[-1]
    s.run("CPlane World Top")
    s.run("SelNone")
    s.frame("sf05/sweep_1.png", DIR5, views=views)
    s.select([rail])
    picks(s, "Sweep1", objects=[sec], finish=False)
    s.key("Enter")
    s.key("Enter")
    s.run("SelNone")
    s.select([rail, sec])  # hidden: the rail starts inside the tube's open end
    s.run("Hide")
    s.run("SelNone")
    s.frame("sf05/sweep_2.png", DIR5, views=views)
    s.run("Show")
    # planar surface with a hole, and a network surface
    reset(s)
    s.run("Rectangle 0,0,0 60,40,0")
    s.run("Circle 30,20,0 10")
    s.run("SelAll")
    s.run("PlanarSrf")
    s.run("SelNone")
    s.frame("sf05/planar.png", DIR5, views=views)
    reset(s)
    s.lines("""
        InterpCrv 0,0,0 30,0,10 60,0,0 Enter
        InterpCrv 0,60,0 30,60,-8 60,60,0 Enter
        InterpCrv 0,0,0 0,30,15 0,60,0 Enter
        InterpCrv 60,0,0 60,30,5 60,60,0 Enter
        InterpCrv 30,0,10 30,30,20 30,60,-8 Enter
    """)
    s.run("SelNone")
    s.frame("sf05/network_1.png", DIR5, views=views)
    s.run("SelAll")
    s.run("NetworkSrf")
    s.run("SelNone")
    s.frame("sf05/network_2.png", DIR5, views=views)
    # editing: offset a surface, a fillet between two planes
    srf = s.ids()[-1]
    s.select(s.ids()[:-1])  # the five curves hidden: the surface alone from here on
    s.run("Hide")
    s.run("SelNone")
    s.select([srf])
    s.run("OffsetSrf 6")
    s.run("SelNone")
    s.frame("sf05/offset.png", DIR5, views=views)
    s.run("Show")
    reset(s)
    s.run("Plane 0,0,0 60,40,0")
    p1 = s.ids()[-1]
    s.run("CPlane Vertical 0,30,0 60,30,0")
    s.run("Plane 0,-10 60,30")
    p2 = s.ids()[-1]
    s.run("CPlane World Top")
    s.run("SelNone")
    s.frame("sf05/fillet_1.png", DIR5, views=views)
    picks(s, "FilletSrf Radius=8", parts=[(p1, "face", 0), (p2, "face", 0)], finish=False)
    s.idle()
    s.run("SelNone")
    s.frame("sf05/fillet_2.png", DIR5, views=views)
    # analysis: zebra and curvature colours on the network surface (drawn Shaded: Pen leaves the colours out)
    reset(s)
    s.lines("""
        InterpCrv 0,0,0 30,0,10 60,0,0 Enter
        InterpCrv 0,60,0 30,60,-8 60,60,0 Enter
        InterpCrv 0,0,0 0,30,15 0,60,0 Enter
        InterpCrv 60,0,0 60,30,5 60,60,0 Enter
        InterpCrv 30,0,10 30,30,20 30,60,-8 Enter
    """)
    s.run("SelAll")
    s.run("NetworkSrf")
    srf = s.ids()[-1]
    s.select([i for i in s.ids() if i != srf])
    s.run("Hide")
    s.select([srf])
    s.run("Zebra Stripes=Thin")
    s.run("SelNone")
    s.frame("sf05/zebra.png", DIR5, views=views, display="Shaded", ids=[srf])
    s.run("ZebraOff")
    s.select([srf])
    s.run("CurvatureAnalysis Style=Mean")
    s.key("Enter")
    s.run("SelNone")
    s.frame("sf05/curvature.png", DIR5, views=views, display="Shaded", ids=[srf])
    s.run("CurvatureAnalysisOff")
    s.run("Show")
    s.tab_strip("sf05", "Surface Tools", ["Fillet Surface", "Blend Surface", "Offset Surface", "Rebuild surface", "Curvature analysis"])


DIR6 = (1.0, -1.3, 0.9)


@chapter(6)
def ch06(s, views):
    """Solids: primitives, Booleans, fillets and chamfers, shell, push and pull, holes."""
    reset(s)
    s.max1()
    s.lines("""
        Box 0,0,0 30,30,0 30
        Sphere 55,15,15 15
        Cylinder 95,15,0 15 30
        Cone 135,15,0 15 30
        Torus 175,15,8 15 6
    """)
    s.run("InterpCrv 205,0,0 215,15,10 225,0,20 235,15,30 Enter")
    s.run("SelLast")
    s.run("Pipe Flat 4 4 Enter")
    s.run("SelNone")
    s.frame("sf06/primitives.png", (0.35, -1.0, 0.9), views=views)
    # Booleans: a box and a cylinder through it, three ways
    for name, cmd in (("union", "BooleanUnion"), ("difference", "BooleanDifference"), ("intersection", "BooleanIntersection")):
        reset(s)
        s.run("Box 0,0,0 40,40,0 30")
        b = s.ids()[-1]
        s.run("Cylinder 40,40,-5 18 40")
        c = s.ids()[-1]
        s.run("SelNone")
        if name == "union":
            s.frame("sf06/bool_before.png", DIR6, views=views)
        if cmd == "BooleanUnion":
            s.select([b, c])
            s.run(cmd)
        else:
            s.select([b])
            picks(s, cmd, objects=[c])
        s.run("SelNone")
        s.frame("sf06/bool_%s.png" % name, DIR6, views=views)
    # a bracket: an L profile extruded into a solid, filleted, a hole, a shell
    reset(s)
    s.run("Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close")
    s.run("SelLast")
    s.run("ExtrudeCrv Solid=Yes DeleteInput=Yes 40")
    s.run("SelNone")
    br = s.ids()[-1]
    s.frame("sf06/bracket_1.png", (1.0, -1.6, 0.9), views=views)
    # the inside corner, rounded
    inner = [e["index"] for e in s.ask({"cmd": "edges", "id": br})["edges"]
             if e.get("type") == "line" and abs(e["start"][0] - 8) < 0.01 and abs(e["start"][2] - 8) < 0.01 and abs(e["end"][0] - 8) < 0.01]
    picks(s, "FilletEdge Radius=6", parts=[(br, "edge", i) for i in inner])
    # the outer vertical edges, chamfered
    outer = [e["index"] for e in s.ask({"cmd": "edges", "id": br})["edges"]
             if e.get("type") == "line" and abs(e["start"][0] - 60) < 0.01 and abs(e["end"][0] - 60) < 0.01
             and abs(e["start"][2] - e["end"][2]) > 1]
    picks(s, "ChamferEdge Distance=3 Style=Equal", parts=[(br, "edge", i) for i in outer])
    s.run("SelNone")
    s.frame("sf06/bracket_2.png", (1.0, -1.6, 0.9), views=views)
    s.start("RoundHole Diameter=8 Depth=Through Direction=Normal Head=Counterbore")
    for at in ([36, 20, 8], [50, 20, 8]):
        s.ask({"cmd": "view", "name": "Perspective", "action": "click", "at": at, "turn": True})
        time.sleep(0.3)
    s.key("Enter")
    s.run("SelNone")
    s.frame("sf06/bracket_3.png", (1.0, -1.6, 0.9), views=views)
    # push and pull, shell
    reset(s)
    s.run("Box 0,0,0 50,40,0 20")
    bx = s.ids()[-1]
    top = faces_named(s, bx, lambda n: n == "top")
    picks(s, "PushPull", parts=[(bx, "face", top[0])], finish=False)
    s.type("10")
    s.run("SelNone")
    s.frame("sf06/pushpull.png", DIR6, views=views)
    reset(s)
    s.run("Box 0,0,0 50,40,0 30")
    bx = s.ids()[-1]
    top = faces_named(s, bx, lambda n: n == "top")
    picks(s, "Shell Thickness=3", parts=[(bx, "face", top[0])])
    s.run("SelNone")
    s.frame("sf06/shell.png", DIR6, views=views)
    s.tab_strip("sf06", "Solid Tools", ["Boolean union", "Boolean difference", "Fillet edges", "Chamfer edges", "Shell closed polysurface", "RoundHole"])


DIR7 = (1.0, -1.25, 0.85)


@chapter(7)
def ch07(s, views):
    """SubD: boxes and spheres that stay smooth, faces pulled out, edges creased, then NURBS."""
    reset(s)
    s.max1()
    s.lines("""
        SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 30,30,0 30
        SubDSphere Type=QuadSphere 60,15,15 15
        SubDCylinder Caps=Yes 100,15,0 15 30
    """)
    s.run("SelNone")
    s.frame("sf07/primitives.png", DIR7, views=views)
    # a SubD box, its middle top face pulled up twice, its bottom edges creased
    reset(s)
    s.run("SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 60,60,0 30")
    s.run("SelNone")
    s.frame("sf07/step_1.png", DIR7, views=views, center=[30, 30, 30])
    s.run("SelSubDRegion Kind=Faces Box=19,19,29,41,41,31")
    s.run("ExtrudeSubD 20")
    s.run("SelNone")
    s.frame("sf07/step_2.png", DIR7, views=views, center=[30, 30, 30])
    s.run("SelSubDRegion Kind=Faces Box=19,19,49,41,41,51")
    s.run("ExtrudeSubD 12")
    s.run("SelNone")
    s.frame("sf07/step_3.png", DIR7, views=views, center=[30, 30, 30])
    s.run("SelSubDRegion Kind=Edges Box=-1,-1,-1,61,61,1")
    s.run("Crease")
    s.run("SelNone")
    s.frame("sf07/step_4.png", DIR7, views=views, center=[30, 30, 30])
    sd = s.ids()[-1]
    s.select([sd])
    s.run("SubDDisplayToggle")
    s.run("SelNone")
    s.frame("sf07/boxmode.png", DIR7, views=views, center=[30, 30, 30])
    s.select([sd])
    s.run("SubDDisplayToggle")
    s.run("SelNone")
    # the top faces inset; a corner point bevelled
    for name, kind, box, command in (("inset", "Faces", "-1,-1,39,61,61,41", "Inset 10"),
                                     ("bevel_vertex", "Vertices", "59,-1,39,61,1,41", "BevelVertex Segments=1 14")):
        reset(s)
        s.run("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 60,60,0 40")
        s.run("SelSubDRegion Kind=%s Box=%s" % (kind, box))
        s.run(command)
        s.run("SelNone")
        s.frame("sf07/%s.png" % name, DIR7, views=views)
    # half a shape, made whole by Reflect
    reset(s)
    s.run("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 30,40,0 30")
    s.run("SelSubDRegion Kind=Faces Box=29,19,14,31,41,31")
    s.run("ExtrudeSubD 25")
    s.run("SelNone")
    s.frame("sf07/reflect_1.png", DIR7, views=views)
    s.run("SelAll")
    s.run("Reflect X")
    s.run("SelNone")
    s.frame("sf07/reflect_2.png", DIR7, views=views)
    # to NURBS
    s.run("SelAll")
    s.run("ToNURBS Merge=Yes DeleteInput=Yes")
    s.run("SelNone")
    s.frame("sf07/tonurbs.png", DIR7, views=views)
    s.tab_strip("sf07", "SubD Tools", ["SubDSphere", "SubDBox", "Reflect SubD object", "ExtrudeSubD", "Convert objects to Nurbs", "Toggle SubD display"])


DIR8 = (1.0, -1.2, 0.9)


@chapter(8)
def ch08(s, views):
    """Meshes: from NURBS, reduced and remeshed, Booleans, holes filled."""
    reset(s)
    s.max1()
    s.run("Sphere 0,0,20 20")
    sp = s.ids()[-1]
    s.select([sp])
    s.run("Mesh Quality=Coarse DeleteInput=Yes Enter")
    s.run("SelNone")
    s.frame("sf08/mesh_coarse.png", DIR8, views=views, display="Shaded")
    s.run("SelAll")
    s.run("ReduceMesh Percent=25 Enter")
    s.run("SelNone")
    s.frame("sf08/mesh_reduced.png", DIR8, views=views, display="Shaded")
    s.run("SelAll")
    s.run("QuadRemesh TargetQuadCount=300 Output=Mesh DeleteInput=Yes Enter")
    s.run("SelNone")
    s.frame("sf08/mesh_quad.png", DIR8, views=views, display="Shaded")
    # Booleans of meshes: a box and a ball
    reset(s)
    s.run("Box -15,-15,0 15,15,0 30")
    s.run("Sphere 15,15,30 14")
    s.run("SelAll")
    s.run("Mesh Quality=Coarse DeleteInput=Yes Enter")
    s.run("SelAll")
    s.run("MeshBooleanUnion")
    s.run("SelNone")
    s.frame("sf08/mesh_union.png", DIR8, views=views, display="Shaded")
    # an open cup meshed, its hole filled
    reset(s)
    s.run("Polyline 0,0,0 25,0,0 25,0,4 Enter")
    s.run("InterpCrv 25,0,4 28,0,25 34,0,45 Enter")
    s.run("SelAll")
    s.run("Join")
    s.run("SelAll")
    s.run("Revolve 0,0,0 0,0,10 360 DeleteInput=Yes")
    s.run("SelAll")
    s.run("Mesh Quality=Coarse DeleteInput=Yes Enter")
    s.run("SelAll")
    s.run("ShowEdges Keep=Yes Enter")
    s.run("SelNone")
    s.frame("sf08/open_mesh.png", DIR8, views=views, display="Shaded")
    s.run("SelAll")
    s.run("FillMeshHoles FillOuter=Yes")
    s.run("SelAll")
    s.run("ShowEdges Keep=Yes Enter")
    s.run("SelNone")
    s.frame("sf08/filled.png", DIR8, views=views, display="Shaded")
    s.tab_strip("sf08", "Mesh Tools", ["Check objects", "Fill mesh Hole", "Mesh from surface/polysurface", "Mesh Boolean union", "QuadRemesh", "ReduceMesh"])


DIR9 = (1.0, -1.3, 0.95)


@chapter(9)
def ch09(s, views):
    """Transform, array, deform."""
    reset(s)
    s.max1()
    # move, copy, rotate, scale, mirror: one block, five results in a row
    s.run("Polyline 0,0,0 20,0,0 20,8,0 8,8,0 8,20,0 0,20,0 Close")
    s.run("SelLast")
    s.run("ExtrudeCrv Solid=Yes DeleteInput=Yes 25")
    b = s.ids()[-1]
    s.run("SelNone")
    s.frame("sf09/block.png", DIR9, views=views)
    s.select([b])
    s.run("Copy 0,0,0 40,0,0 Enter")
    s.run("SelLast")
    s.run("Rotate 50,10,0 45")
    s.select([b])
    s.run("Copy 0,0,0 80,0,0 Enter")
    s.run("SelLast")
    s.run("Scale 80,0,0 0.6")
    s.select([b])
    s.run("Mirror -10,0,0 -10,10,0")
    s.run("SelNone")
    s.frame("sf09/basic.png", (0.6, -1.3, 1.0), views=views)
    # arrays: a grid of posts, a ring of seats, blocks along a curve
    reset(s)
    s.run("Cylinder 0,0,0 3 20")
    s.run("SelLast")
    s.run("Array 5 3 1 15 15 Enter")
    s.run("SelNone")
    s.frame("sf09/array.png", DIR9, views=views)
    reset(s)
    s.run("Box 30,-6,0 42,6,0 8")
    s.run("SelLast")
    s.run("ArrayPolar 0,0,0 12 360 Enter")
    s.run("Cylinder 0,0,0 10 12")
    s.run("SelNone")
    s.frame("sf09/arraypolar.png", DIR9, views=views)
    reset(s)
    s.run("InterpCrv 0,0,0 40,30,0 80,0,0 120,30,0 Enter")
    path = s.ids()[-1]
    s.run("Box -3,-3,0 3,3,0 12")
    item = s.ids()[-1]
    s.select([item])
    s.start("ArrayCrv")
    s.give(path)
    time.sleep(0.4)
    s.type("Items=12")
    s.key("Enter")
    s.run("SelNone")
    s.frame("sf09/arraycrv.png", DIR9, views=views)
    # deform: a tall block twisted, tapered, bent
    for name, cmd in (("twist", "Twist 10,10,0 10,10,80 90"), ("taper", "Taper 10,10,0 10,10,80 10 3"),
                      ("bend", "Bend 10,10,0 10,10,80 40,10,80")):
        reset(s)
        s.run("Box 0,0,0 20,20,0 80")
        if name == "block":
            pass
        s.run("SelAll")
        s.run(cmd)
        s.run("SelNone")
        s.frame("sf09/%s.png" % name, DIR9, views=views)
    s.tab_strip("sf09", "Transform", ["Move", "Copy", "Rotate", "Mirror", "Array", "Polar array", "Twist", "Bend"])


DIR10 = (1.0, -1.3, 0.9)


@chapter(10)
def ch10(s, views):
    """Layers, properties, groups, blocks."""
    reset(s)
    s.max1()
    s.lines("""
        Box 0,0,0 60,40,0 4
        Box 2,2,4 8,8,4 30
        Box 52,2,4 58,8,4 30
        Box 2,32,4 8,38,4 30
        Box 52,32,4 58,38,4 30
    """)
    ids = s.ids()
    s.run("SelNone")
    s.run("-Layer New Posts #3b6fd4 Enter")
    s.run("-Layer New Base #d0603a Enter")
    s.select(ids[1:])
    s.run("ChangeLayer Posts")
    s.select(ids[0:1])
    s.run("ChangeLayer Base")
    s.run("SelNone")
    s.run("4View")
    s.run("Layer")
    time.sleep(0.4)
    st = s.ask({"cmd": "state"})
    W, H = st.get("window", [1415, 980])
    s.win("sf10/layers_panel.png", crop=[W - 330, 56, 330, 300], width=None,
          marks=[(W - 296, 102, 15, "1"), (W - 207, 184, 11, "2"), (W - 182, 184, 11, "3"), (W - 156, 184, 11, "4"),
                 (W - 134, 184, 11, "5")])
    s.max1()
    s.frame("sf10/layers.png", DIR10, views=views, display="Shaded")
    s.run("SelLayer Posts")
    s.frame("sf10/sellayer.png", DIR10, views=views, ids=ids)
    s.run("SelNone")
    # a group: the posts picked together
    s.select(ids[1:])
    s.run("Group Posts")
    s.run("SelNone")
    s.run("SelGroup Posts")
    s.frame("sf10/group.png", DIR10, views=views, ids=ids)
    s.run("SelNone")
    # one post's properties: its layer, its colour
    s.run("4View")
    s.select(ids[1:2])
    s.run("Properties")
    time.sleep(0.5)
    s.win("sf10/properties.png", crop=[W - 330, 56, 330, 300], width=None,
          marks=[(W - 263, 74, 16, "1"), (W - 150, 160, 18, "2"), (W - 160, 196, 18, "3")])
    s.run("SelNone")
    s.run("Layer")
    s.max1()
    # a block: the table made a block and placed three more times
    reset(s)
    s.lines("""
        Box 0,0,0 60,40,0 4
        Box 2,2,4 8,8,4 30
        Box 52,2,4 58,8,4 30
        Box 2,32,4 8,38,4 30
        Box 52,32,4 58,38,4 30
    """)
    s.run("SelAll")
    s.run("Block 0,0,0 Stool")
    s.run("Insert Stool 80,0,0")
    s.run("Insert Stool Rotation=30 160,0,0")
    s.run("Insert Stool Scale=0.6 240,0,0")
    s.run("SelNone")
    s.frame("sf10/blocks.png", (0.5, -1.3, 0.9), views=views)
    s.run("4View")
    s.tab_strip("sf10", "Standard", ["Layer", "Properties"])
    s.max1()


DIR11 = (0.0, -0.001, 1.0)


@chapter(11)
def ch11(s, views):
    """Dimensions, text, hatches, Make2D, layouts."""
    reset(s)
    s.max1()
    s.lines("""
        Rectangle 0,0,0 100,60,0
        Circle 30,30,0 12
        Circle 75,30,0 8
    """)
    s.run("SelNone")
    s.frame("sf11/plate.png", DIR11, views=views, center=[50, 25, 0])
    s.lines("""
        Dim 0,0,0 100,0,0 50,-15,0
        Dim 100,0,0 100,60,0 115,30,0
        Dim 0,30,0 30,30,0 15,70,0
    """)
    s.run("SelNone")
    s.frame("sf11/dims.png", DIR11, views=views, center=[50, 25, 0])
    s.start("DimRadius")
    s.ask({"cmd": "view", "name": "Perspective", "action": "click", "at": [83, 30, 0], "turn": True})
    time.sleep(0.3)
    s.type("95,45,0")
    s.start("Leader 30,42,0 45,55,0 60,55,0 Enter")
    s.type("Hole 24")
    s.run("SelNone")
    s.frame("sf11/notes.png", DIR11, views=views, center=[50, 25, 0])
    curves = [o["id"] for o in s.objects() if "Curve" in o["kind"]]
    s.select(curves)
    s.run("Hatch Pattern=Hatch1 Scale=20 Enter")
    s.run("SelNone")
    s.frame("sf11/hatch.png", DIR11, views=views, center=[50, 25, 0])
    # Make2D of a small solid
    reset(s)
    s.run("Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close")
    s.run("SelLast")
    s.run("ExtrudeCrv Solid=Yes DeleteInput=Yes 40")
    solid = s.ids()
    s.run("SelAll")
    s.run("Make2D View=FourViews HiddenLines=No Enter")
    s.run("SelNone")
    drawn = [i for i in s.ids() if i not in solid]
    s.select(solid)
    s.run("Hide")
    s.frame("sf11/make2d.png", DIR11, views=views, ids=drawn)
    s.run("Show")
    s.run("SelNone")
    s.tab_strip("sf11", "Drafting", ["Linear dimension", "Radial dimension", "Create text", "Leader", "Hatch", "Make2D", "New layout"])


DIR12 = (1.0, -1.25, 0.85)


@chapter(12)
def ch12(s, views):
    """Analysis and checks."""
    reset(s)
    s.max1()
    # a soft surface for zebra and curvature
    s.lines("""
        InterpCrv 0,0,0 30,0,10 60,0,0 Enter
        InterpCrv 0,60,0 30,60,-8 60,60,0 Enter
        InterpCrv 0,0,0 0,30,15 0,60,0 Enter
        InterpCrv 60,0,0 60,30,5 60,60,0 Enter
        InterpCrv 30,0,10 30,30,20 30,60,-8 Enter
    """)
    s.run("SelAll")
    s.run("NetworkSrf")
    srf = s.ids()[-1]
    s.select([i for i in s.ids() if i != srf])
    s.run("Delete")
    s.select([srf])
    s.run("Zebra Stripes=Medium")
    s.run("SelNone")
    s.frame("sf12/zebra.png", DIR12, views=views, display="Shaded")
    s.run("ZebraOff")
    s.select([srf])
    s.run("CurvatureAnalysis Style=Mean")
    s.run("SelNone")
    s.frame("sf12/curvature.png", DIR12, views=views, display="Shaded")
    s.run("CurvatureAnalysisOff")
    # draft angle on a ball (from the top down: more and more steep), thickness on a shelled box
    reset(s)
    s.run("Sphere 0,0,0 20")
    s.run("SelAll")
    s.run("DraftAngleAnalysis Direction=WorldZ Min=0 Max=10")
    s.run("SelNone")
    s.frame("sf12/draft.png", DIR12, views=views, display="Shaded")
    s.run("DraftAngleAnalysisOff")
    reset(s)
    s.run("Box 0,0,0 50,40,0 30")
    bx = s.ids()[-1]
    top = faces_named(s, bx, lambda n: n == "top")
    picks(s, "Shell Thickness=2", parts=[(bx, "face", top[0])])
    s.run("SelAll")
    s.run("ThicknessAnalysis Min=1 Max=5")
    s.run("SelNone")
    s.frame("sf12/thickness.png", DIR12, views=views, display="Shaded")
    s.run("ThicknessAnalysisOff")
    # naked edges: a box with its top face taken off
    reset(s)
    s.run("Box 0,0,0 40,30,0 20")
    bx = s.ids()[-1]
    top = faces_named(s, bx, lambda n: n == "top")
    picks(s, "DeleteFaces", parts=[(bx, "face", top[0])])
    s.run("SelAll")
    s.run("ShowEdges EdgeType=Naked Keep=Yes Enter")
    s.run("SelNone")
    s.frame("sf12/naked.png", DIR12, views=views)
    s.tab_strip("sf12", "Surface Tools", ["Curvature analysis", "Show edges", "Show object direction"])


@chapter(13)
def ch13(s, views):
    """Files and exchange: the File menu, Save / Open, Import / Export, Insert."""
    reset(s)
    s.run("4View")
    s.ask({"cmd": "screenshot", "menus": ["menu.file"]})
    r = s.ask({"cmd": "screenshot", "menus": ["menu.file"]})
    path = os.path.join(IMG, s.lang, "sf13/file_menu.png")
    s.save_png(r, path)
    print("  ", os.path.relpath(path, REPO))
    s.tab_strip("sf13", "Standard", ["New", "Open", "Save", "Print"])
    # a round trip through OBJ: a solid exported as a mesh, imported again
    s.max1()
    s.run("Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close")
    s.run("SelLast")
    s.run("ExtrudeCrv Solid=Yes DeleteInput=Yes 40")
    s.run("SelNone")
    s.frame("sf13/part.png", (1.0, -1.6, 0.9), views=views)
    out = os.path.join(tempfile.gettempdir(), "sf58d2_part_%d.stl" % os.getpid())
    s.run("SelAll")
    s.run("-Export " + out)
    print("   exported:", os.path.exists(out), s.said()[-2:])
    s.clear()
    s.run("Import " + out)
    s.run("SelNone")
    s.frame("sf13/part_stl.png", (1.0, -1.6, 0.9), views=views, display="Shaded")
    if os.path.exists(out):
        os.remove(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--app", default=os.path.join(REPO, "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire"))
    ap.add_argument("--only", type=int, action="append", help="a chapter's number (repeatable)")
    ap.add_argument("--lang", choices=["zh", "en"])
    ap.add_argument("--no-views", action="store_true", help="only the window pictures")
    ap.add_argument("--attach", help="the socket of a test instance already running (no new instance)")
    a = ap.parse_args()
    if not a.attach and not os.path.exists(a.app):
        raise SystemExit("No Sophicfire at %s (build it, or give --app)." % a.app)
    langs = [a.lang] if a.lang else ["en", "zh"]
    todo = sorted(a.only or CHAPTERS)
    for lang in langs:
        views = lang == langs[0] and not a.no_views  # viewport pictures are the same in both languages: taken once
        for n in todo:  # the marks of a chapter's window pictures are written afresh
            m = os.path.join(IMG, lang, "sf%02d" % n, "marks.txt")
            if os.path.exists(m):
                os.remove(m)
        scratch = tempfile.mkdtemp(prefix="sf58d2_%s_" % lang)
        print("[%s] instance in %s" % (lang, scratch))
        with S(a.app, lang, scratch, attach=a.attach) as s:
            for n in todo:
                print("chapter %d" % n)
                CHAPTERS[n](s, views)


if __name__ == "__main__":
    main()
