# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59B (docs/commands/batch59_curved_architecture.md "59B"): flowing forms and shells live, through MCP as an AI
client calls them. intent op=ribbon (a Hadid-like band ground - wall - roof, made from points), op=flow_blob (an
L-shaped museum of blocks, at the blocks' size), op=shell_roof (four supports, nudged toward the compression-only form:
the deviation drops), op=flow_loft (plan curves to one smooth mass), op=crumple (a Gehry-like roof, panels coloured by
bendability) and op=planarize (a dome as flat panels, the deviation said); dry_run first leaves the model as it was;
the quality guard refuses a section that crosses itself; RuledSrf by run_command; get_object's flow.* user text; undo.
A test instance of its own (socket /tmp/sf59b.sock, scratch settings and Claude Desktop config; the user's Sophicfire is
never touched); a watchdog stops it above 1.5 GB, when one call takes more than 90 s, or after 90 s with no call.
Screenshots go to the shots folder (never committed).

    python3 tests/mcp/test_flow_59b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn59b-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf59b.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1800].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after IDLE_S without a call."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag, self.last = inst, 0.0, None, False, time.time()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            idle = not self.call_started and time.time() - self.last > IDLE_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
                print("watchdog: stopping the instance (%.0f MB, over=%s, idle=%s)" % (mb, bool(over), idle))
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    res = r.get("result", {})
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]


