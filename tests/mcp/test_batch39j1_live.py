# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39J1 (docs/commands/batch39_plan.md): hidden parts as stated assumptions, the overlay with numbers, a guess
tried against the image without keeping it, and measure's snap on thin tubes, live in a test instance of DNURBS of its
own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops
the instance above 1.5 GB or when one call takes more than 90 s. The reference images are screenshots of models built
here; every size is known.

- row 1: a solid block with a blind pocket (its inner faces lit, nothing seen through): the guide's method; plan
  assumptions=[...] said in the answer, kept with the model by a run (get_scene), not by a preview, checked;
- row 2: a lofted body seen only from the front: op=widths and view_proportions sections= say the depth cannot be seen,
  with the clues (the camera's target, symmetry);
- row 3: op=overlay answers the overlap and the pieces; a plate with a through hole, the same model: overlap >= 0.97;
- row 4: the model moved 30 off where the image has it, overlay with camera=: the target's and the centres' pixels and
  a warning naming the move;
- row 5: plan dry_run=true overlay=...: the picture and the overlap of the guess, nothing left in the scene or history;
- row 6: a thin tube: measure snap=true takes the tube's own edges, and an end with no crossing edge is kept and said;
  view_proportions path= alone is used (outline), on an empty scene an error naming the right argument.

    python3 tests/mcp/test_batch39j1_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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
scratch = tempfile.mkdtemp(prefix="dn39j1-")
sock = os.path.join(tempfile.gettempdir(), "dn39j1-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
measured = []  # (what, got) for the card


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail[:3000].replace("\n", "\n     ")))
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
    i = text.rfind("numbers: ")
    return json.loads(text[i + 9:].splitlines()[0]) if i >= 0 else {}


def shoot(name, eye, target, lens):
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    t, err, pngs = raw("screenshot", {"view": "Perspective"})
    path = os.path.join(scratch, name)
    with open(path, "wb") as f:
        f.write(pngs[0])
    if os.environ.get("DN39J1_KEEP"):  # to look at the pictures after a failure
        shutil.copy(path, os.path.join(os.environ["DN39J1_KEEP"], name))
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


def difference(body, cutter):
    call("select", ids=[])
    call("run_command", command="BooleanDifference")
    call("send_input", object={"id": body})
    call("send_input", key="Enter")
    call("send_input", object={"id": cutter})
    t, err = call("send_input", key="Enter")
    call("run_command", command="SelNone")
    return t, err


def undo_name():
    t, _ = call("get_state")
    try:
        return json.loads(t).get("undo")
    except ValueError:
        return [line for line in t.splitlines() if "undo" in line.lower()]


