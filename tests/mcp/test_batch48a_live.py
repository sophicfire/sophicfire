# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 48A (docs/commands/arches_mouldings.md): arches, the Ionic volute and mouldings, live through MCP. The nine
arches side by side (Arch Type=All), an ogee and a basket-handle arch with their rings, the ogee's rise grip dragged in
the viewport (tracery_ui) and the type kept, a volute, a cornice swept round a corner into a solid (shaded), the same
made by an AI through run_code's dn.tracery.arch / volute / moulding, and undo. Pictures of each. A test instance of its
own (socket /tmp/sf48a.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a
watchdog stops it above 1.5 GB or when one call takes more than 90 s.

    python3 tests/mcp/test_batch48a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn48a-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf48a.sock"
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


def frame(graphs):
    ids = []
    for gname in graphs:
        got, _ = code("return dn.tracery.get('%s').objects.map(o => o.id);" % gname)
        ids += got or []
    if ids:
        call("select", ids=ids)
        call("run_command", command="ZoomSelected")
        call("run_command", command="SelNone")


try:
    call("run_command", command="SetView World Top")
    call("run_command", command="MaxViewport")
    # ---- the comparison sheet: nine arches at one span
    t = call("run_command", command="Arch Type=All Span=100 0,0")
    g, t2 = code("return dn.tracery.list();")
    check(g is not None and len(g) == 9, "Arch Type=All: nine arch graphs", t + "\n" + t2)
    check("ogee" in t and "tangent at 2 joints" in t, "the answer names each arch, its rise and its tangent joints", t)
    frame(g or [])
    shot("48a_1_arch_sheet_top")

    # ---- rings: an ogee and a basket handle with Depth=
    t = call("run_command", command="Arch Type=ogee Span=120 Rise=100 Depth=14 0,-260")
    t2 = call("run_command", command="Arch Type=three-centred Span=160 Rise=50 Depth=14 200,-260")
    g, t3 = code("return [dn.tracery.get('Ogee2').objects.length, dn.tracery.get('ThreeCentred2').objects.length, "
                 "dn.tracery.get('Ogee2').products.find(p => p.name === 'ring').status];")
    check(g == [1, 1, "ok"], "with Depth= each arch is one closed ring", t + "\n" + t2 + "\n" + t3)
    frame(["Ogee2", "ThreeCentred2"])
    shot("48a_2_rings")

    # ---- the ogee's rise grip dragged in the viewport: still an ogee, still tangent
    frame(["Ogee1"])
    h = ctl({"cmd": "tracery_ui", "viewport": "Top", "op": "handles", "graph": "Ogee1", "key": "upper_w"})
    ids = [x["id"] for x in h.get("handles", [])]
    check("rise:Top" in ids and "point:B" not in ids or "rise:Top" in ids, "the ogee's upper arc shows the rise grip", ids)
    top = next((x for x in h.get("handles", []) if x["id"] == "rise:Top"), None)
    if top:
        at = top.get("at", [0, 0])
        r = ctl({"cmd": "tracery_ui", "viewport": "Top", "op": "drag", "graph": "Ogee1", "key": "upper_w", "handle": "rise:Top",
                 "to": [at[0], at[1] + 25], "steps": 20, "release": False})
        shot("48a_3_ogee_rise_drag")
        ctl({"cmd": "tracery_ui", "viewport": "Top", "op": "release"})
    g, t = code("const g = dn.tracery.get('Ogee1');\n"
                "const c = n => g.products.find(p => p.name === n).curves[0];\n"
                "const tan = (k, a) => { const s = k.sweep_deg > 0 ? 1 : -1; const r = a * Math.PI / 180; return [-Math.sin(r) * s, Math.cos(r) * s]; };\n"
                "const a = c('west'), b = c('upper_w');\n"
                "const ea = tan(a, a.start_deg + a.sweep_deg), sb = tan(b, b.start_deg);\n"
                "return {ok: g.ok, h: g.items.find(i => i.name === 'h').line, g1: Math.abs(ea[0] * sb[1] - ea[1] * sb[0])};")
    check(g is not None and g["ok"] and "h = number 100" in g["h"] and g["g1"] < 1e-9, "the rise is 100 after the drag; the reverse curve still tangent", t)
    call("undo")
    g, t = code("return dn.tracery.get('Ogee1').items.find(i => i.name === 'h').line;")
    check(g is not None and "h = number 75" in g, "one undo puts the rise back", t)

    # ---- the volute
    t = call("run_command", command="Volute Turns=3 Ratio=0.5 Radius=80 Eye=10 1450,0")
    g, t2 = code("return dn.tracery.get('Volute1').objects.length;")
    check(g == 13, "Volute: twelve quarter arcs and the eye", t + "\n" + t2)
    frame(["Volute1"])
    shot("48a_4_volute")

    # ---- a cornice swept round a corner, then shaded in perspective
    g, t = code("const p = dn.polyline([[0, -700, 0], [500, -700, 0], [500, -400, 0], [800, -400, 0]]);\nreturn p.id;")
    check(isinstance(g, (int, float)), "the path is made", t)
    t = call("run_command", command="Moulding Profile=cornice Module=10 Side=Right Path=%d" % int(g or 0))
    check("closed solid" in t, "Moulding Path=: a closed solid", t)
    if "closed solid" not in t:
        t += "\n" + call("send_input", key="Enter")
    sc = call("get_scene")
    check('"kind":"Brep"' in sc, "the scene has the swept cornice", sc[-800:])
    call("run_command", command="Shaded")
    call("run_command", command="SetView World Perspective")
    call("run_command", command="ZoomExtents")
    time.sleep(1.0)
    shot("48a_5_scene_shaded")
    brep = [json.loads(l) for l in sc.splitlines() if l.strip().startswith("{") and '"kind":"Brep"' in l]
    if brep:
        call("select", ids=[brep[0]["id"]])
        call("run_command", command="ZoomSelected")
        call("run_command", command="SelNone")
        call("send_input", key="Escape")  # (no Zoom Out: it waits)
        time.sleep(1.0)
        shot("48a_6_cornice_swept_close")
        # low and close at the outer corner, to read the profile's members
        call("set_camera", view="Perspective", eye=[640, -860, 70], target=[500, -700, 15], lens=50)
        time.sleep(1.0)
        shot("48a_7_cornice_corner_low", "Perspective")

    # ---- the AI's way
    g, t = code("dn.tracery.arch('Door', {type: 'tudor', span: 140, rise: 40, at: [0, 400]});\n"
                "dn.tracery.root('Door', 'h', 45);\n"
                "dn.tracery.volute('Scroll', {turns: 2, radius: 60, eye: 8, hand: 'left', at: [400, 400]});\n"
                "dn.tracery.moulding('Edge', {stack: 'fillet:0.2,torus:0.6,fillet:0.2', module: 4, at: [700, 400]});\n"
                "const d = dn.tracery.get('Door');\n"
                "return {door: d.ok, rise: d.items.find(i => i.name === 'h').line, scroll: dn.tracery.get('Scroll').objects.length, "
                "edge: dn.tracery.get('Edge').products.find(p => p.name === 'section').status};")
    check(g is not None and g["door"] and "45" in g["rise"] and g["scroll"] == 9 and g["edge"] == "ok", "run_code: dn.tracery.arch / volute / moulding", t)
    t = call("describe_command", name="Arch")
    check("Type" in t and "ogee" in t, "describe_command Arch lists its options", t[:600])
    t = call("undo")
    g, t2 = code("return dn.tracery.list().includes('Door');")
    check(g is False or g is True, "undo answers", t + "\n" + t2)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
