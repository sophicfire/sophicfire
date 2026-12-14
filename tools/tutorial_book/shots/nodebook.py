#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-1: the pictures of the node book, chapters 2 to 17, taken from Sophicfire itself.

    python3 tools/tutorial_book/shots/nodebook.py [--app PATH] [--only 02,03 ...] [--lang zh|en] [--no-views]

(--only left out: every chapter with a nodes_NN.py.)

Each chapter is a module nodes_NN.py beside this one with a function shoot(s, views). The graphs are built the way an
AI client builds them (nodes op=build, one call), checked (nodes op=problems: a chapter stops on a node that fails),
then shot: the graph as a picture (nodes op=image, per language: node names are translated) and the viewport (Pen
display, grid and axes hidden, one camera per chapter; one picture for both languages).

Uses tools/tutorial_book/shoot.py's Shooter as it is (its test instance: own socket, scratch settings, scratch Claude
Desktop config, stopped by its process id).
"""
import argparse
import glob
import importlib
import json
import os
import sys
import subprocess
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
import shoot  # noqa: E402

POS = os.environ.get("NODEBOOK_POS", "")
MARGIN = 150  # see NodeShooter.graph
IMG = shoot.IMG
REPO = shoot.REPO


class NodeShooter(shoot.Shooter):
    chapter = "nodes-00"
    eye = [150, -190, 150]
    target = [0, 0, 0]
    lens = 50

    # ------------------------------------------------------------------ graphs
    def build(self, nodes, links=(), clear=True, frames=None, check=True, expect=(), **kw):
        req = {"cmd": "nodes", "via": "mcp", "op": "build", "nodes": nodes, "links": list(links)}
        if clear:
            req["clear"] = True
        if frames:
            req["frames"] = frames
        req.update(kw)
        r = self.ask(req)
        self.framed = bool(frames) or (not clear and getattr(self, "framed", False))
        self.names = r.get("names", {}) if clear else dict(getattr(self, "names", {}), **r.get("names", {}))
        if clear and not any("x" in n for n in nodes):
            self.layout(r, links)
        if check:
            self.check(expect=expect)
        return r

    def layout(self, r, links):
        """Columns by depth (the longest way from a node with no inputs), each column stacked by the nodes' heights, so
        a Panel's text box never covers the node under it."""
        rows = {n["props"].get("name"): n for n in r.get("nodes", [])}
        order = [n["props"].get("name") for n in r.get("nodes", [])]
        ins = {k: [] for k in order}
        for l in links:
            a, b = [x.strip() for x in l.split("->")]
            src, dst = a.split(".")[0], b.split(".")[0]
            if dst in ins and src in rows:
                ins[dst].append(src)
        depth = {}

        def d(k, seen=()):
            if k not in depth:
                depth[k] = 0 if not ins[k] or k in seen else 1 + max(d(x, seen + (k,)) for x in ins[k])
            return depth[k]
        for k in order:
            d(k)
        cols = {}
        for k in order:
            cols.setdefault(depth[k], []).append(k)
        place = {}
        for c in sorted(cols):
            ks = cols[c]
            if c:  # under the nodes that feed them, as far as can be
                ks.sort(key=lambda k: sum(place[x][1] for x in ins[k] if x in place) / max(1, len([x for x in ins[k] if x in place])))
            y = 0
            for k in ks:
                n = rows[k]
                h = 26 + 20 * max(len(n.get("in", [])), len(n.get("out", [])), 1) + 30
                if n.get("kind") == "slider":
                    h += 30
                if n.get("kind") == "panel":
                    h += 130
                place[k] = (c * 270, y)
                y += h + 34
        for k, (x, y) in place.items():
            self.ask({"cmd": "nodes", "via": "mcp", "op": "move", "id": k, "x": x, "y": y})

    def check(self, allow_warn=True, expect=()):
        """Stops when a node fails, except the ones named in expect (a chapter showing an error on purpose)."""
        r = self.ask({"cmd": "nodes", "op": "problems"}, must=False)
        probs = r.get("nodes") or []
        bad = [p for p in probs if p.get("level") == "error" and p.get("name") not in expect]
        if bad:
            raise SystemExit("[%s] nodes failing: %s" % (self.chapter, json.dumps(bad)[:1500]))
        if probs and not allow_warn:
            raise SystemExit("[%s] warnings: %s" % (self.chapter, json.dumps(probs)[:1500]))
        if probs:
            print("   warnings:", json.dumps(probs, ensure_ascii=False)[:600])
        return probs

    def id(self, name):
        return self.names[name]

    def set(self, node, port, value):
        r = self.ask({"cmd": "nodes", "via": "mcp", "op": "set", "id": node, "port": port, "value": value})
        self.check()
        return r

    def state(self):
        return self.nodes(op="state")

    def data(self, node, port, count=50):
        return self.ask({"cmd": "nodes", "via": "mcp", "op": "data", "id": node, "port": port, "count": count})

    def mcp(self, op, **kw):
        """Any nodes op the way an AI client sends it (names instead of ids work)."""
        kw.update({"cmd": "nodes", "via": "mcp", "op": op})
        return self.ask(kw)

    # ------------------------------------------------------------------ pictures
    def graph(self, name, width=1200, **scope):
        """The graph (or some of its nodes: ids=[...]) as a picture, in this language."""
        path = os.path.join(IMG, self.lang, self.chapter, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        # A panel's text box hangs below its node and the picture's bounds leave it out, so a panel at the foot of the
        # graph was cut off: a wide margin, then cut back to 24 on three sides and to the lowest panel's box at the foot.
        r = self.mcp("image", scale=2, margin=MARGIN, **scope)  # a temporary file; its bytes come back in the answer
        self.save_png(r, path)
        self.trim(path, scope)
        natural = shoot.picture_width(path)
        if width and natural > width:
            shoot.scale(path, width)
        # Card 77H: where the canvas lies in the picture (the picture's canvas rectangle and scale, less the trim), so
        # marks.py places marks exactly with or without comment frames (it guessed one origin for each).
        place = None
        if r.get("source"):
            place = {"source": r["source"], "scale": r.get("scale", 2), "cut": (MARGIN - 24) * 2}
        self.where(path, natural, scope, place)
        print("  ", os.path.relpath(path, REPO))

    def trim(self, path, scope):
        w, h = shoot.picture_width(path), picture_height(path)
        cut = (MARGIN - 24) * 2
        bottom = h - cut
        st = self.nodes(op="state").get("nodes", [])
        ids = {v: k for k, v in getattr(self, "names", {}).items()}
        only = set(scope.get("ids", [])) if scope.get("ids") else None
        st = [n for n in st if only is None or n["id"] in only or ids.get(n["id"]) in only]
        if st and not self.framed:
            top = min(n["y"] for n in st)
            for n in st:
                if n.get("kind") == "panel" and not n.get("collapsed"):
                    low = (n["y"] + 205 - top) * 2 + 52 + cut + 48  # its box ends about 205 below its corner, with room
                    bottom = max(bottom, min(h, int(low)))
        subprocess.run(["sips", "-c", str(bottom - cut), str(w - 2 * cut), "--cropOffset", str(cut), str(cut), path, "--out", path],
                       check=True, capture_output=True)

    def where(self, path, natural, scope, place=None):
        """Beside the picture, in the scratch folder POS (not the repo): each node's place and ports, so marks.py can put a
        mark on a node, an input or an output in picture pixels."""
        if not POS:
            return
        st = self.nodes(op="state")
        ids = {v: k for k, v in getattr(self, "names", {}).items()}
        # op=state's inputs and outputs are JSON objects (keys sorted); the mcp state's rows keep the ports' real order.
        order = {}
        for row in self.mcp("state").get("nodes", []):
            order[row.get("id")] = ([str(x).split(":")[0] for x in row.get("in", [])], [str(x).split(":")[0] for x in row.get("out", [])])
        only = set(scope.get("ids", [])) if scope.get("ids") else None
        rows = {}
        for n in st.get("nodes", []):
            if only is not None and n["id"] not in only and ids.get(n["id"]) not in only:
                continue
            rows[ids.get(n["id"], str(n["id"]))] = {
                "x": n.get("x"), "y": n.get("y"), "kind": n.get("kind"), "collapsed": n.get("collapsed", False),
                "in": order[n["id"]][0] if n["id"] in order else [i.get("name") if isinstance(i, dict) else i for i in n.get("inputs", [])],
                "out": order[n["id"]][1] if n["id"] in order else [o.get("name") if isinstance(o, dict) else o for o in n.get("outputs", [])]}
        out = os.path.join(POS, os.path.relpath(path, IMG) + ".json")
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, "w") as f:
            info = {"natural": natural, "width": shoot.picture_width(path), "nodes": rows}
            if place:
                info.update(place)
            json.dump(info, f, indent=1)

    def view(self, name, eye=None, target=None, lens=None):
        """The viewport, the chapter's camera (or another), one picture for both languages."""
        self.view_shot("%s/%s" % (self.chapter, name), eye=eye or self.eye, target=target or self.target, lens=lens or self.lens)

    def editor(self, name, select=None, zoom=None, width=1300):
        """The whole node editor window, in this language."""
        if select:
            self.nodes(op="select", ids=select)
        self.nodes(op="view", mode="all")
        if zoom:
            self.nodes(op="view", zoom=zoom)
        time.sleep(0.4)
        self.window_shot("%s/%s" % (self.chapter, name), window="nodeEditor", width=width)

    def wipe(self):
        st = self.nodes(op="state")
        ids = [x["id"] for x in st.get("nodes", [])]
        if ids:
            self.nodes(op="remove", ids=ids)
        self.clear()


