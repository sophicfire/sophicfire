# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 47B (docs/commands/tracery.md section 13): dragging tracery arcs and circles, live. The viewport's grips dragged
with synthetic mouse events through the control channel's tracery_ui (a derived circle let go of one relation and run
along its locus, the outer circle's rim dragged from a copy, an arc's end snapped onto where two circles meet, a tangent
chain's shared end, a hold switched by a right-click), with pictures of the dragging states; then the same done by an AI
through run_code's dn.tracery (handles, drag, value, hold, release, chain, explode) and undo through MCP. A test instance
of its own (socket /tmp/sf47b.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched);
a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_batch47b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn47b-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf47b.sock"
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


def shot(name, view=None):
    r = ctl({"cmd": "screenshot"} if view is None else {"cmd": "screenshot", "view": view}, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    print("     (no picture: %s)" % str(r)[:200])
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


def ui(**req):
    req["cmd"] = "tracery_ui"
    req.setdefault("viewport", "Top")
    return ctl(req)


def frame(graph):
    """The Top view framed on one graph's curves (selected, ZoomSelected, then nothing selected)."""
    ids, t0 = code("return dn.tracery.get('%s').objects.map(o => o.id);" % graph)
    if ids:
        call("select", ids=ids)
        call("run_command", command="ZoomSelected")
        call("run_command", command="SelNone")


def kinds(r):
    return sorted({mk.get("kind") for mk in r.get("markers", [])})


try:
    # ---- the graphs, made by run_code
    g, t = code("dn.tracery.set('Rose', {example: 'trefoil'});\n"
                "dn.tracery.set('Arc', 'A = point 160 -40\\nB = point 260 -40\\nCA = circle A 60\\nCB = circle B 60\\n"
                "P = point 150 60\\nQ = point 230 110\\nH = apex P Q 18\\nK = circle3 P H Q\\na: arc K from P to Q via:H\\n"
                "ca: circle CA\\ncb: circle CB');\n"
                "dn.tracery.set('Path', 'O = point 0 0');\n"
                "dn.tracery.chain('Path', {prefix: 'c', start: [-180, -150], angle: 60, ends: [[-120, -90], [-40, -130], [30, -80]]});\n"
                "return dn.tracery.list();")
    check(g is not None and sorted(g) == ["Arc", "Path", "Rose"], "three graphs made", t)
    call("run_command", command="SetView World Top")
    call("run_command", command="MaxViewport")
    frame("Rose")

    # ---- the trefoil: a copy's grips, hovered
    h = ui(op="handles", graph="Rose", key="foil#1")
    ids = [x["id"] for x in h.get("handles", [])]
    check({"centre:F", "radius:Outer", "centre:Outer", "fixed:T"} <= set(ids), "a foil copy shows its grips", h)
    F = next((x for x in h.get("handles", []) if x["id"] == "centre:F"), {})
    check(F.get("dof") == 0 and not F.get("editable"), "the foil's centre is determined (0 freedoms)", F)
    ui(op="hover", handle="centre:F")
    shot("47b_1_foil_handles_hover_determined")
    ui(op="hover", handle="radius:Outer")
    shot("47b_2_outer_rim_hover")

    # ---- Alt: let go of one relation, run along the locus (picture mid-drag), then released for good
    r = ui(op="drag", graph="Rose", key="foil#1", handle="centre:F", alt=True, to=[-60, 2], steps=30, release=False)
    check(r.get("ok") and {"locus", "released", "touch"} <= set(kinds(r)), "Alt-drag: locus, released relation and kept tangent points shown", r)
    check(r.get("frames", {}).get("mean_ms", 99) < 40, "a drag frame is quick", r.get("frames"))
    shot("47b_3_release_locus_drag")
    r2 = ui(op="release")
    g, t = code("const g = dn.tracery.get('Rose');\nreturn g.items.find(i => i.name === 'F').line;")
    check(g is not None and g.startswith("F = tangent") and len(g.split()) >= 6, "after the drag F keeps two relations and a radius", t)
    call("undo")

    # ---- the outer rim from a copy: every foil follows, one undo step
    r = ui(op="drag", graph="Rose", key="foil#2", handle="radius:Outer", to=[-120, -69.28], steps=24, release=False)
    shot("47b_4_outer_rim_drag")
    ui(op="release")
    g, t = code("return dn.tracery.get('Rose').items.find(i => i.name === 'R').line;")
    check(g is not None and "R = number 13" in g, "R follows the rim (about 138)", t)
    call("undo")
    g, t = code("return dn.tracery.get('Rose').items.find(i => i.name === 'R').line;")
    check(g is not None and g.startswith("R = number 100"), "one undo puts R back", t)

    # ---- an arc's end snapped onto where CA and CB meet: a relation
    frame("Arc")
    h = ui(op="handles", graph="Arc", key="a")
    ids = [x["id"] for x in h.get("handles", [])]
    check({"point:P", "point:Q", "rise:H"} <= set(ids), "a rise arc shows its ends and the rise grip", ids)
    ui(op="hover", handle="rise:H")
    shot("47b_5_rise_arc_hover")
    top = (60 ** 2 - 50 ** 2) ** 0.5 - 40
    r = ui(op="drag", graph="Arc", key="a", handle="point:P", to=[210.6, top + 0.8], steps=20, release=False)
    check("snap" in kinds(r), "near the meeting point: the snap shows", r)
    shot("47b_6_snap_meet")
    ui(op="release")
    g, t = code("return dn.tracery.get('Arc').items.find(i => i.name === 'P').line;")
    check(g is not None and g.startswith("P = meet CA CB"), "the end is a meet step now", t)
    # it follows: CA grows
    g, t = code("dn.tracery.line('Arc', 'CA = circle A 75');\nconst P = dn.tracery.get('Arc').items.find(i => i.name === 'P');\nreturn P.value.p;")
    check(g is not None and abs(g[0] - 210) > 1, "the end follows the meeting point when CA grows", t)
    # the rise grip dragged: the arc bulges more, h kept while an end moves
    r = ui(op="drag", graph="Arc", key="a", handle="rise:H", to=[200, 130], steps=16, release=True)
    check(r.get("undo_steps") == 1, "one undo step for the drag", r.get("undo_steps"))
    r = ui(op="hold", graph="Arc", key="a", handle="point:Q")
    check(r.get("hold") == "radius", "a right-click switches the hold (rise -> radius)", r)
    r = ui(op="drag", graph="Arc", key="a", handle="point:Q", to=[250, 60], steps=16, release=False)
    shot("47b_7_radius_hold_end_drag")
    ui(op="release")

    # ---- the tangent chain: its shared end dragged, G1 kept; the start direction
    frame("Path")
    h = ui(op="handles", graph="Path", key="c1")
    ids = {x["id"]: x for x in h.get("handles", [])}
    check("turn:c_t1" in ids and not ids["turn:c_t1"]["editable"], "a later arc's start follows the one before (G1)", ids.get("turn:c_t1"))
    r = ui(op="drag", graph="Path", key="c1", handle="point:c_p2", to=[-30, -60], steps=20, release=False)
    shot("47b_8_chain_drag")
    ui(op="release")
    g, t = code("const g = dn.tracery.get('Path');\n"
                "const c = n => g.products.find(p => p.name === n).curves[0];\n"
                "const tan = (k, a) => { const s = k.sweep_deg > 0 ? 1 : -1; const r = a * Math.PI / 180; return [-Math.sin(r) * s, Math.cos(r) * s]; };\n"
                "const a = c('c0'), b = c('c1');\n"
                "const ea = tan(a, a.start_deg + a.sweep_deg), sb = tan(b, b.start_deg);\n"
                "return Math.hypot(ea[0] - sb[0], ea[1] - sb[1]);")
    check(g is not None and g < 1e-9, "the chain is still G1 at the dragged end", t)

    # ---- the AI's way: handles, drag, value, hold, release, chain, explode
    g, t = code("const h = dn.tracery.handles('Rose', 'foil');\n"
                "const d = dn.tracery.drag('Rose', 'foil', 'centre:F', [0, 40], {release: 'M2'});\n"
                "const v = dn.tracery.value('Arc', 'a', 'point:Q', [260, 40]);\n"
                "const ho = dn.tracery.hold('Arc', 'a', 'tangent');\n"
                "const rel = dn.tracery.release('Rose', 'F', 'M1');\n"
                "const after = dn.tracery.handles('Rose', 'foil').handles.find(x => x.id === 'centre:F');\n"
                "return {hold: h.hold, n: h.handles.length, note: d.note, dof: after.dof, arcHold: dn.tracery.handles('Arc', 'a').hold};")
    check(g is not None and g.get("hold") == "derived" and g.get("dof") == 2 and g.get("arcHold") == "tangent" and "let go of M2" in (g.get("note") or ""),
          "run_code: handles, drag with release, value, hold, release", t)
    g, t = code("const r = dn.tracery.explode('Path');\nreturn {n: r.exploded, list: dn.tracery.list()};")
    check(g is not None and g.get("n") == 3 and "Path" not in g.get("list", []), "explode: the chain's curves are plain NURBS", t)
    t = call("undo")
    g, t2 = code("return dn.tracery.list();")
    check(g is not None and "Path" in g, "undo brings the graph back", t + "\n" + t2)
    shot("47b_9_after_ai")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
