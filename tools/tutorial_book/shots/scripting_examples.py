#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58J: the pictures of chapter 34's worked examples (docs/tutorials/book/<lang>/sophicfire-scripting.md, section
"Examples: a few classic algorithms"): seven scripts rewritten from the author's earlier ones, each run for real in a
test instance and drawn in Pen.

    python3 tools/tutorial_book/shots/scripting_examples.py [--app PATH] [--lang zh|en] [--no-views] [--only NAME ...]
    python3 tools/tutorial_book/shots/scripting_examples.py --check     (only: every script is in both chapters, verbatim)

The scripts below are the very text printed in the chapter (--check compares them). A test instance of its own (own_lib:
its own socket, a scratch settings folder, a scratch Claude Desktop config), tier Full (the first example is kept as a
code generator); viewport pictures cropped round the middle of the view.
"""
import argparse
import os
import subprocess
import sys
import tempfile
import time

import own_lib
from own_lib import IMG, REPO

APP_DIR = "scripting"
DIRECTION = (0.56, -0.68, 0.47)  # the chapter's one view direction (scripting.py)

# ------------------------------------------------------------------------------------------------ the scripts
FORMULA = """// @generator FormulaSurface
// @param shape text minimal  minimal or shell
// @param nu integer 40 min=8 max=120 step=1 points along u
// @param nv integer 60 min=8 max=160 step=1 points along v
// @param size number 80 min=10 max=400 step=1 rough size, mm
// @param lines integer 12 min=0 max=40 step=1 isocurves each way
const forms = {
  // a minimal surface, u and v from -2 to 2
  minimal: {u: [-2, 2], v: [-2, 2], k: 1 / 14,
    f: (u, v) => [u - u ** 3 / 3 + u * v * v,
                  v - v ** 3 / 3 + v * u * u,
                  u * u - v * v]},
  // a seashell: three turns, wider as it climbs
  shell: {u: [0, Math.PI], v: [0, 6 * Math.PI], k: 1 / 4,
    f: (u, v) => [v / 18 * Math.sin(u) * Math.cos(v),
                  v / 18 * Math.sin(u) * Math.sin(v),
                  v / 18 * Math.cos(u) + v / 6]},
};
const F = forms[params.shape];
if (!F) throw new Error("shape is minimal or shell");
const grid = [];
for (const u of dn.linspace(F.u[0], F.u[1], params.nu)) {
  const row = [];
  for (const v of dn.linspace(F.v[0], F.v[1], params.nv))
    row.push(dn.mul(F.f(u, v), params.size * F.k));
  grid.push(row);
}
const s = dn.surface(grid);
// a few isocurves, so the form reads in a line drawing
for (const t of dn.linspace(0, 1, params.lines + 2).slice(1, -1)) {
  dn.isocurve(s, "u", t, {normalized: true});
  dn.isocurve(s, "v", t, {normalized: true});
}
"""

HEX = """// hexagonal prisms, smaller near the attractor points
const step = 12;            // mm from a centre to the next
const cols = 24, rows = 18;
const rMin = 1.5, rMax = 6.5; // corner radius, mm
const reach = 120;          // farther than this: full size
// the Point objects in the model, or two of our own
let att = dn.objects({kind: "Point"}).map(o => o.min);
if (att.length === 0) att = [[60, 50, 0], [190, 160, 0]];
for (const i of dn.range(cols)) {
  for (const j of dn.range(rows)) {
    // odd columns half a step up: a honeycomb
    const c = [i * step * 0.866, (j + (i % 2) / 2) * step, 0];
    let d = reach;
    for (const a of att) d = Math.min(d, dn.distance(c, a));
    const r = rMin + (rMax - rMin) * d / reach;
    const hex = dn.polygon(c, r, 6);
    dn.extrude(hex, 2 * r, {deleteInput: true});
  }
}
"""

PLANT = """// a plant that grows by calling itself
const seed = 3;               // the same seed, the same plant
const gens = 6;               // generations of twigs
const fewest = 2, most = 3;   // twigs on each tip
const len0 = 60, lenK = 0.75; // first twig (mm); x each generation
const ang0 = 40, angK = 1.1;  // widest bend (degrees); x each time
let s = seed;
function rnd() {              // a repeatable random number, 0 .. 1
  s = (s * 16807) % 2147483647;
  return s / 2147483647;
}
function turn(v, axis, deg) { // v turned round an axis
  const a = deg * Math.PI / 180, k = dn.unit(axis);
  return dn.add(dn.add(dn.mul(v, Math.cos(a)),
                       dn.mul(dn.cross(k, v), Math.sin(a))),
                dn.mul(k, dn.dot(k, v) * (1 - Math.cos(a))));
}
function grow(p, dir, g, len, ang) {
  if (g > gens) return;                 // where it stops
  const n = fewest + Math.floor(rnd() * (most - fewest + 1));
  for (const i of dn.range(n)) {
    // a tip in a cone round dir: bent by up to ang, any side
    let v = dn.mul(dir, len * (0.25 + 0.75 * rnd()));
    v = turn(v, dn.cross(dir, [0.3, 0.2, 1]), rnd() * ang);
    v = turn(v, dir, rnd() * 360);
    const tip = dn.add(p, v);
    // the twig leaves p along dir: its middle control point
    // is on dir, as far as the tip is along it
    const h = dn.length(v) / 2 /
              Math.max(0.2, dn.dot(dn.unit(v), dir));
    const mid = dn.add(p, dn.mul(dir, h));
    const twig = dn.curve([p, mid, tip], {degree: 2});
    dn.pipe(twig, 2.5 * Math.pow(0.75, g));
    // the same function again, one generation on
    grow(tip, dn.unit(dn.sub(tip, mid)), g + 1, len * lenK,
         Math.min(90, ang * angK));
  }
}
grow([0, 0, 0], [0, 0, 1], 1, len0, ang0);
"""

CIRCLES_SETUP = """// a gently waving surface and two curves on the ground
const g = [];
for (const i of dn.range(6)) {
  const row = [];
  for (const j of dn.range(5))
    row.push([i * 60, j * 50, 12 * Math.sin(i) * Math.cos(j)]);
  g.push(row);
}
const s = dn.surface(g);
const c1 = dn.interpCurve([[0, 40, 0], [120, 90, 0], [300, 50, 0]]);
const c2 = dn.interpCurve([[0, 190, 0], [170, 130, 0],
                           [300, 200, 0]]);