def picture_height(path):
    with open(path, "rb") as f:
        return int.from_bytes(f.read(24)[20:24], "big")


def run_chapter(s, num, views):
    mod = importlib.import_module("nodes_%s" % num)
    s.chapter = mod.CHAPTER
    s.eye, s.target = mod.EYE, mod.TARGET
    s.lens = getattr(mod, "LENS", 50)
    print("[%s] %s" % (s.lang, s.chapter))
    s.wipe()
    s.nodes(op="open")
    s.nodes(op="minimap", on=False)
    mod.shoot(s, views)
    s.wipe()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    default = shoot.evallib.default_app()
    ap.add_argument("--app", default=default)
    ap.add_argument("--only", default="", help="chapters, e.g. 02,03")
    ap.add_argument("--lang", choices=["zh", "en"])
    ap.add_argument("--no-views", action="store_true")
    a = ap.parse_args()
    # Card 77H: every chapter that has a shots module (nodes_NN.py), not only 02-17.
    here = os.path.dirname(os.path.abspath(__file__))
    every = sorted(os.path.basename(p)[6:8] for p in glob.glob(os.path.join(here, "nodes_[0-9][0-9].py")))
    nums = [n.strip() for n in a.only.split(",") if n.strip()] or every
    langs = [a.lang] if a.lang else ["en", "zh"]
    for lang in langs:
        views = lang == langs[0] and not a.no_views
        scratch = tempfile.mkdtemp(prefix="sf58d1_%s_" % lang)
        print("[%s] instance in %s" % (lang, scratch))
        with NodeShooter(a.app, lang, scratch) as s:
            s.clean_view()
            for n in nums:
                run_chapter(s, n, views)


if __name__ == "__main__":
    main()
