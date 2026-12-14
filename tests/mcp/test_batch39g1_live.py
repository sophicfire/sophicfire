# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39G1 (docs/commands/batch39_plan.md): view_proportions reading outlines, live in a test instance of DNURBS of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s. The reference images are the model's own
screenshots from perspective cameras set here; every size is known.

- sections= on a revolved body with a seam (a vase of our own, its lit side close to the backdrop): both edges read
  the body's own outline, within 2% of the model on each side, at several heights and from three cameras;
- image=<a file>: read as path= and said so; a string that is no image file: told to use path=;
- reference_image op=measure silhouette=true: the world axes and the grid touching the object stay out of its box;
- outline=true: the overlap of the model's and the image's silhouettes (2D, the same camera) worse in order for the
  same model, the model scaled by 1.1 and another shape, with the largest deviation and where it is.

    python3 tests/mcp/test_batch39g1_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39g1-")
sock = os.path.join(tempfile.gettempdir(), "dn39g1-%d.sock" % os.getpid())  # short: a socket path has a length limit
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


def png_size(data):
    return struct.unpack(">II", data[16:24])


def shoot(name, eye, target, lens):
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    t, err, pngs = raw("screenshot", {"view": "Perspective"})
    path = os.path.join(scratch, name)
    with open(path, "wb") as f:
        f.write(pngs[0])
    if os.environ.get("DN39G1_KEEP"):  # to look at the pictures after a failure
        shutil.copy(path, os.path.join(os.environ["DN39G1_KEEP"], name))
    return path


def model_box_in_image(path):
    """The model's box in the Perspective view (view_proportions), in pixels of the image fitted into it."""
    t, _ = call("view_proportions", view="Perspective")
    b = numbers(t)["whole"]["box_px"]
    t, _ = call("reference_image", op="measure", view="Perspective", path=path, points=[[0, 0], [1, 0]], known={"points": [[0, 0], [1, 0]], "length": 1})
    x0, y0, s = numbers(t)["fit"]
    return [(b[0] - x0) / s, (b[1] - y0) / s, (b[2] - x0) / s, (b[3] - y0) / s]


def scene_ids():
    t, _ = call("get_scene")
    return [o["id"] for o in (json.loads(line) for line in t.splitlines() if line.startswith("{"))]


