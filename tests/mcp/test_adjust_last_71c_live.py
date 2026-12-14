# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 71C (docs/commands/batch71_blender_unreal.md "71C 调整上一步"): adjust_last through MCP, live in a test instance of
its own (socket /tmp/f71c.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched).
A watchdog stops it above 1.5 GB or when one call takes more than 90 s.
tools/list has adjust_last; nothing to adjust before a step; a box's height, a fillet's radius and an array's count
changed as one undo step each with the result's size and check in the answer; a superseded step refused with its reason;
a command that cannot run again refused; the panel shown and a value edited in it.
With --shots DIR it runs with a window and saves the pictures form71c_fillet.png and form71c_array.png (the whole window
with the panel beside the command line).
    python3 tests/mcp/test_adjust_last_71c_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn71c-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f71c.sock"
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


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=shots is None).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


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


def run(line):
    return call("run_command", command=line)


def sizes(text):
    return [tuple(float(x) for x in s) for s in re.findall(r"size ([-\d.e+]+) x ([-\d.e+]+) x ([-\d.e+]+)", text)]


def window_picture(name):
    if not shots:
        return
    run("SelNone")  # neither changes the model: the step stays adjustable
    run("ZoomExtents")
    r = ask({"cmd": "adjust_last_ui"})
    check(r.get("ok") and r.get("visible"), "the panel is shown for " + name, r)
    r = ask({"cmd": "screenshot", "window": "main"})
    check(r.get("ok"), "picture " + name, str(r.get("error")))
    if r.get("png"):
        os.makedirs(shots, exist_ok=True)
        path = os.path.join(shots, name)
        with open(path, "wb") as f:
            f.write(base64.b64decode(r["png"]))
        print("   picture: " + path, flush=True)


def clear():
    run("SelAll")
    run("Delete")


try:
    names = [t["name"] for t in m.rpc("tools/list", {}).get("result", {}).get("tools", [])]
    check("adjust_last" in names and names[-1] == "adjust_last", "tools/list ends with adjust_last")

    t, e = call("adjust_last")
    check(e and "No step to adjust" in t, "nothing to adjust before a step", t)

    # ---- a box: its height.
    run("Box 0,0,0 10,10,0 5")
    t, e = call("adjust_last")
    check(not e and "Height = 5" in t, "the box's values list its height", t)
    t, e = call("adjust_last", options={"Height": 8})
    check(not e and "Height: 5 -> 8" in t and (10.0, 10.0, 8.0) in sizes(t) and "valid" in t, "height 5 -> 8, size and check said", t)
    check(len(objects()) == 1, "still one box")
    call("undo")
    check(len(objects()) == 0, "one undo: the model before Box")
    clear()

    # ---- a fillet's radius (with a window: the picture with the panel).
    run("Box 0,0,0 10,10,0 10")
    bid = newest_id()
    run("FilletEdge Radius=1")
    call("send_input", part={"id": bid, "edge": 0})
    call("send_input", key="Enter")
    st = ask({"cmd": "state"})
    if st.get("running"):
        call("send_input", key="Enter")
    t, e = call("adjust_last")
    check(not e and "Radius = 1" in t, "the fillet's values list Radius", t)
    t1 = t
    t, e = call("adjust_last", options={"Radius": 3})
    check(not e and "Radius: 1 -> 3" in t and "valid" in t, "radius 1 -> 3", t)
    v1 = re.findall(r"volume ([\d.e+-]+)", t1)
    v3 = re.findall(r"volume ([\d.e+-]+)", t)
    check(v1 and v3 and float(v3[0]) < float(v1[0]), "a larger fillet takes more away", (v1, v3))
    window_picture("form71c_fillet.png")

    # ---- the panel: a value edited in it.
    r = ask({"cmd": "adjust_last_ui", "edit": {"Radius": 2}})
    check(r.get("ok") and r.get("shown", {}).get("Radius") == "2", "the panel edits the radius to 2", r)
    t, e = call("adjust_last")
    check(not e and "Radius = 2" in t, "adjust_last reads the panel's change", t)

    # ---- superseded: another change after the step.
    run("Sphere 30,0,0 2")
    run("Move 0,0,0 0,0,0")  # nothing selected: no change
    sid = newest_id()
    call("select", ids=[sid])
    run("Move 0,0,0 5,0,0")
    t, e = call("adjust_last", options={"Radius": 3})
    check(e and ("superseded" in t or "cannot be adjusted" in t), "a step followed by a Move is refused", t)
    call("select", ids=[])
    run("Point 0,40,0")
    t, e = call("adjust_last", options={"Radius": 3})
    check(e and "cannot be adjusted" in t, "Point cannot be adjusted: a clear refusal", t)
    clear()

    # ---- an array's count (and its picture).
    run("Box 0,0,0 2,2,0 2")
    call("select", ids=[newest_id()])
    run("Array 3 2 1 10 20 Enter")
    t, e = call("adjust_last")
    check(not e and "XNumber = 3" in t, "the array's values", t)
    t, e = call("adjust_last", options={"XNumber": 5})
    check(not e and len(objects()) == 10, "5 x 2 copies", t)
    window_picture("form71c_array.png")
finally:
    try:
        m.close()
    finally:
        dog.stop_flag = True
        print("   peak memory %.0f MB" % dog.peak, flush=True)
        inst.quit()
        inst.stop()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
