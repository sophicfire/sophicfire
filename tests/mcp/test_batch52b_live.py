# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 52B (docs/commands/structure.md): StructureFunicular live. A box-like roof, a dome and a saddle made by
run_command, StructureFunicular run on each with typed options through run_command, the numbers read from the answer
and from the objects' user strings (get_object), the blend on its own layer with the form unchanged, StructureSuggest
Deviation=Yes putting regular + skin first for the box, undo through MCP. A test instance of its own (socket
/tmp/sf52b.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it
above 1.5 GB or when one call takes more than 90 s. Screenshots of the deviation maps go to the shots folder.

    python3 tests/mcp/test_batch52b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn52b-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf52b.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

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
    res = r.get("result", {})
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]


def ctl(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def shot(name):
    r = ctl({"cmd": "screenshot"}, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def objects():
    """get_scene's rows (one JSON object a line)."""
    rows = []
    for line in call("get_scene").splitlines():
        if line.startswith("{"):
            try:
                rows.append(json.loads(line))
            except ValueError:
                pass
    return [r for r in rows if "id" in r]


def ids_on(layer_part):
    return [o["id"] for o in objects() if layer_part in str(o.get("layer", ""))]


def clear():
    call("run_command", command="SelAll")
    call("run_command", command="Delete")


def new_ids(t):
    m = re.search(r"new object ids: \[([^\]]*)\]", t)
    return [int(x) for x in m.group(1).replace(",", " ").split()] if m else []


def only_form(cmd):
    clear()
    t = call("run_command", command=cmd)
    ids = new_ids(t)
    return ids, t


def view(name):
    call("run_command", command="SetView World Perspective")
    call("run_command", command="Zoom Extents")
    shot(name)


try:
    st = ctl({"cmd": "state"})
    check(isinstance(st, dict), "the test instance answers", st)
    call("run_command", command="Units Scale=No Meters")

    # ---- a box-like roof: large deviation, regular + skin first
    ids, t = only_form("Box 0,0,0 40,40,0 6")
    check(len(ids) == 1, "a 40 x 40 x 6 m box", t)
    call("select", ids=ids)
    t = call("run_command", command="StructureFunicular Density=1000 Marks=3")
    check("StructureFunicular" in t and "nodes" in t and "ms" in t, "the answer reports nodes, rounds and time", t)
    check("Reading: large" in t, "the box reads large", t)
    check("Concept only" in t and "概念方案，需结构工程师确认" in t, "the concept-only line", t)
    mx = re.search(r"largest ([0-9.]+)% at ([-0-9.e,]+)", t)
    check(mx is not None and float(mx.group(1)) > 15, "the largest deviation and where", t)
    found = ids_on("Funicular")
    check(len(found) == 1, "the found form on Structure funicular::Funicular", objects())
    if found:
        o = call("get_object", id=found[0])
        check("struct.funicular.reading" in o and "large" in o and "struct.funicular.max_pct" in o, "the numbers in the user strings", o)
    check(len(ids_on("Deviation")) >= 2, "deviation bands on Structure funicular::Deviation")
    check(len(ids_on("Zones")) >= 1, "the zones outlined")
    check(len(ids_on("Marks")) == 3, "three marks")
    view("52b_box_deviation")
    call("select", ids=ids)
    t = call("run_command", command="StructureSuggest Deviation=Yes Regions=No")
    first = re.search(r"\n1\. [^\n]*?\(([a-z_]+), score", t)
    check(first is not None and first.group(1) == "regular_skin", "StructureSuggest Deviation=Yes: regular + skin first", t)
    check("Deviation from the compression-only form: large" in t, "the deviation line in StructureSuggest's report", t)

    # ---- a dome: Blend=50 on its own layer, the form unchanged
    ids, t = only_form("InterpCrv 15,0,0 13.86,0,5.74 10.61,0,10.61 5.74,0,13.86 0,0,15 Enter")
    check(len(ids) == 1, "a quarter circle (interpolated)", t)
    call("select", ids=ids)
    t = call("run_command", command="Revolve 0,0,0 0,0,10 360")
    dome = new_ids(t)
    check(len(dome) == 1, "a revolved dome", t)
    call("select", ids=ids)
    call("run_command", command="Delete")
    if dome:
        before = call("get_object", id=dome[0])
        call("select", ids=dome[:1])
        t = call("run_command", command="StructureFunicular Blend=50")
        check("Blended 50%" in t, "Blend=50 reported", t)
        check(len(ids_on("Blend")) == 1, "the blend on Structure funicular::Blend")
        after = call("get_object", id=dome[0])
        check(before == after, "the form itself unchanged")
        view("52b_dome_deviation")
        t = call("undo")
        check(len(ids_on("Blend")) == 0, "undo takes the run away", t)

    # ---- a freeform roof: two domes with a saddle between, its whole edge on the ground
    clear()
    rows = [[0, 0, 0, 0, 0], [0, 9, 4, 9, 0], [0, 12, 5, 12, 0], [0, 9, 4, 9, 0], [0, 0, 0, 0, 0]]
    pts = " ".join("%d,%d,%d" % (10 * i, 6 * j, rows[j][i]) for j in range(5) for i in range(5))
    t = call("run_command", command="SrfPtGrid 5 5 " + pts)
    free = new_ids(t)
    check(len(free) == 1, "a freeform roof", t)
    if free:
        call("select", ids=free)
        call("run_command", command="StructureFunicular")
        t = call("send_input", key="Enter")
        check("StructureFunicular" in t and "Reading:" in t, "the freeform read", t)
        print(t)
        view("52b_freeform_deviation")

    # ---- a saddle: the tension path
    clear()
    t = call("run_command", command="SrfPt -14,-14,8 14,-14,0 14,14,8 -14,14,0")
    sad = new_ids(t)
    check(len(sad) == 1, "a hypar by four corners", t)
    if sad:
        call("select", ids=sad)
        call("run_command", command="StructureFunicular")
        t = call("send_input", key="Enter")
        check("tension net" in t and "Reading: small" in t, "the saddle is compared with a tension net: small", t)
        view("52b_saddle_deviation")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