try:
    # ---- a vase of our own: a profile of a few spans revolved about z (a seam where it closes, edges between spans)
    call("run_command", command="InterpCrv 40,0,0 55,0,70 30,0,150 42,0,200 Enter")
    call("run_command", command="Line 0,0,0 40,0,0")
    call("run_command", command="SelAll")
    call("run_command", command="Join")
    t, err = call("run_command", command="Revolve 0,0,0 0,0,10 360")
    check(not err, "a revolved vase", t)
    call("run_command", command="SelNone")  # no gumball in the pictures
    vase = scene_ids()

    # ---- 1. sections: both edges are the body's own, not a seam (three cameras, four heights)
    cams = [([-260, -520, 330], [0, 0, 95], 50), ([300, -480, 200], [0, 0, 100], 40), ([-560, -420, 160], [0, 0, 100], 40)]
    heights = [30, 70, 120, 180]
    shots = []
    for i, (eye, tgt, lens) in enumerate(cams):
        p = shoot("vase%d.png" % i, eye, tgt, lens)
        shots.append(p)
        t, err = call("view_proportions", view="Perspective", path=p, sections=heights)
        secs = numbers(t).get("sections", [])
        worst = 0.0
        sides = []
        for s in secs:
            if "edges" not in s or not s.get("model"):
                worst = 99
                continue
            dl, dr = s["edges"]
            a, b = abs(dl) / s["model"], abs(dr) / s["model"]
            worst = max(worst, a, b)
            sides.append("z=%d: left %.1f%% right %.1f%%" % (s["at"], 100 * a, 100 * b))
        measured.append(("vase camera %d, sections both edges" % i, "; ".join(sides)))
        check(not err and len(secs) == len(heights) and worst <= 0.02,
              "sections, camera %d: both edges of the revolved body within 2%% of the model at every height" % i, t)

    # ---- 2. image= given a file
    t, err = call("view_proportions", view="Perspective", image=shots[0], sections=[70])
    check(not err and "read as path=" in t and numbers(t).get("sections"), "image=<file>: read as path=, said so", t)
    t, err = call("view_proportions", view="Perspective", image="/no/such/picture.png", sections=[70])
    check(err and "path=" in t and "boxes" in t, "image=<not a file>: told that image= is the boxes and the file goes in path=", t)
    t, err = call("view_proportions", view="Perspective", image={"whole": [[10, 10], [200, 300]]})
    check(not err and "the reference image, from the boxes given" in t, "image= as boxes still works", t)

    # ---- 3. silhouette=true: the world axes and the grid touching the vase (it stands on the origin) left out
    for i, p in enumerate(shots):
        call("set_camera", view="Perspective", eye=cams[i][0], target=cams[i][1], lens=cams[i][2])
        want = model_box_in_image(p)
        t, err = call("reference_image", op="measure", view="Perspective", path=p, silhouette=True)
        box = numbers(t).get("silhouette_px")
        size = max(want[2] - want[0], want[3] - want[1])
        off = max(abs(a - b) for a, b in zip(box, want)) / size if box else 99
        measured.append(("silhouette=true camera %d" % i, "box %s against the model's %s: %.1f%% off" % (
            [round(v) for v in box] if box else None, [round(v) for v in want], 100 * off)))
        check(not err and off <= 0.03, "silhouette=true, camera %d: the box is the vase's (within 3%%), no axis line in it" % i, t)

    # ---- 4. outline=true: the same model, scaled by 1.1, another shape
    call("set_camera", view="Perspective", eye=cams[0][0], target=cams[0][1], lens=cams[0][2])
    t, err = call("view_proportions", view="Perspective", path=shots[0], outline=True)
    same = numbers(t).get("outline", {})
    check(not err and "2D comparison, not 3D" in t and same.get("iou", 0) >= 0.95, "outline: the same model overlaps 0.95 or more", t)
    call("select", ids=vase)
    call("run_command", command="Scale 0,0,0 1.1")
    call("run_command", command="SelNone")
    t, err = call("view_proportions", view="Perspective", path=shots[0], outline=True)
    bigger = numbers(t).get("outline", {})
    check(not err and bigger.get("worst") == "model beyond the image" and "largest deviation" in t and bigger.get("worst_model"),
          "outline: the model 10% larger: the model reaches beyond the image, where told (pixels, model units, a point)", t)
    call("select", ids=scene_ids())
    call("run_command", command="Delete")
    call("run_command", command="Sphere 0,0,100 75")
    call("run_command", command="SelNone")
    t, err = call("view_proportions", view="Perspective", path=shots[0], outline=True)
    other = numbers(t).get("outline", {})
    ious = [d.get("iou", 0) for d in (same, bigger, other)]
    measured.append(("outline overlap: same / x1.1 / sphere", " / ".join("%.3f" % v for v in ious)))
    measured.append(("outline largest deviation: same / x1.1 / sphere", " / ".join("%.1f px" % d.get("worst_px", 0) for d in (same, bigger, other))))
    check(not err and ious[0] > ious[1] > ious[2], "outline: the overlap worse in order: the same, scaled 1.1, another shape", t)
    check(same.get("worst_px", 99) < bigger.get("worst_px", 0) < other.get("worst_px", 0), "outline: the largest deviation grows in the same order")
    t, err = call("view_proportions", view="Perspective", outline=True)
    check(err and "path=" in t, "outline=true without an image: told to give path=", t)

    print("\nmeasured:")
    for what, got in measured:
        print("  %-48s %s" % (what, got))
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
