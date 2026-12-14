# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 47A (docs/commands/tracery.md): the construction step graph live. TraceryGraph by run_command and send_input
(a trefoil from the example, a root changed, a step that fails and recovers), then run_code's dn.tracery (read every
step's status, change a root, read the drawing), undo through MCP. A test instance of its own (socket /tmp/sf47a.sock,
scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB or
when one call takes more than 90 s.

    python3 tests/mcp/test_batch47a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn47a-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf47a.sock"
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


def code(src):
    t = call("run_code", code=src)
    for line in t.splitlines():
        line = line.strip()
        if line.startswith("returned:"):
            try:
                return json.loads(line[len("returned:"):].strip()), t
            except ValueError:
                break
    return None, t


try:
    t = call("run_command", command="TraceryGraph")
    check("Tracery graph" in t, "TraceryGraph asks for a graph", t)
    t = call("send_input", text="new Rose trefoil")
    check("Tracery Rose" in t and "11 curves" in t, "new Rose trefoil: 11 curves", t)
    t = call("send_input", text="set R 150")
    check("11 curves" in t and "failed" not in t, "set R 150", t)
    t = call("send_input", text="F = tangent Outer M1 M2 in:Outer around:Outer near:A")
    check("Step F failed" in t and "keep their last valid shape" in t, "a step that cannot be made: marked, curves kept", t)
    t = call("send_input", text="F = tangent Outer M1 M2 in:Outer near:A")
    check("failed" not in t, "the step put right again", t)
    t = call("send_input", text="list")
    check("F = tangent Outer M1 M2 in:Outer near:A" in t, "list shows the steps", t)
    t = call("send_input", key="Enter")
    st = ctl({"cmd": "state"})
    check(not st.get("command"), "the command ended", st)

    g, t = code("const g = dn.tracery.get('Rose');\n"
                "return {ok: g.ok, n: g.items.length, F: g.items.find(i => i.name === 'F'), objects: g.objects.length, list: dn.tracery.list()};")
    check(g is not None and g.get("ok") and g.get("objects") == 11 and g.get("list") == ["Rose"], "run_code reads the graph", t)
    if g:
        F = g.get("F", {})
        r = F.get("value", {}).get("c", [0, 0, 0])[2]
        import math
        want = 150 * math.sin(math.pi / 3) / (1 + math.sin(math.pi / 3))
        check(abs(r - want) < 1e-9 and F.get("status") == "ok", "F's radius is R·sin(π/3)/(1+sin(π/3)) at R = 150", F)
    g, t = code("const r = dn.tracery.root('Rose', 'n', 5);\nreturn {made: r.made.length, summary: r.summary};")
    check(g is not None and g.get("made") == 6, "n = 5 through run_code: 6 more curves", t)
    g, t = code("const s = dn.tracery.svg('Rose');\nreturn {len: s.length, svg: s.startsWith('<svg')};")
    check(g is not None and g.get("svg"), "the drawing as SVG", t)
    call("run_command", command="SetView World Top")
    call("run_command", command="Zoom Extents")
    shot("47a_rose_n5")
    t = call("undo")
    g, t2 = code("return dn.tracery.get('Rose').objects.length;")
    check("11" in t2, "undo puts n = 3 back (11 curves)", t + "\n" + t2)
    shot("47a_rose_n3")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
