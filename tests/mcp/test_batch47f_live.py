# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 47F (docs/commands/tracery.md section 17): the construction plate, its replay, the four-stage spec and the
relations, live. A window design through run_command, TraceryDrawing written as PNG (the whole plate and a replay
stage), dn.tracery.plate's stages, relations tracery= and check tracery=, setSpec through run_code (what was made again),
a solid grown from a pattern and its plate (the stages end with the pattern and the solid), the plate window opened by
the command with its slider moved (a screenshot of the window), describe_command TraceryDrawing, describe_node of a
tracery node, get_guide topic=tracery, undo. A test instance of its own (socket /tmp/sf47f.sock, scratch settings and
Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB, when one call takes
more than 90 s or after 90 s with no call.

    python3 tests/mcp/test_batch47f_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn47f-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf47f.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after LIMIT_S with no call at all."""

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
            idle = not self.call_started and time.time() - self.last > LIMIT_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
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
    t = call("run_command", command="Tracery Example=Window 0,0,0")
    g, t2 = code("return dn.tracery.list();")
    design = g[-1] if g else None
    check(bool(design), "Tracery Example=Window made a design", t + t2)
    # the whole plate and one replay stage, as PNG (no window through MCP)
    whole = os.path.join(shots, "47f_window_plate.png")
    t = call("run_command", command="TraceryDrawing Target=%s File=%s" % (design, whole))
    check(os.path.exists(whole) and os.path.getsize(whole) > 20000, "TraceryDrawing File=...png writes the plate", t)
    stage = os.path.join(shots, "47f_window_stage8.png")
    t = call("run_command", command="TraceryDrawing Target=%s Stage=8 File=%s" % (design, stage))
    check(os.path.exists(stage) and "stages" in t, "a replay stage written", t)
    # run_code: the stages, the letters
    g, t = code("const p = dn.tracery.plate('%s', {stage: 2});\n"
                "return {count: p.count, kinds: p.stages.map(s => s.kind), letters: Object.keys(p.letters).length, svg: p.svg.length};" % design)
    check(g and g["count"] > 10 and g["kinds"][0] == "given" and g["kinds"][-1] == "bars" and g["letters"] > 3, "dn.tracery.plate stages and letters", t)
    # relations and check
    t = call("relations", tracery=design)
    check("holds" in t and "tangency" in t and "symmetry" in t and "bars" in t and "does NOT" not in t, "relations tracery= says the window holds", t)
    t = call("check", tracery=design, checks=["tracery"])
    check(t.startswith("tracery") and "pass" in t, "check tracery= passes", t)
    # the four-stage spec: a pattern from the design and a solid from the pattern; change the solid only, then the cell
    g, t = code("dn.tracery.design({example: 'circles6', at: [400, 0, 0]}, 'Six');\n"
                "dn.tracery.field({cell: 'Six', symmetry: 'wallpaper', group: 'p1', nx: 2, ny: 2, at: [400, 300, 0]}, 'SixPanel');\n"
                "dn.tracery.solid({source: 'SixPanel', method: 'steps', steps: 2}, 'SixSolid');\n"
                "return 1;")
    check(g == 1, "a design, a pattern from it and a solid from the pattern", t)
    g, t = code("const a = dn.tracery.setSpec('SixSolid', {solid: {height: 9}});\n"
                "return {a: a.spec.recomputed, spec: Object.keys(dn.tracery.spec('SixSolid'))};")
    g2, t2 = code("const b = dn.tracery.setSpec('SixSolid', {design: {bar: 5}});\nreturn {b: b.spec.recomputed};")
    if g and g2:
        g["b"] = g2["b"]
    t = t + t2
    check(g and g["a"] == ["solid:SixSolid"] and "design:Six" in g["b"] and "pattern:SixPanel" in g["b"] and "solid:SixSolid" in g["b"]
          and "pattern" in g["spec"] and "solid" in g["spec"], "setSpec makes again only what lies downstream", t)
    solid_plate = os.path.join(shots, "47f_solid_plate.png")
    t = call("run_command", command="TraceryDrawing Target=SixSolid File=%s" % solid_plate)
    check(os.path.exists(solid_plate), "the solid's plate", t)
    g, t = code("const p = dn.tracery.plate('SixSolid');\nreturn p.stages.slice(-3).map(s => s.kind);")
    check(g == ["bars", "pattern", "solid"], "the solid's stages end with the bars, the pattern and the solid", t)
    t = call("undo")
    g, t2 = code("return dn.tracery.get('Six').spec.bar;")
    check(g == 4, "one undo puts the bar back (circles6: 4)", t2)
    # the window with its slider, as TraceryDrawing opens it for a person (an MCP client gets no window: control's test hook)
    r = ctl({"cmd": "tracery_plate_ui", "name": design, "stage": 6})
    check(r.get("ok") and "Tracery plate" in r.get("opened", ""), "the plate window opens at stage 6", json.dumps(r)[:300])
    time.sleep(1.0)
    r = ctl({"cmd": "screenshot", "window": "traceryPlate"}, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, "47f_plate_window.png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
    check(r.get("ok"), "the plate window (screenshot)", json.dumps(r)[:300])
    # descriptions
    t = call("describe_command", name="TraceryDrawing")
    check("Stage" in t and "Panels" in t and "Letters" in t, "describe_command TraceryDrawing", t[:400])
    t = call("describe_node", kind="tracery.foilRing")
    check("Foil" in t and "Cusps" in t, "describe_node tracery.foilRing", t[:400])
    t = call("get_guide", topic="tracery")
    check("TraceryDrawing" in t and "relations" in t and "setSpec" in t, "get_guide topic=tracery", t[:400])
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
