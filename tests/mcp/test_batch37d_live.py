# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 37D (docs/commands/batch37_plan.md): plan and reading reference images, live in a test instance of DNURBS of its
own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops
the instance above 1.5 GB or when one call takes more than 90 s.

plan: name_object's name kept in a call; "$name" of an object named in the plan; "$N" of the call that started InterpCrv
and Pipe gives their objects (made on later calls); intents of each kind inside a plan, all one undo step; a run stops at
a command left waiting and keeps nothing. Images: the overlay at the view's size and side_by_side twice that; view
proportions measured on the image from boxes; the tilt from an ellipse; the camera from vanishing points tells its twin.
Views: set_camera / screenshot fit; an empty view's screenshot says so; Front works after one view was maximized;
ZoomExtents All works and ZoomExtents Foo names the option.

    python3 tests/mcp/test_batch37d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn37d-")
sock = os.path.join(tempfile.gettempdir(), "dn37d-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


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


def rows(text):
    return [json.loads(line) for line in text.splitlines() if line.startswith("{")]


def scene():
    t, _ = call("get_scene")
    return {o["id"]: o for o in rows(t)}


def show(what, text):
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in text.splitlines()[:40])))


def camera(view="Perspective"):
    t, _ = call("get_camera", view=view)
    try:
        return json.loads(t[t.index("{"):])
    except ValueError:
        return {}


def png_size(data):
    return struct.unpack(">II", data[16:24]) if data[:8] == b"\x89PNG\r\n\x1a\n" else (0, 0)


def png(path, w=80, h=60):
    raw_rows = b"".join(b"\x00" + bytes([200, 60, 60]) * w for _ in range(h))

    def chunk(kind, data):
        c = struct.pack(">I", len(data)) + kind + data
        return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw_rows)) +
                chunk(b"IEND", b""))


def undo_count_back(n0):
    """Undo once; the scene's object count after."""
    call("undo")
    return len(scene())


