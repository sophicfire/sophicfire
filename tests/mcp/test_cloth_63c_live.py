# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 63C (docs/commands/batch63_pattern_cloth.md "63C 结果"): the cloth's results through MCP, live in a test instance of
its own (socket /tmp/f63c.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless: the cloth tool offers bake, stretch and patterns_out; two pieces sewn and draped, op=bake (every seam edge
creased), again as NURBS thickened (in place), undo; op=stretch; op=patterns_out with a DXF written to the scratch folder
and read back; the typed ClothBake and PatternsOut. With --shots DIR an instance with a window saves the pictures
(form63c_*.png): a four-piece lampshade sewn and hung from a smaller top square, set as a SubD with its seams creased,
thickened, its cloth in the stretch map's colours, and its patterns laid out flat with allowance, names and notches.
    python3 tests/mcp/test_cloth_63c_live.py [app] [scratch folder] [--shots DIR]
"""
import base64
import json
import math
import os
import re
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn63c-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f63c.sock"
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


def placement_of(name):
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


def picture(name, view="Perspective", rendered=True):
    call("run_command", command="SelNone")
    call("run_command", command="ZoomExtents All")
    evallib.wait_idle(sock, 10)
    r = ask({"cmd": "screenshot", "view": view, "display": "shaded"})
    check(r.get("ok"), "picture " + name, str(r.get("error")))
    if rendered:
        r2 = ask({"cmd": "screenshot", "view": view, "display": "rendered"})
        save_png(r2.get("png"), name.replace(".png", "_rendered.png"))
    return save_png(r.get("png"), name)


def only(ids):
    """Everything hidden but these objects."""
    call("run_command", command="Show")
    keep = set(ids)
    others = [o["id"] for o in objects() if o["id"] not in keep]
    call("run_command", command="SelNone")
    if others:
        call("select", ids=others)
        call("run_command", command="Hide")


def ids_named(part):
    return [o["id"] for o in objects() if part in (o.get("name") or "")]


# ---- headless: the ops, the typed commands
folder = start("headless", True)
try:
    tools = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    cloth = [t for t in tools if t["name"] == "cloth"]
    ops = cloth[0]["inputSchema"]["properties"]["op"]["enum"] if cloth else []
    check(all(o in ops for o in ("bake", "stretch", "patterns_out")), "the cloth tool offers bake, stretch and patterns_out", ops)
    check("op=bake sets the shape" in m.instructions, "the instructions say what op=bake does")
    call("cloth", op="add_panel", rect=[200, 300], name="A", at=[0, 0])
    call("cloth", op="add_panel", rect=[200, 300], name="B", at=[300, 0])
    call("cloth", op="seam", a="A.seg2", b="B.seg4", reversed=True)
    call("cloth", op="set", params={"meshDensity": 16})
    t, e = call("cloth", op="sim", floor=False)
    check(not e and "kept as meshes" in t, "draped", t[:300])
    before = len(objects())
    t, e = call("cloth", op="bake")
    print("   " + t.replace("\n", "\n   "), flush=True)
    check(not e and "SubD made" in t and "linked to pieces A, B and seams seam1" in t, "bake: a SubD linked to its pieces and seam", t[:600])
    mt = re.search(r"(\d+) of (\d+) seam edges creased", t)
    check(mt and mt.group(1) == mt.group(2) and int(mt.group(1)) > 0, "bake: every seam edge creased", t[:300])
    check(len(objects()) == before + 1, "one object more")
    t, e = call("cloth", op="bake", output="nurbs", thickness=True)
    check(not e and "made again in place" in t and "NURBS faces" in t and "0.5 thick" in t, "bake again: NURBS, thickened, in place", t[:500])
    check(len(objects()) == before + 1, "still one object")
    call("undo")
    t, e = call("cloth", op="stretch", on=True)
    check(not e and "Stretch map on 2 cloth results" in t, "stretch map on", t[:300])
    dxf = os.path.join(folder, "f63c_patterns.dxf")
    t, e = call("cloth", op="patterns_out", allowance=8, path=dxf)
    print("   " + t.replace("\n", "\n   "), flush=True)
    check(not e and "2 pattern pieces from the cloth, 1 seam" in t and "read back: 4 polylines" in t and "2 lines" in t, "patterns out with DXF read back", t[:800])
    check(os.path.exists(dxf), "the DXF is in the scratch folder", dxf)
    call("undo")
    # The typed commands.
    t, e = call("run_command", command="ClothBake Thickness=No Output=SubD")
    t2, e2 = call("send_input", key="Enter")
    check(not e2 and "SubD made" in t2, "ClothBake typed, Enter", t2[:300])
    t, e = call("run_command", command="PatternsOut Allowance=12")
    t2, e2 = call("send_input", key="Enter")
    check(not e2 and "seam allowance 12" in t2, "PatternsOut typed, Enter", t2[:300])
finally:
    stop_instance()

# ---- with a window: the pictures
if shots:
    start("window", False, tier="Modeling")
    try:
        # A lampshade of four panels 150 x 150, standing round a square (75 from the middle), their sides sewn, hung from a
        # smaller top square (corners 45 from the middle) so the tops gather.
        names = ["Front", "Right", "Back", "Left"]
        for i, n in enumerate(names):
            call("cloth", op="add_panel", rect=[150, 150], name=n, at=[220 * i, 0])
            call("cloth", op="set", piece=n, force=-90, thickness=1.5)
            pid = placement_of(n)
            call("select", ids=[pid])
            call("run_command", command="Move %g,0,0 0,0,0" % (220 * i))
            call("run_command", command="Rotate3D 0,0,0 100,0,0 90")
            call("run_command", command="Move 0,0,0 0,-75,200")
            if i:
                call("run_command", command="Rotate3D 0,0,0 0,0,100 %d" % (90 * i))
            call("run_command", command="SelNone")
        for i, n in enumerate(names):
            nxt = names[(i + 1) % 4]
            t, e = call("cloth", op="seam", a=n + ".seg2", b=nxt + ".seg4", reversed=True)
            check(not e, "seam %s-%s" % (n, nxt), t[:200])
        for i, n in enumerate(names):
            a = math.radians(90 * i)
            for sx in (-45, 45):
                x, y = sx, -45
                call("cloth", op="pin", piece=n, at=[round(x * math.cos(a) - y * math.sin(a), 6), round(x * math.sin(a) + y * math.cos(a), 6), 275])
        call("cloth", op="set", params={"meshDensity": 24})
        t, e = call("cloth", op="sim", seconds=70)
        print("   " + t.replace("\n", "\n   "), flush=True)
        check(not e and "kept as meshes" in t, "window: the lampshade draped", t[:600])
        t, e = call("cloth", op="bake")
        print("   " + t.replace("\n", "\n   "), flush=True)
        check(not e and "SubD made" in t, "window: the lampshade set as a SubD", t[:600])
        bake = [o["id"] for o in objects() if o.get("name") == "布料 定形"]
        # A copy of the SubD kept for its picture (the bake itself is made again thickened below).
        call("select", ids=bake)
        call("run_command", command="Copy InPlace=Yes")
        call("run_command", command="SelNone")
        subd_copy = [o["id"] for o in objects() if o.get("name") == "布料 定形" and o["id"] not in bake]
        check(len(subd_copy) == 1, "window: the SubD copied for its picture", subd_copy)
        t, e = call("cloth", op="bake", thickness=True)
        check(not e and "1.5 thick" in t and "made again in place" in t, "window: thickened", t[:400])
        results = [i for i in ids_named(" 布料") if i not in bake and i not in subd_copy]
        for o in objects():
            if o["id"] in results:
                print("   %s: min %s max %s" % (o.get("name"), o.get("min"), o.get("max")), flush=True)
        t, e = call("cloth", op="stretch", on=True)
        print("   " + t, flush=True)
        check(not e and "Stretch map on 4" in t, "window: the stretch map", t[:300])
        t, e = call("cloth", op="patterns_out", allowance=8)
        print("   " + t.replace("\n", "\n   "), flush=True)
        check(not e and "4 pattern pieces" in t and "8 notches" in t, "window: the lampshade's patterns", t[:600])
        laid = [o["id"] for o in objects() if o.get("layer") == "裁片"]
        # The pieces (and their placements) taken away for the pictures: their marks are drawn in every view.
        pattern = [o["id"] for o in objects() if o.get("layer") in ("版片", "版片摆放")]
        call("select", ids=pattern)
        call("run_command", command="Delete")
        only(subd_copy)
        picture("form63c_bake_creases.png")
        only(bake)
        picture("form63c_thick.png")
        only(results)
        picture("form63c_stretch_map.png", rendered=False)
        only(laid)
        picture("form63c_patterns.png", view="Top", rendered=False)
    finally:
        stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
