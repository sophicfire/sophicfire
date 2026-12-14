# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39F (docs/commands/batch39_plan.md): reading depth from one perspective image by fitting ellipses, live in a
test instance of DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is
never touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s. The reference images
are the model's own screenshots from perspective cameras set here (no outside images); every size is known.

- reference_image op=ellipse: a circle (a disc of radius 1000) from three cameras, on its plane and as a true circle
  (its normal found); an elliptical disc 1200 x 600; a wheel (radius 1000, 300 thick, standing on the ground): its
  diameter and its thickness from the near rim and the far rim (along_first); a loft of elliptical sections: its top
  and bottom faces, said to be flat;
- view_proportions sections= with "ellipse": "auto": the image's section in depth against the model's (a round model
  against the image of the flat one: deeper by how much);
- errors told; check.py --practice's line (and nothing without it).

    python3 tests/mcp/test_batch39f_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import math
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
import check as checker  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39f-")
sock = os.path.join(tempfile.gettempdir(), "dn39f-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
measured = []  # (what, got, want) for the card


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
    failed += 0 if ok else 1


def rel(got, want):
    return abs(got - want) / abs(want)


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


# ---- check.py --practice: the line for the AI names the items not passed and by how much; the verdict is unchanged
line = checker.practice_line("im_x", False, [("ratio", True, ""), ("count", False, "want 3, got 0"), ("deviation", False, "")])
check(line == "PRACTICE FEEDBACK FOR THE AI: im_x did not pass: count (want 3, got 0); deviation.", "check.py --practice: the line for the AI", line)
check(checker.practice_line("im_x", True, []) == "PRACTICE FEEDBACK FOR THE AI: im_x passed.", "check.py --practice: a pass")
out = subprocess.run([sys.executable, os.path.join(HERE, "..", "..", "tools", "eval", "check.py"), "--help"], capture_output=True, text=True).stdout
check("--practice" in out and "default off" in out, "check.py --help: --practice, default off")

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
    if os.environ.get("DN39F_KEEP"):  # to look at the pictures after a failure
        shutil.copy(path, os.path.join(os.environ["DN39F_KEEP"], name))
    return path


def ellipse(path, **args):
    t, err = call("reference_image", op="ellipse", view="Perspective", path=path, **args)
    return t, err, numbers(t).get("ellipses", [])


def axis_angle(n, axis):
    return math.degrees(math.acos(min(1.0, abs(n[axis]) / math.sqrt(sum(v * v for v in n)))))


try:
    # ---- 1. a circle: a disc of radius 1000 at z=500, from three perspective cameras
    call("run_command", command="Circle 0,0,500 1000")
    call("run_command", command="PlanarSrf")
    call("run_command", command="SelNone")  # no gumball in the pictures
    cams = [([3000, -6000, 4000], [0, 0, 500], 50), ([-5000, -3000, 2500], [0, 0, 500], 35), ([1000, -4000, 6000], [200, 0, 500], 70)]
    for i, (eye, tgt, lens) in enumerate(cams):
        p = shoot("disc%d.png" % i, eye, tgt, lens)
        t, err, es = ellipse(p, plane="z=500")
        sp = es[0]["space"][0] if es and "space" in es[0] else {}
        ok = not err and sp and rel(sp["a"], 1000) <= 0.02 and rel(sp["b"], 1000) <= 0.02
        measured.append(("circle r1000 cam%d plane z=500" % i, "%.0f x %.0f" % (sp.get("a", 0), sp.get("b", 0)), "1000 x 1000"))
        check(ok and "measured, assuming it lies on z=500" in t, "op=ellipse plane=z=500, camera %d: the circle's half axes within 2%%" % i, t)
        t, err, es = ellipse(p, circle=True, at=[0, 0, 500])
        cands = es[0].get("space", []) if es else []
        best = min(cands, key=lambda c: axis_angle(c["normal"], 2)) if cands else {}
        ang = axis_angle(best["normal"], 2) if best else 99
        measured.append(("circle cam%d circle=true" % i, "normal %.1f deg off z, radius %.0f" % (ang, best.get("a", 0)), "0 deg, 1000"))
        check(not err and best and ang <= 3 and rel(best["a"], 1000) <= 0.02 and "two tilts" in t,
              "op=ellipse circle=true, camera %d: one of the two normals within 3 deg of z, the radius within 2%%" % i, t)

    # ---- 1b. an elliptical disc 1200 x 600 (long along x) at z=500
    call("select", ids=[1, 2])
    call("run_command", command="Delete")
    call("run_command", command="Ellipse 0,0,500 1200,0,500 0,600,500")
    call("run_command", command="PlanarSrf")
    call("run_command", command="SelNone")
    for i, (eye, tgt, lens) in enumerate(cams):
        p = shoot("edisc%d.png" % i, eye, tgt, lens)
        t, err, es = ellipse(p, plane="z=500")
        sp = es[0]["space"][0] if es and "space" in es[0] else {}
        ok = not err and sp and rel(sp["a"], 1200) <= 0.02 and rel(sp["b"], 600) <= 0.02 and axis_angle(sp["major"], 0) <= 3
        measured.append(("ellipse 1200x600 cam%d" % i, "%.0f x %.0f, long axis %.1f deg off x" % (sp.get("a", 0), sp.get("b", 0), axis_angle(sp.get("major", [1, 0, 0]), 0)), "1200 x 600"))
        check(ok and "flat, not a circle" in t, "op=ellipse, camera %d: the ellipse 1200 x 600 within 2%%, its long axis along x, said to be flat" % i, t)

    # ---- 2. a wheel: radius 1000, 300 thick along y, standing on the ground
    t, _ = call("get_scene")
    ids = [o["id"] for o in (json.loads(l) for l in t.splitlines() if l.startswith("{"))]
    call("select", ids=ids)
    call("run_command", command="Delete")
    call("run_command", command="Cylinder Axis=Y 0,-150,1000 1000 300")
    call("run_command", command="SelNone")
    wheel_cams = [([-3500, -6000, 2500], [0, 0, 900], 50, "right"), ([4000, -5000, 1800], [0, 0, 900], 40, "left"),
                  ([3000, -5500, 3000], [0, 0, 900], 45, "left")]
    for i, (eye, tgt, lens, near) in enumerate(wheel_cams):
        p = shoot("wheel%d.png" % i, eye, tgt, lens)
        t, err, es = ellipse(p, normal="y", touches="z=0",
                             ellipses=[{"label": "near rim", "side": near}, {"label": "far rim", "along_first": True}])
        n = numbers(t)
        sp = es[0]["space"][0] if es and "space" in es[0] else {}
        thick = n.get("between", {}).get("along_normal", 0)
        diam = 2 * sp.get("a", 0)
        measured.append(("wheel cam%d" % i, "diameter %.0f, thickness %.0f" % (diam, thick), "2000, 300"))
        check(not err and rel(diam, 2000) <= 0.03 and rel(thick, 300) <= 0.03 and "near rim is the nearer the camera" in t,
              "op=ellipse ellipses=[near rim, far rim along_first], camera %d: diameter and thickness within 3%%" % i, t)
    # The near rim as a true circle: its normal is y.
    t, err, es = ellipse(p, circle=True, touches="z=0", side=near)
    cands = es[0].get("space", []) if es else []
    best = min(cands, key=lambda c: axis_angle(c["normal"], 1)) if cands else {}
    ang = axis_angle(best["normal"], 1) if best else 99
    measured.append(("wheel near rim circle=true", "normal %.1f deg off y, radius %.0f" % (ang, best.get("a", 0)), "0 deg, 1000"))
    check(not err and best and ang <= 3 and rel(best["a"], 1000) <= 0.03, "op=ellipse circle=true touches=z=0: the near rim's normal within 3 deg of y", t)

    # ---- 3. a loft of elliptical sections: 3000 x 1500 half axes at the ground, 2400 x 1200 at 8000, capped
    t, _ = call("get_scene")
    ids = [o["id"] for o in (json.loads(l) for l in t.splitlines() if l.startswith("{"))]
    call("select", ids=ids)
    call("run_command", command="Delete")
    t1, _ = call("run_command", command="Ellipse 0,0,0 3000,0,0 0,1500,0")
    t2, _ = call("run_command", command="Ellipse 0,0,8000 2400,0,8000 0,1200,8000")
    t, _ = call("get_scene")
    curves = [o["id"] for o in (json.loads(l) for l in t.splitlines() if l.startswith("{"))]
    call("select", ids=curves)
    call("run_command", command="Loft")
    call("send_input", key="Enter")
    t, _ = call("get_scene")
    loft = [o["id"] for o in (json.loads(l) for l in t.splitlines() if l.startswith("{")) if o["kind"] == "Brep"]
    call("select", ids=loft)
    call("run_command", command="Cap")
    call("select", ids=curves)
    call("run_command", command="Hide")
    call("run_command", command="SelNone")
    loft_cams = [([9000, -16000, 14000], [0, 0, 4000], 50), ([-14000, -12000, 16000], [0, 0, 4000], 45)]
    pics = []
    for i, (eye, tgt, lens) in enumerate(loft_cams):
        p = shoot("loft%d.png" % i, eye, tgt, lens)
        pics.append(p)
        for side, h, a, b in (("top", 8000, 2400, 1200), ("bottom", 0, 3000, 1500)):
            t, err, es = ellipse(p, plane="z=%d" % h, side=side)
            sp = es[0]["space"][0] if es and "space" in es[0] else {}
            measured.append(("loft cam%d %s z=%d" % (i, side, h), "%.0f x %.0f" % (sp.get("a", 0), sp.get("b", 0)), "%d x %d" % (a, b)))
            check(not err and sp and rel(sp["a"], a) <= 0.03 and rel(sp["b"], b) <= 0.03 and "flat, not a circle" in t,
                  "op=ellipse side=%s plane=z=%d, camera %d: the loft's section %d x %d within 3%%, flat" % (side, h, i, a, b), t)
        t, err = call("view_proportions", view="Perspective", path=p, sections=[{"at": 8000, "ellipse": "auto"}])
        sec = numbers(t).get("sections", [{}])[0]
        ic, mc = sec.get("image_cut", [0, 0]), sec.get("cut", [0, 0])
        measured.append(("loft cam%d sections z=8000 auto, same model" % i, "image %.0f x %.0f" % tuple(ic), "model %.0f x %.0f" % tuple(mc)))
        check(not err and ic[1] > 0 and rel(ic[1], mc[1]) <= 0.05 and rel(ic[0], mc[0]) <= 0.03 and "deep (" in t,
              "sections ellipse=auto, camera %d: the image's section at the top in depth, as the model's (within 5%%)" % i, t)
    # The model made round (circles of the long half axes): the same image says the model is deeper.
    call("select", ids=loft + curves)
    call("run_command", command="Delete")
    call("run_command", command="Circle 0,0,0 3000")
    call("run_command", command="Circle 0,0,8000 2400")
    t, _ = call("get_scene")
    circles = [o["id"] for o in (json.loads(l) for l in t.splitlines() if l.startswith("{"))]
    call("select", ids=circles)
    call("run_command", command="Loft")
    call("send_input", key="Enter")
    call("run_command", command="SelNone")
    call("set_camera", view="Perspective", eye=loft_cams[0][0], target=loft_cams[0][1], lens=loft_cams[0][2])
    t, err = call("view_proportions", view="Perspective", path=pics[0], depth=True, sections=[8000])
    sec = numbers(t).get("sections", [{}])[0]
    diff = sec.get("depth_diff", 0)
    measured.append(("round model against the flat loft's image, z=8000", "model deeper by %.0f" % diff, "image section %s, model cut %s" % (
        [round(v) for v in sec.get("image_cut", [])], [round(v) for v in sec.get("cut", [])])))
    check(not err and diff > 0.2 * sec.get("image_cut", [0, 1])[1] and "deeper in depth" in t,
          "sections depth=true: a round model against the image of the flat loft: the model is deeper, by how much", t)

    # ---- errors told
    t, err = call("reference_image", op="ellipse", view="Perspective", path=pics[0], points=[[1, 1], [2, 2], [3, 3]])
    check(err and "5 or more" in t, "op=ellipse with 3 points: told", t)
    t, err = call("reference_image", op="ellipse", view="Perspective", path=pics[0], side="middle")
    check(err and "side is all, top" in t, "op=ellipse side=middle: told", t)
    t, err = call("reference_image", op="ellipse", view="Perspective", path=pics[0], ellipses=[{"label": "far", "along_first": True}])
    check(err and "along_first needs an ellipse before it" in t, "along_first first in the list: told", t)
    t, err = call("reference_image", op="ellipse", view="Perspective", path=pics[0], normal="w")
    check(not err and "normal is x, y, z" in t, "a bad normal: told", t)
    t, err = call("reference_image", op="ellipse", view="Perspective", path=pics[0])
    check(not err and "give an assumption" in t, "no assumption: the image ellipse only, and the assumptions it can take", t)
    t, err = call("reference_image", op="ellipse", view="Perspective")
    check(err and "needs the image" in t, "no image: told", t)
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    print("measured (for the card):")
    for what, got, want in measured:
        print("  %-48s %-40s want %s" % (what, got, want))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
