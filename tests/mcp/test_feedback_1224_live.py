# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-24 (docs/commands/feedback_0_4_0.md), live, in test instances of their own (own sockets, scratch settings,
scratch Claude Desktop config; the user's Sophicfire is never touched; files only in the scratch folder):

- a window instance: the question before an AI client writes a file has a third answer, "Yes, and new files in this
  folder": after it, new files in that folder (and under it) and the client's own files are written without a question,
  a file that was there before is still asked about, and another folder is asked about; the answers say so;
- screenshot width= / height= draw a viewport at the size asked (a window instance and a headless one), max_width only
  ever makes a picture smaller, and a headless instance draws at max_width;
- a client that gave a progress token gets notifications/progress while a call takes long, with growing numbers;
- QuadRemesh's progress notes say what is being made ("Remeshing: layouts on the input ...");
- render_window's scene option lists all seven built-in scenes;
- a headless instance started with --files reads (Import, dn.readText) only in --files and --read-files;
- an environment scene (Coast) draws the library's textures and lists the guessed materials; Inland is temperate and
  takes a season (skipped where the web view has no WebGPU);
- `--tools compact`: the tools used most are listed, every other one is called through use_tool, the list and the
  instructions are a fraction of the usual ones.

    python3 tests/mcp/test_feedback_1224_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import base64
import json
import math
import os
import re
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnfb1224-")
os.makedirs(scratch, exist_ok=True)
OUT, OTHER, READ = (os.path.join(scratch, d) for d in ("out", "other", "library"))
for d in (OUT, OTHER, READ):
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
os.makedirs(os.path.join(OUT, "sub"))
sockdir = tempfile.mkdtemp(prefix="dnfb-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0
LIMIT_S = 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1200].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def png_size(b64):
    return struct.unpack(">II", base64.b64decode(b64)[16:24])


class Client:
    """An MCP client on a bridge's stdin / stdout that keeps the notifications it is sent."""

    def __init__(self, p):
        self.p, self.n, self.notes = p, 0, []

    def rpc(self, method, params, timeout=LIMIT_S + 10, token=None):
        self.n += 1
        if token is not None:
            params = dict(params, _meta={"progressToken": token})
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params}) + "\n")
        self.p.stdin.flush()
        end = time.time() + timeout
        while time.time() < end:
            if not select.select([self.p.stdout], [], [], max(0.1, end - time.time()))[0]:
                break
            line = self.p.stdout.readline()
            if not line:
                return {"error": {"message": "the bridge ended"}}
            m = json.loads(line)
            if m.get("id") == self.n:
                return m
            self.notes.append(m)
        return {"error": {"message": "no answer in %d s" % timeout}}

    def call(self, tool, token=None, **args):
        r = self.rpc("tools/call", {"name": tool, "arguments": args}, token=token)
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        images = [c["data"] for c in res.get("content", []) if c.get("type") == "image"]
        return text, images


def answered(c, button, tool, **args):
    """Calls a tool and answers the question it asks with `button`, as the user would. (answer, whether a question came)"""
    seen = {}
    stop = threading.Event()

    def answer():
        while not stop.is_set():
            try:
                wins = evallib.ask(sock, {"cmd": "windows"}, timeout=20).get("windows", [])
            except OSError:
                wins = []
            if [w for w in wins if w.get("modal") and w.get("name") == "mcpAsk"]:
                seen["press"] = evallib.ask(sock, {"cmd": "press", "window": "mcpAsk", "target": button}, timeout=20)
                return
            time.sleep(0.15)

    t = threading.Thread(target=answer)
    t.start()
    text, _ = c.call(tool, **args)
    time.sleep(0.4)  # a question that came with the call would be up by now
    stop.set()
    t.join()
    return text, "press" in seen


FOLDER = "Yes, and new files in this folder"

