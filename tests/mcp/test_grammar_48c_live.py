# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 48C (docs/commands/grammar.md): the shape grammar live. IceRay by run_command (flat and extruded), Grammar
stepping, undoing and running a derivation with typed options, Show, run_code's dn.grammar (derive, start, a rule the
AI writes, replay, set), the document's undo, screenshots. A test instance of its own (socket /tmp/sf48c.sock, scratch
settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB or when
one call takes more than 90 s.

    python3 tests/mcp/test_grammar_48c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn48c-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf48c.sock"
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


def view(name, which="Top", display=None):
    call("run_command", command="SetView World " + which)
    if display:
        call("run_command", command="SetDisplayMode Mode=" + display)
    call("run_command", command="Zoom Extents")
    return shot(name)


try:
    # an ice-ray panel, flat, then one extruded beside it
    t = call("run_command", command="IceRay Width=600 Height=900 Size=120 Seed=1 BarWidth=8 Frame=22 Depth=0")
    check("Ice-ray lattice" in t and "IceRay1" in t, "IceRay makes a flat panel", t)
    t = call("run_command", command="IceRay Width=600 Height=900 Size=120 Seed=2 Depth=18 At=700,0,0")
    check("IceRay2" in t and "18 deep" in t, "IceRay Depth=18 extrudes it", t)
    g, t = code("const d = dn.grammar.get('IceRay2');\n"
                "return {steps: d.derivation.length, shapes: d.shapes.length, list: dn.grammar.list()};")
    check(g is not None and g.get("steps", 0) > 20 and g.get("shapes", 0) == g.get("steps", 0) + 1 and g.get("list") == ["IceRay1", "IceRay2"],
          "dn.grammar.get reads the derivation (pieces = cracks + 1)", t)
    for k, (seed, size) in enumerate([(3, 100), (4, 140), (5, 90)]):
        t = call("run_command", command="IceRay Width=600 Height=900 Size=%d Seed=%d Depth=%d At=%d,0,0" % (size, seed, 0 if k % 2 else 15, 1400 + 700 * k))
        check("IceRay%d" % (3 + k) in t, "IceRay seed %d size %d" % (seed, size), t)
    view("48c_iceray_top", "Top", "Shaded")
    view("48c_iceray_persp", "Perspective", "Shaded")

    # Grammar: step a new derivation, undo, run to the end, Show
    t = call("run_command", command="Grammar Load=ice-ray Name=Win Seed=4 Params=W:400,H:400,size:110 Step=3 At=0,1000,0")
    check("Win" in t and "3 applied" in t, "Grammar Load= Step=3", t)
    t = call("run_command", command="Grammar Name=Win Undo=1")
    g, t2 = code("return dn.grammar.get('Win').derivation.length;")
    check(g == 2, "Grammar Undo=1 takes one application back", t + "\n" + t2)
    t = call("run_command", command="Grammar Name=Win Apply=crack Shape=0")
    check("rewritten already" in t or "applies" in t or "no rule" in t.lower(), "a rule on a shape already rewritten is refused, said why", t)
    t = call("run_command", command="Grammar Name=Win Run=All")
    g, t2 = code("const r = dn.grammar.replay('Win');\nreturn {ok: r.ok, n: r.steps};")
    check(g is not None and g.get("ok") and g.get("n", 0) > 5, "Run=All, and the derivation replays to the same shapes", t + "\n" + t2)
    t = call("run_command", command="Grammar Name=Win Show=Yes")
    check("crack on ice" in t and "Live shapes" in t, "Grammar Show lists the derivation and shape ids", t[:600])

    # the two re-expressed recursions and a grammar the AI writes
    g, t = code("const f = dn.grammar.start('tangent-fill', {name: 'Fill', params: {R: 100, n: 4, levels: 2}, at: [0, -400, 0], steps: 'all'});\n"
                "const l = dn.grammar.derive('lot-split', {seed: 2});\n"
                "const mine = {id: 'bands', name: 'Bands', axiom: [{kind: 'rectangle', label: 'a', x0: 0, y0: 0, x1: 300, y1: 100}],\n"
                "  rules: [{name: 'cut', label: 'a', when: ['width > 40'], op: 'divide', params: {ratios: [1, 1.618], axis: 'long'}, out: ['a', 'b']}]};\n"
                "const c = dn.grammar.check(mine);\n"
                "const d = dn.grammar.start(mine, {name: 'Mine', at: [800, -400, 0], steps: 'all'});\n"
                "return {fill: f.derivation.length, lots: l.shapes.length, ok: c.ok, mine: d.derivation.length, objs: d.made.length};")
    check(g is not None and g.get("fill", 0) > 8 and g.get("lots", 0) > 4 and g.get("ok") and g.get("mine", 0) >= 2,
          "tangent-fill, lot-split and a grammar written in run_code", t)
    g, t = code("try { dn.grammar.check({id: 'x'}); return dn.grammar.check({id: 'x'}).problems.length; } catch (e) { return String(e); }")
    check(isinstance(g, int) and g > 0, "check names a grammar's problems", t)
    g, t = code("const before = dn.grammar.get('Win').shapes.length;\nconst s = dn.grammar.set('Win', {params: {size: 80}});\n"
                "return {before: before, after: dn.grammar.get('Win').shapes.length};")
    check(g is not None and g.get("after", 0) > g.get("before", 0), "set size:80 derives it afresh, smaller pieces", t)
    view("48c_all_top", "Top", "Shaded")

    # the document's undo: the last set taken back
    call("undo")
    g, t = code("return dn.grammar.get('Win').values.size;")
    check(g == 110, "undo restores the derivation (size 110)", t)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