dn.select([s.id, c1.id, c2.id]);
"""

CIRCLES = """// circles on a surface, sized by the distance to two curves
const nu = 24, nv = 16;        // circles across and along
const rMin = 1.5, rMax = 6;    // the radius is kept in here
const k = 1 / 30;              // mm of radius per mm of distance
const sel = dn.selected();
const srf = sel.find(o => o.kind === "Brep");
const crv = sel.filter(o => o.kind.endsWith("Curve"));
if (!srf || crv.length !== 2)
  throw new Error("select one surface and two curves first");
for (const j of dn.range(nv)) {
  for (const i of dn.range(nu)) {
    // every other row half a step over
    const u = (i + 0.25 + (j % 2) / 2) / nu, v = (j + 0.5) / nv;
    const e = dn.surfaceAt(srf.id, u, v, {normalized: true});
    const p = Array.from(e.point), nrm = Array.from(e.normal);
    const d = dn.closestPoint(crv[0].id, p).distance +
              dn.closestPoint(crv[1].id, p).distance;
    const r = Math.min(rMax, Math.max(rMin, d * k));
    dn.circle(p, r, {normal: nrm});
  }
}
"""

VAULT_SETUP = """// a vault, 400 x 240 mm and 110 mm high
const g = [];
for (const i of dn.range(5)) {
  const row = [];
  for (const j of dn.range(5))
    row.push([i * 100, j * 60,
              [0, 90, 120, 90, 0][j] * (1 - 0.15 * Math.abs(i - 2))]);
  g.push(row);
}
dn.select([dn.surface(g).id]);
"""

DIAMOND = """// a diamond lattice shell on the selected surface
const nu = 14, nv = 8;     // divisions, both even
const r = 2.5;             // bar radius, mm
const srf = dn.selected().find(o => o.kind === "Brep");
if (!srf) throw new Error("select a surface first");
const P = [];              // a grid of points on the surface
for (const i of dn.range(nu + 1)) {
  P.push([]);
  for (const j of dn.range(nv + 1)) {
    const e = dn.surfaceAt(srf.id, i / nu, j / nv,
                           {normalized: true});
    P[i].push(Array.from(e.point));
  }
}
const bars = [];
for (let i = 0; i < nu; i += 2) {
  for (let j = 0; j < nv; j += 2) {
    // one diamond: the middles of the sides of a 2 x 2 cell
    const q = [P[i][j + 1], P[i + 1][j + 2],
               P[i + 2][j + 1], P[i + 1][j]];
    for (const n of dn.range(4))
      bars.push(dn.line(q[n], q[(n + 1) % 4]).id);
  }
}
// all the lines at once: one SubD body, the nodes grown smooth
dn.select(bars);
dn.command("MultiPipe Radius=" + r + " Cap=Round", "Enter");
dn.remove(bars);
"""

WEAVE_SETUP = """// a waving sheet, 300 x 300 mm
const g = [];
for (const i of dn.range(6)) {
  const row = [];
  for (const j of dn.range(6))
    row.push([i * 60, j * 60,
              25 * Math.sin(i * 1.1) + 15 * Math.cos(j)]);
  g.push(row);
}
dn.select([dn.surface(g).id]);
"""

WEAVE = """// strands woven over and under across the selected surface
const warp = 10, weft = 10;   // strands each way
const depth = 4;              // how far above / below, mm
const r = 3;                  // strand radius, mm
const srf = dn.selected().find(o => o.kind === "Brep");
if (!srf) throw new Error("select a surface first");
// a point on the surface moved along its normal: side 1 above,
// -1 below, 0 on it
function off(u, v, side) {
  const e = dn.surfaceAt(srf.id, u, v, {normalized: true});
  return dn.add(Array.from(e.point),
                dn.mul(Array.from(e.normal), side * depth));
}
for (const i of dn.range(warp)) {       // the warp, along v
  const u = (i + 0.5) / warp, pts = [off(u, 0, 0)];
  for (const j of dn.range(weft))
    pts.push(off(u, (j + 0.5) / weft, (i + j) % 2 ? 1 : -1));
  pts.push(off(u, 1, 0));
  dn.pipe(dn.interpCurve(pts), r);
}
for (const j of dn.range(weft)) {       // the weft, along u
  const v = (j + 0.5) / weft, pts = [off(0, v, 0)];
  for (const i of dn.range(warp))
    pts.push(off((i + 0.5) / warp, v, (i + j) % 2 ? -1 : 1));
  pts.push(off(1, v, 0));
  dn.pipe(dn.interpCurve(pts), r);
}
"""

STAIR = """// a landscape stair between two sloping edges
const edge1 = [[0, 0, 0], [3000, 0, 900]];     // bottom, top
const edge2 = [[0, 2400, 0], [2200, 3200, 900]];
const riser = 150;        // mm
const wave = 250;         // how far a nose swings out, mm
const n = Math.round((edge1[1][2] - edge1[0][2]) / riser);
const flat = p => [p[0], p[1], 0];
// uphill: the two edges' directions, added, on the ground
const up = dn.unit(flat(dn.add(dn.sub(edge1[1], edge1[0]),
                               dn.sub(edge2[1], edge2[0]))));
