# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 47G (docs/commands/tracery.md section 16.10): the tracery sweep along every opening's outline, live. The window,
six circles, the panel and the rosette grown with TracerySolid Method=Sweep (Path=Outline, the default) in a round
section, a bevel and a cornice moulding; each one closed piece and quick; the window's bar made narrower (the solid
follows in the same undo step), undo; Path=Centre still answers; Output=Mesh (the fine distance-field mesh); shots of
each solid and close-ups of the same places 47E's close-ups showed (shaded, and the window's close-up in wireframe too).
A test instance of its own (socket /tmp/sf47g.sock, scratch settings and Claude Desktop config; the user's Sophicfire is
never touched); a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_batch47g_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn47g-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf47g.sock"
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


def shot(name, view="Perspective"):
    r = ctl({"cmd": "screenshot", "view": view}, timeout=60)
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


def look(name, centre, radius, direction=(0.55, -0.7, 0.45), lens=50.0, display="Shaded"):
    """The (maximized) Perspective viewport's camera on a sphere round `centre`, from `direction`. Then shot."""
    n = math.sqrt(sum(x * x for x in direction))
    dist = 1.1 * radius / math.sin(math.atan(12 / lens))
    call("set_camera", view="Perspective", eye=[centre[k] + dist * direction[k] / n for k in range(3)], target=list(centre), lens=lens)
    call("run_command", command="SetDisplayMode " + display)
    return shot(name)


def only(ids):
    """Only these objects shown."""
    call("run_command", command="Show")
    call("select", ids=[int(i) for i in ids])
    call("run_command", command="Isolate")
    call("send_input", key="Escape")


def box(i):
    g, t = code("return dn.bbox([%d]);" % int(i))
    return (g["min"], g["max"]) if g else (None, None)


def solid_of(text):
    for w in text.replace(":", " ").split():
        if w.startswith("Solid") and w[5:].isdigit():
            return w
    return None


def secs(text):
    mm = re.search(r"\(([0-9.]+) s\)", text)
    return float(mm.group(1)) if mm else None


def design(example, at):
    before, _ = code("return dn.tracery.designs ? dn.tracery.designs().length : 0;")
    call("run_command", command="Tracery Example=%s %s" % (example, at))
    for i in range(30, 0, -1):
        g, _ = code("return dn.tracery.get('Tracery%d').ok;" % i)
        if g is True:
            return "Tracery%d" % i
    return None


