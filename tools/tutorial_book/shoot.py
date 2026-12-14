#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58B (docs/commands/batch58_plan.md): the screenshots of the tutorial sample chapters, taken from Sophicfire itself.

    python3 tools/tutorial_book/shoot.py [--app PATH] [--only nodes|cut] [--lang zh|en]

Each language gets a test instance of its own (tools/eval/evallib.Instance: its own socket in /tmp, a scratch settings
folder with the UI language set, a scratch Claude Desktop config), one at a time, stopped by its own process id. The
user's Sophicfire, its control.sock and its settings are never touched.

The rules every picture follows (docs/tutorials/book/README in the build script's docstring):
- viewport pictures: the Perspective view maximised, display mode Pen (white ground, black lines; it also draws
  the lines Knife scores on a face, which Technical leaves out), grid and axes
  hidden, the same camera direction for every picture of a chapter, cropped to 900 x 600 points (3:2), saved at 2x and
  scaled to 1200 x 800; the same picture serves both languages;
- window pictures (node editor, the Cut tab, the DrawCut panel): taken from the instance in that language, saved to
  img/<lang>/;
- nothing is marked here: the red rings and numbers are drawn by the build script over the picture (one colour, one size).
"""
import argparse
import base64
import json
import os
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib  # noqa: E402

IMG = os.path.join(REPO, "docs", "tutorials", "book", "img")
CROP = [80, 40, 900, 600]           # the viewport's middle, 3:2, in points (the axes icon left out)
VIEW_W = 1200                        # viewport pictures' width after scaling
# One direction for the whole Cut chapter: from the south-east, above (the box is 120 x 80 x 50 at the origin).
CUT_TARGET = [60, 40, 16]
CUT_EYE = [60 + 196, 40 - 222, 16 + 176]
NODE_TARGET = [0, 0, -4]
NODE_EYE = [150, -190, 150]


class Shooter:
    def __init__(self, app, lang, scratch):
        self.lang = lang
        self.sock = "/tmp/sf58b_%s_%d.sock" % (lang, os.getpid())
        os.makedirs(os.path.join(scratch, "settings", "Sophicfire"), exist_ok=True)
        with open(os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini"), "w", encoding="utf-8") as f:
            f.write("[%%General]\nLanguage=%s\n" % ("zh_CN" if lang == "zh" else "en"))
            if os.environ.get("SHOT_WINDOW"):  # the window's width in points, for window pictures (--no-views) only:
                f.write(saved_geometry(int(os.environ["SHOT_WINDOW"])))  # at 1700 every tab and switch shows
        self.inst = evallib.Instance(app, self.sock, scratch)

    def __enter__(self):
        self.inst.start(90)
        return self

    def __exit__(self, *exc):
        p = self.inst.proc
        if p and p.poll() is None:
            os.kill(p.pid, signal.SIGTERM)  # our own instance, by its process id
            try:
                p.wait(20)
            except subprocess.TimeoutExpired:
                os.kill(p.pid, signal.SIGKILL)
        self.inst.proc = None
        if os.path.exists(self.sock):
            os.remove(self.sock)

    # ---------------------------------------------------------------- talking to it
    def ask(self, req, must=True):
        r = evallib.ask(self.sock, req, timeout=300)
        if must and not r.get("ok", False):
            raise SystemExit("%s failed: %s" % (json.dumps(req)[:200], json.dumps(r)[:400]))
        return r

    def run(self, text, finish="Enter"):
        """Command lines played; a command left waiting at the end (Grid's options, an empty Delete) is answered with
        `finish` once, then Escape."""
        self.ask({"cmd": "run", "text": text})
        last, same, sent = None, 0, []
        end = time.time() + 300
        while time.time() < end:
            st = self.ask({"cmd": "state"})
            if not st.get("playing") and not st.get("running"):
                return st
            same = same + 1 if st.get("prompt") == last else 0
            last = st.get("prompt")
            if same >= 10:  # one second on the same prompt: waiting for input
                key = finish if not sent else "Escape"
                if len(sent) >= 2:
                    raise SystemExit("%r stays at %r" % (text, last))
                self.ask({"cmd": "key", "key": key})
                sent.append(key)
                same = 0
            time.sleep(0.1)
        raise SystemExit("%r did not finish" % text)

    def nodes(self, **kw):
        kw["cmd"] = "nodes"
        return self.ask(kw)

    def ids(self):
        return [o["id"] for o in self.ask({"cmd": "scene"}).get("objects", [])]

    def objects(self):
        return self.ask({"cmd": "scene"}).get("objects", [])

    def cutters(self):
        return [o["id"] for o in self.objects() if o.get("layer") == "Cutters"]

    def select(self, ids):
        self.run("SelNone")
        self.ask({"cmd": "select", "ids": list(ids)})

    def cut(self, box, opts):
        """One DrawCut on the box alone (a cutter left selected would be cut too)."""
        self.select([box])
        self.run("DrawCut " + opts + "\nSelNone")

    # ---------------------------------------------------------------- pictures
    def save_png(self, r, path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(base64.b64decode(r["png"]))

    def view_shot(self, name, eye, target, lens=50):
        self.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": eye, "target": target, "lens": lens})
        r = self.ask({"cmd": "screenshot", "view": "Perspective", "display": "Pen", "crop": CROP})
        path = os.path.join(IMG, name)
        self.save_png(r, path)
        scale(path, VIEW_W)
        print("  ", os.path.relpath(path, REPO))

    def window_shot(self, name, window=None, crop=None, width=None):
        req = {"cmd": "screenshot"}
        if window:
            req["window"] = window
        r = self.ask(req)
        path = os.path.join(IMG, self.lang, name)
        self.save_png(r, path)
        if crop:  # x, y, w, h in the picture's own (2x) pixels
            x, y, w, h = crop
            # sips takes an offset of 0 as "centred": 1 instead
            subprocess.run(["sips", "-c", str(h), str(w), "--cropOffset", str(max(1, y)), str(max(1, x)), path, "--out", path],
                           check=True, capture_output=True)
        if width:
            scale(path, width)
        print("  ", os.path.relpath(path, REPO))

    def node_image(self, name, width=1200, **scope):
        path = os.path.join(IMG, self.lang, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        self.nodes(op="image", path=path, scale=2, margin=24, **scope)
        if width and picture_width(path) > width:
            scale(path, width)
        print("  ", os.path.relpath(path, REPO))

    def clean_view(self):
        self.run("MaxViewport")
        self.run("Grid ShowGrid=No ShowAxes=No Apply=All")

    def clear(self):
        if self.ids():
            self.run("SelAll\nDelete")

    def fresh_box(self):
        self.clear()
        self.run("Box 0,0,0 120,80,0 50\nSelNone")
        return self.ids()[-1]


def saved_geometry(width, height=960):
    """The settings' line that opens the window at this size (QWidget::saveGeometry's format, version 3)."""
    import struct
    top = 60
    frame = struct.pack(">4i", 0, top, width - 1, top + height + 27)
    inner = struct.pack(">4i", 0, top + 28, width - 1, top + height + 27)
    g = struct.pack(">IHH", 0x1D9D0CB, 3, 0) + frame + inner + struct.pack(">iBBi", 0, 0, 0, 1728) + inner
    return '\n[window]\ngeometry="@ByteArray(%s)"\n' % "".join("\\x%x" % b for b in g)


def picture_width(path):
    with open(path, "rb") as f:
        return int.from_bytes(f.read(24)[16:20], "big")


def scale(path, width):
    subprocess.run(["sips", "--resampleWidth", str(width), path, "--out", path], check=True, capture_output=True)


# ==================================================================================== the Cut chapter
def shoot_cut(s, views):
    cam = dict(eye=CUT_EYE, target=CUT_TARGET)
    s.ask({"cmd": "tab", "name": "切削" if s.lang == "zh" else "Cut"})
    if views:
        # 01 the box alone
        box = s.fresh_box()
        s.view_shot("cut/box.png", **cam)
        # 02 a pocket in the top face, a rounded rectangle 50 x 24, 12 deep
        s.cut(box, "Face=top Center=0,0 Size=50,24 Depth=12 Corner=Round,4")
        s.view_shot("cut/pocket.png", **cam)
        # 03 the same hole through
        box = s.fresh_box()
        s.cut(box, "Face=top Center=0,0 Size=50,24 Depth=Through Corner=Round,4")
        s.view_shot("cut/through.png", **cam)
        # 04 the modes, each on a fresh box, the same cutter (a 44 x 30 rectangle on the top face)
        modes = {
            "cut": "Mode=Cut Depth=14",
            "join": "Mode=Join Depth=14",
            "intersect": "Mode=Intersect Depth=Through",
            "slice": "Mode=Slice Depth=14",
            "inset": "Mode=Inset Depth=4 Thickness=3",
            "knife": "Mode=Knife",
            "make": "Mode=Make Depth=14",
        }
        for m, opts in modes.items():
            box = s.fresh_box()
            s.cut(box, "Face=top Center=0,0 Size=44,30 Corner=Round,3 " + opts)
            lift = []
            if m == "slice":  # the piece cut off lifted, to be seen
                lift = [o["id"] for o in s.objects() if o["id"] != box and o.get("layer") != "Cutters"]
            elif m == "make":  # the cutter made, lifted off the face
                lift = [o["id"] for o in s.objects() if o["id"] != box]
            if lift:
                s.select(lift)
                s.run("Move 0,0,0 0,0,20\nSelNone")
            s.view_shot("cut/mode_%s.png" % m, **cam)
        # 05 live: three vents, then six with round ends (EditCutters), then the cutter moved
        box = s.fresh_box()
        s.cut(box, "Face=top Center=-16,0 Size=8,44 Depth=10 Array=3,16,X")
        s.view_shot("cut/live_1.png", **cam)
        cutter = s.cutters()[-1]
        s.select([cutter])
        s.run("EditCutters Array=6,14,X Corner=Round,4 Depth=16 Move=-19,0\nSelNone")
        s.view_shot("cut/live_2.png", **cam)
        s.select([cutter])
        s.run("Move 0,0,0 0,-12,0\nSelNone")
        s.view_shot("cut/live_3.png", **cam)
        # 06 applied: the cut baked, the cutter deleted
        s.select([box])
        s.run("ApplyCutters DeleteCutters=Yes\nSelNone")
        s.view_shot("cut/applied.png", **cam)
        # 07 extract: a hexagon cut on the top, its cutter taken out and used on the east side
        box = s.fresh_box()
        s.cut(box, "Shape=Polygon Sides=6 Face=top Center=-25,0 Radius=14 Depth=10")
        s.select([box])
        s.run("ExtractCutter\nSelNone")
        extracted = s.cutters()[-1]
        s.cut(box, "Shape=Custom Curve=#%d Face=side.east Center=0,0 Depth=10" % extracted)
        s.select([extracted])
        s.run("Hide\nSelNone")
        s.view_shot("cut/extract.png", **cam)
        # 00 the chapter's opening picture: one block, several cuts
        box = s.fresh_box()
        s.cut(box, "Face=top Center=-36,0 Size=7,44 Depth=12 Corner=Round,3.5 Array=5,11,X")
        s.cut(box, "Shape=Circle Face=top Center=34,0 Radius=14 Depth=Through")
        s.cut(box, "Mode=Inset Face=side.south Center=0,0 Size=96,26 Corner=Round,4 Depth=3 Thickness=2")
        s.cut(box, "Mode=Join Face=side.east Center=0,0 Size=44,22 Corner=Round,6 Depth=6")
        s.view_shot("cut/hero.png", **cam)
    # window pictures, in this language: the Cut tab and the DrawCut panel while it waits for a face
    s.fresh_box()
    s.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": CUT_EYE, "target": CUT_TARGET, "lens": 50})
    s.run("SelAll")
    s.ask({"cmd": "run", "text": "DrawCut"})
    time.sleep(1)
    s.ask({"cmd": "drawcut_ui", "show": True})
    time.sleep(0.5)
    w = s.ask({"cmd": "state"}).get("window", [1415, 980])
    s.window_shot("cut_tab.png", crop=[0, 0, 2000, 112], width=1300)
    s.window_shot("drawcut_panel.png", crop=[2 * (w[0] - 330), 112, 580, 1020], width=580)
    s.window_shot("cut_window.png", width=1300)
    s.ask({"cmd": "key", "key": "Escape"})


# ==================================================================================== node chapter 1
def shoot_nodes(s, views):
    cam = dict(eye=NODE_EYE, target=NODE_TARGET)
    s.clear()
    s.nodes(op="open")
    s.nodes(op="minimap", on=False)
    time.sleep(0.5)
    s.window_shot("ne_empty.png", window="nodeEditor", width=1300)
    # placing a node: the quick search, "circle" typed
    s.nodes(op="quickadd", x=300, y=200, text="circle")
    time.sleep(0.4)
    s.window_shot("ne_quickadd.png", window="nodeEditor", width=1300)
    # closed by picking a row (the popup stays open otherwise), and the node it made taken away again
    s.nodes(op="quickadd", x=300, y=200, text="circle", choose=1)
    left = [x["id"] for x in s.nodes(op="state")["nodes"]]
    if left:
        s.nodes(op="remove", ids=left)
    # one node, alone
    c = s.nodes(op="add", kind="crv.circle", x=260, y=0)["id"]
    s.node_image("node_circle.png", ids=[c])
    # a slider wired into it
    r = s.nodes(op="add", kind="slider", x=0, y=0, name="radius")["id"]
    s.nodes(op="set", id=r, port="Max", value="60")
    s.nodes(op="set", id=r, port="Value", value="40")
    s.nodes(op="connect", **{"from": r, "out": "Value", "to": c, "in": "Radius"})
    s.node_image("node_wire.png", ids=[r, c])
    if views:
        s.view_shot("nodes/circle_40.png", **cam)
    # the first small definition: points on the circle, a ball on every point
    n = s.nodes(op="add", kind="slider", x=0, y=150, name="count")["id"]
    s.nodes(op="set", id=n, port="Max", value="30")
    s.nodes(op="set", id=n, port="Value", value="12")
    d = s.nodes(op="add", kind="crv.divide", x=500, y=40)["id"]
    b = s.nodes(op="add", kind="slider", x=0, y=300, name="size")["id"]
    s.nodes(op="set", id=b, port="Value", value="4")
    sp = s.nodes(op="add", kind="sf.sphere", x=760, y=20)["id"]
    s.nodes(op="connect", **{"from": c, "out": "Circle", "to": d, "in": "Curve"})
    s.node_image("node_divide.png", ids=[d])  # one input wired, one not: the parts of a node
    s.nodes(op="connect", **{"from": n, "out": "Value", "to": d, "in": "Count"})
    s.node_image("graph_points.png", ids=[r, n, c, d])
    if views:
        s.view_shot("nodes/points_12.png", **cam)
    s.nodes(op="connect", **{"from": d, "out": "Points", "to": sp, "in": "Base"})
    s.nodes(op="connect", **{"from": b, "out": "Value", "to": sp, "in": "Radius"})
    s.node_image("graph_full.png")
    if views:
        s.view_shot("nodes/beads_12.png", **cam)
    s.nodes(op="set", id=n, port="Value", value="24")
    s.nodes(op="set", id=b, port="Value", value="2.5")
    if views:
        s.view_shot("nodes/beads_24.png", **cam)
    s.nodes(op="set", id=n, port="Value", value="12")
    s.nodes(op="set", id=b, port="Value", value="4")
    # a comment frame round the inputs
    s.ask({"cmd": "nodes", "op": "comment", "ids": [r, n, b], "name": "Inputs" if s.lang == "en" else "输入",
           "note": "Drag these to change the ring" if s.lang == "en" else "拖这几个滑块，这圈珠子跟着变"}, must=False)
    s.node_image("graph_frame.png")
    # the editor with the whole graph, the Divide Curve node selected (its settings on the right)
    s.nodes(op="select", ids=[d])
    s.nodes(op="view", mode="all")
    s.nodes(op="view", zoom=0.62)  # the whole graph in the canvas, still drawn in full detail (from 0.6)
    time.sleep(0.4)
    s.window_shot("ne_full.png", window="nodeEditor", width=1300)
    # the graph taken away again, so its preview does not show in the Cut pictures
    s.nodes(op="remove", ids=[x["id"] for x in s.nodes(op="state")["nodes"]])
    s.nodes(op="close")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    # A worktree has no build of its own: the main checkout's build is used then.
    main_build = os.path.join(REPO.split("/.claude/worktrees/")[0], "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire")
    ap.add_argument("--app", default=evallib.default_app() if os.path.exists(evallib.default_app()) else main_build)
    ap.add_argument("--only", choices=["nodes", "cut"])
    ap.add_argument("--lang", choices=["zh", "en"])
    ap.add_argument("--no-views", action="store_true", help="only the window pictures")
    a = ap.parse_args()
    if not os.path.exists(a.app):
        raise SystemExit("No Sophicfire at %s (give --app)." % a.app)
    langs = [a.lang] if a.lang else ["en", "zh"]
    for lang in langs:
        views = lang == langs[0] and not a.no_views  # viewport pictures are the same in both languages: taken once
        scratch = tempfile.mkdtemp(prefix="sf58b_%s_" % lang)
        print("[%s] instance in %s" % (lang, scratch))
        with Shooter(a.app, lang, scratch) as s:
            s.clean_view()  # once: MaxViewport flips between one view and four
            if a.only in (None, "nodes"):
                shoot_nodes(s, views)
            if a.only in (None, "cut"):
                s.clear()
                shoot_cut(s, views)


if __name__ == "__main__":
    main()
