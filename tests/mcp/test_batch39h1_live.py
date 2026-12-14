# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39H1 (docs/commands/batch39_plan.md): reading the image before modelling, and saying where a model differs
from it, live in a test instance of DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the
user's DNURBS is never touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.
The reference images are screenshots of models built here; every size is known.

- row 1: an empty scene and only a screenshot of a vase of our own: reference_image op=widths (and view_proportions
  sections= on the empty scene) read five widths within 3% of the model's, with the known height as the scale;
- row 2: the vase from above in perspective: op=ellipse centre_on= the model's axis reads the rim's height within 2%,
  and axis= (the axis drawn on the image) holds the ellipse's centre on it;
- row 3: thin rods (8 and 20 across) and a plate 6 thick: widths within 10% (the drawn lines' width taken off), each
  with an estimated error; op=measure snap=true reads the plate's thickness;
- row 4: one wing of a model of our own made 12 shorter: outline=true lists that piece, its size and the wing by name.

    python3 tests/mcp/test_batch39h1_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39h1-")
sock = os.path.join(tempfile.gettempdir(), "dn39h1-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
measured = []  # (what, got) for the card


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started = inst, 0.0, "", None
        self.stop_flag = False
        threading.Thread(target=self.loop, daemon=True).start()

    def rss(self):
        try:
            return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
        except (subprocess.CalledProcessError, ValueError):
            return 0.0

    def loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def raw(tool, args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    pngs = [base64.b64decode(c["data"]) for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")) or "error" in r, pngs


def call(tool, **args):
    t, err, _ = raw(tool, args)
    return t, err


def numbers(text):
    i = text.find("numbers: ")
    return json.loads(text[i + 9:].splitlines()[0]) if i >= 0 else {}


def shoot(name, eye, target, lens):
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    t, err, pngs = raw("screenshot", {"view": "Perspective"})
    path = os.path.join(scratch, name)
    with open(path, "wb") as f:
        f.write(pngs[0])
    if os.environ.get("DN39H1_KEEP"):  # to look at the pictures after a failure
        shutil.copy(path, os.path.join(os.environ["DN39H1_KEEP"], name))
    return path


def fit_of(path):
    t, _ = call("reference_image", op="measure", view="Perspective", path=path, points=[[0, 0], [1, 0]], known={"points": [[0, 0], [1, 0]], "length": 1})
    return numbers(t)["fit"]


def boxes_in_image(path, ids):
    """Each object's box in the Perspective view (view_proportions), in pixels of the image fitted into it."""
    t, _ = call("view_proportions", view="Perspective", ids=ids)
    x0, y0, s = fit_of(path)
    out = {}
    for p in numbers(t)["parts"]:
        b = p["box_px"]
        out[p["ids"][0]] = [(b[0] - x0) / s, (b[1] - y0) / s, (b[2] - x0) / s, (b[3] - y0) / s]
    return out


def scene_ids():
    t, _ = call("get_scene")
    return [o["id"] for o in (json.loads(line) for line in t.splitlines() if line.startswith("{"))]


def new_id(text):
    for line in text.splitlines():
        if line.startswith("new object ids:"):
            return [int(v) for v in line.split("[")[1].split("]")[0].split()]
    return []


def clear():
    ids = scene_ids()
    if ids:
        call("select", ids=ids)
        call("run_command", command="Delete")


try:
    # ---- a vase of our own: a profile revolved about z, 200 tall
    call("run_command", command="InterpCrv 40,0,0 55,0,70 30,0,150 42,0,200 Enter")
    call("run_command", command="Line 0,0,0 40,0,0")
    call("run_command", command="SelAll")
    call("run_command", command="Join")
    t, err = call("run_command", command="Revolve 0,0,0 0,0,10 360")
    check(not err, "a revolved vase", t)
    call("run_command", command="SelNone")
    heights = [20, 60, 100, 140, 180]
    t, _ = call("view_proportions", view="Perspective", sections=heights)  # the model's own cuts: its true widths
    true_w = [s["cut"][0] for s in numbers(t)["sections"]]

    # ---- row 1: an elevation-like screenshot (far, long lens, level), then an empty scene: widths from the image alone
    p_side = shoot("vase_side.png", [0, -6000, 100], [0, 0, 100], 400)
    p_top = shoot("vase_top.png", [-260, -520, 330], [0, 0, 95], 50)
    # The axis drawn on the top image: two small balls on it, their middles on the image (then deleted).
    a0 = new_id(call("run_command", command="Sphere 0,0,0 1")[0])
    a1 = new_id(call("run_command", command="Sphere 0,0,200 1")[0])
    call("set_camera", view="Perspective", eye=[-260, -520, 330], target=[0, 0, 95], lens=50)
    bx = boxes_in_image(p_top, a0 + a1)
    ax0 = [(bx[a0[0]][0] + bx[a0[0]][2]) / 2, (bx[a0[0]][1] + bx[a0[0]][3]) / 2]
    ax1 = [(bx[a1[0]][0] + bx[a1[0]][2]) / 2, (bx[a1[0]][1] + bx[a1[0]][3]) / 2]
    clear()
    check(scene_ids() == [], "the scene is empty")

    t, err = call("reference_image", op="widths", view="Perspective", path=p_side, known={"height": 200}, positions=heights)
    ws = numbers(t).get("widths", [])
    offs = [abs(w.get("width", 0) - tw) / tw for w, tw in zip(ws, true_w)]
    measured.append(("row 1 widths (image only) vs model", "; ".join("z=%d: %.1f / %.1f (%.1f%%, +-%.2f)" % (
        h, w.get("width", 0), tw, 100 * o, w.get("err", 0)) for h, w, tw, o in zip(heights, ws, true_w, offs))))
    check(not err and len(ws) == 5 and max(offs) <= 0.03 and "image alone" in t and numbers(t).get("image_only"),
          "row 1: op=widths on an empty scene: five widths within 3% of the model's, said to be from the image alone", t)
    check(all("err" in w for w in ws), "row 1: every width has an error estimate")
    t, err = call("view_proportions", view="Perspective", path=p_side, sections=heights, known={"height": 200})
    ws2 = numbers(t).get("widths", [])
    check(not err and len(ws2) == 5 and "image alone" in t and all(abs(a.get("width", 0) - b.get("width", 1)) < 1e-6 for a, b in zip(ws, ws2)),
          "row 1: view_proportions sections= on the empty scene reads the image alone too", t)
    t, err = call("reference_image", op="widths", view="Perspective", path=p_side, count=3)
    check(not err and "No scale" in t and all("width_px" in w for w in numbers(t).get("widths", [])), "row 1: without a scale, widths in pixels", t)

    # ---- row 2: the rim's height from the top image, the circle's centre held on the model's axis
    rim = 200.0
    t, err = call("reference_image", op="ellipse", view="Perspective", path=p_top, centre_on=[[0, 0, 0], [0, 0, 1]], side="top")
    c = (numbers(t).get("ellipses") or [{}])[0].get("axis_circle", {})
    h_off = abs(c.get("height", 0) - rim) / rim
    r_off = abs(c.get("radius", 0) - 42) / 42
    measured.append(("row 2 rim, centre_on the model axis", "height %.1f (want 200, %.2f%%), radius %.1f (want 42, %.1f%%)" % (
        c.get("height", 0), 100 * h_off, c.get("radius", 0), 100 * r_off)))
    check(not err and h_off <= 0.02 and r_off <= 0.05, "row 2: centre_on: the rim's height within 2% (radius within 5%)", t)
    t, err = call("reference_image", op="ellipse", view="Perspective", path=p_top, axis=[ax0, ax1], side="top")
    e = (numbers(t).get("ellipses") or [{}])[0]
    ctr = e.get("image", {}).get("centre", [0, 0])
    # The centre's distance from the axis line on the image.
    dx, dy = ax1[0] - ax0[0], ax1[1] - ax0[1]
    ln = (dx * dx + dy * dy) ** 0.5
    off_axis = abs((ctr[0] - ax0[0]) * dy - (ctr[1] - ax0[1]) * dx) / ln
    along = e.get("axis_along_px", 0)
    a_off = abs(along - ln) / ln
    measured.append(("row 2 rim, axis on the image", "centre %.2f px off the axis; %.1f px along it (the rim's centre drawn at %.1f: %.2f%%)" % (
        off_axis, along, ln, 100 * a_off)))
    check(not err and off_axis < 0.01 and a_off <= 0.02 and "free fit put its centre" in t,
          "row 2: axis=: the ellipse's centre on the axis, its place along it within 2% of the rim's", t)

    # ---- row 3: thin rods (8 and 20 across, 400 tall) and a plate 6 thick, seen square from the front, far away
    call("run_command", command="Cylinder 0,0,0 4 400")
    call("run_command", command="Cylinder 60,0,0 10 400")
    call("run_command", command="Box 120,-20,0 200,20 6")
    call("run_command", command="SelNone")
    rods = scene_ids()
    p_rods = shoot("rods.png", [100, -9000, 3], [100, 0, 200], 300)  # level with the plate: neither of its faces seen
    bx = boxes_in_image(p_rods, rods)
    for rid, d in ((rods[0], 8.0), (rods[1], 20.0)):
        b = bx[rid]
        box = [b[0] - 15, b[1] - 15, b[2] + 15, b[3] + 15]
        t, err = call("reference_image", op="widths", view="Perspective", path=p_rods, box=box, known={"height": 400}, count=3)
        w = numbers(t).get("widths", [])
        got = sum(x.get("width", 0) for x in w) / max(1, len(w))
        raw_px = sum(x.get("raw_px", 0) for x in w) / max(1, len(w))
        upp = numbers(t).get("units_per_px", 0)
        off = abs(got - d) / d
        off_raw = abs(raw_px * upp - d) / d
        measured.append(("row 3 rod %g across" % d, "%.2f +-%.2f (%.1f%% off); the mask's edges read %.2f (%.1f%% off), %.1f px across" % (
            got, w[0].get("err", 0) if w else 0, 100 * off, raw_px * upp, 100 * off_raw, raw_px)))
        check(not err and off <= 0.10 and w and w[0].get("err", 0) > 0 and "+-" in t,
              "row 3: rod %g across within 10%% with an error estimate" % d, t)
    b = bx[rods[2]]
    box = [b[0] - 15, b[1] - 15, b[2] + 15, b[3] + 15]
    t, err = call("reference_image", op="widths", view="Perspective", path=p_rods, box=box, axis="horizontal", fractions=[0.5],
                  units_per_px=numbers(call("reference_image", op="widths", view="Perspective", path=p_rods,
                                            box=[bx[rods[1]][0] - 15, bx[rods[1]][1] - 15, bx[rods[1]][2] + 15, bx[rods[1]][3] + 15],
                                            known={"height": 400}, count=1)[0]).get("units_per_px", 0))
    w = (numbers(t).get("widths") or [{}])[0]
    off = abs(w.get("width", 0) - 6) / 6
    measured.append(("row 3 plate 6 thick (widths across)", "%.2f +-%.2f (%.1f%% off)" % (w.get("width", 0), w.get("err", 0), 100 * off)))
    check(not err and off <= 0.10, "row 3: the plate's thickness within 10% (widths along a horizontal axis)", t)
    # op=measure snap=true: two points picked 3 px off the plate's top and bottom edges, snapped to them.
    cx = (b[0] + b[2]) / 2
    rb = bx[rods[1]]
    t, err = call("reference_image", op="measure", view="Perspective", path=p_rods, snap=True,
                  points=[[cx, b[1] - 3], [cx, b[3] + 3]],
                  known={"points": [[(rb[0] + rb[2]) / 2, rb[1] - 2], [(rb[0] + rb[2]) / 2, rb[3] + 2]], "length": 400})
    seg = (numbers(t).get("segments") or [{}])[0]
    off = abs(seg.get("length", 0) - 6) / 6
    t0, _ = call("reference_image", op="measure", view="Perspective", path=p_rods, points=[[cx, b[1] - 3], [cx, b[3] + 3]],
                 known={"points": [[(rb[0] + rb[2]) / 2, rb[1] - 2], [(rb[0] + rb[2]) / 2, rb[3] + 2]], "length": 400})
    before = (numbers(t0).get("segments") or [{}])[0].get("length", 0)
    measured.append(("row 3 plate 6 thick (measure snap)", "%.2f +-%.2f (%.1f%% off); the same points unsnapped: %.2f (%.0f%% off)" % (
        seg.get("length", 0), seg.get("err", 0), 100 * off, before, 100 * abs(before - 6) / 6)))
    check(not err and off <= 0.10 and "snapped" in t and seg.get("err", 0) > 0, "row 3: measure snap=true: the plate's thickness within 10%, +- given", t)
    clear()

    # ---- row 4: a body with two wings and a fin, named; the image of it, then its left wing made 12 shorter
    def part(cmd, name):
        ids = new_id(call("run_command", command=cmd)[0])
        call("name_object", id=ids[0], name=name)
        return ids[0]
    part("Box -30,-20,0 30,20 40", "body")
    left = part("Box -110,-10,15 -30,10 25", "left wing")
    part("Box 30,-10,15 110,10 25", "right wing")
    part("Box -5,-5,40 5,5 70", "fin")
    call("run_command", command="SelNone")
    cam4 = ([-150, -420, 220], [0, 0, 30], 50)
    p_wings = shoot("wings.png", *cam4)
    t, err = call("view_proportions", view="Perspective", path=p_wings, outline=True)
    same = numbers(t).get("outline", {})
    check(not err and same.get("iou", 0) > 0.95 and not same.get("regions"), "row 4: the same model: no piece differs", t)
    # The left wing rebuilt 12 shorter (its outer end at x -98).
    call("select", ids=[left])
    call("run_command", command="Delete")
    part("Box -98,-10,15 -30,10 25", "left wing")
    call("run_command", command="SelNone")
    call("set_camera", view="Perspective", eye=cam4[0], target=cam4[1], lens=cam4[2])
    t, err = call("view_proportions", view="Perspective", path=p_wings, outline=True)
    regs = numbers(t).get("outline", {}).get("regions", [])
    r0 = regs[0] if regs else {}
    measured.append(("row 4 left wing 12 shorter", "first piece: %s, nearest %s, side %s, reaches %.1f (want 12), size %s" % (
        r0.get("kind"), r0.get("part_name"), r0.get("side"), r0.get("reach", 0), [round(v, 1) for v in r0.get("size", [])])))
    check(not err and r0.get("kind") == "image only" and r0.get("part_name") == "left wing" and r0.get("side") == "-x"
          and abs(r0.get("reach", 0) - 12) <= 3 and "left wing" in t,
          "row 4: outline=true lists the missing piece: image only, by the left wing, its -x side, about 12", t)
    check(len(regs) <= 5, "row 4: at most 5 pieces")

    print("\nmeasured:")
    for what, got in measured:
        print("  %-40s %s" % (what, got))
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