# ---------------------------------------------------------------- a window instance
inst = evallib.Instance(app, sock, scratch, tier="Full").start()
m = evallib.Mcp(app, sock, scratch, client_answers=True)
c = Client(m.p)
c.n = m.n
try:
    c.call("run_command", command="Box 0,0,0 40,30,0 20")
    c.call("run_command", command="Sphere 60,10,10 12")
    a = os.path.join(OUT, "a.3dm")
    t, asked = answered(c, FOLDER, "save_as", path=a)
    check(asked and os.path.exists(a) and "for this session" in t and OUT in t, "save_as answered 'Yes, and new files in this folder': saved, the answer says the folder is allowed", t)
    b = os.path.join(OUT, "b.3dm")
    t, asked = answered(c, "No", "save_as", path=b)
    check(not asked and os.path.exists(b) and "Not asked" in t, "a new file in that folder: saved with no question, said in the answer", t)
    size = os.path.getsize(a)
    c.call("run_command", command="Box 100,0,0 110,10,0 10")
    t, asked = answered(c, "No", "save_as", path=a)
    check(not asked and os.path.getsize(a) != size, "the client's own file of this session written again with no question", t)
    theirs = os.path.join(OUT, "theirs.3dm")
    shutil.copy(b, theirs)
    stamp = os.path.getmtime(theirs)
    t, asked = answered(c, "No", "save_as", path=theirs)
    check(asked and os.path.getmtime(theirs) == stamp, "a file that was there before is still asked about (No: left as it was)", t)
    sub = os.path.join(OUT, "sub", "f.3dm")
    t, asked = answered(c, "No", "save_as", path=sub)
    check(not asked and os.path.exists(sub), "a new file in a subfolder of it: no question", t)
    c.call("select", ids=[1])
    obj = os.path.join(OUT, "c.obj")
    t, asked = answered(c, "No", "run_command", command="Export " + obj)
    for _ in range(40):
        if os.path.exists(obj):
            break
        time.sleep(0.25)
    check(not asked and os.path.exists(obj), "Export of a new file in that folder: no question", t)
    d = os.path.join(OTHER, "d.3dm")
    t, asked = answered(c, "Yes", "save_as", path=d)
    check(asked and os.path.exists(d) and "for this session" not in t, "another folder is asked about (Yes: saved, the folder not allowed)", t)
    e = os.path.join(OTHER, "e.3dm")
    t, asked = answered(c, "No", "save_as", path=e)
    check(asked and not os.path.exists(e), "a second file in that other folder is asked about again (No: not saved)", t)
    hist, _ = c.call("get_history", lines=40)
    check("not asked (the folder is allowed for this session)" in hist and "allowed by the user, and new files in" in hist, "the command history says what was allowed and what was not asked", hist[-900:])

    # screenshots at a size asked
    t, img = c.call("screenshot", view="Perspective")
    w0 = png_size(img[0])[0] if img else 0
    check(img and w0 <= 1400, "screenshot of a viewport, no size asked: at most 1400 wide (%s)" % (png_size(img[0]) if img else None,), t)
    t, img = c.call("screenshot", width=1800)
    check(img and png_size(img[0])[0] == 1800, "screenshot width=1800: 1800 wide (%s)" % (png_size(img[0]) if img else None,), t)
    t, img = c.call("screenshot", width=1600, height=900)
    check(img and png_size(img[0]) == (1600, 900), "screenshot width=1600 height=900: that size", t)
    t, img = c.call("screenshot", **{"from": "SW", "width": 2000, "max_width": 1000})
    check(img and png_size(img[0])[0] == 1000, "width=2000 with max_width=1000: scaled down to 1000", t)
    t, img = c.call("screenshot", width=5000)
    check(not img and "16 to 4096" in t, "width=5000 is refused with the limits", t)

    # progress while a call takes long
    c.notes.clear()
    t0 = time.time()
    t, _ = c.call("run_code", token="tok-1", seconds=20, code="const t = Date.now(); let n = 0; while (Date.now() - t < 11500) n++; return 1;")
    took = time.time() - t0
    notes = [x for x in c.notes if x.get("method") == "notifications/progress"]
    vals = [x["params"]["progress"] for x in notes]
    check(len(notes) >= 2 and all(x["params"].get("progressToken") == "tok-1" for x in notes) and vals == sorted(vals) and len(set(vals)) == len(vals),
          "a call of %.0f s with a progress token: %d progress notes, their numbers growing (%s)" % (took, len(notes), [x["params"].get("message") for x in notes][:3]), t)
    c.notes.clear()
    c.call("run_code", seconds=20, code="const t = Date.now(); let n = 0; while (Date.now() - t < 6500) n++; return 1;")
    check(not [x for x in c.notes if x.get("method") == "notifications/progress"], "the same with no token: no progress notes")

    # 2026-12-24 (quadremesh_speed.md, section 6): QuadRemesh's progress says what is being made, not only "Remeshing"
    ball = os.path.join(OUT, "ball.obj")
    with open(ball, "w") as f:
        nu, nv = 48, 24
        for j in range(1, nv):
            for i in range(nu):
                th, ph = 2 * math.pi * i / nu, math.pi * j / nv
                r = 30 * (1 + 0.12 * math.sin(3 * th) * math.sin(2 * ph))
                f.write("v %.5f %.5f %.5f\n" % (r * math.sin(ph) * math.cos(th), r * math.sin(ph) * math.sin(th), r * math.cos(ph)))
        f.write("v 0 0 30\nv 0 0 -30\n")
        top, bottom = nu * (nv - 1) + 1, nu * (nv - 1) + 2
        for i in range(nu):
            k = (i + 1) % nu
            f.write("f %d %d %d\n" % (top, i + 1, k + 1))
            f.write("f %d %d %d\n" % (bottom, nu * (nv - 2) + k + 1, nu * (nv - 2) + i + 1))
            for j in range(nv - 2):
                p0, p1, p2, p3 = nu * j + i + 1, nu * j + k + 1, nu * (j + 1) + k + 1, nu * (j + 1) + i + 1
                f.write("f %d %d %d\nf %d %d %d\n" % (p0, p3, p2, p0, p2, p1))
    before = set(re.findall(r'"id":\s*(\d+)', c.call("get_scene")[0]))
    t, _ = c.call("run_command", command='-Import "%s"' % ball)
    made = sorted(set(re.findall(r'"id":\s*(\d+)', c.call("get_scene")[0])) - before, key=int)
    check(len(made) == 1, "a mesh ball imported (%s)" % made, t)
    if made:
        c.call("select", ids=[int(made[0])])
        c.notes.clear()
        t, _ = c.call("run_command", token="tok-2", command="QuadRemesh TargetQuadCount=9000 AdaptiveSize=50 DetectHardEdges=No Symmetry=None Output=Mesh "
                                                               "KeepPolygroups=No DensityPaint=No DeleteInput=No Enter")
        said = [x["params"].get("message", "") for x in c.notes if x.get("method") == "notifications/progress"]
        check("Remeshed" in t and [x for x in said if x.startswith("Remeshing: layouts on the input")],
              "QuadRemesh with a progress token: the notes say what is being made (%s)" % said[:2], t)

    tools = c.rpc("tools/list", {})["result"]["tools"]
    rw = [x for x in tools if x["name"] == "render_window"][0]
    check(rw["inputSchema"]["properties"]["scene"]["enum"] == ["Studio", "Daylight", "Waterfront", "Night", "Coast", "Island", "Inland"],
          "render_window scene lists the seven built-in scenes", rw["inputSchema"]["properties"]["scene"])
    check("Coast" in rw["description"] and "Environment scenes" in rw["description"], "render_window's description names the environment scenes and where the guide tells of them")

    # an environment scene: the library's textures, the guesses, the trees' climate (needs WebGPU in the web view)
    c.call("run_command", command="SelNone")
    made = {}
    for name, box in (("Oak floor", "0,20000,0 6000,24000,0 200"), ("Pool mosaic", "7000,20000,0 12000,24000,0 200"), ("glass screen", "0,24000,0 6000,24100,0 3000"),
                      ("perforated metal screen", "7000,24000,0 12000,24100,0 3000"), ("slab", "13000,20000,0 17000,24000,0 200")):
        t, _ = c.call("run_command", command="Box " + box)
        ids = [int(x) for x in t.split("new object ids: [", 1)[1].split("]", 1)[0].replace(",", " ").split()] if "new object ids: [" in t else []
        if ids:
            made[name] = ids[0]
            c.call("name_object", id=ids[0], name=name)
    t, _ = c.call("render_window", op="open", scene="Coast")
    time.sleep(6)
    st = evallib.ask(sock, {"cmd": "render_window", "op": "status"}, 60).get("status", {})
    if st.get("renderer") != "environment" or not (st.get("environment") or {}).get("built"):
        print("skip the environment scene checks: the scene was not built here (no WebGPU in the web view?): %s" % (st.get("sceneError") or t[:200]))
    else:
        t, _ = c.call("render_window", op="materials")
        lines = {n: next((l for l in t.split("\n") if ('("%s" in its name' % n) in l), "") for n in made}
        check('"textures":["colour"]' in lines.get("Oak floor", "") and "wood" in lines["Oak floor"], "an environment scene draws the wood's texture", lines.get("Oak floor") or t[:600])
        check('"textures":["colour"]' in lines.get("Pool mosaic", "") and "glazed tile" in lines["Pool mosaic"], "... and the mosaic's", lines.get("Pool mosaic") or t[:600])
        check('"holes"' in lines.get("perforated metal screen", ""), "... and the holes of perforated metal", lines.get("perforated metal screen") or t[:600])
        check('"glass":true' in lines.get("glass screen", ""), "an object on the black default layer named glass is glass", lines.get("glass screen") or t[:600])
        check("Guessed" in t and "concrete" in t.split("Guessed", 1)[-1], "an environment scene lists the guessed materials too", t[-700:])
        gpu = (st.get("environment") or {}).get("gpu") or {}
        errors = [e.get("text", "") for e in st.get("log", []) if e.get("level") == "error"]
        check(not errors and not st.get("sceneError"), "the scene has no errors", errors[:3])
        check(0 < gpu.get("modelDraws", 0) <= gpu.get("objects", 0), "the model is drawn in %s pieces (%s objects made)" % (gpu.get("modelDraws"), gpu.get("objects")))
        t, _ = c.call("render_window", op="set_scene", scene="Inland")
        time.sleep(6)
        code, _ = c.call("render_window", op="get_scene")
        st = evallib.ask(sock, {"cmd": "render_window", "op": "status"}, 60).get("status", {})
        errors = [e.get("text", "") for e in st.get("log", []) if e.get("level") == "error"]
        check("climate: 'temperate'" in code and "no errors" in t and not errors, "Inland is a temperate site and builds with no errors", (t[:200], errors[:3]))
        t, _ = c.call("render_window", op="set_scene", code=code.split("export const name", 1)[-1].join(["export const name", ""]).replace("season: 'summer'", "season: 'autumn'") if "export const name" in code else code)
        check("no errors" in t, "a season is taken (autumn)", t[:300])
    c.call("render_window", op="close")
