# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 72B (docs/commands/batch72_node_ecosystem.md "72B"): loops drawn as a Loop Start / Loop End pair, live through MCP in
a test instance of its own (socket /tmp/f72b.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire
is never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless, Modeling: nodes op=build makes a loop (1 doubled 5 times: 32) and the answer's loops line says the rounds and
why it stopped; Until (100 halved until under 1: 7 rounds); Max Seconds (stops with the round); a million rounds with no
time limit computing in the background while the control channel still answers at once, then nodes op=stop stops it; a
growing tree (each round the tree scaled, turned and set on the trunk twice: 2^(N+1) - 1 branches) with Keep, made into
storyboard frames with nodes op=loop_storyboard and read back with storyboard op=get.
With --shots DIR: a window instance: the tree in the perspective view, the loop nodes in the node editor and the
storyboard of the kept rounds (form72b_*.png).
    python3 tests/mcp/test_loop_pair_72b_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn72b-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f72b.sock"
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


def ask(req, timeout=None):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout or LIMIT_S + 10)
    finally:
        dog.call_started = None


def build(nodes, links, **more):
    t0 = time.time()
    t, err = call("nodes", op="build", nodes=nodes, links=links, **more)
    return t, err, time.time() - t0


DOUBLING = ([{"name": "x", "kind": "number", "set": {"Value": 1}},
             {"name": "s", "kind": "loop.start"},
             {"name": "twice", "kind": "expression", "set": {"Expression": "x * 2"}},
             {"name": "e", "kind": "loop.end", "set": {"Rounds": 5}}],
            ["x.Value -> s.A", "s.A -> twice.x", "s.Loop -> e.Loop", "twice.Result -> e.A"])

UNTIL = ([{"name": "x", "kind": "number", "set": {"Value": 100}},
          {"name": "s", "kind": "loop.start"},
          {"name": "half", "kind": "expression", "set": {"Expression": "x / 2"}},
          {"name": "small", "kind": "maths.smaller", "set": {"B": 1}},
          {"name": "e", "kind": "loop.end", "set": {"Rounds": 100}}],
         ["x.Value -> s.A", "s.A -> half.x", "half.Result -> small.A", "half.Result -> e.A", "small.Smaller -> e.Until", "s.Loop -> e.Loop"])


def counting(rounds, seconds):
    return ([{"name": "x", "kind": "number", "set": {"Value": 0}},
             {"name": "s", "kind": "loop.start"},
             {"name": "inc", "kind": "expression", "set": {"Expression": "x + 1"}},
             {"name": "e", "kind": "loop.end", "set": {"Rounds": rounds, "Max Seconds": seconds}}],
            ["x.Value -> s.A", "s.A -> inc.x", "s.Loop -> e.Loop", "inc.Result -> e.A"])


# A tree: each round the whole tree scaled to 0.72, turned a quarter about Z, tilted +-30 degrees about X and set on top of
# the 10-long trunk, twice, beside the trunk: 1, 3, 7, 15 ... 2^(N+1) - 1 branches after N rounds.
def tree(rounds):
    return ([{"name": "trunk", "kind": "crv.line", "set": {"Start": "0,0,0", "End": "0,0,10"}, "x": 0, "y": 0},
             {"name": "s", "kind": "loop.start", "x": 240, "y": 0},
             {"name": "shrink", "kind": "xf.scale", "set": {"Factor": 0.72, "Center": "0,0,0"}, "x": 480, "y": 0},
             {"name": "twist", "kind": "xf.rotate.axis", "set": {"Angle": 90, "Axis": "0,0,1"}, "x": 720, "y": 0},
             {"name": "left", "kind": "xf.rotate.axis", "set": {"Angle": 30, "Axis": "1,0,0"}, "x": 960, "y": -120},
             {"name": "right", "kind": "xf.rotate.axis", "set": {"Angle": -30, "Axis": "1,0,0"}, "x": 960, "y": 120},
             {"name": "up_left", "kind": "xf.move", "set": {"Motion": "0,0,10"}, "x": 1200, "y": -120},
             {"name": "up_right", "kind": "xf.move", "set": {"Motion": "0,0,10"}, "x": 1200, "y": 120},
             {"name": "e", "kind": "loop.end", "set": {"Rounds": rounds, "Keep": True}, "x": 1440, "y": 0},
             {"name": "pick", "kind": "number", "set": {"Value": -1}, "x": 1440, "y": 300},
             {"name": "round", "kind": "loop.round", "x": 1680, "y": 160}],
            ["trunk.Line -> s.A", "s.A -> shrink.Geometry", "shrink.Geometry -> twist.Geometry", "twist.Geometry -> left.Geometry",
             "twist.Geometry -> right.Geometry", "left.Geometry -> up_left.Geometry", "right.Geometry -> up_right.Geometry",
             "s.Loop -> e.Loop", "trunk.Line -> e.A", "up_left.Geometry -> e.A", "up_right.Geometry -> e.A",
             "e.Kept A -> round.Kept", "pick.Value -> round.Round Index"])


def loops_line(text):
    for line in text.splitlines():
        if "rounds, stopped by" in line or "round, stopped by" in line or "not computed" in line or "failed:" in line:
            return line.strip()
    return ""


