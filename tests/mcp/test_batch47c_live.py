# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 47C (docs/commands/tracery.md section 14): tracery motifs live. The Tracery command by run_command with typed
options (the window example, an extruded rosette with history), set_history_value on the bars (the graph, its curves
and the bars follow), run_code's dn.tracery (motifs, motif expanded without adding, design added, a root changed and
the bars made again), screenshots, undo. A test instance of its own (socket /tmp/sf47c.sock, scratch settings and
Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB or when one call takes
more than 90 s.

    python3 tests/mcp/test_batch47c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn47c-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf47c.sock"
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


def view(name, top=True):
    call("run_command", command="SetView World " + ("Top" if top else "Perspective"))
    call("run_command", command="Zoom Extents")
    return shot(name)


try:
    # the classic window: an equilateral arch of two lancets, a cusped quatrefoil over them
    t = call("run_command", command="Tracery Example=Window 0,0,0")
    check("Bars:" in t and "openings" in t, "Tracery Example=Window makes trimmed bars", t)
    g, t = code("const g = dn.tracery.get('Tracery1');\n"
                "return {ok: g.ok, bars: g.bars, spec: g.spec, n: g.objects.length, lobe: !!g.products.find(p => p.name === 'lobe')};")
    check(g is not None and g.get("ok") and g.get("bars") and g.get("lobe") and g.get("spec", {}).get("frame") == 1,
          "dn.tracery.get reads the design (its bars and options)", t)
    call("run_command", command="SelNone")
    view("47c_window_top")

    # history on: an extruded rosette, then an option changed through the record
    call("run_command", command="History Record=Yes")
    t = call("run_command", command="Tracery Example=Rosette Depth=6 Layers=2 260,0,0")
    check("History recorded" in t and "extruded" in t, "an extruded rosette with history", t)
    g, t = code("const g = dn.tracery.get('Tracery2');\nreturn {bars: g.bars, n: g.spec.count};")
    bars = g.get("bars") if g else None
    check(bars and g.get("n") == 12, "the rosette's bars and count", t)
    if bars:
        o = call("get_object", id=int(bars))
        check("closed" in o.lower() or "solid" in o.lower(), "the extruded bars are a closed solid", o[:600])
        t = call("set_history_value", id=int(bars), key="count", value=8)
        g, t2 = code("const g = dn.tracery.get('Tracery2');\nreturn {n: g.spec.count, petals: g.objects.filter(o => o.key.startsWith('petal')).length, bars: g.bars};")
        check(g is not None and g.get("n") == 8 and g.get("petals") == 8 and g.get("bars") == bars,
              "set_history_value count=8: the graph, its curves and the same bars object follow", t + "\n" + t2)
    call("run_command", command="SelNone")
    call("run_command", command="SetDisplayMode Shaded")
    view("47c_rosette_extruded", top=False)

    # run_code: the motifs, one expanded without adding, a design added, a root changed
    g, t = code("const m = dn.tracery.motifs();\nreturn {motifs: m.motifs, examples: m.examples.map(e => e.name)};")
    check(g is not None and "mouchettes" in g.get("motifs", []) and "window" in g.get("examples", []), "dn.tracery.motifs()", t)
    g, t = code("const x = dn.tracery.motif({motif: 'foils', count: 5, cusps: true});\n"
                "return {ok: x.ok, openings: x.bars.openings, lines: x.text.split('\\n').length, structure: x.structure};")
    check(g is not None and g.get("ok") and g.get("openings") == 6 and g.get("lines", 0) > 20, "dn.tracery.motif expands a cusped cinquefoil (1 + 5 openings)", t)
    g, t = code("const r = dn.tracery.design({example: 'mouchettes2', at: [0, -220, 0]}, 'Pair');\n"
                "return {name: r.name, bars: r.bars, made: r.made.length};")
    check(g is not None and g.get("name") == "Pair" and g.get("bars") and g.get("made", 0) > 3, "dn.tracery.design adds the fish bladder pair", t)
    g, t = code("const before = dn.tracery.get('Pair').bars;\nconst r = dn.tracery.root('Pair', 'w', 9);\n"
                "return {changed: r.changed.length, same: dn.tracery.get('Pair').bars === before};")
    check(g is not None and g.get("same") and g.get("changed", 0) >= 1, "a root changed: the bars made again in place", t)
    view("47c_all_top")
    t = call("undo")
    g, t2 = code("return dn.tracery.get('Pair').spec.bar;")
    check(t2.find("5") >= 0, "undo puts the bar width back", t + "\n" + t2)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
