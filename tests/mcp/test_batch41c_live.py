# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 41C (docs/commands/diagram.md, section 9): the storyboard to step diagrams and MCP's diagram tool, live in a test
instance of Sophicfire of its own (own socket, scratch settings, scratch Claude Desktop config; the user's app is never
touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

A. one sentence to six diagrams: diagram op=sequence with the grammar's sentence; each step built on the model through
   MCP (run_code, diagram op=roles), diagram op=step_done after each; diagram source=storyboard answers six tiles, the
   picture, and every check passes; what each tile shows comes from comparing with the step before (the extruded mass
   red, the carved courtyard red dashes with the box before as black dashes, the programme colours in the last tile);
   export= writes the SVG and the PNG.
B. the checks catch three wrong sheets: red left on an object the step did not change, a person floating, a mass
   changed without the step before drawn.

    python3 tests/mcp/test_batch41c_live.py [app] [--out DIR] [--socket /tmp/sf41c.sock]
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

args = list(sys.argv[1:])
out_dir = None
sock = "/tmp/sf41c.sock"
if "--out" in args:
    i = args.index("--out")
    out_dir = args[i + 1]
    del args[i:i + 2]
if "--socket" in args:
    i = args.index("--socket")
    sock = args[i + 1]
    del args[i:i + 2]
app = args[0] if args else evallib.default_app()
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started, self.stop_flag = inst, 0.0, "", None, False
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
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


# The grammar's example in its schematic units (a floor about 10 of them = 3.5 m), built here in millimetres: a grammar
# point (x, y, z) is the model point (350 x, -350 y, 350 z) (north is +y).
JS_HEAD = """
const U = 350;
const P = (x, y, z) => [U * x, -U * y, U * z];
const B = (x, y, z, w, d, h) => dn.box([U * x, -U * (y + d), U * z], [U * (x + w), -U * y, U * (z + h)]);
const named = (o, n) => { dn.name(o, n); return o; };
const mass = () => dn.find('mass');
"""
CTX = [[-50, -40, 34, 24, 14], [-8, -44, 44, 22, 20], [44, -40, 40, 22, 10], [96, -30, 26, 34, 18], [98, 12, 28, 36, 24],
       [96, 56, 26, 26, 10], [-52, -8, 26, 28, 10], [-52, 28, 26, 34, 18], [-48, 76, 50, 18, 8], [14, 82, 36, 18, 12], [62, 80, 28, 18, 6]]
W, D, H = 80, 70, 48
STEPS = [
    {"title": "SITE  场地", "caption": "周边为既有街区；地块朝南临街"},
    {"title": "EXTRUDE  挤出", "caption": "按容积率上限挤满地块"},
    {"title": "CARVE  挖庭院", "caption": "中心挖空，每户获得内院采光"},
    {"title": "PRESS  压低南翼", "caption": "南翼降至两层，阳光进入庭院"},
    {"title": "CUT  切开入口", "caption": "南翼东端切开，街道直通庭院"},
    {"title": "PROGRAM  程序", "caption": "功能分色"},
]
# What the AI does for each step: code, then roles by object name.
BUILD = [
    ("for (const c of %s) named(B(c[0], c[1], 0, c[2], c[3], c[4]), 'ctx');\n"
     "named(dn.polyline([P(0,0,0), P(%d,0,0), P(%d,%d,0), P(0,%d,0)], {closed: true}), 'lotline');\n"
     "const r = dn.polyline([P(0,0,0.3), P(%d,0,0.3), P(%d,%d,0.3), P(0,%d,0.3)], {closed: true});\n"
     "named(dn.planarSurface(r), 'lotsrf'); dn.remove(r);\n"
     "named(dn.points([P(58,-18,0)]), 'north');\n"
     "named(dn.points([P(34,76,0)]), 'label');\n" % (json.dumps(CTX), W, W, D, D, W, W, D, D),
     [("ctx", {"role": "context"}), ("lotline", {"role": "lot"}), ("lotsrf", {"outline": "dashed"}), ("north", {"role": "north"}),
      ("label", {"role": "label", "text": "28 m"})]),
    ("named(B(0, 0, 0, %d, %d, %d), 'mass');\n"
     "named(dn.line(P(40,35,%d), P(40,35,%d)), 'up');\n"
     "for (const c of [[0,0],[%d,0],[%d,%d],[0,%d]]) named(dn.line(P(c[0],c[1],%d), P(c[0],c[1],%d)), 'push');\n"
     % (W, D, H, H + 5, H + 36, W, W, D, D, H + 1, H + 15),
     [("lotsrf", {"role": "hidden"}), ("up", {"role": "arrow"}), ("push", {"role": "arrow_red"})]),
    ("const cut = B(20, 20, -1, 40, 30, %d);\n"
     "named(dn.difference(mass(), cut), 'mass');\n"
     "named(dn.planarSurface(dn.polyline([P(20,20,0.4), P(60,20,0.4), P(60,50,0.4), P(20,50,0.4)], {closed: true})), 'court');\n"
     "named(dn.line(P(66,30,%d), P(66,30,%d)), 'down');\n" % (H + 2, H + 54, H + 22),
     [("down", {"role": "arrow"})]),
    ("named(dn.difference(mass(), B(20, 50, 20, 40, 21, %d)), 'mass');\n"
     "named(dn.line(P(40,60,%d), P(40,60,24)), 'press');\n"
     "named(dn.points([P(-69,129,60)]), 'sun');\n"
     "named(dn.polyline([P(-69,129,60), P(20,50,20), P(20,20,0), P(60,20,0), P(60,50,20)], {closed: true}), 'light');\n" % (H, H + 32),
     [("court", {"role": "sun"}), ("press", {"role": "arrow"}), ("sun", {"role": "sun_icon", "text": "S"}), ("light", {"role": "sun_light"})]),
    ("named(dn.difference(mass(), B(44, 49, -1, 17, 22, 22)), 'mass');\n"
     "named(dn.line(P(52,100,0.3), P(52,72,0.3)), 'enter');\n"
     "named(dn.points([P(52,92,0), P(50,32,0)]), 'people');\n",
     [("court", {"role": "none"}), ("enter", {"role": "arrow_red"}), ("people", {"role": "person"})]),
    ("const m = mass();\n"
     "const pub = dn.intersection(dn.copy(m, [0, 0, 0]), B(20.5, 49.5, -1, 24.5, 22, 22));\n"
     "const rest = dn.difference(m, B(20.5, 49.5, -1, 24.5, 22, 22));\n"
     "const com = dn.intersection(dn.copy(rest, [0, 0, 0]), B(-1, -1, -1, %d, %d, 9));\n"
     "const res = dn.difference(rest, B(-1, -1, -1, %d, %d, 9));\n"
     "named(pub, 'pub'); named(com, 'com'); named(res, 'res');\n"
     "named(dn.points([P(30,30,0), P(48,26,0), P(-20,92,0), P(100,94,0)]), 'trees');\n"
     "named(dn.points([P(52,88,0), P(70,94,0), P(30,36,0)]), 'walkers');\n" % (W + 2, D + 2, W + 2, D + 2),
     [("people", {"role": "hidden"}), ("court", {"role": "landscape"}), ("pub", {"role": "program:pub"}), ("com", {"role": "program:com"}),
      ("res", {"role": "program:res"}), ("trees", {"role": "tree"}), ("walkers", {"role": "person"})]),
]


def ids_named(inst_sock, name):
    sc = evallib.ask(inst_sock, {"cmd": "scene"})
    return [o["id"] for o in sc.get("objects", []) if o.get("name") == name]


def draw(m, args):
    """diagram op=draw: the text and the picture's bytes."""
    r = m.rpc("tools/call", {"name": "diagram", "arguments": args})
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    png = [base64.b64decode(c["data"]) for c in res.get("content", []) if c.get("type") == "image"]
    return text, (png[0] if png else b""), bool(res.get("isError")) or "error" in r


scratch = tempfile.mkdtemp(prefix="sf41c_")
out_dir = out_dir or os.path.join(scratch, "out")
os.makedirs(out_dir, exist_ok=True)
inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, a=None):
    dog.call_started = time.time()
    try:
        return m.call(tool, a or {})
    finally:
        dog.call_started = None


