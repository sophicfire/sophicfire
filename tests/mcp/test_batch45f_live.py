# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): the one-click recipes through MCP, live in a test
instance of its own (socket /tmp/sf45f.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched); a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

- describe_node gives each recipe kind's guide; describe_command ScatterBrush its guide;
- every recipe example opens with op=example and computes without problems; a perspective screenshot of each;
- ScatterBrush: a site painted with a few dabs, then trees and people scattered by it; a screenshot;
- ExplodedAssembly: a small table lamp of several parts (one of them two pieces in one object) drawn exploded to a PNG.

    python3 tests/mcp/test_batch45f_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn45f-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
ONLY = os.environ.get("ONLY", "")
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf45f.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
KINDS = ["tile.wfc", "terrain.preset", "recipe.canopy", "recipe.pillow", "recipe.kinetic", "sdf.curve", "sdf.from_mesh"]
# example: (eye, target) in metres
EXAMPLES = {
    "recipe_terrain_presets": ([520, -260, 330], [170, 170, 0]),
    "recipe_tensile_canopy": ([44, -50, 28], [13, 1, 3]),
    "recipe_inflatable_pavilion": ([30, -34, 18], [0, 0, 2.5]),
    "recipe_kinetic_facade": ([30, -32, 13], [6.5, 0, 5.4]),
    "recipe_sdf_curve_mesh": ([26, -30, 22], [0, 0, 3.5]),
    "recipe_tiles_facade": ([46, -50, 13], [15, 0, 10]),
    "recipe_tiles_paving": ([30, -22, 22], [13, 8.5, 0]),
}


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


inst = evallib.Instance(app, sock, scratch, tier="Full").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call_raw(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    return r.get("result", {})


def call(tool, **args):
    res = call_raw(tool, **args)
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(res)


def shot(name, view=None):
    req = {"cmd": "screenshot"}
    if view:
        req["view"] = view
    r = evallib.ask(sock, req, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def new_ids(text):
    mm = re.search(r"new object ids: \[\s*([\d ,]*)\]", text)
    return [int(x) for x in re.findall(r"\d+", mm.group(1))] if mm else []


try:
    units = call("get_state")
    mm_model = "millimet" in units.lower()
    scale = 1000.0 if mm_model else 1.0
    print("     units:", "mm" if mm_model else "m (or other)")
    if not ONLY:
        for k in KINDS:
            t = call("describe_node", kind=k)
            check("example" in t.lower() and not t.startswith("error"), "describe_node " + k, t[:400])
        t = call("describe_command", name="ScatterBrush")
        check("ScatterBrush" in t and "density" in t, "describe_command ScatterBrush", t[:400])

    for key, (eye, target) in EXAMPLES.items():
        if ONLY and ONLY not in key:
            continue
        t = call("nodes", op="example", name=key)
        check(not t.startswith("error"), "example %s opens" % key, t[:400])
        time.sleep(1.5)
        pr = call("nodes", op="problems")
        check("level\":\"error" not in pr and "level\":\"warning" not in pr, "example %s: no problems" % key, pr[:600])
        call("set_camera", view="Perspective", eye=eye, target=target, lens=50)  # the examples are in plain numbers
        time.sleep(1.0)
        check(shot("shot_" + key, "Perspective"), "screenshot of %s" % key)
        if key == "recipe_tiles_facade":
            print("     ", call("nodes", op="data", id="report", port="Data")[:300].replace("\n", " "))
    call("nodes", op="close")

    if not ONLY or ONLY == "scatter":
        # ---- ScatterBrush on a 60 x 40 m site
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        t = call("run_command", command="MeshPlane XFaces=60 YFaces=40 0,0,0 %g,%g,0" % (60 * scale, 40 * scale))
        site = new_ids(t)
        check(len(site) == 1, "site mesh", t[:300])
        call("select", ids=site)
        t = call("run_command", command="ScatterBrush Size=%g Strength=0.9 Seed=2" % (7 * scale))
        for x, y in [(12, 30), (18, 27), (24, 25), (30, 24), (36, 22), (42, 18), (47, 13), (40, 9), (33, 8), (14, 12), (17, 9)]:
            t = call("send_input", text="%g,%g,0" % (x * scale, y * scale))
        t = call("send_input", key="Enter")
        print("     ", t[:300].replace("\n", " "))
        mm = re.search(r"(\d+) trees and (\d+) people", t)
        check(mm is not None and int(mm.group(1)) > 5 and int(mm.group(2)) > 5, "trees and people scattered", t[:300])
        call("run_command", command="SelNone")
        call("set_camera", view="Perspective", eye=[70 * scale, -38 * scale, 40 * scale], target=[30 * scale, 19 * scale, 0], lens=50)
        time.sleep(1.0)
        check(shot("shot_scatter_brush", "Perspective"), "screenshot of the scattered site")

    if not ONLY or ONLY == "exploded":
        # ---- ExplodedAssembly: a table lamp
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        s = scale / 1000.0  # millimetres of the lamp in the model's units
        parts = []
        for cmd, name in [
            ("Cylinder %g,0,0 %g %g" % (0, 90 * s, 18 * s), "Base"),
            ("Cylinder 0,0,%g %g %g" % (18 * s, 8 * s, 300 * s), "Stem"),
            ("Sphere 0,0,%g %g" % (330 * s, 22 * s), "Joint"),
            ("Cone 0,0,%g %g %g" % (350 * s, 130 * s, 170 * s), "Shade"),
        ]:
            t = call("run_command", command=cmd)
            if "waiting for input" in t:
                t = call("send_input", key="Enter")
            ids = new_ids(t)
            check(len(ids) == 1, "lamp part %s" % name, t[:300])
            if ids:
                call("name_object", id=ids[0], name=name)
                parts += ids
        call("select", ids=parts)
        path = os.path.join(shots, "exploded_lamp.png")
        t = call("run_command", command="ExplodedAssembly Export=%s" % path)
        print("     ", t[:300].replace("\n", " "))
        check(os.path.exists(path), "exploded assembly drawn", t[:300])
        svg = os.path.join(shots, "exploded_lamp.svg")
        call("select", ids=parts)
        call("run_command", command="ExplodedAssembly Export=%s" % svg)
        call("run_command", command="SelNone")
        call("set_camera", view="Perspective", eye=[900 * s, -1100 * s, 800 * s], target=[0, 0, 250 * s], lens=50)
        time.sleep(1.0)
        shot("shot_lamp_model", "Perspective")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
