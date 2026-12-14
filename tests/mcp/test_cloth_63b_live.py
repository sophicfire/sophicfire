# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 63B (docs/commands/batch63_pattern_cloth.md "63B 布料求解"): the cloth solve through MCP, live in a test instance
of its own (socket /tmp/f63b.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless: cloth op=sim (a few steps: the open seam said with where; to rest: closed, kept, one undo step), op=status,
an unknown op refused, the typed ClothSim kept with Enter. With --shots DIR an instance with a window saves the shaded
pictures (form63b_*.png, framed with ZoomExtents): two pieces sewn and hung, a sheet on a sphere, the WEINKLE reference
case at rest (when the drive is there; read where it is, never copied), a pinned sheet.
    python3 tests/mcp/test_cloth_63b_live.py [app] [scratch folder] [--shots DIR]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

# Card PAUSEAI: clothing and vehicles are paused for AI clients. This test of their own MCP
# paths runs with nothing paused: DNURBS_PAUSED_DOMAINS_FILE, a file with no domains, read by the test instance and its
# bridge (their environment; an AI client cannot set it). tests/mcp/test_paused_ai_live.py tests the pause itself.
_unpaused = os.path.join(tempfile.mkdtemp(prefix="dnunpaused-"), "paused_domains.json")
with open(_unpaused, "w") as _f:
    _f.write('{"domains": []}\n')
os.environ["DNURBS_PAUSED_DOMAINS_FILE"] = _unpaused

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn63b-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f63b.sock"
WEINKLE = os.environ.get("DNURBS_CLOTH_REFERENCE", "")  # the reference project file
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


class Watchdog:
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
                print("WATCHDOG: killing the instance (%.0f MB, call running %s)" % (mb, over), flush=True)
                self.inst.proc.kill()
            time.sleep(0.25)


inst = dog = m = None


def start(sub, headless, tier="Full"):
    global inst, dog, m
    folder = os.path.join(scratch, sub)
    inst = evallib.Instance(app, sock, folder, tier=tier, headless=headless).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, folder)
    return folder


