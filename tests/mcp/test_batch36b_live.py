# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 36B (docs/commands/batch36_gaps.md): the surface and modeling gaps, live in a test instance of DNURBS of its own
(own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops the
instance above 1.5 GB or when one call takes more than 90 s.

intent blend measures both seams; intent thicken on a coarse cage subdivides first and comes out even; a reference
image's opacity survives saving and opening; op=camera with three vanishing points; each MCP input logged in
mcp_input.log (settings folder); Rotate Copy=Yes twice; BooleanDifference after send_input object picks.

    python3 tests/mcp/test_batch36b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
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
scratch = tempfile.mkdtemp(prefix="dn36b-")
sock = os.path.join(tempfile.gettempdir(), "dn36b-%d.sock" % os.getpid())  # short: a socket path has a length limit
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
log_path = os.path.join(scratch, "settings", "mcp_input.log")


def mcall(tool, args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        took = time.time() - dog.call_started
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r, took


def call(tool, **args):
    t, err, _ = mcall(tool, args)
    return t, err


def rows(text):
    return [json.loads(line) for line in text.splitlines() if line.startswith("{")]


def scene():
    t, _ = call("get_scene")
    return {o["id"]: o for o in rows(t)}


def obj(i):
    t, _ = call("get_object", id=i)
    r = rows(t)
    return r[0] if r else {}


def show(what, text):
    lines = [l for l in text.splitlines() if not l.strip().startswith("new: id")]
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in lines[:40])))


def new_ids(text):
    return [int(x) for x in re.findall(r"^\s*new: id (\d+)", text, re.M)]


def run(cmd):
    t, err = call("run_command", command=cmd)
    if err:
        print("setup failed:", cmd, t)
    return new_ids(t)


def camera(view="Perspective"):
    t, _ = call("get_camera", view=view)
    try:
        return json.loads(t[t.index("{"):])
    except ValueError:
        return {}


def png(path, w=64, h=40):
    """A small grey picture (no outside images)."""
    raw = b"".join(b"\x00" + bytes([128, 128, 128]) * w for _ in range(h))
    def chunk(kind, data):
        c = struct.pack(">I", len(data)) + kind + data
        return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) +
                chunk(b"IEND", b""))


def log_text():
    try:
        return open(log_path, encoding="utf-8").read()
    except OSError:
        return ""