def ctl(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None
        dog.last = time.time()


def shot(name):
    t0 = time.time()
    r = ctl({"cmd": "screenshot", "view": "Perspective"}, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        print("shot %s %.1f s" % (name, time.time() - t0))
        return True
    return False


def objects():
    rows = []
    for line in call("get_scene").splitlines():
        if line.startswith("{"):
            try:
                rows.append(json.loads(line))
            except ValueError:
                pass
    return [r for r in rows if "id" in r]


def clear():
    call("run_command", command="Show")
    if objects():
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
    st = call("get_state")
    if "running: (none)" not in st and '"running": ""' not in st:
        call("send_input", key="Escape")


def new_ids(t):
    mm = re.search(r"new object ids: \[([^\]]*)\]", t)
    return [int(x) for x in mm.group(1).replace(",", " ").split()] if mm else []


def intent_new(t):
    return [int(x) for x in re.findall(r"^\s+new: id (\d+)", t, re.M)]


def view(name, eye, target, display="Shaded", zebra=None):
    call("run_command", command=display)
    dots = [o["id"] for o in objects() if o.get("kind") == "TextDot"]
    if dots:  # the guard's marks: in a picture of their own
        call("set_camera", view="Perspective", eye=eye, target=target, lens=40)
        call("run_command", command="SelNone")
        shot(name + "_marks")
        call("select", ids=dots)
        call("run_command", command="Hide")
    call("run_command", command="SelNone")
    call("set_camera", view="Perspective", eye=eye, target=target, lens=40)
    shot(name)
    if zebra:
        call("select", ids=zebra)
        call("run_command", command="Zebra")
        call("send_input", key="Enter")
        call("run_command", command="SelNone")
        shot(name + "_zebra")
        call("run_command", command="ZebraOff")


try:
    st = ctl({"cmd": "state"})
    check(isinstance(st, dict), "the test instance answers", st)
    call("run_command", command="Units Scale=No Millimeters")

    # ---- a Hadid-like ribbon pavilion: dry run, then the run
    clear()
    pts = [[0, 0, 0], [14000, 0, 300], [24000, 0, 4000], [27000, 0, 10000], [36000, 0, 13000], [50000, 0, 11500], [60000, 0, 5000], [66000, 0, 0]]
    t = call("intent", op="ribbon", points=pts, width=12000, end_width=20000, thickness=400, twist=25, dry_run=True)
    check("dry run" in t and "FlowRibbon" in t, "ribbon dry run", t)
    check(len(objects()) == 0, "the dry run leaves the model as it was", objects())
    t = call("intent", op="ribbon", points=pts, width=12000, end_width=20000, thickness=400, twist=25)
    check("intent ribbon done" in t and "closed solid" in t and "Check:" in t and "no self-intersection" in t, "the ribbon: a closed solid, checked", t)
    rib = intent_new(t)
    if rib:
        o = call("get_object", id=rib[-1])
        check("flow.made" in o and "FlowRibbon" in o and "flow.self_intersects" in o, "the check rides on the object (user text)", o)
    view("59b_ribbon_pavilion", [75000, -62000, 32000], [33000, 0, 5000], zebra=rib[-1:])

    # ---- a SubD blob museum from blocks, at their size
    clear()
    blocks = [{"min": [0, 0, 0], "max": [42000, 16000, 11000]}, {"min": [28000, 0, 0], "max": [42000, 38000, 11000]},
              {"min": [30000, 24000, 0], "max": [40000, 36000, 24000]}, {"min": [-6000, 3000, 0], "max": [8000, 13000, 6000]}]
    t = call("intent", op="flow_blob", blocks=blocks, segments=2)
    check("intent flow_blob done" in t and "of the blocks' size" in t, "flow_blob: a SubD at the blocks' size", t)
    mm = re.search(r"(\d+)% x (\d+)% x (\d+)% of the blocks", t)
    check(mm is not None and min(int(x) for x in mm.groups()) >= 96, "kept within 4 % of the blocks' size each way", t)
    objs = objects()
    solids = [o for o in objs if o.get("kind") != "TextDot"]
    check(len(solids) == 1 and solids[0].get("kind") == "SubD", "one SubD, the boxes taken in", objs)
    view("59b_blob_museum", [-32000, -52000, 42000], [20000, 18000, 6000], zebra=[o["id"] for o in objs])

    # ---- a funicular-nudged shell roof
    clear()
    t = call("intent", op="shell_roof", supports=[[0, 0, 0], [32000, 0, 0], [34000, 28000, 0], [-2000, 26000, 0]], height=9000, nudge=60, thickness=160)
    check("intent shell_roof done" in t, "shell_roof", t)
    mm = re.search(r"within\) ([0-9.]+)% -> ([0-9.]+)%", t)
    check(mm is not None and float(mm.group(2)) < float(mm.group(1)), "nudged: the deviation from the compression-only form drops", t)
    check("Concept only" in t, "the concept-only line", t)
    view("59b_shell_roof", [-26000, -36000, 21000], [16000, 14000, 3000], zebra=intent_new(t)[-1:])

    # ---- flow_loft: plan curves at their heights to one smooth mass
    clear()
    secs = []
    for cmd in ["Rectangle 0,0,0 30000,18000,0", "Ellipse 15000,9000,10000 29000,9000,10000 15000,17000,10000",
                "Ellipse 16000,10000,22000 26000,10000,22000 16000,15000,22000", "Circle 17000,11000,30000 3500"]:
        secs += new_ids(call("run_command", command=cmd))
    check(len(secs) == 4, "four plan curves", secs)
    t = call("intent", op="flow_loft", sections=secs, dry_run=True)
    check("dry run" in t and len(objects()) == 4, "flow_loft dry run", t)
    t = call("intent", op="flow_loft", sections=secs)
    check("intent flow_loft done" in t and "one face" in t and "G2" in t and "closed solid" in t, "flow_loft: one G2 face, capped", t)
    view("59b_flow_loft_mass", [-30000, -45000, 30000], [15000, 9000, 14000], zebra=intent_new(t)[-1:])

    # ---- the guard: a section that crosses itself is refused, nothing left behind
    clear()
    eight = " ".join("%g,%g,0" % (10000 * math.sin(2 * math.pi * i / 24 + 0.37), 6000 * math.sin(2 * math.pi * i / 24 + 0.37) * math.cos(2 * math.pi * i / 24 + 0.37)) for i in range(24))
    a = new_ids(call("run_command", command="Polyline " + eight + " Close"))
    check(len(a) == 1, "a figure-eight section", a)
    call("select", ids=a)
    b = new_ids(call("run_command", command="Copy 0,0,0 0,0,8000 Enter"))
    before = len(objects())
    t = call("intent", op="flow_loft", sections=a + b)
    check("error" in t and "crosses itself" in t, "the guard refuses a form that crosses itself", t)
    check(len(objects()) == before, "nothing handed over", objects())

    # ---- a Gehry-like crumpled roof: panels coloured by bendability
    clear()
    rows = [[0, 5000, 6500, 1500], [2500, 9000, 9500, 3000], [2000, 8000, 9000, 2500], [0, 3000, 4000, 0]]
    t = call("run_command", command="SrfPtGrid 4 4 " + " ".join("%d,%d,%d" % (14000 * i, 10000 * j, rows[j][i]) for j in range(4) for i in range(4)))
    roof = new_ids(t)
    check(len(roof) == 1, "a rough roof surface", t)
    if roof:
        t = call("intent", op="crumple", id=roof[0], amount=75, size=3200)
        mm = re.search(r"(\d+) cold-bendable.*?(\d+) folded", t)
        check("intent crumple done" in t and mm is not None and int(mm.group(1)) > 0 and int(mm.group(2)) > 0, "crumple: bendable and folded panels", t)
        call("select", ids=roof)
        call("run_command", command="Hide")
        view("59b_crumpled_roof", [-22000, -34000, 34000], [21000, 15000, 4000], display="Rendered")

    # ---- a planarized dome (a hemisphere revolved from a quarter circle)
    clear()
    arc = new_ids(call("run_command", command="Arc 0,0,0 20000,0,0 0,0,20000"))
    if not arc:
        arc = new_ids(call("run_command", command="InterpCrv 20000,0,0 18478,0,7654 14142,0,14142 7654,0,18478 0,0,20000 Enter"))
    call("select", ids=arc)
    dome = new_ids(call("run_command", command="Revolve 0,0,0 0,0,10 360"))
    check(len(dome) == 1, "a dome", dome)
    if dome:
        call("select", ids=arc)
        call("run_command", command="Delete")
        t = call("intent", op="planarize", id=dome[0], size=3500)
        mm = re.search(r"(\d+) planar quads, (\d+) quads folded", t)
        check("intent planarize done" in t and mm is not None and int(mm.group(1)) > int(mm.group(2)), "planarize: mostly planar quads on a dome", t)
        check("Largest deviation from the surface" in t, "the deviation said", t)
        call("select", ids=dome)
        call("run_command", command="Hide")
        view("59b_planarized_dome", [-42000, -56000, 32000], [0, 0, 8000], display="Rendered")

    # ---- RuledSrf by hand, and undo
    clear()
    a = new_ids(call("run_command", command="Line 0,0,0 10000,0,0"))
    b = new_ids(call("run_command", command="Line 10000,6000,4000 0,6000,0"))
    call("select", ids=a + b)
    t = call("run_command", command="RuledSrf")
    check("RuledSrf" in t and "not developable" in t and "turned round" in t, "RuledSrf: lined up, twisted", t)
    t = call("undo")
    check(len(objects()) == 2, "undo takes it back", t)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
