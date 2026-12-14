# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39K-bug (docs/commands/batch39_plan.md §39K-bug): nine bugs met in the image tasks, each shown on a model made
here, live in a test instance of DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the
user's DNURBS is never touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.
Before the fix (main's build) each case failed as written next to it.

1. push_face on an L with a hole (OCCT stretch): the base's top +1 left the upright 60 high (was 61).
2. plan: Move with a distance 0 waits for input: the plan stops at that call, says the prompt and how to fix it, and the
   calls after it are not run (was: stopped two calls later, at the first call that would cancel it).
3. reference_image op=widths known={"height": 200} on a cylinder seen from above: widths within 3 % of 120, the scale
   between the ends' ellipse middles, said (was 102-103: 14 % small).
4. op=ellipse on the cylinder's bottom (the front half of the rim only): warned, with op=widths / plan dry_run overlay=
   (was: centre far off, a long axis of 1491 px, no warning).
5. select_parts where={"z": 305} on SubD faces whose centres are at 304.875: 4 faces, and the tolerance said (was 0).
6. intent subd op=socket with a box round an arm's end (end and four side faces): only the end face used, the others
   listed as left out; 1 recess mouth (was 5 faces used, 0 openings).
7. the socket's depth (pushed in 80): rim to floor, 50 to 85 (was 15.8).
8. SaveAs /path at Full: saved there, no save window; Save of an untitled model with no path: refused at once with how
   to give the path (was: SaveAs /path refused as an option, Save opened the save window).
9. intent subd op=bridge segments=1/2/3: 12/24/36 faces (it was right); segments="3" now 3 rows (was 2 unsaid), 2.5
   refused.

    python3 tests/mcp/test_batch39k_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import os
import re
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
scratch = tempfile.mkdtemp(prefix="dn39k-")
sock = os.path.join(tempfile.gettempdir(), "dn39k-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail).replace("\n", "\n     ")))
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
        except (subprocess.CalledProcessError, ValueError, AttributeError):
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


# Full: case 8 saves a file (asked each time: allowed here as the user would, through the question window).
inst = evallib.Instance(app, sock, scratch, tier="Full").start()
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


def run(line):
    return call("run_command", command=line)


def ctl(req):
    return evallib.ask(sock, req, timeout=10)


def objects():
    t, _ = call("get_scene")
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def clear():
    call("send_input", key="Escape")
    if objects():
        run("SelAll")
        run("Delete")


def info(oid):
    t, _ = call("get_object", id=oid)
    try:
        return json.loads(t[t.index("{"):])
    except ValueError:
        return {}


def numbers(text):
    i = text.find("numbers: ")
    return json.loads(text[i + 9:].splitlines()[0]) if i >= 0 else {}


def rows(text):
    return [json.loads(line) for line in text.splitlines() if line.startswith("{")]


try:
    # ---- 1. push_face on an L with a hole through its base (not planar: OCCT's stretch was used)
    run("Box 0,0,0 100,40,0 10")
    run("Box 0,0,0 10,40,0 60")
    call("select", ids=[o["id"] for o in objects()])
    run("BooleanUnion")
    L = objects()[0]["id"]
    run("Cylinder 60,20,-5 5 20")
    cyl = [o["id"] for o in objects() if o["id"] != L][0]
    call("select", ids=[L])
    run("BooleanDifference")
    call("send_input", object={"id": cyl})
    call("send_input", key="Enter")
    L = objects()[0]["id"]
    faces = rows(call("list_faces", id=L)[0])
    top = [f["index"] for f in faces if f["type"] == "plane" and abs(f["point"][2] - 10) < 1e-6 and f["normal"][2] > 0.9]
    check(len(top) == 1 and objects()[0]["max"][2] == 60, "1: an L 60 high with a hole in its base (%d base top face)" % len(top))
    t, err = call("push_face", id=L, faces=top, distance=1)
    o = objects()[0]
    check(not err and abs(o["max"][2] - 60) < 1e-6, "1: push_face base top +1: the upright stays 60 high (box max z %.4g; %s)" % (o["max"][2], t.splitlines()[0]), t[:600])
    top2 = [f for f in rows(call("list_faces", id=L)[0]) if f["type"] == "plane" and f["normal"][2] > 0.9]
    check(any(abs(f["point"][2] - 11) < 1e-6 for f in top2), "1: the base's top is at 11 now", [f["point"] for f in top2])
    call("undo")

    # ---- 2. plan: a step left waiting (Move with a distance 0)
    clear()
    calls = [{"tool": "run_command", "command": "Box 0,0,0 10,10,0 10"},
             {"tool": "select", "ids": ["$1"]},
             {"tool": "run_command", "command": "Move 0,0,0 0,0,0"},
             {"tool": "select", "ids": ["$1"]},
             {"tool": "run_command", "command": "Sphere 50,0,0 5"}]
    t, err = call("plan", calls=calls, mode="run")
    head = t.splitlines()[0] if t else ""
    check(err and "call 3 of 5 failed" in head and "Point to move to" in head and "Fix this call" in head and "not run" in head,
          "2: the plan stops at call 3 (Move), with its prompt and how to fix it", head)
    check("call 4:" not in t and "call 5:" not in t, "2: calls 4 and 5 were not run", t[-600:])
    st, _ = call("get_state")
    check(objects() == [] and '"running": ""' in st, "2: nothing kept, no command left waiting")
    t, err = call("plan", calls=calls)
    check("call 3 of 5 fails" in t.splitlines()[0], "2: the preview says the same", t.splitlines()[0])

    # ---- 3 and 4: a cylinder 200 tall, 120 across, seen from above in perspective (far, long lens)
    clear()
    run("Cylinder 0,0,0 60 200")
    run("SelNone")
    call("set_camera", view="Perspective", eye=[0, -5200, 3100], target=[0, 0, 100], lens=400)
    _, _, pngs = raw("screenshot", {"view": "Perspective"})
    pot = os.path.join(scratch, "pot.png")
    with open(pot, "wb") as f:
        f.write(pngs[0])
    clear()
    t, err = call("reference_image", op="widths", view="Perspective", path=pot, known={"height": 200}, fractions=[0.25, 0.5, 0.75])
    ws = [w.get("width", 0) for w in numbers(t).get("widths", [])]
    check(not err and len(ws) == 3 and all(abs(w - 120) <= 0.03 * 120 for w in ws),
          "3: widths with known height 200: %s (true 120, within 3 %%)" % ", ".join("%.1f" % w for w in ws), t[:900])
    check("middles of the end ellipses" in t, "3: the answer says which two points the scale is taken between",
          [line for line in t.splitlines() if line.startswith("Scale")])
    t, err = call("reference_image", op="ellipse", view="Perspective", path=pot, side="bottom", box=[0, 0, 2000, 2000], plane="z=0")
    check("warning: this ellipse is not to be trusted" in t and "op=widths" in t and "dry_run" in t,
          "4: the half rim's ellipse is warned about, with op=widths / dry_run overlay", t[:900])
    e = (numbers(t).get("ellipses") or [{}])[0]
    check("warning" in e, "4: and the warning is in the numbers", json.dumps(e)[:300])

    # ---- 5. SubD faces by position: centres at 304.875, where z 305
    run("SubDBox XFaces=2 YFaces=2 ZFaces=2 -100,-100,0 100,100,0 305")
    sd = objects()[0]["id"]
    call("select_parts", id=sd, kind="vertices", where={"box": {"min": [-1, -1, 300], "max": [1, 1, 310]}})
    run("Move 0,0,0 0,0,-0.5")
    tops = rows(call("list_faces", id=sd, where={"normal": [0, 0, 1]})[0])
    check(len(tops) == 4 and all(abs(f["centre"][2] - 304.875) < 1e-6 for f in tops), "5: four top faces with centres at 304.875")
    t, err = call("select_parts", id=sd, kind="faces", where={"z": 305})
    mt = re.search(r"(\d+) faces met the condition .*within ([0-9.]+) of it", t)
    check(not err and mt and mt.group(1) == "4", "5: where z 305 picks the 4 faces and says the tolerance (%s)" % (mt.group(2) if mt else "?"), t[:500])
    t, err = call("select_parts", id=sd, kind="faces", where={"z": 305, "tol": 0.01})
    check(err and "Nothing was picked" in t, "5: tol=0.01 given: none (as asked)", t[:300])

    # ---- 6 and 7. a socket at an arm's end, picked by a box that also takes the arm's side faces
    clear()
    run("SubDBox XFaces=3 YFaces=3 ZFaces=1 -300,-300,0 300,300,0 200")
    sd = objects()[0]["id"]
    call("select_parts", id=sd, kind="faces", where={"normal": [1, 0, 0], "box": {"min": [299, -101, -1], "max": [301, 101, 201]}})
    run("ExtrudeSubD Mode=Region 300")
    boxed = rows(call("list_faces", id=sd, where={"box": {"min": [440, -400, -10], "max": [610, 400, 210]}})[0])
    end = [f["index"] for f in boxed if f["centre"][0] > 590]
    check(len(boxed) == 5 and len(end) == 1, "6: the box round the arm's end holds 5 faces (its end and 4 sides)")
    t, err = call("intent", op="socket", id=sd, where={"box": {"min": [440, -400, -10], "max": [610, 400, 210]}}, wall=30, depth=80)
    mu = re.search(r"end faces used: ([0-9, ]+)", t)
    used = [int(x) for x in mu.group(1).split(",")] if mu else []
    check(not err and used == end and "left out" in t and "1 socket" in t, "6: only the end face used (%s), the 4 sides listed as left out" % used, t[:900])
    o = info(sd).get("openings", {})
    check(o.get("count") == 1 and o.get("recesses") == 1, "6: one recess mouth", json.dumps(o)[:400])
    depth = (o.get("list") or [{}])[0].get("depth", 0)
    check(50 < depth < 85, "7: pushed in 80: %.4g deep, rim to floor on the smooth surface" % depth, json.dumps(o)[:400])
    check("rim to floor" in t, "7: the answer says the depth is rim to floor", t[:900])

    # ---- 8. saving through MCP: a path, no window
    clear()
    run("Box 0,0,0 10,10,0 10")
    path = os.path.join(scratch, "k39.3dm")
    t, err = run("SaveAs %s" % path)
    pressed = {}
    for _ in range(50):  # the question a file command asks (window mcpAsk): allowed as the user would
        pressed = ctl({"cmd": "press", "window": "mcpAsk", "target": "Yes"})
        if pressed.get("ok"):
            break
        time.sleep(0.2)
    for _ in range(50):
        if os.path.exists(path):
            break
        time.sleep(0.2)
    titles = [w.get("title") for w in ctl({"cmd": "windows", "controls": False}).get("windows", [])]
    check(os.path.exists(path) and "Save As" not in titles, "8: SaveAs /path saved there with no save window (windows %s)" % titles, t[:300])
    t0 = time.time()
    t, err = run("-SaveAs")
    check(err and "save window" in t and time.time() - t0 < 5, "8: SaveAs with no path is refused at once, saying to give the path", t[:300])

    # ---- 9. bridge segments
    clear()
    run("SubDBox XFaces=6 YFaces=2 ZFaces=4 -60,-20,0 60,20,0 80")
    sd = objects()[0]["id"]
    fr = {"normal": [0, -1, 0], "box": {"min": [-41, -21, 19], "max": [41, -19, 61]}}
    to = {"normal": [0, 1, 0], "box": {"min": [-41, 19, 19], "max": [41, 21, 61]}}
    made = {}
    for seg in (1, 2, 3, "3"):
        t, err = call("intent", op="bridge", id=sd, segments=seg, dry_run=True, **{"from": fr, "to": to})
        mb = re.search(r"bridged by (\d+) faces", t)
        made[str(seg) + ("s" if isinstance(seg, str) else "")] = int(mb.group(1)) if mb else -1
    check(made.get("1") == 12 and made.get("2") == 24 and made.get("3") == 36, "9: segments 1, 2, 3: 12, 24, 36 faces (%s)" % made)
    check(made.get("3s") == 36, "9: segments \"3\" (a string): 3 rows too, not 2 unsaid")
    t, err = call("intent", op="bridge", id=sd, segments=2.5, dry_run=True, **{"from": fr, "to": to})
    check(err and "whole number" in t, "9: segments 2.5 refused", t[:300])
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