try:
    # ---- the blend's measured line: both seams (batch 35 left "do not meet along an open edge (within 27)")
    a = run("SrfPt 0,-120000,0 10000,-120000,0 10000,-110000,0 0,-110000,0")[0]
    b = run("SrfPt 15000,-120000,3000 25000,-120000,3000 25000,-110000,3000 15000,-110000,3000")[0]
    t, err, _ = mcall("intent", {"op": "blend", "from": {"id": a, "edge": 1}, "to": {"id": b, "edge": 3}, "continuity": "G2"})
    show("blend", t)
    between = re.findall(r"check continuity: between \d+ and \d+: 1 seam: 1 G2", t)
    check(not err and len(between) == 2 and "do not meet" not in t, "intent blend: both seams measured G2 (%d lines)" % len(between), t)

    # ---- thicken a coarse cage's roof 400 (a_org_05): subdivided first, within 400 +- 15 %
    sd = run("SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 12000,9000,0 6000")[0]
    t, _ = call("list_faces", id=sd, where={"z": 6000})
    roof = [r["index"] for r in rows(t) if "index" in r]
    call("name_object", id=sd, faces=roof, name="roof")
    t, err, took = mcall("intent", {"op": "thicken", "id": sd, "group": "roof", "thickness": 400})
    show("thicken roof 400", t)
    lay = re.search(r"lies ([0-9.]+) to ([0-9.]+), mean ([0-9.]+)", t)
    check(not err and "subdivided once first" in t and lay and float(lay.group(1)) >= 340 and float(lay.group(2)) <= 460,
          "thicken roof: subdivided first, the layer %s (batch 35: 315 to 486), %.1f s" % (lay.group(0) if lay else "?", took), t)
    top = scene().get(sd, {}).get("max", [0, 0, 0])[2]
    groups = obj(sd).get("face_groups", {})
    check(6300 <= top <= 6500 and groups.get("roof", 0) >= 9, "thicken roof: top at %.0f, the roof group %s faces" % (top, groups.get("roof")),
          json.dumps(groups))

    # ---- a reference image's opacity: on the view (get_camera shows it; the 3dm keeps it: tests/test_batch36b.cpp,
    # saveTo takes the views from namedView, which carries it)
    pic = os.path.join(scratch, "ref.png")
    png(pic)
    t, err = call("reference_image", op="place", view="Perspective", path=pic, opacity=0.4)
    check(not err, "reference_image place opacity 0.4", t)
    bg = camera().get("background", {})
    check(abs(bg.get("opacity", 0) - 0.4) < 1e-6 and bg.get("path", "").endswith("ref.png"),
          "get_camera shows the background image at opacity 0.4", json.dumps(bg))
    call("reference_image", op="remove", view="Perspective")

    # ---- op=camera with three vanishing points: three-point perspective, the principal point found, put on the view
    W, H, f, px, py = 1600.0, 1000.0, 900.0, 830.0, 470.0
    yaw, pitch, roll = math.radians(35), math.radians(20), math.radians(3)
    d = (math.cos(pitch) * math.cos(yaw), math.cos(pitch) * math.sin(yaw), -math.sin(pitch))
    r0 = (d[1], -d[0], 0.0)
    n = math.hypot(r0[0], r0[1])
    r0 = (r0[0] / n, r0[1] / n, 0.0)
    u0 = (r0[1] * d[2] - r0[2] * d[1], r0[2] * d[0] - r0[0] * d[2], r0[0] * d[1] - r0[1] * d[0])
    right = tuple(math.cos(roll) * r0[i] + math.sin(roll) * u0[i] for i in range(3))
    up = tuple(-math.sin(roll) * r0[i] + math.cos(roll) * u0[i] for i in range(3))
    dot = lambda a_, b_: sum(x * y for x, y in zip(a_, b_))

    def vanish(w):
        return [px + f * dot(w, right) / dot(w, d), py + f * -dot(w, up) / dot(w, d)]

    vps = [vanish((1, 0, 0)), vanish((0, 1, 0)), vanish((0, 0, -1))]
    t, err = call("reference_image", op="camera", vanishing=vps, image_size=[W, H], target=[0, 0, 0], distance=50000)
    show("camera from three vanishing points", t)
    cam = camera()
    said_roll = re.search(r"roll ([-0-9.]+)", t)
    check(not err and "three-point perspective" in t and "principal point [830, 470]" in t and said_roll,
          "op=camera three points: three-point perspective, the principal point found, the roll", t)
    # The view looks through the photo's middle; its roll is that ray's (2.3 here: 3 on the principal ray).
    check(said_roll and abs(cam.get("roll", 99) - float(said_roll.group(1))) < 0.06 and not cam.get("twopoint"),
          "the view's camera: roll %.2f as said, not two-point" % cam.get("roll", 99), json.dumps(cam))

    dirn = cam.get("direction", [0, 0, 0])
    at = vanish(dirn)
    check(abs(at[0] - W / 2) < 1 and abs(at[1] - H / 2) < 1, "the view's line of sight goes through the photo's middle (%.1f, %.1f)" % tuple(at))

    # ---- the MCP input log
    lt = log_text()
    check("> " in lt and "| running" in lt and "< ok" in lt, "mcp_input.log in the settings folder: each request and its outcome", lt[-800:])

    # ---- Rotate Copy=Yes twice in a session. Reproduced: the first line leaves Rotate waiting for another angle (Copy=Yes
    # repeats); Escape ends it with the copy selected, so a second Rotate Copy=Yes without selecting again turns the copy
    # (the sum of the angles). Now the end says the copies are selected.
    bx = run("Box 40000,0,0 44000,2000,0 1000")[0]
    call("select", ids=[bx])
    t1, _ = call("run_command", command="Rotate Copy=Yes 40000,0,0 30")
    show("Rotate Copy=Yes 30", t1)
    first = new_ids(t1)
    check("Rotate" in t1 and "waiting" in t1, "Rotate Copy=Yes 30: still waiting for another angle (Copy repeats)", t1)
    t, _ = call("send_input", key="Escape")
    show("Escape", t)
    check("copies are selected now" in t, "Escape: the answer says the copy is selected now", t)
    t2, _ = call("run_command", command="Rotate Copy=Yes 40000,0,0 45")
    second = new_ids(t2)
    call("send_input", key="Escape")
    call("select", ids=[bx])
    t3, _ = call("run_command", command="Rotate Copy=Yes 40000,0,0 45")
    third = new_ids(t3)
    call("send_input", key="Escape")
    sc = scene()

    def heading(i):
        o = sc.get(i, {})
        c = [(o["min"][k] + o["max"][k]) / 2 for k in range(3)] if "min" in o else [0, 0, 0]
        return math.degrees(math.atan2(c[1] - 0, c[0] - 40000))

    print("   copies:", first, second, third, ["%.1f" % heading(i) for i in [bx] + first + second + third])
    check(len(second) == 1 and abs(heading(second[0]) - (heading(bx) + 75)) < 1.0,
          "without selecting again the second Rotate turned the selected copy: at %.1f deg (the box at %.1f): the report's 'sum'" %
          (heading(second[0]) if second else 0, heading(bx)))
    check(len(third) == 1 and abs(heading(third[0]) - (heading(bx) + 45)) < 1.0,
          "the original selected again: its copy at %.1f deg (45 from the box)" % (heading(third[0]) if third else 0))
    lt = log_text()
    check("Rotate <- Esc" in lt and "start Rotate" in lt, "the log shows the starts and the Escape reaching Rotate",
          "\n".join(l for l in lt.splitlines() if "Rotate" in l)[-1200:])

    # ---- BooleanDifference after send_input object picks, on a large SubD converted to NURBS
    big = run("SubDBox XFaces=6 YFaces=6 ZFaces=6 0,40000,0 20000,60000,0 20000")[0]
    call("select", ids=[big])
    conv = run("ToNURBS DeleteInput=Yes")
    body = [i for i in conv if scene().get(i, {}).get("kind") == "Brep"]
    cutter = run("Box 15000,45000,15000 25000,55000,15000 10000")[0]
    call("select", ids=[])
    t, err = call("run_command", command="BooleanDifference")
    t, err = call("send_input", object={"id": body[0] if body else 0})
    print("   pick 1:", t[:200].replace("\n", " "))
    t, err = call("send_input", key="Enter")
    print("   Enter 1:", t[:200].replace("\n", " "))
    t, err = call("send_input", object={"id": cutter})
    print("   pick 2:", t[:200].replace("\n", " "))
    t, err, took = mcall("send_input", {"key": "Enter"})
    show("BooleanDifference's second Enter (%.1f s)" % took, t)
    st, _ = call("get_state")
    done = '"running": ""' in st or "running: (none)" in st or "Command:" in st
    check(done, "BooleanDifference ended with the Enter after the second set (no extra Enter)", st[:400])
    if not done:
        call("send_input", key="Escape")
    lt = log_text()
    check("BooleanDifference <- Enter" in lt, "the log shows the Enter reaching BooleanDifference",
          "\n".join(l for l in lt.splitlines() if "Boolean" in l)[-1200:])
    print("---- the log's last lines\n" + "\n".join("   | " + l for l in lt.splitlines()[-24:]))
finally:
    print("peak memory %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