try:
    start("h", "Modeling", True)
    # ---- N rounds through op=build: the answer says the rounds and why it stopped
    t, err, took = build(*DOUBLING, clear=True)
    check(not err and "5 rounds, stopped by rounds" in t and re.search(r"A:Any: 32\b", t), "doubling 5 rounds through op=build: 32, loops line", t[:1500])
    print("   build + compute %.2f s; %s" % (took, loops_line(t)))
    # ---- Until
    t, err, took = build(*UNTIL, clear=True)
    check(not err and "7 rounds, stopped by until: after round 7" in t and "0.78125" in t, "halved until under 1: 7 rounds", t[:1500])
    # ---- Max Seconds: says the round it stopped after
    t, err, took = build(*counting(1000000, 1.0), clear=True)
    mo = re.search(r"(\d+) rounds, stopped by time: after round (\d+)", t)
    check(not err and mo and mo.group(1) == mo.group(2) and int(mo.group(1)) > 10, "Max Seconds 1 stops it and says the round", t[:1500])
    check(took < 10, "and the answer came in %.1f s" % took)
    # ---- a long loop computes off the window's thread: the control channel answers meanwhile; Stop stops it
    t, err, took = build(*counting(1000000, 0), clear=True, wait_s=1)
    check(not err and ("computing" in t), "a million rounds with no time limit: the answer says computing", t[:600])
    t0 = time.time()
    st = ask({"cmd": "state"}, timeout=10)
    answered = time.time() - t0
    check(st.get("ok") and answered < 1.0, "the window answers while the loop computes (%.3f s)" % answered)
    t, err = call("nodes", op="progress")
    check(not err and "computing" in t.lower(), "nodes op=progress: computing", t[:300])
    t0 = time.time()
    t, err = call("nodes", op="stop")
    t2, err2 = call("nodes", op="state", wait_s=5)
    stopped = time.time() - t0
    line = loops_line(t2)
    check(not err and not err2 and stopped < 5 and ("not computed" in line or "Stopped" in line or "stopped" in t2.lower()),
          "nodes op=stop stops it (%.2f s): %s" % (stopped, line), t2[:800])
    # ---- the tree with Keep, scrubbed, then storyboard frames
    t, err, took = build(*tree(6), clear=True)
    check(not err and "6 rounds, stopped by rounds" in t, "the tree grows 6 rounds", t[:1500])
    check(re.search(r"A:Any x127\b", t) is not None, "2^7 - 1 = 127 branches after 6 rounds", t[:1500])
    print("   tree build + compute %.2f s" % took)
    t, err = call("nodes", op="set", id="pick", port="Value", value="2")
    t, err = call("nodes", op="data", id="round", port="Data", count=200)
    check(not err and ('"items": 7' in t or "items: 7" in t or t.count("Curve") >= 7 or "7 items" in t), "Loop Round 2 gives the tree of round 2 (7 branches)", t[:600])
    t, err = call("nodes", op="loop_storyboard", id="e", limit=7)
    check(not err and "round 6" in t and "round 0" in t, "loop_storyboard makes frames of the kept rounds", t[:800])
    t, err = call("storyboard", op="get")
    check(not err and "Round 0" in t and "Round 6" in t, "storyboard op=get lists the rounds' frames", t[:1200])
    stop_instance()

    # ---- a window, for the pictures
    if shots:
        os.makedirs(shots, exist_ok=True)
        start("w", "Modeling", False)
        t, err, took = build(*tree(6), clear=True)
        check(not err and "6 rounds" in t, "window: the tree", t[:400])
        # Only the loop's result previewed (the inside shows round 0; Loop Round shows the picked round).
        for n in ("trunk", "s", "shrink", "twist", "left", "right", "up_left", "up_right", "round"):
            call("nodes", op="preview", id=n, on=False)
        call("nodes", op="open")
        call("run_command", command="Zoom Extents")
        time.sleep(1.0)
        r = ask({"cmd": "screenshot", "view": "Perspective"})
        if r.get("png"):
            p = os.path.join(shots, "form72b_tree.png")
            open(p, "wb").write(base64.b64decode(r["png"]))
            print("   picture: " + p)
        check(bool(r.get("png")), "picture of the tree", r.get("error"))
        r = ask({"cmd": "screenshot", "window": "Node Editor"})
        if r.get("png"):
            p = os.path.join(shots, "form72b_editor.png")
            open(p, "wb").write(base64.b64decode(r["png"]))
            print("   picture: " + p)
        check(bool(r.get("png")), "picture of the loop nodes in the editor", r.get("error"))
        t, err = call("nodes", op="loop_storyboard", id="e", limit=7, replace=True)
        check(not err, "window: loop_storyboard", t[:400])
        time.sleep(2.0)
        r = ask({"cmd": "screenshot", "window": "Modeling Strategy"})
        if r.get("png"):
            p = os.path.join(shots, "form72b_storyboard.png")
            open(p, "wb").write(base64.b64decode(r["png"]))
            print("   picture: " + p)
        check(bool(r.get("png")), "picture of the storyboard of the rounds", r.get("error"))
        stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