try:
    # ---- row 1: a solid block with a blind pocket: what the image cannot show, written down
    t, err = call("get_guide", topic="logic/image")
    check(not err and "Hidden parts are assumptions" in t and "conservative" in t and "evidence" in t.lower() and "assumptions=" in t,
          "row 1: the guide's reading-the-image section has the method (list the hidden parts, conservative without evidence, what counts as evidence)", t[:400])
    block = new_id(call("run_command", command="Box -60,-40,0 60,40 50")[0])
    pocket = new_id(call("run_command", command="Box -30,-20,20 30,20 60")[0])
    t, err = difference(block[0], pocket[0])
    check(len(scene_ids()) == 1, "row 1: the block with its blind pocket is one solid", t)
    cam1 = ([-160, -260, 260], [0, 0, 25], 50)
    p_block = shoot("block.png", *cam1)
    clear()
    assume = [{"what": "inside", "value": "solid", "basis": "no light through the pocket; its inner faces are lit, not seen through"},
              {"what": "depth", "value": 80, "basis": "no side view: from the camera's target and the width"}]
    plan_calls = [{"tool": "run_command", "command": "Box -60,-40,0 60,40 50"}]
    t, err = call("plan", mode="dry_run", calls=plan_calls, assumptions=assume)
    check(not err and "assumptions" in t and "inside: solid" in t and "a preview keeps nothing" in t, "row 1: a preview says the assumptions", t)
    t, _ = call("get_scene")
    check("assumptions kept" not in t and scene_ids() == [], "row 1: a preview keeps neither objects nor assumptions", t)
    t, err = call("plan", mode="run", calls=plan_calls, assumptions=assume)
    check(not err and "assumptions kept with the model" in t and "depth: 80" in t, "row 1: a run says the assumptions kept", t)
    t, _ = call("get_scene")
    check("assumptions kept with the model" in t and "inside: solid" in t and "basis: no light through" in t,
          "row 1: get_scene lists the assumptions (what, value, basis)", t)
    measured.append(("row 1 get_scene", [line for line in t.splitlines() if line.startswith("- ")]))
    t, err = call("plan", mode="run", calls=[{"tool": "get_state"}], assumptions=[{"what": "inside", "drop": True}])
    t2, _ = call("get_scene")
    check(not err and "inside: solid" not in t2 and "depth: 80" in t2, "row 1: drop=true takes one out", t2)
    t, err = call("plan", mode="dry_run", calls=plan_calls, assumptions=[{"what": "inside", "value": "solid"}])
    check(err and "basis" in t and "Nothing was run" in t, "row 1: an assumption with no basis is refused, nothing run", t)
    # The solid guess against the image: the overlay's numbers.
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p_block,
                                           "camera": {"eye": cam1[0], "target": cam1[1], "lens": cam1[2]}})
    o = numbers(t).get("outline", {})
    measured.append(("row 1 solid block vs image with its pocket", "overlap %.3f, %d pieces" % (o.get("iou", 0), len(o.get("regions", [])))))
    check(not err and pngs and o.get("iou", 0) > 0.9, "row 1: the solid guess scored against the image (outline overlap > 0.9)", t)
    clear()
    call("plan", mode="run", calls=[{"tool": "get_state"}], assumptions=[{"what": "depth", "drop": True}])

    # ---- row 2: a lofted body seen only from the front: the depth is said not to be seen
    call("run_command", command="Rectangle -40,-25,0 40,25")
    call("run_command", command="Rectangle -25,-15,120 25,15")
    call("run_command", command="SelAll")
    t, err = call("run_command", command="Loft Enter")
    lofted = [i for i in scene_ids()]
    call("run_command", command="SelNone")
    p_front = shoot("loft_front.png", [0, -4000, 60], [0, 0, 60], 300)
    t, err = call("reference_image", op="widths", view="Perspective", path=p_front, known={"height": 120}, count=3)
    dep = numbers(t).get("depth", {})
    check(not err and "Depth" in t and "cannot be seen" in t and "target" in t and "symmetric" in t and dep.get("seen") is False and dep.get("along") == "y",
          "row 2: op=widths says the depth (along y) is not in the image, with the target and symmetry as clues", t)
    measured.append(("row 2 widths depth note", [line.strip() for line in t.splitlines() if "Depth" in line or line.strip().startswith("- the")][:4]))
    t, err = call("view_proportions", view="Perspective", path=p_front, sections=[30, 90])
    check(not err and "cannot be seen" in t and numbers(t).get("depth", {}).get("seen") is False, "row 2: sections= with an image says it too", t)
    clear()

    # ---- row 3: overlay gives numbers; a plate with a through hole, the same model
    plate = new_id(call("run_command", command="Box -80,-80,0 80,80 20")[0])
    drill = new_id(call("run_command", command="Cylinder 0,0,-10 35 40")[0])
    t, err = difference(plate[0], drill[0])
    check(len(scene_ids()) == 1, "row 3: the plate with a through hole is one solid", t)
    cam3 = ([-60, -140, 420], [0, 0, 10], 50)  # from above: the floor seen through the hole
    p_hole = shoot("plate_hole.png", *cam3)
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p_hole})
    o = numbers(t).get("outline", {})
    measured.append(("row 3 plate with a through hole, same model", "overlap %.4f, pieces %d" % (o.get("iou", 0), len(o.get("regions", [])))))
    check(not err and pngs and "overlap" in t and o.get("iou", 0) >= 0.97, "row 3: overlay answers the overlap; the holed plate against itself >= 0.97", t)
    t, err = call("view_proportions", view="Perspective", path=p_hole, outline=True)
    measured.append(("row 3 outline=true, same", "overlap %.4f" % numbers(t).get("outline", {}).get("iou", 0)))
    # A guess without the hole: lower, and a piece listed.
    solid = new_id(call("run_command", command="Box -80,-80,0 80,80 20")[0])
    holed = [i for i in scene_ids() if i not in solid]
    call("select", ids=holed)
    call("run_command", command="Hide")
    call("run_command", command="SelNone")
    call("set_camera", view="Perspective", eye=cam3[0], target=cam3[1], lens=cam3[2])
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p_hole})
    o2 = numbers(t).get("outline", {})
    regs = o2.get("regions", [])
    measured.append(("row 3 the same plate without its hole", "overlap %.4f, first piece %s" % (o2.get("iou", 0), regs[0].get("kind") if regs else None)))
    check(not err and o2.get("iou", 1) < o.get("iou", 0) - 0.03 and regs and regs[0].get("kind") == "model only" and "where they differ" in t,
          "row 3: the guess without the hole scores lower and lists the hole as a piece only in the model", t)
    call("run_command", command="Show")
    clear()

    # ---- row 4: the camera's target and the model's place against the image
    part = new_id(call("run_command", command="Box -40,-30,0 40,30 60")[0])
    call("run_command", command="SelNone")
    cam4 = ([-200, -300, 200], [0, 0, 30], 50)
    p_box = shoot("box_target.png", *cam4)
    t, err, _ = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p_box,
                                        "camera": {"eye": cam4[0], "target": cam4[1], "lens": cam4[2]}})
    c = numbers(t).get("centres", {})
    check(not err and c.get("verdict") == "agree" and "target" in t, "row 4: model where the image has it: the centres agree", t)
    call("select", ids=part)
    call("run_command", command="Move 0,0,0 30,0,0")
    call("run_command", command="SelNone")
    call("set_camera", view="Perspective", eye=[300, 300, 300], target=[0, 0, 0], lens=35)  # the view's own camera elsewhere
    t, err, _ = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p_box,
                                        "camera": {"eye": cam4[0], "target": cam4[1], "lens": cam4[2]}})
    c = numbers(t).get("centres", {})
    mv = c.get("model_move", [0, 0, 0])
    measured.append(("row 4 model moved +30 x", "target px %s, model centre px %s, image object px %s, verdict %s, move %s" % (
        [round(v) for v in c.get("target_px", [])], [round(v) for v in c.get("model_centre_px", [])],
        [round(v) for v in c.get("image_object_centre_px", [])], c.get("verdict"), [round(v, 1) for v in mv])))
    check(not err and c.get("verdict") == "model off" and "WARNING" in t and abs(mv[0] + 30) <= 8 and abs(mv[2]) <= 8,
          "row 4: target on the image's object, the model 30 off: a warning, move about -30 in x", t)
    cam_now, _ = call("get_camera", view="Perspective")
    check("300" in cam_now, "row 4: camera= used for the overlay only: the view's own camera put back", cam_now)
    clear()

    # ---- row 5: a guess tried with plan dry_run=true overlay=..., nothing kept
    call("run_command", command="Cylinder 0,0,0 40 90")
    call("run_command", command="SelNone")
    cam5 = ([-180, -260, 160], [0, 0, 45], 50)
    p_cyl = shoot("cyl.png", *cam5)
    clear()
    hist_before, _ = call("get_history", lines=50)
    undo_before = undo_name()
    guesses = {}
    for label, cmd in (("radius 40", "Cylinder 0,0,0 40 90"), ("radius 30", "Cylinder 0,0,0 30 90")):
        t, err, pngs = raw("plan", {"dry_run": True, "calls": [{"tool": "run_command", "command": cmd}],
                                    "overlay": {"path": p_cyl, "view": "Perspective", "camera": {"eye": cam5[0], "target": cam5[1], "lens": cam5[2]}}})
        guesses[label] = numbers(t).get("outline", {}).get("iou", 0)
        check(not err and pngs and "dry run" in t and "drawn before everything was taken back" in t, "row 5: dry_run with overlay answers the picture (%s)" % label, t)
    measured.append(("row 5 two guesses tried", "overlap: radius 40 %.3f, radius 30 %.3f" % (guesses["radius 40"], guesses["radius 30"])))
    check(guesses["radius 40"] >= 0.97 and guesses["radius 30"] < guesses["radius 40"] - 0.05, "row 5: the right guess scores near 1, the wrong one lower")
    hist_after, _ = call("get_history", lines=50)
    check(scene_ids() == [] and undo_name() == undo_before, "row 5: nothing left in the scene or the undo history")
    new_lines = [line for line in hist_after.splitlines() if line not in hist_before.splitlines()]
    check(all("previewed" in line or "[AI]" in line or not line.strip() for line in new_lines) and not any("Cylinder" in line and "previewed" not in line for line in new_lines),
          "row 5: the command history keeps no Cylinder line (only 'previewed')", "\n".join(new_lines))
    t, err = call("plan", mode="run", calls=[{"tool": "get_state"}], overlay={"path": p_cyl})
    check(err and "preview" in t, "row 5: overlay= with mode=run is refused", t)
    t, err = call("plan", dry_run=False, calls=[{"tool": "get_state"}])
    check(err and "mode=run" in t, "row 5: dry_run=false without mode is refused (no silent run)", t)

    # ---- row 6: a thin tube, measured across with snap=true
    call("run_command", command="Cylinder 0,0,0 5 300")  # 10 across, standing
    call("run_command", command="SelNone")
    p_tube = shoot("tube.png", [0, -3000, 150], [0, 0, 150], 200)
    bx = boxes_in_image(p_tube, scene_ids())
    b = list(bx.values())[0]
    cy, left, right = (b[1] + b[3]) / 2 + 17, b[0], b[2]
    known = {"points": [[(left + right) / 2, b[1]], [(left + right) / 2, b[3]]], "length": 300}
    # Ends picked a little off the tube's edges: one 2 px outside, one 1.5 px inside.
    pts = [[left - 2, cy], [right - 1.5, cy]]
    t, err = call("reference_image", op="measure", view="Perspective", path=p_tube, snap=True, points=pts, known=known)
    seg = (numbers(t).get("segments") or [{}])[0]
    t0, _ = call("reference_image", op="measure", view="Perspective", path=p_tube, points=pts, known=known)
    unsnapped = (numbers(t0).get("segments") or [{}])[0].get("length", 0)
    measured.append(("row 6 tube 10 across, snap", "%.2f +-%.2f (%.1f%% off); unsnapped %.2f; ends: %s" % (
        seg.get("length", 0), seg.get("err", 0), 100 * abs(seg.get("length", 0) - 10) / 10, unsnapped,
        "; ".join(x.strip() for x in t.split("snapped (")[1:2]))))
    check(not err and abs(seg.get("length", 0) - 10) <= 1.0 and "crossing the segment" in t, "row 6: the tube's width within 10% with snap", t)
    # An end out on the backdrop, far from anything: kept, and said why.
    t, err = call("reference_image", op="measure", view="Perspective", path=p_tube, snap=True, points=[[left - 40, cy], [right - 1.5, cy]], known=known)
    seg = (numbers(t).get("segments") or [{}])[0]
    check(not err and "not moved" in t and seg.get("snap_found", [True])[0] is False, "row 6: an end with no edge crossing near it is kept, and the answer says why", t)
    # view_proportions path= alone: used (as outline), not ignored.
    t, err = call("view_proportions", view="Perspective", path=p_tube)
    check(not err and "compared as outline=true" in t and "overlap" in t, "row 6: view_proportions path= alone is used (outline)", t)
    clear()
    t, err = call("view_proportions", view="Perspective", path=p_tube)
    check(err and "op=widths" in t and "sections=" in t, "row 6: on an empty scene path= alone is an error naming sections= / op=widths", t)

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
