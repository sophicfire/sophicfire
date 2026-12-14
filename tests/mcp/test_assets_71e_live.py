# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 71E (docs/commands/batch71_blender_unreal.md "71E"): the assets tool through MCP, live in a test instance of its own
(socket /tmp/f71e.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog
stops it above 1.5 GB or when one call takes more than 90 s. The user's assets go to the scratch settings folder.
Headless, Read: list and find answer; place and save are refused.
Headless, Modeling: assets is the last tool listed and the instructions say how to use it; list (kinds, counts), find in
Chinese and English; place a tree on a slab (seated on its top), five trees as one block, a window in a wall, a material
on the slab, a node group into the node editor; save a placed bench (into the scratch settings folder and into the
document), find it again by its Chinese name, place it.
With --shots DIR: a window instance, the library window with thumbnails and a scene of placed assets pictured
(form71e_library.png, form71e_placed.png).
    python3 tests/mcp/test_assets_71e_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn71e-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f71e.sock"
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


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def newest():
    return max(o["id"] for o in objects())


def run(line):
    t, err = call("run_command", command=line)
    if err:
        print("   run_command %s: %s" % (line, t[:300]))
    return t


def ids_of(text):
    mm = re.search(r"ids: ([\d, ]+)", text)
    return [int(x) for x in mm.group(1).split(",")] if mm else []


def build_site():
    run("Box 0,0,0 20000,20000,0 300")
    slab = newest()
    run("Box 4000,10000,300 16000,10300,300 3000")
    wall = newest()
    run("SelNone")
    return slab, wall


try:
    # ---- Read: list and find, nothing changed
    start("read", "Read", True)
    t, err = call("assets", op="list")
    check(not err and "builtin:bench" in t and "kinds: object 4" in t and "pose 0 (comes with batch 70B)" in t, "Read: list answers, with the kinds", t[:600])
    t, err = call("assets", op="place", asset="tree-round", at=[0, 0, 0])
    check(err and "Read Only" in t, "Read: place refused", t)
    t, err = call("assets", op="save", name="x")
    check(err and "Read Only" in t, "Read: save refused", t)
    stop_instance()

    # ---- Modeling
    folder = start("modeling", "Modeling", True)
    r = m.rpc("tools/list", {})
    names = [x["name"] for x in r.get("result", {}).get("tools", [])]
    check(names and names[-1] == "assets", "assets is the last tool listed", names[-3:])
    check("Assets (card 71E)" in m.instructions, "the instructions say how to use the asset library")
    t, err = call("assets", op="find", query="窗")
    check(not err and "builtin:punched-window" in t and "builtin:pointed-window" in t and "builtin:bench" not in t, "find 窗: the windows", t[:800])
    t, err = call("assets", op="find", query="tree")
    check(not err and t.splitlines()[1].startswith("builtin:tree-"), "find tree: the trees first", t[:400])
    t, err = call("assets", op="find", query="木 长凳")
    check(not err and "builtin:bench" in t, "find 木 长凳: the bench (a word in its description, one in its name)", t[:400])
    t, err = call("assets", op="list", kind="material")
    check(not err and t.startswith("6 assets"), "list kind=material: 6", t[:300])

    slab, wall = build_site()
    n0 = len(objects())
    t, err = call("assets", op="place", asset="builtin:tree-round", at=[3000, 3000, 5000])
    check(not err and ("at: 3000, 3000, 300" in t) and ("on object: %d" % slab) in t, "place a tree: seated on the slab's top", t)
    for k in range(5):
        t, err = call("assets", op="place", asset="tree-round", at=[2000 + 3000 * k, 17000, 0])
        check(not err, "place tree %d" % (k + 1), t)
    check(len(objects()) == n0 + 6, "six trees, six instances", len(objects()) - n0)
    t, err = call("assets", op="place", asset="punched-window", on=wall, at=[10000, 10000, 1200])
    check(not err and ids_of(t), "place a window in the wall (on=wall)", t)
    t, err = call("assets", op="place", asset="concrete", at=[18000, 2000, 1000])
    check(not err and ("on object: %d" % slab) in t, "a material onto the slab", t)
    t, err = call("assets", op="place", asset="hex-cells")
    check(not err and "node:" in t, "a node group into the node editor", t)
    t, err = call("assets", op="place", asset="arch-modernist", at=[30000, 30000, 0])
    check(err and "onto an object" in t, "a style with nothing below is refused", t)
    t, err = call("assets", op="place", asset="no-such-asset", at=[0, 0, 0])
    check(err and "No asset" in t, "an unknown asset is refused", t)

    # save, reload, find, place
    t, err = call("assets", op="place", asset="bench", at=[8000, 4000, 0])
    bench = ids_of(t)
    check(not err and len(bench) == 3, "place a bench (3 objects)", t)
    t, err = call("assets", op="save", ids=bench, name="Site bench", name_zh="场地长凳", category="Site", category_zh="场地", tags=["bench", "场地"])
    check(not err and "user:site-bench" in t, "save the bench as an asset", t)
    check(os.path.exists(os.path.join(folder, "settings", "assets", "site-bench.json")) and
          os.path.exists(os.path.join(folder, "settings", "assets", "site-bench.3dm")), "saved into the scratch settings folder")
    t, err = call("assets", op="find", query="场地长凳")
    check(not err and t.splitlines()[1].startswith("user:site-bench"), "found again by its Chinese name", t[:300])
    t, err = call("assets", op="save", ids=[slab], name="Ground slab", to="document")
    check(not err and "document:ground-slab" in t, "save into the document", t)
    t, err = call("assets", op="list", source="document")
    check(not err and "document:ground-slab" in t, "list source=document", t[:400])
    t, err = call("assets", op="place", asset="user:site-bench", at=[12000, 4000, 0])
    check(not err and len(ids_of(t)) == 3 and "at: 12000, 4000, 300" in t, "the saved bench placed again, on the slab", t)
    t, err = call("undo")
    check(len(objects()) > 0, "undo after placing")
    stop_instance()

    # ---- a window, for the pictures
    if shots:
        os.makedirs(shots, exist_ok=True)
        start("window", "Modeling", False)
        slab, wall = build_site()
        call("assets", op="place", asset="punched-window", on=wall, at=[7000, 10000, 1200])
        call("assets", op="place", asset="french-window", on=wall, at=[12000, 10000, 600])
        for k, x in enumerate((2000, 6000, 10000, 14000, 18000)):
            call("assets", op="place", asset="tree-round" if k % 2 == 0 else "tree-conifer", at=[x, 16500, 0])
        call("assets", op="place", asset="bench", at=[6000, 6000, 0])
        call("assets", op="place", asset="bench", at=[12000, 6000, 0])
        call("assets", op="place", asset="scale-figure", at=[9000, 7000, 0])
        call("assets", op="place", asset="planter", at=[15000, 6000, 0])
        run("Zoom AllExtents")
        # As a drop from the library onto the middle of the view: on the slab, seated on its top.
        r = ask({"cmd": "assets_ui", "op": "drop", "asset": "bollard", "pixel": [300, 250]})
        check(r.get("ok") and r.get("host") == slab and abs(r.get("point", [0, 0, 0])[2] - 300) < 1e-6, "a bollard dropped on the view stands on the slab", r)
        run("SelNone")
        r = ask({"cmd": "screenshot", "view": "Perspective", "display": "rendered"})
        check(r.get("ok"), "picture of the placed assets", str(r.get("error")))
        if r.get("png"):
            p = os.path.join(shots, "form71e_placed.png")
            with open(p, "wb") as f:
                f.write(base64.b64decode(r["png"]))
            print("   picture: " + p)
        r = ask({"cmd": "assets_ui", "op": "open", "size": [900, 640]})
        check(r.get("ok") and r.get("thumbnails", 0) >= 30, "the library window with its thumbnails", r)
        p = os.path.join(shots, "form71e_library.png")
        r = ask({"cmd": "assets_ui", "op": "grab", "path": p})
        check(r.get("ok"), "picture of the library window", r)
        r = ask({"cmd": "assets_ui", "op": "open", "search": "窗", "about": "builtin:pointed-window"})
        p2 = os.path.join(shots, "form71e_library_search.png")
        ask({"cmd": "assets_ui", "op": "grab", "path": p2})
        check(r.get("ok") and len(r.get("shown", [])) >= 4, "the library searched for 窗", r.get("shown"))
        stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