finally:
    m.close()
    inst.stop()

# ---------------------------------------------------------------- a headless instance started with --files
open(os.path.join(READ, "note.txt"), "w").write("from the library")
open(os.path.join(OTHER, "note.txt"), "w").write("elsewhere")
hs = os.path.join(sockdir, "h.sock")
settings = os.path.join(scratch, "hsettings")
os.makedirs(os.path.join(settings, "Sophicfire"), exist_ok=True)
open(os.path.join(settings, "Sophicfire", "Sophicfire.ini"), "w").write("[ai]\nmcpPermission=Full\n")
cfg = os.path.join(scratch, "h_claude.json")
open(cfg, "w").write("{}\n")
env = dict(os.environ, DNURBS_SETTINGS_DIR=settings, DNURBS_CLAUDE_DESKTOP_CONFIG=cfg)
env.pop("DNURBS_CONTROL_SOCKET", None)
p = subprocess.Popen([app, "--mcp", "--headless", "--control-socket", hs, "--recovery-dir", os.path.join(scratch, "hrec"), "--files", OUT, "--read-files", READ],
                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, encoding="utf-8", env=env)
h = Client(p)
try:
    h.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "sophicfire-test", "version": "1"}})
    h.call("run_command", command="Box 0,0,0 40,30,0 20")
    t, img = h.call("screenshot")
    check(img and png_size(img[0])[0] == 1400, "headless, no size asked: drawn 1400 wide (%s)" % (png_size(img[0]) if img else None,), t)
    t, img = h.call("screenshot", max_width=1200)
    check(img and png_size(img[0])[0] == 1200, "headless, max_width=1200: drawn 1200 wide", t)
    t, img = h.call("screenshot", width=2400)
    check(img and png_size(img[0])[0] == 2400, "headless, width=2400: 2400 wide", t)
    inside = os.path.join(OUT, "h.3dm")
    t, _ = h.call("save_as", path=inside)
    check(os.path.exists(inside), "headless: save_as inside --files", t)
    shutil.copy(inside, os.path.join(READ, "lib.3dm"))
    shutil.copy(inside, os.path.join(OTHER, "x.3dm"))
    t, _ = h.call("run_command", command="Import " + os.path.join(OTHER, "x.3dm"))
    n, _ = h.call("get_scene")
    check("reads files only from the folders it was started with" in t and "--read-files" in t, "headless with --files: Import of a file outside is refused, naming the folders", t)
    t, _ = h.call("run_command", command="Import " + inside)
    check("new" in t and "error" not in t.lower(), "Import of a file inside --files runs", t)
    t, _ = h.call("run_command", command="Import " + os.path.join(READ, "lib.3dm"))
    check("new" in t and "error" not in t.lower(), "Import from a --read-files folder runs", t)
    t, _ = h.call("save_as", path=os.path.join(READ, "w.3dm"))
    check(not os.path.exists(os.path.join(READ, "w.3dm")), "a --read-files folder is not written to", t)
    t, _ = h.call("run_code", code="return dn.readText(%s)" % json.dumps(os.path.join(OTHER, "note.txt")))
    check("reads files only from the folders" in t, "dn.readText outside is refused the same way", t)
    t, _ = h.call("run_code", code="return dn.readText(%s)" % json.dumps(os.path.join(READ, "note.txt")))
    check("from the library" in t, "dn.readText in a --read-files folder reads", t)