try:
    # ---------------------------------------------------------------- A
    sentence = "六步：场地 / 挤出 / 挖庭院 / 压低南翼争取日照 / 切开入口 / 程序上色"
    t, err = call("diagram", {"op": "sequence", "sentence": sentence, "steps": STEPS, "show": False})
    check(not err and "6 steps" in t and "step_done" in t, "sequence: six storyboard frames from one sentence", t)
    t, err = call("storyboard", {"op": "get"})
    check(not err and "6 frames" in t and "building" in t, "the storyboard holds the six steps, ready to build", t)
    for i, (code, roles) in enumerate(BUILD):
        t, err = call("run_code", {"code": JS_HEAD + code})
        check(not err, "step %d built with run_code" % (i + 1), t)
        for name, role in roles:
            ids = ids_named(sock, name)
            if not ids:
                check(False, "step %d: objects named %s" % (i + 1, name))
                continue
            t, err = call("diagram", dict({"op": "roles", "ids": ids}, **role))
            check(not err, "step %d: %s -> %s" % (i + 1, name, role), t)
        t, err = call("diagram", {"op": "step_done", "frame": i})
        check(not err and ("frame index %d kept" % i) in t, "step %d done: %s" % (i + 1, t.split("drawn as:")[-1].strip()), t)  # card 42D: frames from 0 in every answer
    t0 = time.time()
    text, png, err = draw(m, {"source": "storyboard", "export": os.path.join(out_dir, "six_from_sentence.svg")})
    took = time.time() - t0
    print("     draw took %.1f s" % took)
    print("     " + text.replace("\n", "\n     "))
    check(not err and "6 tile(s), 930 x 600" in text, "draw source=storyboard: six tiles, 930 x 600", text)
    check("checks: all good" in text, "every check passes", text)
    lines = text.split("\n")
    tile = {int(l[:2]): l for l in lines if l[:2].isdigit()}
    check("operated" in tile.get(1, "") and "context" in tile.get(1, ""), "01 SITE: the lot is this step's (red), the blocks around are context", tile.get(1))
    check("1 operated" in tile.get(2, "") and "arrow" in tile.get(2, ""), "02 EXTRUDE: the mass red, the arrows", tile.get(2))
    check("previous" in tile.get(3, "") and "removed" in tile.get(3, "") and "operated" in tile.get(3, ""),
          "03 CARVE: the box before black dashed, the courtyard red dashed (the courtyard floor red)", tile.get(3))
    check("previous" in tile.get(4, "") and "removed" in tile.get(4, "") and "sun_icon" in tile.get(4, ""), "04 PRESS: removed top, the step before, the sun", tile.get(4))
    check("removed" in tile.get(5, "") and "person" in tile.get(5, ""), "05 CUT: the entrance cut red dashed, people", tile.get(5))
    check("program:res" in tile.get(6, "") and "program:com" in tile.get(6, "") and "program:pub" in tile.get(6, "") and "tree" in tile.get(6, "")
          and "operated" not in tile.get(6, ""), "06 PROGRAM: housing, shops, public; trees; nothing red", tile.get(6))
    check(png[:8] == b"\x89PNG\r\n\x1a\n" and len(png) > 20000, "the answer carries the picture (%d bytes)" % len(png))
    if png:
        with open(os.path.join(out_dir, "six_from_sentence.png"), "wb") as f:
            f.write(png)
    svg = os.path.join(out_dir, "six_from_sentence.svg")
    check(os.path.exists(svg) and "<svg" in open(svg, encoding="utf-8").read(400), "export wrote the SVG")
    text2, _, err = draw(m, {"source": "storyboard", "image": False, "export": os.path.join(out_dir, "six_from_sentence_2x.png")})
    check(not err and os.path.exists(os.path.join(out_dir, "six_from_sentence_2x.png")), "export wrote the 2x PNG")
    text3, _, err = draw(m, {"source": "storyboard", "frames": [2], "titles": ["CARVE  挖出庭院"], "image": False})
    check(not err and "1 tile(s)" in text3 and "CARVE  挖出庭院" in text3, "one frame alone, its title changed here", text3)
    t, err = call("diagram", {"op": "draw", "source": "model", "view": "plan", "image": False})
    check(not err and "1 tile(s)" in t, "the model as it is, in plan", t)

    # ---------------------------------------------------------------- B: the checks catch wrong sheets
    res = ids_named(sock, "res")
    ctx = ids_named(sock, "ctx")
    # 1. red left on an object this step did not change
    text, _, err = draw(m, {"source": "groups", "image": False, "groups": [
        {"ids": res + ctx, "title": "ONE  一", "caption": "红", "roles": {str(res[0]): "operated"}},
        {"ids": res + ctx, "title": "TWO  二", "caption": "还是红", "roles": {str(res[0]): "operated"}}]})
    check("red stays on an object this step did not change" in text, "wrong 1: red left on an unchanged object is caught", text)
    # 2. a person floating above the ground
    t, err = call("run_code", {"code": JS_HEAD + "named(dn.points([P(-30, 110, 12)]), 'floater');"})
    floater = ids_named(sock, "floater")
    call("diagram", {"op": "roles", "ids": floater, "role": "person"})
    text, _, err = draw(m, {"source": "groups", "image": False, "groups": [{"ids": res + ctx + floater, "title": "FLOAT  悬空", "caption": "人悬空"}]})
    check("person floats" in text, "wrong 2: a floating person is caught", text)
    # 3. a tile that changes the mass (said so: changed) drawn without the step before; with it, it passes
    groups = [{"ids": res + ctx, "title": "A  前", "caption": "前"}, {"ids": res + ctx, "title": "B  后", "caption": "后", "changed": True}]
    text, _, err = draw(m, {"source": "groups", "image": False, "groups": groups})
    check("neither the step before" in text, "wrong 3: a changed mass without the step before is caught", text)
    # with the step before drawn (here the housing mass as black dashes over the shops and the public wing) it passes
    groups[1]["ids"] = res + ctx + ids_named(sock, "pub") + ids_named(sock, "com")
    groups[1]["roles"] = {str(res[0]): "previous"}
    text, _, err = draw(m, {"source": "groups", "image": False, "groups": groups})
    check("neither the step before" not in text, "with the step before drawn it passes", text)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
print("out: " + out_dir)
print("FAILED %d" % failed if failed else "PASS")
sys.exit(1 if failed else 0)