// the nose of step i: from edge1 to edge2, bowed
function nose(i) {
  const a = flat(dn.lerp(edge1[0], edge1[1], i / n));
  const b = flat(dn.lerp(edge2[0], edge2[1], i / n));
  const bow = i === 0 ? 0 : wave * Math.sin(i * 0.9);
  return dn.linspace(0, 1, 7).map(t => dn.add(dn.lerp(a, b, t),
                       dn.mul(up, bow * Math.sin(Math.PI * t))));
}
for (const i of dn.range(n)) {
  const f = nose(i), b = nose(i + 1);
  const outline = dn.join([
    dn.interpCurve(f), dn.line(f[6], b[6]),
    dn.interpCurve(b.reverse()), dn.line(b[6], f[0])]);
  dn.extrude(outline, (i + 1) * riser, {deleteInput: true});
}
"""

SCRIPTS = {"formula": FORMULA, "hex": HEX, "plant": PLANT, "circles_setup": CIRCLES_SETUP, "circles": CIRCLES,
           "vault_setup": VAULT_SETUP, "diamond": DIAMOND, "weave_setup": WEAVE_SETUP, "weave": WEAVE, "stair": STAIR}


def check():
    """Every script is printed in both chapters exactly (as a fenced block)."""
    bad = 0
    for lang in ("zh", "en"):
        text = open(os.path.join(REPO, "docs", "tutorials", "book", lang, "sophicfire-scripting.md"), encoding="utf-8").read()
        for name, code in SCRIPTS.items():
            if "```\n" + code + "```" not in text:
                print("not in %s: %s" % (lang, name))
                bad += 1
        long = [l for l in text.splitlines() if len(l) > 66 and l.startswith((" ", "/", "c", "f", "d", "l", "i"))
                and ("dn." in l or "//" in l or "const" in l)]
        for l in long:
            print("long line in %s (%d): %s" % (lang, len(l), l))
    print("check:", "ok" if not bad else "%d missing" % bad)
    return bad == 0


# ------------------------------------------------------------------------------------------------ shooting
class Ex(own_lib.Own):
    crop = None

    def code(self, text, must=True):
        r = self.ask({"cmd": "code", "action": "run", "code": text, "seconds": 120, "max_objects": 20000}, must=False)
        t = r.get("text") or str(r)
        if must and ("error" in t.split("\n")[0] or not r.get("ok", True)):
            raise SystemExit("script failed: " + t[:1500])
        return t

    def frame(self, ids=None, k=1.0, lens=50, lift=0.0, left=0.0):
        """A camera from the chapter's direction that fits the objects (all of them, or ids)."""
        objs = [o for o in self.objects() if ids is None or o["id"] in ids]
        mn = [min(o["min"][i] for o in objs) for i in range(3)]
        mx = [max(o["max"][i] for o in objs) for i in range(3)]
        c = [(mn[i] + mx[i]) / 2 for i in range(3)]
        c[2] += lift * (mx[2] - mn[2])
        d = sum((mx[i] - mn[i]) ** 2 for i in range(3)) ** 0.5 * 1.55 * k
        right = (0.773, 0.636, 0.0)  # the picture's right, on the ground, for DIRECTION
        c = [c[i] - right[i] * left * d for i in range(3)]
        self.cam = dict(eye=[c[i] + DIRECTION[i] * d for i in range(3)], target=c, lens=lens)

    def pic(self, name, width=own_lib.shoot.VIEW_W):
        """A Pen picture, 900 x 600 points round the middle of the view (the target in the picture's centre)."""
        self.run("SelNone")
        c = self.cam
        self.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": c["eye"], "target": c["target"], "lens": c["lens"]})
        if self.crop is None:
            r = self.ask({"cmd": "screenshot", "view": "Perspective", "display": "Pen"})
            path = os.path.join(self.scratch, "whole.png")
            self.save_png(r, path)
            w = own_lib.shoot.picture_width(path) // 2
            h = int(subprocess.run(["sips", "-g", "pixelHeight", path], capture_output=True, text=True).stdout.split()[-1]) // 2
            self.crop = [max(0, (w - 900) // 2), max(0, (h - 600) // 2), 900, 600]
            print("   view", w, h, "crop", self.crop)
        r = self.ask({"cmd": "screenshot", "view": "Perspective", "display": "Pen", "crop": self.crop})
        path = os.path.join(IMG, APP_DIR, name)
        self.save_png(r, path)
        own_lib.scale(path, width)
        print("  ", os.path.relpath(path, REPO), os.path.getsize(path) // 1024, "KB")


def shoot(s, views, only):
    def want(n):
        return not only or n in only

    if want("formula"):
        s.clear()
        t = s.call("run_code", generator="FormulaSurface", about="a surface from a formula over a (u, v) grid", code=FORMULA)
        print("   formula:", t.split("\n")[0][:160])
        if views:
            s.frame(k=1.15)
            s.pic("ex_minimal.png", 900)
        first = s.ids()[0]
        s.batch("RunGenerator Id=%d shape=shell nv=90" % first, "SelNone")
        print("   shell:", len(s.ids()), "objects")
        if views:
            s.frame(k=1.4)
            s.pic("ex_shell.png", 900)
        s.select([s.ids()[0]])
        s.run("GeneratorSliders")
        time.sleep(0.8)
        path = os.path.join(IMG, s.lang, APP_DIR, "ex_sliders.png")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        s.ask({"cmd": "genslider_ui", "action": "shot", "path": path})
        subprocess.run(["sips", "-c", "470", "560", "--cropOffset", "1", "1", path, "--out", path], check=True, capture_output=True)
        print("  ", os.path.relpath(path, REPO))
        s.run("SelNone")
    if want("hex"):
        s.clear()
        print("   hex:", s.code(HEX).split("\n")[0][:100], len(s.ids()))
        if views:
            s.frame(k=1.2)
            s.pic("ex_hex.png", 1000)
    if want("plant"):
        s.clear()
        print("   plant:", s.code(PLANT).split("\n")[0][:100], len(s.ids()))
        if views:
            s.frame(k=1.0)
            s.pic("ex_plant.png", 1000)
    if want("circles"):
        s.clear()
        s.code(CIRCLES_SETUP)
        if views:
            s.frame(k=1.15)
            s.pic("ex_circles_input.png", 900)
            s.select(s.ids())
        print("   circles:", s.code(CIRCLES).split("\n")[0][:100], len(s.ids()))
        if views:
            s.pic("ex_circles.png", 1000)
    if want("diamond"):
        s.clear()
        s.code(VAULT_SETUP)
        srf = s.ids()
        print("   diamond:", s.code(DIAMOND).split("\n")[0][:100], len(s.ids()), [o["kind"] for o in s.objects()][-1])
        if views:
            s.hide(srf)
            s.frame(k=1.2)
            s.pic("ex_diamond.png", 1000)
        t0 = time.time()
        print("   to NURBS:", s.code("dn.toNurbs(dn.objects({kind: 'SubD'}).map(o => o.id));").split("\n")[0][:80], "%.1fs" % (time.time() - t0))
    if want("weave"):
        s.clear()
        s.code(WEAVE_SETUP)
        srf = s.ids()
        print("   weave:", s.code(WEAVE).split("\n")[0][:100], len(s.ids()))
        if views:
            s.hide(srf)
            s.frame(k=1.05)
            s.pic("ex_weave.png", 1000)
    if want("stair"):
        s.clear()
        print("   stair:", s.code(STAIR).split("\n")[0][:100], len(s.ids()))
        if views:
            s.frame(k=1.3)
            s.pic("ex_stair.png", 1000)
    if want("hero") and views:
        # the section's opening picture: the hexagon field, the plant and the shell standing on its two attractors
        s.clear()
        left_over = set(s.ids())  # the hidden surfaces of the examples before: not in the framing
        s.code(HEX)
        field = [i for i in s.ids() if i not in left_over]
        print("   left over:", len(left_over), "field:", len(field))
        s.code(PLANT.replace("grow([0, 0, 0]", "grow([60, 50, 0]"))
        before = max(s.ids())
        s.call("run_code", generator="FormulaSurface", about="a surface from a formula", code=FORMULA, values={"shape": "shell", "nv": 90})
        gen = [o["id"] for o in s.objects() if o["id"] > before]
        s.select(gen)
        s.run("Move 0,0,0 190,160,0\nSelNone")
        s.frame(ids=field, k=1.35, lift=2.0, left=0.03)
        s.pic("ex_hero.png", 1000)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    main_build = os.path.join(REPO.split("/.claude/worktrees/")[0], "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire")
    ap.add_argument("--app", default=main_build)
    ap.add_argument("--lang", choices=["zh", "en"])
    ap.add_argument("--no-views", action="store_true")
    ap.add_argument("--only", nargs="*", default=[])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--scratch", default=None)
    a = ap.parse_args()
    if a.check:
        sys.exit(0 if check() else 1)
    langs = [a.lang] if a.lang else ["en", "zh"]
    for lang in langs:
        views = lang == langs[0] and not a.no_views
        scratch = tempfile.mkdtemp(prefix="sf58j_%s_" % lang, dir=a.scratch)
        print("[%s] instance in %s" % (lang, scratch))
        with Ex(a.app, lang, scratch, "Full") as s:
            print("   pid", s.inst.proc.pid)
            s.clean_view()
            shoot(s, views, a.only if views else ["formula"])
    subprocess.run(["du", "-sh", os.path.join(IMG, APP_DIR)])


if __name__ == "__main__":
    main()