finally:
    try:
        p.stdin.close()
        p.wait(timeout=30)
    except Exception:
        p.kill()

# ---------------------------------------------------------------- the compact tool set
def bridge(extra, name):
    d = os.path.join(scratch, name)
    os.makedirs(os.path.join(d, "settings", "Sophicfire"), exist_ok=True)
    open(os.path.join(d, "settings", "Sophicfire", "Sophicfire.ini"), "w").write("[ai]\nmcpPermission=Full\n")
    open(os.path.join(d, "claude.json"), "w").write("{}\n")
    e = dict(os.environ, DNURBS_SETTINGS_DIR=os.path.join(d, "settings"), DNURBS_CLAUDE_DESKTOP_CONFIG=os.path.join(d, "claude.json"))
    e.pop("DNURBS_CONTROL_SOCKET", None)
    e.pop("DNURBS_MCP_TOOLS", None)
    return subprocess.Popen([app, "--mcp", "--headless", "--control-socket", os.path.join(sockdir, name + ".sock"), "--recovery-dir", os.path.join(d, "rec")] + extra,
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, encoding="utf-8", env=e)


sizes = {}
for name, extra in (("usual", []), ("compact", ["--tools", "compact"])):
    p = bridge(extra, name)
    k = Client(p)
    try:
        init = k.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "sophicfire-test", "version": "1"}})
        tools = k.rpc("tools/list", {})["result"]["tools"]
        sizes[name] = (len(tools), len(json.dumps(tools, ensure_ascii=False, separators=(",", ":"))), len(init["result"]["instructions"]))
        if name == "compact":
            names = [t["name"] for t in tools]
            others = [t for t in tools if t["name"] == "use_tool"][0]["inputSchema"]["properties"]["name"]["enum"]
            check("use_tool" in names and "run_command" in names and "render_window" not in names and "render_window" in others and
                  sizes["usual"][0] == len(names) - 1 + len(others), "the compact set: %d tools listed, %d more through use_tool, none lost" % (len(names), len(others)))
            check(sizes["compact"][1] < 0.4 * sizes["usual"][1] and sizes["compact"][2] < 3000,
                  "the compact list is %d characters (the usual one %d), its instructions %d (the usual %d)" % (sizes["compact"][1], sizes["usual"][1], sizes["compact"][2], sizes["usual"][2]))
            check("use_tool" in init["result"]["instructions"] and "get_guide topic=start" in init["result"]["instructions"], "its instructions say how the other tools are called and where the rest is read")
            k.call("run_command", command="Box 0,0,0 40,30,0 20")
            t, _ = k.call("use_tool", name="get_camera", arguments={})
            check('"direction"' in t, "use_tool name=get_camera answers as get_camera", t)
            t, _ = k.call("use_tool", name="get_camera", arguments={"nonsense": 1})
            check("does not know the argument nonsense" in t, "a call through use_tool is checked as the tool's own call", t)
            t, _ = k.call("use_tool", arguments={})
            check("use_tool takes name=TOOL" in t, "use_tool with no name says what it takes", t)
            t, _ = k.call("describe_tool", name="render_window")
            check("op" in t and "scene" in t, "describe_tool gives a tool that is not listed", t[:300])
    finally:
        try:
            p.stdin.close()
            p.wait(timeout=30)
        except Exception:
            p.kill()

shutil.rmtree(sockdir, ignore_errors=True)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
