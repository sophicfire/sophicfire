# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 47D (docs/commands/tracery.md section 15): tracery pattern fields live. The four examples through run_command
(TraceryField Example=...), a field made by typed options, cut by a rectangle (TraceryCut Mode=Frame), put round a
cylinder (TraceryMap Mode=Ring), the cell's root changed (the field follows in one undo step), run_code's dn.tracery
field / cut / map / pattern, screenshots framed on each pattern (Top; the band in Perspective, shaded), undo. A test
instance of its own (socket /tmp/sf47d.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never
touched); a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_batch47d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn47d-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf47d.sock"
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


def shot(name, view):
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


def framed(name, ids, view="Top", display=None):
    """The (maximized) Perspective viewport's camera on these objects: straight down with a long lens (as a plan), or from
    the south-east above; tight on their box. Then shot."""
    import math
    g, t = code("return dn.bbox([%s]);" % ", ".join(str(int(i)) for i in ids))
    if not g:
        print("     (no box: %s)" % t[:200])
        return False
    lo, hi = g["min"], g["max"]
    c = [(lo[k] + hi[k]) / 2 for k in range(3)]
    w, h, d = hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]
    if view == "Top":
        lens = 200.0
        hx, hy = math.atan(18 / lens), math.atan(12 / lens)
        dist = 1.08 * max(w / 2 / math.tan(hx), h / 2 / math.tan(hy)) + d
        call("set_camera", view="Perspective", eye=[c[0], c[1] - dist * 1e-4, c[2] + dist], target=c, lens=lens)
    else:
        lens = 50.0
        r = 0.5 * math.sqrt(w * w + h * h + d * d)
        dist = 1.1 * r / math.sin(math.atan(12 / lens))
        v = [0.55, -0.7, 0.45]
        n = math.sqrt(sum(x * x for x in v))
        call("set_camera", view="Perspective", eye=[c[k] + dist * v[k] / n for k in range(3)], target=c, lens=lens)
    call("run_command", command="SetDisplayMode " + (display or "Shaded"))
    return shot(name, "Perspective")


def pattern(name):
    g, t = code("return dn.tracery.pattern('%s');" % name)
    return g or {}, t


try:
    call("run_command", command="MaxViewport")
    # the four examples, side by side
    places = {"Carlisle": "0,0,0", "Rosefade": "1700,200,0", "Rolled": "3700,200,0", "Ringband": "5600,200,0"}
    names = {}
    for ex, at in places.items():
        t = call("run_command", command="TraceryField Example=%s %s" % (ex, at))
        check("openings" in t and "Field" in t, "TraceryField Example=%s" % ex, t)
        names[ex] = "Field%d" % (len(names) + 1)
    p, t = pattern(names["Carlisle"])
    check(p.get("bars") and p.get("spec", {}).get("cut", {}).get("mode") == "frame", "the Carlisle panel is cut by its rectangle with a frame", t)
    framed("47d_carlisle_top", [p.get("bars")])
    p, t = pattern(names["Rosefade"])
    check(p.get("spec", {}).get("cut", {}).get("mode") == "fade", "the rose field fades towards its circle", t)
    framed("47d_rosefade_top", [p.get("bars")])
    p, t = pattern(names["Rolled"])
    check(p.get("spec", {}).get("field", {}).get("symmetry") == "roll", "the strip rolled into a ring (log-polar)", t)
    framed("47d_rolled_top", [p.get("bars")])
    p, t = pattern(names["Ringband"])
    mb = p.get("mappedBars")
    check(mb, "the band is on the cylinder", t)
    if mb:
        o = call("get_object", id=int(mb))
        check("polysurface" in o.lower() or "surface" in o.lower(), "the band on the cylinder is a trimmed polysurface", o[:500])
        framed("47d_ringband_perspective", [mb], view="Perspective", display="Shaded")
        cyl = pattern(names["Ringband"])[0].get("spec", {}).get("map", {}).get("surface")
        if cyl:
            call("select", ids=[int(cyl)])
            call("run_command", command="Hide")
            framed("47d_ringband_alone", [mb], view="Perspective", display="Shaded")
            call("run_command", command="Show")

    # typed options: a field, a cut, a map
    t = call("run_command", command="Tracery Example=Panel 0,-900,0")
    check("Bars:" in t, "a panel cell", t)
    t = call("run_command", command="TraceryField Symmetry=Wallpaper Group=P4m CountX=3 CountY=2 0,-1500,0")
    check("p4m wallpaper" in t and "copies" in t, "TraceryField by typed options (p4m)", t)
    g, t2 = code("return dn.tracery.patterns();")
    field = g[-1] if g else None
    check(field == "Field5", "dn.tracery.patterns lists the new field", t2)
    g, t2 = code("const r = dn.command('Rectangle -40,-1540,0 230,-1360,0');\n"
                 "const k = dn.tracery.cut('Field5', {mode: 'frame', boundary: r.id});\n"
                 "return {pieces: k.pattern.pieces, openings: k.pattern.openings};")
    check(g is not None and g.get("pieces") == 1, "dn.tracery.cut: framed, one piece", t2)
    framed("47d_typed_cut_top", [pattern("Field5")[0].get("bars")])
    g, t2 = code("const c = dn.command('Cylinder 0,-2600,0 120 200');\n"
                 "const f = dn.tracery.field({cell: 'Tracery5', symmetry: 'wallpaper', group: 'p1', ny: 1, at: [0, -2300, 0]}, 'Band');\n"
                 "const r = dn.tracery.map('Band', {mode: 'ring', surface: c.id});\n"
                 "return {periods: r.pattern.periods, gap: r.pattern.seamGap, mapped: r.pattern.mappedBars};")
    check(g is not None and g.get("periods", 0) >= 6 and g.get("gap", 1) < 0.01 and g.get("mapped"), "dn.tracery.map: a ring round the cylinder, seam closed", t2)

    # the cell's root changed: the fields made from it follow, one undo step
    g, t2 = code("const before = dn.tracery.pattern('Band').bars;\n"
                 "const r = dn.tracery.root('Tracery5', 'w', 9);\n"
                 "const p = dn.tracery.pattern('Band');\n"
                 "return {same: p.bars === before, changed: r.changed.length};")
    check(g is not None and g.get("same") and g.get("changed", 0) > 3, "a root of the cell changed: the band follows in place", t2)
    t = call("undo")
    g, t2 = code("return dn.tracery.get('Tracery5').spec.bar;")
    check("5" in t2, "one undo puts the cell and its fields back", t + "\n" + t2)
    mb = pattern("Band")[0].get("mappedBars")
    if mb:
        framed("47d_band_perspective", [mb], view="Perspective", display="Shaded")
    t = call("run_command", command="TraceryCut Pattern=Field1 Mode=Whole")
    check("whole" in t and "kept" in t, "TraceryCut Mode=Whole keeps whole cells", t)
    t = call("run_command", command="TraceryCut Pattern=Field5 Mode=Fade FadeDistance=60")
    check("fade" in t, "TraceryCut Mode=Fade", t)
    t = call("describe_command", name="TraceryMap")
    check("Ring" in t and "Periods" in t, "describe_command TraceryMap", t[:400])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