def stop_instance():
    try:
        m.close()
    finally:
        dog.stop_flag = True
        print("   peak memory %.0f MB" % dog.peak, flush=True)
        inst.quit()
        inst.stop()


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def ask(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def newest_id():
    objs = objects()
    return max(o["id"] for o in objs) if objs else 0


def placement_of(name):
    """The 3D placement object of a piece, from op=list."""
    t, _ = call("cloth", op="list")
    for line in t.split("\n"):
        if line.startswith("piece %s (" % name) and "3D placement object" in line:
            return int(line.split("3D placement object ")[1].split(")")[0])
    return 0


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


def shaded(name):
    """The pattern curves and their placements deleted (the cloth meshes stay; the seam marks go with the pieces), zoomed
    to what is left, a shaded Perspective picture (and a rendered one beside it, without the mesh's edges)."""
    call("run_command", command="SelNone")
    call("run_command", command="SelCrv")
    call("run_command", command="Delete")
    call("run_command", command="ZoomExtents")
    evallib.wait_idle(sock, 10)
    r = ask({"cmd": "screenshot", "view": "Perspective", "display": "shaded"})
    check(r.get("ok"), "picture " + name, str(r.get("error")))
    r2 = ask({"cmd": "screenshot", "view": "Perspective", "display": "rendered"})
    save_png(r2.get("png"), name.replace(".png", "_rendered.png"))
    return save_png(r.get("png"), name)


def clear():
    call("run_command", command="SelAll")
    call("run_command", command="Delete")


# ---- headless: op=sim, op=status, the typed command
folder = start("headless", True)
try:
    tools = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    cloth = [t for t in tools if t["name"] == "cloth"]
    ops = cloth[0]["inputSchema"]["properties"]["op"]["enum"] if cloth else []
    check("sim" in ops and "status" in ops, "the cloth tool offers sim and status", ops)
    check("op=sim drapes" in m.instructions, "the instructions say what op=sim does")
    call("cloth", op="add_panel", rect=[200, 300], name="A", at=[0, 0])
    call("cloth", op="add_panel", rect=[200, 300], name="B", at=[300, 0])
    t, e = call("cloth", op="seam", a="A.seg2", b="B.seg4", reversed=True)
    check(not e and "seam1 made" in t, "two pieces sewn", t[:300])
    call("cloth", op="set", params={"meshDensity": 16})
    t, e = call("cloth", op="sim", steps=5, keep=False, floor=False)
    check(not e and "stopped by steps after 5 iterations" in t and "seams not closed: seam1 (gap" in t, "sim 5 steps: the open seam said, with where", t[:900])
    before = len(objects())
    t, e = call("cloth", op="sim", floor=False)
    check(not e and "stopped by rest" in t and "seams: all 1 closed" in t and "kept as meshes" in t, "sim to rest: closed and kept", t[:900])
    print("   " + t.replace("\n", "\n   "), flush=True)
    check(len(objects()) == before + 2, "two result meshes")
    t, e = call("cloth", op="status")
    check(not e and "piece A: cloth result object" in t and "not running" in t, "status: each piece's result", t[:500])
    t, e = call("undo")
    check(len(objects()) == before, "undo takes the sim back", t[:200])
    t, e = call("cloth", op="fold")
    check(e and "Unknown op fold" in t and "bake" in t, "an unknown op names the ops (bake came with 63C)", t[:300])
    # The typed command, kept with Enter (run to rest first).
    t, e = call("run_command", command="ClothSim Floor=No Stiffness=0.7")
    check(not e and "particles" in t, "ClothSim runs (its status in the answer)", t[:500])
    t, e = call("cloth", op="status")
    check("ClothSim is running" in t, "status while it runs: its line", t[:500])
    t, e = call("send_input", key="Enter")
    check(not e and "Cloth kept" in t, "Enter keeps it", t[:500])
    check(len(objects()) == before + 2, "kept: two result meshes")
    t, _ = call("cloth", op="list")
    check("stiffness 0.7" in t, "the run's stiffness written back", t[:900])
finally:
    stop_instance()

# ---- with a window: the pictures
if shots:
    start("window", False, tier="Modeling")
    try:
        # 1. Two pieces sewn, hung from the top corners as one curtain.
        call("cloth", op="add_panel", rect=[200, 300], name="Left", at=[0, 0])
        call("cloth", op="add_panel", rect=[200, 300], name="Right", at=[260, 0])
        call("cloth", op="seam", a="Left.seg2", b="Right.seg4", reversed=True)
        for p in ("Left", "Right"):
            call("cloth", op="set", piece=p, force=-160)
        # Stood up: each placement turned about the x axis (the 2D y goes up), the top edge 400 high.
        for p in ("Left", "Right"):
            pid = placement_of(p)
            call("select", ids=[pid])
            call("run_command", command="Rotate3D 0,0,0 100,0,0 90")
            call("run_command", command="Move 0,0,0 0,0,250")
        call("run_command", command="SelNone")
        for piece, at in (("Left", [-100, 0, 400]), ("Left", [130, 0, 400]), ("Right", [360, 0, 400])):
            call("cloth", op="pin", piece=piece, at=at)
        call("cloth", op="set", params={"meshDensity": 30})
        t, e = call("cloth", op="sim", seconds=60)
        check(not e and "kept as meshes" in t, "window: two pieces sewn and hung", t[:600])
        shaded("form63b_two_sewn.png")
        clear()
        # 2. A sheet on a sphere.
        call("run_command", command="Sphere 0,0,0 100")
        call("cloth", op="add_panel", rect=[360, 360], name="Sheet", at=[0, 0])
        call("cloth", op="set", piece="Sheet", force=-120)
        call("select", ids=[placement_of("Sheet")])
        call("run_command", command="Move 0,0,0 0,0,112")
        call("run_command", command="SelNone")
        call("cloth", op="set", params={"meshDensity": 34})
        t, e = call("cloth", op="sim", floor_height=-200, seconds=80)
        check(not e and "kept as meshes" in t and "sphere" in t, "window: draped on the sphere (its fast path)", t[:600])
        print("   " + t.replace("\n", "\n   "), flush=True)
        shaded("form63b_sphere.png")
        clear()
        # 3. The WEINKLE reference case at rest.
        if os.path.exists(WEINKLE):
            r = ask({"cmd": "run", "text": "-Import \"%s\"" % WEINKLE})
            evallib.wait_idle(sock, 30)
            t, e = call("cloth", op="sim", seconds=80)
            check(not e and "kept as meshes" in t, "window: the WEINKLE reference case", t[:600])
            print("   " + t.replace("\n", "\n   "), flush=True)
            shaded("form63b_weinkle_reference.png")
            clear()
        else:
            print("   (the WEINKLE reference project is not there; its picture skipped)")
        # 4. A pinned sheet: two corners held high, the rest falling to the floor.
        call("cloth", op="add_panel", rect=[300, 300], name="Flag", at=[0, 0])
        call("cloth", op="set", piece="Flag", force=-160)
        call("select", ids=[placement_of("Flag")])
        call("run_command", command="Move 0,0,0 0,0,300")
        call("run_command", command="SelNone")
        call("cloth", op="pin", piece="Flag", at=[-150, 150, 420])
        call("cloth", op="pin", piece="Flag", at=[150, 150, 420])
        call("cloth", op="set", params={"meshDensity": 32})
        t, e = call("cloth", op="sim", seconds=80)
        check(not e and "kept as meshes" in t, "window: a pinned sheet", t[:600])
        shaded("form63b_pinned.png")
    finally:
        stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
