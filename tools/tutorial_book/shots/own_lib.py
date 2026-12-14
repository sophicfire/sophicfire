#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: shared helpers for the shot scripts of the Sophicfire book's own-tools chapters (part two: Sketch, Live,
base surface, generators, Sculpt, SDF, Voxel, Generative, Bricks, Balloon).

It builds on tools/tutorial_book/shoot.py (its Shooter: a test instance of its own, one at a time, stopped by its own
process id) and adds what these chapters need: an MCP client on the same instance (for command lines with clicks: the
`batch` tool), a camera per chapter, a clipped crop of the tab row with the positions of its buttons (for the red rings),
and real drags in the view (brushes). The rules of the pictures are those of shoot.py.

    python3 tools/tutorial_book/shots/<chapter>.py [--app PATH] [--lang zh|en] [--no-views]
"""
import argparse
import json
import math
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import shoot  # noqa: E402
from shoot import evallib, scale, IMG, REPO  # noqa: E402,F401


class Own(shoot.Shooter):
    def __init__(self, app, lang, scratch, tier="Modeling"):
        super().__init__(app, lang, scratch)
        self.inst.tier = tier
        self.app = app
        self.scratch = scratch
        self.mcp = None
        self.cam = None

    def __enter__(self):
        super().__enter__()
        self.mcp = evallib.Mcp(self.app, self.sock, self.scratch)
        return self

    def __exit__(self, *exc):
        if self.mcp:
            try:
                self.mcp.close()
            except Exception:
                pass
        super().__exit__(*exc)

    # ------------------------------------------------------------------ commands
    def call(self, tool, **args):
        t, err = self.mcp.call(tool, args)
        if err:
            raise SystemExit("%s %s failed: %s" % (tool, json.dumps(args)[:300], t[:1500]))
        return t

    def batch(self, *commands):
        """Command lines, each a string or {"command": ..., "inputs": [...]} (clicks as {"click": [x, y, z]})."""
        return self.call("batch", commands=list(commands))

    def last_id(self):
        return self.ids()[-1]

    def new_ids(self, before):
        return [i for i in self.ids() if i not in before]

    def hide(self, ids):
        if ids:
            self.select(ids)
            self.run("Hide\nSelNone")

    def drag(self, start, end, path=(), mods=""):
        """A real drag in the Perspective view, through world points."""
        req = {"cmd": "view", "name": "Perspective", "action": "drag", "at": start, "to": end, "path": list(path), "real": True}
        if mods:
            req["mods"] = mods
        return self.ask(req)

    def click(self, at, mods=""):
        req = {"cmd": "view", "name": "Perspective", "action": "click", "at": at, "real": True}
        if mods:
            req["mods"] = mods
        return self.ask(req)

    def wait_prompt(self, seconds=30):
        end = time.time() + seconds
        while time.time() < end:
            st = self.ask({"cmd": "state"})
            if st.get("running"):
                return st
            time.sleep(0.2)
        return self.ask({"cmd": "state"})

    # ------------------------------------------------------------------ pictures
    def camera(self, eye, target, lens=50):
        self.cam = dict(eye=eye, target=target, lens=lens)

    def fit(self, ids, fill=0.88):
        """The chapter's camera moved, its direction kept, so the box of these objects fills the picture."""
        objs = [o for o in self.objects() if o["id"] in ids and o.get("min")]
        lo = [min(o["min"][i] for o in objs) for i in range(3)]
        hi = [max(o["max"][i] for o in objs) for i in range(3)]
        c = [(lo[i] + hi[i]) / 2 for i in range(3)]
        f = [self.cam["eye"][i] - self.cam["target"][i] for i in range(3)]
        n = math.sqrt(sum(v * v for v in f))
        f = [v / n for v in f]
        rx = [-f[1], f[0], 0.0]
        rn = math.hypot(rx[0], rx[1])
        rx = [v / rn for v in rx]
        up = [f[1] * rx[2] - f[2] * rx[1], f[2] * rx[0] - f[0] * rx[2], f[0] * rx[1] - f[1] * rx[0]]
        # as basics.py's frame: lens 50 is a 46.8 degree diagonal over the view (1011 x 722 points)
        focal = math.hypot(505.5, 361) / math.tan(math.radians(46.793 / 2)) * self.cam.get("lens", 50) / 50
        th, tv = 450 * fill / focal, 300 * fill / focal
        dist = 1.0
        for q in [(x, y, z) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]:
            rel = [q[i] - c[i] for i in range(3)]
            along = sum(rel[i] * f[i] for i in range(3))
            dist = max(dist, along + abs(sum(rel[i] * rx[i] for i in range(3))) / th, along + abs(sum(rel[i] * up[i] for i in range(3))) / tv)
        self.cam = dict(self.cam, eye=[c[i] + f[i] * dist for i in range(3)], target=c)

    def shot(self, name, display="Pen", cam=None):
        c = cam or self.cam
        self.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": c["eye"], "target": c["target"],
                  "lens": c.get("lens", 50)})
        r = self.ask({"cmd": "screenshot", "view": "Perspective", "display": display, "crop": shoot.CROP})
        path = os.path.join(IMG, name)
        self.save_png(r, path)
        scale(path, shoot.VIEW_W)
        print("  ", os.path.relpath(path, REPO))

    def set_camera_now(self):
        c = self.cam
        self.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": c["eye"], "target": c["target"], "lens": c.get("lens", 50)})

    def tab_shot(self, tab, name, ids=None, width=1300):
        """The tab row cropped to the tab's buttons; prints the centre of each button in the saved picture's pixels
        (for `mark X,Y,R N` lines)."""
        self.ask({"cmd": "tab", "name": tab})
        time.sleep(0.4)
        ui = self.ask({"cmd": "ui"})
        row = [b for b in ui["buttons"] if b.get("visible") and b.get("rect") and b["rect"][1] < 80]
        right = max(b["rect"][0] + b["rect"][2] for b in row) if row else 1000
        cw = min(2830, max(640, 2 * (right + 16)))  # short tabs stay narrow, so they print larger
        self.window_shot(name, crop=[0, 0, cw, 112], width=None)
        path = os.path.join(IMG, self.lang, name)
        k = 1.0
        if cw > width:
            scale(path, width)
            k = width / cw
        out = []
        for b in row:
            x, y, w, h = b["rect"]
            out.append((b["left"], round((x + w / 2) * 2 * k), round((y + h / 2) * 2 * k)))
        print("   buttons:", out)
        return out

    def window_full(self, name, width=1300):
        self.window_shot(name, width=width)


def main(shoot_fn, tier="Modeling", doc=""):
    ap = argparse.ArgumentParser(description=doc)
    main_build = os.path.join(REPO.split("/.claude/worktrees/")[0], "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire")
    ap.add_argument("--app", default=evallib.default_app() if os.path.exists(evallib.default_app()) else main_build)
    ap.add_argument("--lang", choices=["zh", "en"])
    ap.add_argument("--no-views", action="store_true", help="only the window pictures")
    a = ap.parse_args()
    langs = [a.lang] if a.lang else ["en", "zh"]
    for lang in langs:
        views = lang == langs[0] and not a.no_views
        scratch = tempfile.mkdtemp(prefix="sf58d3_%s_" % lang)
        print("[%s] instance in %s" % (lang, scratch))
        with Own(a.app, lang, scratch, tier) as s:
            s.clean_view()
            shoot_fn(s, views)