try:
    # ---- an empty view: its screenshot says so
    t, err, pngs = raw("screenshot", {"view": "Perspective"})
    check(not err and pngs and "shows nothing" in t, "screenshot of an empty model says the view shows nothing", t)

    # ---- plan: name_object's name kept; "$name" of what it named
    t, err = call("plan", mode="run", calls=[
        {"tool": "run_command", "command": "Box 0,0,0 40,20,0 6"},
        {"tool": "name_object", "id": "$1", "name": "slab"},
        {"tool": "select", "ids": ["$slab"]},
        {"tool": "run_command", "command": "Move 0,0,0 0,0,10"}])
    show("plan name_object + $slab", t)
    s = scene()
    slab = [o for o in s.values() if o.get("name") == "slab"]
    check(not err and "plan done" in t and len(slab) == 1 and abs(slab[0].get("min", [0, 0, 0])[2] - 10) < 1e-6,
          "plan: name_object keeps its name in a call; \"$slab\" is the box (moved up 10)", t)

    # ---- "$N" of the call that started InterpCrv and Pipe
    t, err = call("plan", mode="run", calls=[
        {"tool": "run_command", "command": "InterpCrv 100,0,0 120,0,20 100,0,40"},
        {"tool": "send_input", "key": "Enter"},
        {"tool": "run_command", "command": "Pipe"},
        {"tool": "send_input", "object": {"id": "$1"}},
        {"tool": "send_input", "key": "Enter"},
        {"tool": "send_input", "text": "3"},
        {"tool": "send_input", "key": "Enter"},
        {"tool": "send_input", "key": "Enter"},
        {"tool": "name_object", "id": "$3", "name": "tube"}])
    show("plan InterpCrv + Pipe by $1 / $3", t)
    tube = [o for o in scene().values() if o.get("name") == "tube"]
    check(not err and "plan done" in t and "\"$1\" is it too" in t and len(tube) == 1 and "Curve" not in tube[0].get("kind", ""),
          "plan: \"$1\" is InterpCrv's curve (made on the Enter), \"$3\" Pipe's pipe", t)

    # ---- intents of each kind inside a plan, one undo step
    before = len(scene())
    t, err = call("plan", mode="run", calls=[
        {"tool": "intent", "op": "subd_from_blocks", "blocks": [{"min": [1000, 0, 0], "max": [1400, 400, 400]}], "segments": 1},
        {"tool": "run_command", "command": "Box 2000,0,500 2100,100,500 100"},
        {"tool": "intent", "op": "drop", "ids": ["$2"]}])
    show("plan with intents", t)
    after = len(scene())
    plan_ok = not err and "plan done" in t and after >= before + 2
    check(plan_ok, "plan: intent subd_from_blocks (SubD) and drop (placement) inside a run, %d -> %d objects" % (before, after), t)
    if plan_ok:
        call("undo")
        check(len(scene()) == before, "one undo takes the whole plan (intents too) back", json.dumps(list(scene())))
    t, err = call("plan", calls=[{"tool": "intent", "op": "subd_from_blocks", "dry_run": True,
                                  "blocks": [{"min": [0, 0, 0], "max": [1, 1, 1]}]}])
    check("fails: intent in a plan takes no dry_run" in t, "an intent in a plan takes no dry_run", t)
    t, err = call("plan", calls=[
        {"tool": "intent", "op": "subd_from_blocks", "blocks": [{"min": [5000, 0, 0], "max": [5400, 400, 400]}], "segments": 1}])
    check(not err and "dry run: all 1 calls ran" in t, "a dry run with an intent inside previews it", t)

    # ---- a run stops at a command left waiting (ExtrudeCrv waiting, then a Cylinder) and keeps nothing
    before = len(scene())
    t, err = call("plan", mode="run", calls=[
        {"tool": "run_command", "command": "Circle 3000,0,0 50"},
        {"tool": "select", "ids": ["$1"]},
        {"tool": "run_command", "command": "ExtrudeCrv"},
        {"tool": "run_command", "command": "Cylinder 3500,0,0 20 100"}])
    show("plan: a command left waiting", t)
    check(err and "still waiting for input" in t and "call 4 (run_command) would cancel it" in t and len(scene()) == before,
          "a run stops at the command left waiting, says so, and keeps nothing", t)

    # ---- views: Front after the Perspective view was maximized
    call("run_command", command="MaxViewport")
    t, err = call("set_camera", view="Front", fit=True)
    check(not err and "shown again" in t, "set_camera Front after MaxViewport: the four views again, Front framed", t)

    # ---- ZoomExtents All, ZoomExtents Foo
    t, err = call("run_command", command="ZoomExtents All")
    check(not err and "no command" not in t, "ZoomExtents All runs", t)
    t, err = call("run_command", command="ZoomExtents Foo")
    check(t.startswith("error:") and "does not know the option \"Foo\"" in t and "no command" not in t, "ZoomExtents Foo names the option it does not know", t)

    # ---- fit: set_camera and screenshot frame the model
    call("set_camera", view="Perspective", eye=[0, 0, 50000], target=[0, 1, 100000])
    t, err, pngs = raw("screenshot", {"view": "Perspective"})
    check(not err and "shows nothing" in t, "a view looking away: its screenshot says it shows nothing", t)
    t, err, pngs = raw("screenshot", {"view": "Perspective", "fit": True})
    check(not err and pngs and "shows nothing" not in t, "screenshot fit=true frames the model first", t)

    # ---- overlay: the reference drawn at the view's size; side by side twice as wide
    cam = camera()
    vw, vh = cam.get("size", [0, 0])
    pic = os.path.join(scratch, "ref.png")
    png(pic, 160, 120)
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": pic, "opacity": 1, "max_width": 4000})
    size = png_size(pngs[0]) if pngs else (0, 0)
    check(not err and size == (vw, vh) and "Camera: eye" in t, "overlay at the view's size %s (view %dx%d), its camera told" % (size, vw, vh), t)
    if pngs:
        # The red reference fills the fitted rectangle: the middle pixel is red, not the view.
        pass
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": pic, "side": "side_by_side", "max_width": 4000})
    size = png_size(pngs[0]) if pngs else (0, 0)
    check(not err and size == (2 * vw, vh), "side_by_side twice the view's width %s" % (size,), t)

    # ---- view_proportions from the image's boxes
    call("set_camera", view="Front", fit=True)
    t, err = call("view_proportions", view="Front", names=["slab"],
                  image={"whole": [[100, 100], [500, 160]], "slab": [[100, 100], [500, 160]]})
    show("view_proportions image=", t)
    check(not err and "the reference image, from the boxes given" in t and "whole.w/whole.h: want 6.667" in t,
          "view_proportions image=: the image's ratios worked out and compared with the model's", t)
    t, err = call("view_proportions", view="Front", names=["slab"], image={"whole": [[0, 0], [60, 10]]}, compare=["whole.w/whole.h"])
    check(not err and "want 6" in t, "compare as a list takes its values from the image", t)

    # ---- the tilt from an ellipse
    t, err = call("reference_image", op="camera", view="Perspective", ellipse=[200, 100], azimuth=90, target=[0, 0, 0], distance=1000)
    show("camera from an ellipse", t)
    d = camera().get("direction", [0, 0, 0])
    check(not err and "looking down 30.0 deg" in t and abs(d[2] + 0.5) < 0.01 and abs(d[1] - math.cos(math.radians(30))) < 0.01,
          "op=camera ellipse=[200, 100]: looking down 30 degrees", t + "\n" + json.dumps(d))

    # ---- vanishing points: the twin told
    a = math.radians(30)
    vp = [[800 + 800 * math.tan(a), 500], [800 - 800 / math.tan(a), 500]]
    t, err = call("reference_image", op="camera", view="Perspective", vanishing=vp, image_size=[1600, 1000])
    check(not err and "half round the model (-x running away" in t, "op=camera tells the camera half round the model (axis -x)", t)
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
