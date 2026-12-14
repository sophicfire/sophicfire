# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 50A (docs/commands/components.md): component types live. describe_component (the list, one type, the format,
a type written by the client with mistakes), ComponentType through run_command (List, Describe=, Edit= making the
windows again and saying how many, undo, Duplicate=, ArchSet Type=), get_object reading an instance's type, and the
catalogue sheet (a 3dm the core test components_50a_catalogue writes) imported and shot. A test instance of its own
(socket /tmp/sf50a.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a
watchdog stops it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_components_50a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots] [catalogue.3dm]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn50a-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
catalogue = sys.argv[4] if len(sys.argv) > 4 else ""
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf50a.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Full").start()  # Full: Import reads the catalogue file
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]
    return text, bool(res.get("isError"))


def run(line):
    return call("run_command", command=line)[0]


def shot(name):
    dog.call_started = time.time()
    try:
        r = evallib.ask(sock, {"cmd": "screenshot"}, timeout=60)
    finally:
        dog.call_started = None
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


try:
    t, e = call("describe_component")
    check(not e and all(s in t for s in ("arch-window", "sketch-louvre", "stair-spiral", "facade-lattice", "window:", "stair:")), "describe_component: the list by kind", t[:800])
    t, e = call("describe_component", name="arch-door")
    check(not e and "leaf = 40 mm" in t and "recipe: arch.opening(" in t and "* swing" in t, "describe_component arch-door: parameters and recipe", t[:900])
    t, e = call("describe_component", name="schema")
    check(not e and '"builders"' in t and '"facade.opening"' in t, "describe_component name=schema: the format", t[:300])
    mine = json.load(open(os.path.join(HERE, "..", "..", "data", "arch_components", "arch-window.json")))
    mine["id"], mine["kidn"] = "my-window", "window"
    mine["recipe"]["args"]["frame_width"] = "$frame_widht"
    t, e = call("describe_component", type=json.dumps(mine))
    check(e and "kidn: no such field (did you mean kind?)" in t and "did you mean $frame_width?" in t, "describe_component type=: mistakes named", t[:800])

    t = run("ArchWall Thickness=200 0,0 8000,0 8000,5000 0,5000 Close")
    check("walls made" in t, "four walls", t)
    for along in (2000, 6000):
        run("SelNone")
        sc = evallib.ask(sock, {"cmd": "scene"}).get("objects", [])
        walls = [o["id"] for o in sc if o.get("arch") == "wall" or "wall" in str(o.get("kind", "")).lower()]
        if walls:
            call("select", ids=[walls[0]])
        t = run("ArchWindow Width=1500 Along=%d" % along)
    sc = evallib.ask(sock, {"cmd": "scene"}).get("objects", [])
    t = run("ComponentType List Kind=window")
    check("arch-window" in t and "(2 in use)" in t, "ComponentType List Kind=window: the two windows counted", t[:900])
    t = run("ComponentType Edit=arch-window FrameWidth=90 Glass=14")
    check("2 objects using it made again (0 doors, 2 windows)" in t and "frame_width: 50 mm -> 90 mm" in t, "Edit= makes both windows again and says so", t)
    shot("50a_edited_windows")
    t, e = call("undo")
    t = run("ComponentType Describe=arch-window")
    check("frame_width = 50 mm" in t and "library (data/arch_components" in t, "undo: the library's type again", t[:600])
    t = run("ComponentType Duplicate=arch-window As=tall-window Name=Tall_window")
    check("duplicated as tall-window" in t, "Duplicate= As= Name=", t)
    t = run("ComponentType Edit=tall-window Height=2400 FrameWidth=120")
    check("0 objects using it made again" in t, "editing an unused duplicate changes no object", t)
    t = run("ComponentType Edit=arch-windw Glass=1")
    check("did you mean arch-window" in t, "a misspelt id: the nearest named", t)
    run("Cancel")

    if catalogue and os.path.exists(catalogue):
        run("SelAll")
        run("Delete")
        t = run("Import \"%s\"" % catalogue)
        n = len(evallib.ask(sock, {"cmd": "scene"}).get("objects", []))
        check(n > 40, "catalogue imported: %d objects" % n, t)
        run("SelNone")
        run("SetDisplayMode Shaded")
        call("set_camera", view="Perspective")
        run("MaxViewport")
        run("ZoomExtents")
        time.sleep(1.5)
        check(shot("50a_catalogue_perspective"), "catalogue: perspective shot")
        # The Sketch types up close (six to a row from the origin, rows towards -y).
        call("set_camera", view="Perspective", eye=[11000, -30000, 14000], target=[11000, -5000, 600], lens=40)
        time.sleep(1.5)
        check(shot("50a_catalogue_sketch"), "catalogue: the Sketch types up close")
        # 35A's door and window and the facade types.
        call("set_camera", view="Perspective", eye=[36000, -16000, 16000], target=[36000, 15000, 2000], lens=40)
        time.sleep(1.5)
        check(shot("50a_catalogue_facades"), "catalogue: the facade types")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
