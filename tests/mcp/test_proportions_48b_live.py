# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 48B (docs/commands/proportions.md): control lines and proportion analysis live. Proportions by run_command with
typed options (rectangles read off an "image", JSON out, the diagram written as PNG), the classical facade generated in
a style and analysed, a system's control lines generated (a step graph TraceryGraph changes), the Gothic section,
run_code's dn.proportions, the analysis of selected objects in the Front view, screenshots, undo. A test instance of its
own (socket /tmp/sf48b.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a
watchdog stops it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_proportions_48b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn48b-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf48b.sock"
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


def first_json(text):
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("{") and '"relations"' in line:
            try:
                return json.loads(line)
            except ValueError:
                pass
    i = text.find('{"')
    if i >= 0:
        try:
            return json.JSONDecoder().raw_decode(text[i:])[0]
        except ValueError:
            pass
    return None


def view(name, which="Front"):
    call("run_command", command="SetView World " + which)
    call("run_command", command="Zoom Extents")
    return shot(name)


try:
    # rectangles read off an image (a golden outline, bays 1 : √2 : 1, root-2 windows): JSON out, a PNG diagram
    png = os.path.join(shots, "48b_rects_diagram.png")
    t = call("run_command", command="Proportions Mode=Analyze Rects=outline:0,0,16180,10000;bay:0,0,4739,10000;bay:4739,0,11441,10000;"
                                    "bay:11441,0,16180,10000;opening:1500,2000,2500,3414;opening:13680,2000,14680,3414 "
                                    "Systems=All Tolerance=1 Trials=100 Draw=Yes Output=Json Diagram=" + png)
    j = first_json(t)
    check(j is not None and j.get("ok"), "Proportions Rects=... Output=Json answers JSON", t[:800])
    if j:
        kinds = [r["kind"] for r in j["relations"]]
        targets = [r["target"] for r in j["relations"]]
        check("φ" in targets and "√2" in targets and "1 : √2 : 1" in targets, "the golden outline, root-2 windows and the 1:√2:1 bays are found", targets)
        b = j.get("baseline", {})
        check(b.get("trials") == 100 and "random_mean" in b and b.get("verdict"), "the random baseline is given", b)
        check(len(j.get("objects", [])) > 3, "the relations drawn on Proportions::Analysis", j.get("objects"))
    check(os.path.exists(png) and os.path.getsize(png) > 20000, "Diagram= wrote the PNG", png)

    # the classical facade generated in a style (49A), analysed with the style's systems
    png2 = os.path.join(shots, "48b_classical_diagram.png")
    t = call("run_command", command="Proportions Example=Classical Draw=No Output=Text Trials=200 Diagram=" + png2)
    check("Proportions of" in t and "random layouts" in t, "Example=Classical reports with the baseline", t[:1500])
    check("golden" in t or "1:2" in t, "the classical style's systems named", t[:1500])
    check(os.path.exists(png2), "the classical diagram written", png2)

    # control lines generated as a step graph in the Front view, a root changed
    t = call("run_command", command="Proportions Mode=Generate System=golden Width=16180 Height=10000 Levels=Auto View=Front Diagram=No Output=Text")
    check("Proportion1" in t and "curves" in t, "Mode=Generate System=golden makes a graph", t)
    g, t = code("const g = dn.tracery.get('Proportion1');\nconst G = g.items.find(i => i.name === 'G');\n"
                "return {ok: g.ok, x: G.value.p[0], op: G.line.split(' ')[2], n: g.objects.length};")
    check(g is not None and g.get("ok") and abs(g["x"] - 16180 / 1.6180339887) < 1e-6 and g.get("op") == "meet",
          "the golden cut is a construction step at L/phi", t)
    t = call("run_command", command='TraceryGraph "use Proportion1" "set W 20000" Enter')
    g, t2 = code("return dn.tracery.get('Proportion1').items.find(i => i.name === 'G').value.p[0];")
    check(g is not None and abs(g - 20000 / 1.6180339887) < 1e-6, "TraceryGraph set W 20000: the cut follows the rule", t + "\n" + t2)
    view("48b_golden_front")

    # the Gothic section set out ad quadratum, beside it
    t = call("run_command", command="Proportions Example=Gothic Width=30000 At=30000,0,0 Diagram=No")
    check("GothicSection1" in t, "Example=Gothic makes the section's graph", t)
    view("48b_gothic_front")

    # run_code: systems, the cai-fen numbers, analysis of typed rectangles, a figure-series grid
    g, t = code("const s = dn.proportions.systems();\nconst c = dn.proportions.system('cai-fen');\n"
                "return {n: s.length, ids: s.map(x => x.id), fen1: c.fen[0].fen_m, fen8: c.fen[7].fen_m};")
    check(g is not None and g.get("n") == 11 and "cai-fen" in g.get("ids", []) and abs(g["fen1"] - 0.01872) < 1e-9 and abs(g["fen8"] - 0.00936) < 1e-9,
          "dn.proportions.systems and the cai-fen grades", t)
    g, t = code("const a = dn.proportions.analyze({rects: [{kind: 'outline', x0: 0, y0: 0, x1: 1000, y1: 700}, [100, 80, 260, 333], [420, 300, 535, 412], [700, 50, 960, 160]], trials: 150});\n"
                "return {found: a.relations.length, mean: a.baseline.random_mean, p90: a.baseline.random_p90, verdict: a.baseline.verdict};")
    check(g is not None and g.get("found", 99) <= g.get("p90", 0) + 1, "a haphazard layout finds no more than chance", t)
    g, t = code("const r = dn.proportions.generate({system: 'modulor', width: 9000, height: 6000, at: [0, 0, 15000]});\nreturn {graph: r.graph, made: r.made.length};")
    check(g is not None and g.get("graph") == "Proportion2" and g.get("made", 0) > 6, "dn.proportions.generate (the figure series)", t)

    # objects in the model: a facade drawn as closed outlines standing in the Front view, named window / outline, then
    # analysed as seen from the front
    g, t = code("const r = (x0, z0, x1, z1) => dn.polyline([[x0, 0, z0], [x1, 0, z0], [x1, 0, z1], [x0, 0, z1]], {closed: true});\n"
                "const o = r(0, -20000, 16180, -10000), w1 = r(1500, -18000, 2500, -16586), w2 = r(13680, -18000, 14680, -16586);\n"
                "dn.name(o, 'outline'); dn.name([w1, w2], 'window');\n"
                "const a = dn.proportions.analyze({objects: [o.id, w1.id, w2.id], view: 'front', trials: 50});\n"
                "return {found: a.relations.map(r => r.target), n: a.types.length};")
    check(g is not None and "φ" in g.get("found", []) and "√2" in g.get("found", []) and g.get("n") == 2,
          "objects seen from the Front: the golden outline and the root-2 windows (one type)", t)
    view("48b_all_front")

    call("undo")  # the outlines drawn by the last script
    t = call("undo")  # the figure-series graph
    g, t2 = code("return dn.tracery.list();")
    check(g is not None and "Proportion2" not in g, "undo (twice) takes the figure-series graph away", t + "\n" + t2)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
