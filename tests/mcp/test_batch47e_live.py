# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 47E (docs/commands/tracery.md section 16): tracery grown into solids, live. The three examples through
run_command (TracerySolid Example=Ring / Pendant / Panel), a design grown by typed options in each way (Steps, Sweep,
SDF), the cell's root changed (the solid follows in one undo step), TraceryCheck for jewellery and a panel with the cut
lines exported, run_code's dn.tracery solid / check / cutlines, screenshots of each solid and close-ups of junctions and
cusps (shaded), undo. A test instance of its own (socket /tmp/sf47e.sock, scratch settings and Claude Desktop config;
the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_batch47e_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import math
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn47e-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf47e.sock"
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


def look(name, centre, radius, direction=(0.55, -0.7, 0.45), lens=50.0, display="Shaded"):
    """The (maximized) Perspective viewport's camera on a sphere round `centre`, from `direction`. Then shot."""
    n = math.sqrt(sum(x * x for x in direction))
    dist = 1.1 * radius / math.sin(math.atan(12 / lens))
    call("set_camera", view="Perspective", eye=[centre[k] + dist * direction[k] / n for k in range(3)], target=list(centre), lens=lens)
    call("run_command", command="SetDisplayMode " + display)
    return shot(name, "Perspective")


def framed(name, ids, direction=(0.55, -0.7, 0.45), display="Shaded"):
    """Only these objects shown (Isolate; the close-ups after it see them alone too), framed, shot."""
    call("run_command", command="Show")
    call("select", ids=[int(i) for i in ids])
    call("run_command", command="Isolate")
    call("send_input", key="Escape")
    g, t = code("return dn.bbox([%s]);" % ", ".join(str(int(i)) for i in ids))
    if not g:
        print("     (no box: %s)" % t[:200])
        return None
    lo, hi = g["min"], g["max"]
    c = [(lo[k] + hi[k]) / 2 for k in range(3)]
    r = 0.5 * math.sqrt(sum((hi[k] - lo[k]) ** 2 for k in range(3)))
    look(name, c, r, direction, display=display)
    return lo, hi


def hide():
    """Hide what is selected; a Hide left waiting (nothing was selected) is let go."""
    call("run_command", command="Hide")
    call("send_input", key="Escape")


def solid_of(text):
    for w in text.replace(":", " ").split():
        if w.startswith("Solid") and w[5:].isdigit():
            return w
    return None


try:
    call("run_command", command="MaxViewport")
    # the three examples, apart
    places = {"Ring": "0,0,0", "Pendant": "200,0,0", "Panel": "0,400,0"}
    made = {}
    for ex, at in places.items():
        t = call("run_command", command="TracerySolid Example=%s At=%s" % (ex, at))
        name = solid_of(t)
        check(name and "closed" in t and "NOT closed" not in t and " 1 piece" in t, "TracerySolid Example=%s: one closed piece" % ex, t[-800:])
        made[ex] = name
    sols, t = code("return dn.tracery.solids();")
    check(sols and len(sols) == 3, "dn.tracery.solids lists three", t)
    ids = {s["name"]: s["id"] for s in (sols or [])}
    # the ring: whole, without its cylinder, and close
    if made.get("Ring"):
        rid = ids.get(made["Ring"])
        # only the solids: the patterns' bars, centre lines, construction and the cylinder hidden
        for layer in ("Tracery::Mapped", "Tracery::Bars", "Tracery::Skeleton", "Tracery::Construction"):
            call("run_command", command="SelLayer " + layer)
            hide()
        g, t = code("const s = dn.tracery.solids().find(x => x.name === '%s');\n"
                    "const p = dn.tracery.pattern(s.source);\n"
                    "return [p.spec.map.surface, p.spec.cut.boundary];" % made["Ring"])
        if g:
            call("select", ids=[int(i) for i in g if i])
            hide()
        lohi = framed("47e_ring", [rid])
        if lohi:
            lo, hi = lohi
            look("47e_ring_close", [hi[0] - 0.6, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2], 3.2, direction=(1, -0.3, 0.25))
        t = call("run_command", command="TraceryCheck Target=%s Use=Jewellery Metal=Gold18" % made["Ring"])
        check("jewellery" in t and "g in gold18" in t and "1 piece" in t, "TraceryCheck: the ring in 18k gold", t)
    if made.get("Pendant"):
        pid = ids.get(made["Pendant"])
        lohi = framed("47e_pendant", [pid], direction=(0.2, -0.5, 1.0))
        if lohi:
            lo, hi = lohi
            w = hi[0] - lo[0]
            look("47e_pendant_close", [(lo[0] + hi[0]) / 2 + 0.22 * w, (lo[1] + hi[1]) / 2 + 0.12 * w, 0.5], 0.16 * w, direction=(0.3, -0.6, 0.8))
        t = call("run_command", command="TraceryCheck Target=%s Use=Jewellery Metal=Silver" % made["Pendant"])
        check("smallest hole" in t and "g in silver" in t, "TraceryCheck: the pendant in silver", t)
        o = call("get_object", id=int(pid))
        check("mesh" in o.lower(), "the pendant is a mesh", o[:400])
    if made.get("Panel"):
        nid = ids.get(made["Panel"])
        lohi = framed("47e_panel", [nid], direction=(0.3, -0.8, 0.9))
        if lohi:
            lo, hi = lohi
            w = hi[0] - lo[0]
            look("47e_panel_close", [(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, 6], 0.1 * w, direction=(0.4, -0.7, 0.6))
            look("47e_panel_fade_corner", [lo[0] + 0.1 * w, lo[1] + 0.1 * w, 6], 0.12 * w, direction=(0.4, -0.7, 0.6))
        svg = os.path.join(scratch, "47e_panel_cut.svg")
        dxf = os.path.join(scratch, "47e_panel_cut.dxf")
        t = call("run_command", command="TraceryCheck Target=%s Use=Panel Tool=4 Export=%s" % (made["Panel"], svg))
        check("open area" in t and os.path.exists(svg), "TraceryCheck: the panel, cut lines as SVG", t)
        t = call("run_command", command="TraceryCheck Target=%s Use=Panel Export=%s" % (made["Panel"], dxf))
        check(os.path.exists(dxf) and "ARC" in open(dxf).read(), "TraceryCheck: cut lines as DXF with exact arcs", t)

    # a design grown by typed options, each way, apart
    t = call("run_command", command="Tracery Example=Window 0,-400,0")
    check("Bars:" in t or "Tracery" in t, "a window design", t)
    design = None
    g, t2 = code("return dn.tracery.solids().length;")
    for i in range(1, 20):
        g, t2 = code("return dn.tracery.get('Tracery%d').ok;" % i)
        if g is True:
            design = "Tracery%d" % i
    t = call("run_command", command="TracerySolid Source=%s Method=Steps Steps=3 Height=12" % design)
    steps = solid_of(t)
    check(steps and "closed" in t and "NOT closed" not in t, "TracerySolid Method=Steps on the window", t)
    g, t2 = code("const s = dn.tracery.solid({source: '%s', method: 'sweep', section: 'moulding:cornice', height: 8});\n"
                 "return [s.solid.name, s.solid.closed, s.solid.pieces, s.solid.id];" % design)
    check(g and g[1] is True and g[2] == 1, "dn.tracery.solid: a cornice section swept along the window, one closed piece", t2)
    sweep_id = g[3] if g else None
    t = call("run_command", command="Tracery Example=Circles6 300,-400,0")
    g, t2 = code("const n = dn.tracery.solids().length;\n"
                 "const d = dn.tracery.get('Tracery' + (%d + 1)).ok ? 'Tracery' + (%d + 1) : '';\n"
                 "return d;" % (int(design[7:]), int(design[7:])))
    circ = g or None
    t = call("run_command", command="TracerySolid Source=%s Method=SDF Profile=Round Height=5 Resolution=160 Output=Mesh" % circ)
    sdf = solid_of(t)
    check(sdf and "closed" in t and "NOT closed" not in t, "TracerySolid Method=SDF Profile=Round on six circles", t[-800:])
    sols, t = code("return dn.tracery.solids();")
    ids = {s["name"]: s["id"] for s in (sols or [])}
    call("run_command", command="Show")
    for layer in ("Tracery::Bars", "Tracery::Skeleton", "Tracery::Construction", "Tracery::Mapped"):
        call("run_command", command="SelLayer " + layer)
        hide()
    if sweep_id:
        call("select", ids=[int(sweep_id)])
        hide()
    for nm, key in ((sdf, "47e_circles_sdf"), (steps, "47e_window_steps")):
        if nm and ids.get(nm):
            framed(key, [ids[nm]], direction=(0.3, -0.7, 0.8))
    if steps and ids.get(steps):
        g, t2 = code("return dn.bbox([%d]);" % int(ids[steps]))
        if g:
            lo, hi = g["min"], g["max"]
            look("47e_window_steps_close", [(lo[0] + hi[0]) / 2, lo[1] + 0.62 * (hi[1] - lo[1]), 6], 0.16 * (hi[0] - lo[0]), direction=(0.25, -0.6, 0.8))
        call("select", ids=[int(ids[steps])])
        hide()
    if sweep_id:
        call("run_command", command="Show")
        for layer in ("Tracery::Bars", "Tracery::Skeleton", "Tracery::Construction", "Tracery::Mapped"):
            call("run_command", command="SelLayer " + layer)
            hide()
        if steps and ids.get(steps):
            call("select", ids=[int(ids[steps])])
            hide()
        framed("47e_window_sweep", [sweep_id], direction=(0.3, -0.7, 0.8))
        # close: the oculus's cusped foil meeting the lights' arches (the window's middle, up)
        g, t2 = code("return dn.bbox([%d]);" % int(sweep_id))
        if g:
            lo, hi = g["min"], g["max"]
            cx = (lo[0] + hi[0]) / 2
            look("47e_window_sweep_close", [cx, lo[1] + 0.62 * (hi[1] - lo[1]), 4], 0.16 * (hi[0] - lo[0]), direction=(0.25, -0.6, 0.8))
            look("47e_window_sweep_apex", [cx, hi[1] - 6, 4], 0.07 * (hi[0] - lo[0]), direction=(0.25, -0.6, 0.8))
    if sdf and ids.get(sdf):
        framed("47e_circles_sdf", [ids[sdf]], direction=(0.3, -0.7, 0.8))
        g, t2 = code("return dn.bbox([%d]);" % int(ids[sdf]))
        if g:
            lo, hi = g["min"], g["max"]
            look("47e_circles_sdf_close", [(lo[0] + hi[0]) / 2, hi[1] - 0.2 * (hi[1] - lo[1]), 0], 0.15 * (hi[0] - lo[0]), direction=(0.2, -0.5, 0.8))

    # the cell's bar narrower: the steps solid follows in the same undo step; one undo puts both back
    g0, _ = code("return dn.tracery.get('%s').spec.bar;" % design)
    sid = ids.get(steps)
    o0 = call("get_object", id=int(sid)) if sid else ""
    g, t2 = code("const before = dn.tracery.solids().find(s => s.name === '%s').id;\n"
                 "dn.tracery.root('%s', 'w', 4);\n"
                 "const after = dn.tracery.solids().find(s => s.name === '%s').id;\n"
                 "return {same: before === after};" % (steps, design, steps))
    check(g and g.get("same"), "the window's bar narrower: the solid made again in place", t2)
    o1 = call("get_object", id=int(sid)) if sid else ""
    check(o1 != o0, "the solid changed with its source", o1[:300])
    t = call("undo")
    g, t2 = code("return dn.tracery.get('%s').spec.bar;" % design)
    o2 = call("get_object", id=int(sid)) if sid else ""
    # get_object's first line is the model's revision, which goes on counting through a change and its undo: left out.
    same = [l for l in o2.splitlines() if not l.startswith("revision:")] == [l for l in o0.splitlines() if not l.startswith("revision:")]
    check(g == g0 and same, "one undo puts the window and its solid back", "bar %s (was %s)" % (g, g0))
    g, t2 = code("const c = dn.tracery.check('%s', {use: 'jewellery', metal: 'silver'});\n"
                 "const x = dn.tracery.cutlines('%s', {format: 'dxf'});\n"
                 "return {pieces: c.pieces, weight: c.weight, dxf: x.text.indexOf('ARC') > 0, summary: c.summary};" % (steps, steps))
    check(g and g.get("pieces") == 1 and g.get("weight", 0) > 0 and g.get("dxf"), "dn.tracery.check and cutlines", t2)
    t = call("describe_command", name="TracerySolid")
    check("Method" in t and "Steps" in t and "SDF" in t, "describe_command TracerySolid", t[:400])
    t = call("describe_command", name="TraceryCheck")
    check("Use" in t and "Export" in t, "describe_command TraceryCheck", t[:400])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
