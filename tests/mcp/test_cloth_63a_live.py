# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 63A (docs/commands/batch63_pattern_cloth.md "63A"): pattern pieces and seams through MCP, live in a test instance
of its own (socket /tmp/f63a.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless: the cloth tool (add_panel, list, seam one-to-one and one-to-two, the mismatch said, segment split and rename,
set, pin, arrange round a box, an unknown op refused), the typed commands (Pattern, Seam), undo, save_as and the file
opened again. With --shots DIR an instance with a window saves the pictures (form63a_*.png): the pattern view beside
the 3D view, the WEINKLE reference case imported (when the drive is there; read where it is, never copied), the pieces
arranged round an object.
    python3 tests/mcp/test_cloth_63a_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn63a-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f63a.sock"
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


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


# ---- headless: the tool and the commands
folder = start("headless", True)
try:
    tools = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    names = [t["name"] for t in tools]
    check("cloth" in names, "tools/list has cloth", names[-3:])  # 64B's read_music comes after it
    check("Cloth patterns (card 63A)" in m.instructions, "the instructions say how pieces and seams are named")
    t, e = call("cloth", op="add_panel", rect=[200, 300], name="前片")
    check(not e and "piece 前片" in t and "前片.seg1" in t, "add_panel rect: a piece with four segments", t[:400])
    t, e = call("cloth", op="add_panel", rect=[200, 300], name="后片")
    t, e = call("cloth", op="add_panel", rect=[100, 300], name="侧上")
    t, e = call("cloth", op="add_panel", rect=[100, 300], name="侧下")
    t, e = call("cloth", op="add_panel", rect=[120, 250], name="袖")
    t, e = call("cloth", op="seam", a="前片.seg2", b="后片.seg4")
    check(not e and "seam1 made" in t and "MISMATCH" not in t.split("seam seam1")[1].split("\n")[0], "seam one-to-one (300 against 300)", t[:600])
    t, e = call("cloth", op="seam", a="前片.seg3", b=["侧上.seg1", "侧下.seg1"])
    check(not e and "seam2 made" in t and "100 + 100 = 200" in t, "seam one-to-two: the chain's lengths add up", t[:800])
    t, e = call("cloth", op="seam", a="前片.seg4", b="袖.seg2", reversed=True, kind="overlock")
    check(not e and "shown yellow" in t and "MISMATCH" in t and "(reversed)" in t, "a mismatch (300 against 250) said, reversed and kind kept", t[:900])
    t, e = call("cloth", op="seam", a="前片.nothing", b="后片.seg1")
    check(e and "its segments: seg1" in t, "an unknown segment is refused with the ones there are", t[:300])
    t, e = call("cloth", op="segment", piece="后片", segment="seg3", name="领口")
    check(not e and "后片.领口" in t, "a segment renamed", t[:300])
    t, e = call("cloth", op="list")
    lines = t.split("\n")
    check(not e and any("后片.领口" in l for l in lines), "list names the renamed segment", t[:300])
    pid = [o for o in objects() if o.get("name") == "后片"]
    check(len(pid) == 1, "the piece's curve carries its name (Rhino sees the name)")
    t, e = call("cloth", op="set", piece="后片", kind="rigid", shrink=0.9, force=200, color="#ff8800", thickness=1.5, grain=30)
    check(not e and "rigid, shrink 0.9, force 200, color #ff8800, thickness 1.5, grain 30" in t, "set: kind, shrink, force, colour, thickness, grain", t[:600])
    t, e = call("cloth", op="set", piece="后片", shrink=2)
    check(e, "shrink outside 0.6..1.4 refused", t[:200])
    t, e = call("cloth", op="pin", piece="前片", at=[0, 0, 100])
    check(not e and "pin1" in t, "a pin", t[:200])
    t, e = call("cloth", op="set", params={"meshDensity": 30, "stiffness": 0.8})
    check(not e and "meshDensity 30" in t, "the solver's parameters", t[:400])
    t, e = call("cloth", op="fold")
    check(e and "Unknown op fold" in t and "patterns_out" in t, "an unknown op names the ops (bake and patterns_out came with 63C)", t[:300])
    # Arranged round a box.
    call("run_command", command="Box -150,-100,0 150,100,0 600")
    box = newest_id()
    check(any(o["id"] == box and o.get("kind") == "Brep" for o in objects()), "the box to arrange round", objects()[-1:])
    t, e = call("cloth", op="arrange", around=box, gap=60, pieces=["前片", "后片", "侧上", "侧下"])
    check(not e and "前片 front" in t and "侧下 right" in t, "arrange round the box", t[:500])
    check("facing [0, -1, 0]" in t, "the front piece faces out (-y)", t[:900])
    # A split through MCP, then the typed commands.
    t, e = call("cloth", op="segment", piece="袖", split=[0, 0, 0])
    check(not e or "split" in t, "segment split answers", t[:300])
    t, e = call("run_command", command="Seam 侧上.seg3 侧下.seg3 Enter")
    check(not e and "seam4" in t, "Seam typed", t[:300])
    t, e = call("undo")
    t, e = call("cloth", op="list")
    check("seam4" not in t and "seam3" in t, "undo takes the typed seam back", t[:200])
    # Saved and opened again: the pieces and seams are kept.
    before, _ = call("cloth", op="list")
    path = os.path.join(folder, "f63a_live.3dm")
    t, e = call("save_as", path=path)
    check(not e and os.path.exists(path), "save_as", t[:300])
    ask({"cmd": "run", "text": "-Open \"%s\"" % path})
    evallib.wait_idle(sock, 30)
    after, _ = call("cloth", op="list")
    check(after.split("\n")[0] == before.split("\n")[0] and "后片.领口" in after and "seam3" in after, "opened again: the same pieces and seams",
          after[:400])
    r = ask({"cmd": "bench", "frames": 60})
    print("   bench (headless): " + str(r.get("result") or r.get("error")), flush=True)
finally:
    stop_instance()

# ---- with a window: the pictures
if shots:
    start("window", False, tier="Modeling")
    try:
        # 1. Two pieces sewn with a one-to-two seam and a mismatch, the pattern view beside the 3D view.
        for name, wh in [("前片", [200, 300]), ("后片", [200, 300]), ("侧上", [100, 150]), ("侧下", [100, 150])]:
            call("cloth", op="add_panel", rect=wh, name=name)
        call("cloth", op="seam", a="前片.seg2", b="后片.seg4")
        call("cloth", op="seam", a="前片.seg4", b=["侧上.seg2", "侧下.seg2"])
        call("cloth", op="seam", a="后片.seg2", b="侧上.seg4", reversed=True)
        call("run_command", command="Box -150,-100,0 150,100,0 400")
        box = newest_id()
        t, e = call("cloth", op="arrange", around=box, gap=40)
        check(not e, "window: arranged", t[:200])
        call("run_command", command="SelNone")
        t, e = call("run_command", command="PatternView")
        check(not e, "PatternView", t[:200])
        evallib.wait_idle(sock, 10)
        r = ask({"cmd": "screenshot", "window": "main"})
        check(r.get("ok"), "the pattern view beside the 3D view", str(r.get("error")))
        save_png(r.get("png"), "form63a_pattern_view.png")
        r = ask({"cmd": "screenshot", "view": "Perspective", "display": "shaded"})
        save_png(r.get("png"), "form63a_arranged.png")
        call("run_command", command="PatternView")
        # 2. The WEINKLE reference case (read where it is).
        if os.path.exists(WEINKLE):
            call("run_command", command="SelAll")
            call("run_command", command="Delete")
            r = ask({"cmd": "run", "text": "-Import \"%s\"" % WEINKLE})
            evallib.wait_idle(sock, 30)
            t, e = call("cloth", op="list")
            check(t.startswith("6 pattern pieces, 12 seams"), "window: the WEINKLE reference imported", t[:300])
            call("run_command", command="SelNone")
            call("run_command", command="PatternView")
            evallib.wait_idle(sock, 10)
            r = ask({"cmd": "screenshot", "window": "main"})
            save_png(r.get("png"), "form63a_weinkle_reference.png")
            call("run_command", command="PatternView")
        else:
            print("   (the WEINKLE reference project is not there; its picture skipped)")
    finally:
        stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
