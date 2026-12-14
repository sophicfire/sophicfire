# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 71A (docs/commands/batch71_blender_unreal.md "71A"): the export tool and ExportGltf / ExportUsd through MCP, live in a
test instance of its own (socket /tmp/f71a.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s. Every file is written inside the
scratch folder.
Headless, Modeling permission: the export tool is listed and refused (it needs Full).
Headless, Full (the scratch folder given with --files): a box, a cylinder, a SubD, a mesh, a line, a block with 3
instances and a cloner of 4; export op=gltf (.glb), op=usd (.usda, .usdz, curves=true, subd=mesh); the answer's objects,
triangles and bytes against the files; read back matches; an empty selection and a bad ending are refused; a path outside
the --files folder is refused (nobody to ask); ExportGltf typed through run_command.
With --shots DIR: a window instance, the same scene pictured (form71a_scene.png).
    python3 tests/mcp/test_export_71a_live.py [app] [scratch folder] [--shots DIR]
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

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn71a-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f71a.sock"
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


def start(sub, tier, headless):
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
        if inst.headless:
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


def newest():
    return max(o["id"] for o in ask({"cmd": "scene"}).get("objects", []))


def run(line):
    t, err = call("run_command", command=line)
    if err:
        print("   run_command %s: %s" % (line, t[:300]))
    if ask({"cmd": "state"}).get("running"):  # a command still asking (Copy's next point): finished with Enter
        call("send_input", key="Enter")
    return t


def build_scene():
    run("Box 0,0,0 1000,2000,3000")
    run("Cylinder 5000,0,0 500 2000")
    run("SubDBox XFaces=2 YFaces=2 ZFaces=2 8000,0,0 9000,1000,0 1000")
    run("MeshBox XFaces=2 YFaces=2 ZFaces=2 0,5000,0 500,5500,0 500")
    run("Line 0,-1000,0 3000,-1000,0")
    run("Box 20000,0,0 20100,100,0 100")
    chair = newest()
    call("select", ids=[chair])
    run("Block 20000,0,0 Chair")
    inst1 = newest()
    for dy in (3000, 6000):
        call("select", ids=[inst1])
        run("Copy 0,0,0 0,%d,0" % dy)
    run("Box 0,20000,0 200,20200,0 400")
    src = newest()
    t, err = call("cloners", op="add", sources=[src], mode="Linear", params={"Count": 4, "Spacing": 500, "Origin": "0,20000,0"})
    check(not err, "cloners op=add", t)
    run("SelNone")


def number(text, key):
    mm = re.search(key + r": (\d+)", text)
    return int(mm.group(1)) if mm else -1


try:
    # ---- Modeling: listed, refused
    start("modeling", "Modeling", True)
    r = m.rpc("tools/list", {})
    names = [t["name"] for t in r.get("result", {}).get("tools", [])]
    check(names and names[-1] == "export", "export is the last tool listed", names[-3:])
    check("Export (card 71A)" in m.instructions, "the instructions say how to export")
    t, err = call("export", op="gltf", path=os.path.join(scratch, "modeling", "x.glb"), selection="all")
    check(err and "Full" in t, "Modeling: export refused, it needs Full", t)
    stop_instance()

    # ---- Full, headless, writing into its --files folder
    folder = start("full", "Full", True)
    build_scene()
    sc = ask({"cmd": "scene"}).get("objects", [])
    print("   scene: %d objects" % len(sc))
    out = {}
    for name, args in (("live.glb", dict(op="gltf")), ("live.gltf", dict(op="gltf")), ("live.usda", dict(op="usd", curves=True)),
                       ("live.usdz", dict(op="usd")), ("live_mesh.usda", dict(op="usd", subd="mesh"))):
        path = os.path.join(folder, name)
        t0 = time.time()
        t, err = call("export", path=path, selection="all", **args)
        dt = time.time() - t0
        out[name] = t
        size = os.path.getsize(path) if os.path.exists(path) else -1
        if name.endswith(".gltf") and os.path.exists(path[:-5] + ".bin"):
            size += os.path.getsize(path[:-5] + ".bin")
        print("   %s: %d bytes, call %.2f s" % (name, size, dt))
        check(not err and "read back: matches" in t, "export " + name + ": written and read back the same", t)
        check(number(t, "file size") == size, name + ": the answer's size is the file's", (number(t, "file size"), size))
        want = 9 if args.get("curves") else 8  # the line only in USD with curves=true
        check(number(t, "objects") == want, name + ": the objects counted (%d)" % want, t[:300])
        check(number(t, "triangles") > 0, name + ": triangles counted")
    check("instances" in out["live.glb"] and "sharing their meshes" in out["live.glb"], "glTF: the blocks and the cloner as instances", out["live.glb"][:500])
    check("catmullClark" in open(os.path.join(folder, "live.usda"), encoding="utf-8").read(), "USD: the SubD as a catmullClark cage")
    check("catmullClark" not in open(os.path.join(folder, "live_mesh.usda"), encoding="utf-8").read(), "USD subd=mesh: no cage")
    check("BasisCurves" in open(os.path.join(folder, "live.usda"), encoding="utf-8").read(), "USD curves=true: the line as BasisCurves")
    # refused ones
    t, err = call("export", op="gltf", path=os.path.join(folder, "none.glb"))
    check(err and "nothing to export" in t, "an empty selection is refused", t)
    t, err = call("export", op="usd", path=os.path.join(folder, "bad.glb"), selection="all")
    check(err and ".usda or .usdz" in t, "op=usd with .glb is refused", t)
    outside = os.path.join(scratch, "outside")
    os.makedirs(outside, exist_ok=True)
    t, err = call("export", op="gltf", path=os.path.join(outside, "x.glb"), selection="all")
    check(err and not os.path.exists(os.path.join(outside, "x.glb")), "headless: a folder it was not started with is refused", t)
    # typed through run_command (a file command: Full; headless allows it in its folder)
    run("SelAll")
    typed = os.path.join(folder, "typed.glb")
    t = run("ExportGltf " + typed)
    check(os.path.exists(typed), "ExportGltf typed through run_command writes the file", t)
    stop_instance()

    # ---- a window, for the picture
    if shots:
        start("window", "Full", False)
        build_scene()
        run("Zoom AllExtents")
        r = ask({"cmd": "screenshot", "view": "Perspective", "display": "shaded"})
        check(r.get("ok"), "picture of the scene", str(r.get("error")))
        if r.get("png"):
            os.makedirs(shots, exist_ok=True)
            p = os.path.join(shots, "form71a_scene.png")
            with open(p, "wb") as f:
                f.write(base64.b64decode(r["png"]))
            print("   picture: " + p)
        stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