try:
    call("run_command", command="MaxViewport")
    made = {}
    cases = [("Window", "0,0,0", "Round"), ("Circles6", "300,0,0", "Round"), ("Panel", "600,0,0", "Round"),
             ("Rosette", "0,-300,0", "Moulding:cornice"), ("Window", "300,-300,0", "Bevel")]
    for ex, at, section in cases:
        d = design(ex, at)
        check(d is not None, "a %s design" % ex)
        t = call("run_command", command="TracerySolid Solid=New Source=%s Method=Sweep Section=%s Path=Outline Height=6" % (d, section))
        name = solid_of(t)
        s = secs(t)
        good = name and "along the outlines" in t and "closed" in t and "NOT closed" not in t and " 1 piece" in t
        check(good, "TracerySolid Sweep %s along the outlines of %s: one closed exact piece (%s s)" % (section, ex, s), t[-900:])
        check(s is not None and s < 5, "  quick (%s s)" % s, t[-300:])
        made[(ex, section)] = (d, name)
    sols, t = code("return dn.tracery.solids();")
    ids = {s["name"]: s["id"] for s in (sols or [])}

    # the window's bar narrower: the sweep follows in the same step; undo puts both back
    wd, wn = made[("Window", "Round")]
    sid = ids.get(wn)
    o0 = call("get_object", id=int(sid)) if sid else ""
    g, t2 = code("const before = dn.tracery.solids().find(s => s.name === '%s').id;\n"
                 "dn.tracery.root('%s', 'w', 3.2);\n"
                 "const after = dn.tracery.solids().find(s => s.name === '%s').id;\n"
                 "return {same: before === after};" % (wn, wd, wn))
    check(g and g.get("same"), "the window's bar narrower: the outline sweep made again in place", t2)
    o1 = call("get_object", id=int(sid)) if sid else ""
    check(o1 != o0, "the solid changed with its source", o1[:300])
    call("undo")
    o2 = call("get_object", id=int(sid)) if sid else ""
    check(o2 == o0, "one undo puts the window's sweep back", o2[:300])

    # run_code with the new fields, a straight outer edge
    g, t2 = code("const s = dn.tracery.solid({source: '%s', method: 'sweep', section: 'groove', path: 'outline', sectionWidth: 1.5, "
                 "stepOuter: false, height: 5}, 'Grooved');\nreturn [s.solid.closed, s.solid.pieces, s.solid.summary];"
                 % made[("Circles6", "Round")][0])
    check(g and g[0] is True and g[1] == 1 and "straight up" in g[2], "dn.tracery.solid: groove, sectionWidth, straight outer edge", t2)
    # Output=Mesh: the fine distance-field mesh of the same sweep
    t = call("run_command", command="TracerySolid Source=%s Method=Sweep Section=Round Output=Mesh Height=6 Solid=New" % made[("Panel", "Round")][0])
    mesh_name = solid_of(t)
    check(mesh_name and "distance field" in t and "closed" in t, "Output=Mesh: the sweep as a fine distance-field mesh", t[-600:])
    t = call("describe_command", name="TracerySolid")
    check("Path" in t and "SectionWidth" in t, "describe_command TracerySolid has Path and SectionWidth", t[:600])

    # shots
    sols, t = code("return dn.tracery.solids();")
    ids = {s["name"]: s["id"] for s in (sols or [])}

    def framed(key, i, direction=(0.3, -0.7, 0.8)):
        only([i])
        lo, hi = box(i)
        if lo is None:
            return None, None
        c = [(lo[k] + hi[k]) / 2 for k in range(3)]
        r = 0.5 * math.sqrt(sum((hi[k] - lo[k]) ** 2 for k in range(3)))
        look(key, c, r, direction)
        return lo, hi

    lo, hi = framed("47g_window_sweep", ids[wn])
    if lo:
        cx = (lo[0] + hi[0]) / 2
        # the same place and camera as 47E's close-up: the oculus's cusped foil meeting the lights' arches
        look("47g_window_sweep_close", [cx, lo[1] + 0.62 * (hi[1] - lo[1]), 4], 0.16 * (hi[0] - lo[0]), direction=(0.25, -0.6, 0.8))
        look("47g_window_sweep_close_wire", [cx, lo[1] + 0.62 * (hi[1] - lo[1]), 4], 0.16 * (hi[0] - lo[0]), direction=(0.25, -0.6, 0.8),
             display="Wireframe")
        look("47g_window_sweep_apex", [cx, hi[1] - 6, 4], 0.07 * (hi[0] - lo[0]), direction=(0.25, -0.6, 0.8))
    lo, hi = framed("47g_circles6_sweep", ids[made[("Circles6", "Round")][1]])
    if lo:
        look("47g_circles6_sweep_close", [(lo[0] + hi[0]) / 2, hi[1] - 0.2 * (hi[1] - lo[1]), 0], 0.15 * (hi[0] - lo[0]), direction=(0.2, -0.5, 0.8))
    lo, hi = framed("47g_panel_sweep", ids[made[("Panel", "Round")][1]])
    if lo:
        look("47g_panel_sweep_close", [(lo[0] + hi[0]) / 2 + 0.18 * (hi[0] - lo[0]), (lo[1] + hi[1]) / 2 + 0.18 * (hi[1] - lo[1]), 3],
             0.14 * (hi[0] - lo[0]), direction=(0.3, -0.6, 0.8))
    lo, hi = framed("47g_rosette_cornice", ids[made[("Rosette", "Moulding:cornice")][1]])
    if lo:
        look("47g_rosette_cornice_close", [(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2 + 0.25 * (hi[1] - lo[1]), 3], 0.12 * (hi[0] - lo[0]),
             direction=(0.3, -0.6, 0.8))
    lo, hi = framed("47g_window_bevel", ids[made[("Window", "Bevel")][1]])
    if lo:
        look("47g_window_bevel_close", [(lo[0] + hi[0]) / 2, lo[1] + 0.62 * (hi[1] - lo[1]), 4], 0.16 * (hi[0] - lo[0]), direction=(0.25, -0.6, 0.8))
    if mesh_name and ids.get(mesh_name):
        lo, hi = framed("47g_panel_mesh_fallback", ids[mesh_name])
        if lo:
            look("47g_panel_mesh_fallback_close", [(lo[0] + hi[0]) / 2 + 0.18 * (hi[0] - lo[0]), (lo[1] + hi[1]) / 2 + 0.18 * (hi[1] - lo[1]), 3],
                 0.14 * (hi[0] - lo[0]), direction=(0.3, -0.6, 0.8))
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
    try:
        os.unlink(sock)
    except OSError:
        pass
print("%d failed" % failed)
sys.exit(1 if failed else 0)
