# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 71B (docs/commands/batch71_blender_unreal.md "71B"): live sync through MCP (export op=live, live_status, live_off)
and the LiveExport command, live in a test instance of its own (socket /tmp/f71b.sock, scratch settings, scratch Claude
Desktop config; the user's Sophicfire is never touched). A watchdog stops it above 1.5 GB or when one call takes more than
90 s. Every sync folder is inside the scratch folder. Nothing outside it is read or written: the other side (Blender,
Unreal) is stood in for by reading the files back with our own readers (op=live_status).
Headless, Modeling: op=live refused (it needs Full); op=live_status answers (off).
Headless, Full (the scratch folder given with --files): 50 boxes; op=live format=usd selection="all": the root and 50
object files, read back matching; one box moved: within a second only its file (and the manifest) is written again; a box
deleted: the root drops its reference; op=live_off, then a change: nothing written; format=gltf: 50 .glb; a folder outside
--files refused; LiveExport typed through run_command.
With --shots DIR: a window instance, sync on, its status line pictured (form71b_status.png, form71b_window.png).
    python3 tests/mcp/test_live_export_71b_live.py [app] [scratch folder] [--shots DIR]
"""
import base64
import hashlib
import json
import os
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn71b-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f71b.sock"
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


def run(line):
    t, err = call("run_command", command=line)
    if err:
        print("   run_command %s: %s" % (line, t[:300]))
    return t


def boxes(n):
    code = "for (let i = 0; i < %d; i++) { const x = (i %% 25) * 300, y = Math.floor(i / 25) * 300; dn.box([x, y, 0], [x + 200, y + 200, 100 + i]); }" % n
    t, err = call("run_code", code=code)
    check(not err, "%d boxes made with run_code" % n, t[:300])
    return sorted(o["id"] for o in ask({"cmd": "scene"}).get("objects", []))


def snapshot(folder):
    out = {}
    for root, _dirs, files in os.walk(folder):
        for f in files:
            p = os.path.join(root, f)
            with open(p, "rb") as fh:
                out[os.path.relpath(p, folder)] = (hashlib.sha1(fh.read()).hexdigest(), os.stat(p).st_mtime_ns)
    return out


def changed(a, b):
    return sorted([k for k in b if a.get(k) != b[k]] + [k + " (gone)" for k in a if k not in b])


def sequence(folder):
    try:
        with open(os.path.join(folder, "sophicfire_live.json"), encoding="utf-8") as f:
            return json.load(f).get("sequence", -1)
    except (OSError, ValueError):
        return -1


def wait_sequence(folder, above, tries=40):
    """The manifest's sequence above `above` (40 tries, 50 ms apart: 2 s at most); the seconds it took, or None."""
    t0 = time.time()
    for _ in range(tries):
        if sequence(folder) > above:
            return time.time() - t0
        time.sleep(0.05)
    return None


try:
    # ---- Modeling: refused, the status answered
    folder = start("modeling", "Modeling", True)
    t, err = call("export", op="live", path=os.path.join(folder, "sync"), selection="all")
    check(err and "Full" in t, "Modeling: export op=live refused, it needs Full", t)
    t, err = call("export", op="live_status")
    check(not err and "Live sync is off." in t, "Modeling: op=live_status answers (off)", t)
    check("op=live" in m.instructions, "the instructions say how to keep a folder in step")
    t, err = call("get_guide", topic="render_elsewhere")
    check(not err and "在别处出图" in t and "export op=live" in t and "USD Stage" in t, "get_guide topic=render_elsewhere", t[:400])
    stop_instance()

    # ---- Full, headless, into its --files folder
    folder = start("full", "Full", True)
    ids = boxes(50)
    check(len(ids) == 50, "50 objects", len(ids))
    sync = os.path.join(folder, "sync")
    t0 = time.time()
    t, err = call("export", op="live", path=sync, format="usd", selection="all")
    print("   on: call %.2f s" % (time.time() - t0))
    check(not err and "Live sync on: USD" in t and "50 objects" in t and "read back: matches" in t, "op=live: on, 50 objects, read back matches", t)
    objs = sorted(os.listdir(os.path.join(sync, "objects")))
    check(len(objs) == 50 and os.path.exists(os.path.join(sync, "sophicfire.usda")), "the root and 50 object files", len(objs))
    root = open(os.path.join(sync, "sophicfire.usda"), encoding="utf-8").read()
    check(root.count("prepend references = @./objects/obj_") == 50, "the root references 50 files")
    before = snapshot(sync)
    seq = sequence(sync)
    time.sleep(0.05)
    target = ids[17]
    call("select", ids=[target])
    t_edit = time.time()
    run("Move 0,0,0 0,0,500")
    took = wait_sequence(sync, seq)
    since = time.time() - t_edit
    print("   one moved: the manifest went up %.0f ms after the Move call returned (%.0f ms after it was sent)" % ((took or 9) * 1000, since * 1000))
    check(took is not None and took < 1.0, "the change is in the folder within a second", took)
    ch = changed(before, snapshot(sync))
    check(ch == sorted(["objects/obj_%d.usda" % target, "sophicfire_live.json"]), "only that object's file (and the manifest) written again", ch)
    t, err = call("export", op="live_status")
    check(not err and "read back: matches" in t and "1 object files written" in t, "op=live_status: matches, the last round wrote 1 file", t)
    # deleted: the root drops it, the file goes
    seq = sequence(sync)
    call("select", ids=[ids[3]])
    run("Delete")
    check(wait_sequence(sync, seq) is not None, "a delete is written")
    root = open(os.path.join(sync, "sophicfire.usda"), encoding="utf-8").read()
    check("obj_%d.usda" % ids[3] not in root and not os.path.exists(os.path.join(sync, "objects", "obj_%d.usda" % ids[3])), "the root drops the deleted one and its file goes")
    seq = sequence(sync)
    run("Box 0,5000,0 100,5100,0 100")
    check(wait_sequence(sync, seq) is not None, "an added box is written")
    t, err = call("export", op="live_status")
    check(not err and "50 objects" in t and "read back: matches" in t, "after a delete and an add: 50 objects, matches", t)
    # off: nothing more written
    t, err = call("export", op="live_off")
    check(not err and "Live sync is off." in t, "op=live_off", t)
    before = snapshot(sync)
    call("select", ids=[ids[20]])
    run("Move 0,0,0 0,0,100")
    time.sleep(1.5)
    check(changed(before, snapshot(sync)) == [], "after op=live_off a change writes nothing")
    # glTF
    gsync = os.path.join(folder, "gsync")
    t, err = call("export", op="live", path=gsync, format="gltf", selection="all")
    glbs = [f for f in os.listdir(os.path.join(gsync, "objects")) if f.endswith(".glb")] if os.path.isdir(os.path.join(gsync, "objects")) else []
    check(not err and "read back: matches" in t and len(glbs) == 50, "format=gltf: 50 .glb, read back matches", t)
    call("export", op="live_off")
    # refused: outside the --files folder (nobody to ask), a relative path
    outside = os.path.join(scratch, "outside_sync")
    t, err = call("export", op="live", path=outside, selection="all")
    check(err and not os.path.exists(outside), "headless: a folder outside --files is refused", t)
    t, err = call("export", op="live", path="relative/sync", selection="all")
    check(err and "whole path" in t, "a relative path is refused", t)
    # typed (a file command: Full; headless allows its own folder, named as a path of its own: the folder last)
    typed = os.path.join(folder, "typed")
    t = run("LiveExport Format=Usd Scope=All %s" % typed)
    check(os.path.exists(os.path.join(typed, "sophicfire.usda")), "LiveExport typed through run_command", t[:300])
    t, err = call("export", op="live_status")
    check("Live sync on: USD" in t and "typed" in t, "on after LiveExport typed", t)
    call("export", op="live_off")
    t, err = call("export", op="live_status")
    check("Live sync is off." in t, "off again", t)
    stop_instance()

    # ---- a window, for the pictures
    if shots:
        folder = start("window", "Full", False)
        boxes(50)
        sync = os.path.join(folder, "sync")
        r = ask({"cmd": "export", "op": "live", "path": sync, "format": "usd", "selection": "all"})
        check(r.get("ok") and r.get("on"), "window: live sync on (control channel)", str(r)[:300])
        run("Zoom AllExtents")
        ids = sorted(o["id"] for o in ask({"cmd": "scene"}).get("objects", []))
        call("select", ids=[ids[7]])
        run("Move 0,0,0 0,0,400")
        time.sleep(1.0)
        os.makedirs(shots, exist_ok=True)
        r = ask({"cmd": "screenshot", "window": "main"})
        check(r.get("ok") and r.get("png"), "picture of the window", str(r.get("error")))
        if r.get("png"):
            p = os.path.join(shots, "form71b_window.png")
            with open(p, "wb") as f:
                f.write(base64.b64decode(r["png"]))
            print("   picture: " + p)
        st = ask({"cmd": "export", "op": "live_status"})
        print("   status: " + st.get("status", ""))
        check(st.get("on") and not st.get("differences"), "window: status on, read back matches", str(st)[:300])
        ask({"cmd": "export", "op": "live_off"})
        stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
