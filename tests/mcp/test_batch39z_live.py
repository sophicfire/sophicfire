# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39Z (docs/commands/batch39_plan.md §39Z): the tool problems the chair test (build B) ran into, live in a test
instance of Sophicfire of its own (own short socket under /tmp, scratch settings, scratch Claude Desktop config; the
user's Sophicfire is never touched). A watchdog kills the instance above 1.5 GB or when one call takes over 90 s. Every
model is made here (B's frame curves are written out below).

1. MultiPipe waiting at its node prompt: node radii given with send_input, then send_input key=Enter: the pipe is made
   and nothing is left playing; with Cap=Round the feet's tips are on the curves' ends (z -13), not 12 above.
2. A reference mesh: select says why it cannot pick it and how to hide it; reference_mesh op=reference visible=false
   hides it (still a reference), visible=true shows it.
3. check deviation together=true: two boxes against one reference that is both: max 0; apart: each id's far side.
4. reference_image op=camera pairs=: pixels made from a known camera (the viewport's lens definition) give the camera
   back; set on the view, get_camera agrees; the view's own projection (view_proportions) agrees with the definition.
5. run_code: dn.delete(ids) deletes; dn.mesh with a face turned over, a non-manifold edge and a face with a corner
   twice says so, counted and where.

    python3 tests/mcp/test_batch39z_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path.insert(0, os.path.join(ROOT, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39z-")
sock = "/tmp/dn39z-%d.sock" % os.getpid()
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail).replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started = inst, 0.0, "", None
        self.stop_flag = False
        threading.Thread(target=self.loop, daemon=True).start()

    def rss(self):
        try:
            return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
        except (subprocess.CalledProcessError, ValueError, AttributeError):
            return 0.0

    def loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Full").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def run(line):
    return call("run_command", command=line)


def objects():
    t, _ = call("get_scene")
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def clear():
    call("send_input", key="Escape")
    objs = objects()
    if any(o.get("reference") for o in objs):
        call("reference_mesh", op="reference", on=False)
    if objs:
        run("SelAll")
        run("Delete")


def code(src, **kw):
    return call("run_code", code=src, **kw)


def returned(text):
    for line in text.splitlines():
        if line.startswith("returned:"):
            return json.loads(line.split(":", 1)[1])
    return None


# B's frame: the legs, arms, seat ring and back (chair_B_rebuild_run_code.js), mirrored in x.
HALF = [
    [[318, -378, -13], [318, -335, 200], [312, -275, 370], [306, -245, 445]],
    [[306, -245, 445], [336, -203, 505], [347, -165, 550], [342, -120, 585]],
    [[342, -120, 585], [340, -50, 640], [334, 0, 677], [322, 50, 697], [302, 100, 712], [280, 160, 724], [245, 222, 724]],
    [[300, -65, 462], [306, -75, 510], [322, -88, 550], [342, -120, 585]],
    [[306, -245, 445], [305, -160, 455], [300, -65, 462]],
    [[300, -65, 462], [280, 40, 458], [250, 135, 452], [205, 207, 445]],
    [[205, 207, 445], [204, 236, 395], [203, 300, 220], [210, 378, -13]],
    [[306, -245, 445], [150, -258, 450], [0, -262, 452]],
    [[205, 207, 445], [100, 222, 455], [0, 226, 458]],
    [[245, 222, 724], [212, 272, 768], [135, 320, 790], [0, 335, 798]],
    [[245, 222, 724], [205, 240, 696], [135, 270, 690], [0, 290, 690]],
]
CURVES = []
for c in HALF:
    CURVES.append(c)
    CURVES.append([[-p[0], p[1], p[2]] for p in c])

try:
    # 1. MultiPipe at its node prompt, then Enter.
    t, err = code("const cs = []; for (const p of %s) cs.push(dn.interpCurve(p).id); return cs;" % json.dumps(CURVES))
    ids = returned(t)
    check(not err and ids and len(ids) == 22, "1: B's 22 frame curves made", t[-300:])
    call("select", ids=ids)
    t, err = run("MultiPipe Radius=14 Sides=6 StrutSegments=1 Cap=Round FitToCurves=No")
    check(not err and "node" in t.lower(), "1: MultiPipe waits for nodes", t[-400:])
    started = time.time()
    for p, r in [([318, -378, -13], 10), ([-318, -378, -13], 10), ([210, 378, -13], 8), ([-210, 378, -13], 8), ([306, -245, 445], 32)]:
        call("send_input", text="%g,%g,%g" % tuple(p))
        call("send_input", text=str(r))
    nodes_s = time.time() - started
    started = time.time()
    t, err = call("send_input", key="Enter")
    enter_s = time.time() - started
    state, _ = call("get_state")
    st = json.loads(state[state.find("{"):]) if "{" in state else {}
    check(not err and "pipe made" in t, "1: send_input key=Enter makes the pipe (%.1f s; 5 node radii typed in %.1f s)" % (enter_s, nodes_s), t[-600:])
    check(not st.get("playing") and not st.get("running"), "1: nothing left playing or running after Enter", state[:400])
    subd = [o for o in objects() if o["kind"] == "SubD"]
    check(len(subd) == 1, "1: one SubD pipe", subd)
    if subd:
        lo = subd[0]["min"][2] if "min" in subd[0] else None
        if lo is None:
            g, _ = call("get_object", id=subd[0]["id"])
            mm = re.search(r'"min":\s*\[([^\]]+)\]', g)
            lo = float(mm.group(1).split(",")[2]) if mm else None
        check(lo is not None and abs(lo + 13) < 1.0, "1: Cap=Round: the feet's tips at the curves' ends, z -13 (got %s; it was about 0)" % lo)
    clear()

    # 2. A reference: not picked, hidden and shown with visible=.
    t, err = code("return dn.mesh([[0,0,0],[100,0,0],[100,100,0],[0,100,0],[0,0,100],[100,0,100],[100,100,100],[0,100,100]], "
                  "[[0,3,2,1],[4,5,6,7],[0,1,5,4],[1,2,6,5],[2,3,7,6],[3,0,4,7]]).id;")
    rid = returned(t)
    call("reference_mesh", op="reference", ids=[rid])
    t, err = call("select", ids=[rid])
    check("reference" in t and "visible=false" in t, "2: select says it is a reference and how to hide it", t)
    t, err = call("reference_mesh", op="reference", visible=False)
    o = [x for x in objects() if x["id"] == rid]
    check(not err and o and o[0].get("hidden") and o[0].get("reference"), "2: visible=false hides the reference, still a reference", (t, o))
    t, err = call("reference_mesh", op="reference", visible=True, ids=[rid])
    o = [x for x in objects() if x["id"] == rid]
    check(not err and o and not o[0].get("hidden") and o[0].get("reference"), "2: visible=true shows it again", (t, o))
    clear()

    # 3. check deviation together.
    t, err = code("const a = dn.box([0,0,0],[100,100,10]), b = dn.box([0,0,200],[100,100,210]);"
                  "const r = dn.mesh([[0,0,0],[100,0,0],[100,100,0],[0,100,0],[0,0,10],[100,0,10],[100,100,10],[0,100,10],"
                  "[0,0,200],[100,0,200],[100,100,200],[0,100,200],[0,0,210],[100,0,210],[100,100,210],[0,100,210]],"
                  "[[0,3,2,1],[4,5,6,7],[0,1,5,4],[1,2,6,5],[2,3,7,6],[3,0,4,7],"
                  "[8,11,10,9],[12,13,14,15],[8,9,13,12],[9,10,14,13],[10,11,15,14],[11,8,12,15]]);"
                  "return [a.id, b.id, r.id];")
    a, b, r = returned(t)
    call("reference_mesh", op="reference", ids=[r])
    t, err = call("check", ids=[a, b], against=[r], checks=["deviation"], together=True)
    mx = re.search(r"max deviation ([0-9.e+-]+)", t)
    check(not err and "together to" in t and mx and float(mx.group(1)) < 0.01, "3: together: the two boxes against the reference, max 0", t[:600])
    t, err = call("check", ids=[a, b], against=[r], checks=["deviation"])
    maxes = [float(x) for x in re.findall(r"max deviation ([0-9.e+-]+)", t)]
    check(maxes and min(maxes) > 150, "3: apart, each id's far side is the other box (%s)" % maxes, t[:400])
    clear()

    # 4. Camera from point pairs.
    cam, _ = call("get_camera", view="Perspective")
    cj = json.loads(cam[cam.find("{"):])
    vw, vh = cj["size"]
    eye, target, lens = [900.0, -1400.0, 650.0], [0.0, 0.0, 400.0], 60.0

    def sub(p, q):
        return [p[0] - q[0], p[1] - q[1], p[2] - q[2]]

    def dot(p, q):
        return sum(x * y for x, y in zip(p, q))

    def cross(p, q):
        return [p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]]

    def unit(p):
        n = math.sqrt(dot(p, p))
        return [x / n for x in p]

    d = unit(sub(target, eye))
    up = unit(sub([0, 0, 1], [x * d[2] for x in d]))
    right = cross(d, up)
    f = lens / 24.0 * min(vw, vh)  # the photo is the view's own size: drawn at 1 x

    def px(p):
        v = sub(p, eye)
        z = dot(v, d)
        return [vw / 2 + f * dot(v, right) / z, vh / 2 - f * dot(v, up) / z]

    pts = [[318, -378, 0], [-318, -378, 0], [210, 378, 0], [-210, 378, 0], [306, -245, 445], [-306, -245, 445], [0, 335, 798], [342, -120, 585]]
    pairs = [{"point": p, "pixel": px(p)} for p in pts]
    t, err = call("reference_image", op="camera", pairs=pairs, image_size=[vw, vh])
    lm = re.search(r"lens ([0-9.]+) mm", t)
    rm = re.search(r"RMS ([0-9.]+) px", t)
    check(not err and lm and abs(float(lm.group(1)) - lens) < 0.3 and rm and float(rm.group(1)) < 0.5,
          "4: op=camera pairs gives the lens back (%s) with a small miss" % (lm.group(1) if lm else None), t)
    cam, _ = call("get_camera", view="Perspective")
    cj = json.loads(cam[cam.find("{"):])
    e2 = cj.get("eye", [0, 0, 0])
    dd = unit(sub(cj.get("target", [0, 0, 0]), e2))
    check(abs(cj.get("lens", 0) - lens) < 0.3 and dot(dd, d) > math.cos(math.radians(0.2)) and math.dist(e2, eye) < 10,
          "4: the view's camera set to it (eye %s, lens %.2f)" % ([round(x) for x in e2], cj.get("lens", 0)), cam[:400])
    # The definition matches the view: a small box's middle where the definition puts it.
    t, err = code("return dn.box({center: [306, -245, 445], size: [6, 6, 6]}).id;")
    bid = returned(t)
    t, err = call("view_proportions", view="Perspective", ids=[bid])
    nums = {}
    i = t.rfind("numbers: ")
    if i >= 0:
        try:
            nums = json.loads(t[i + 9:].splitlines()[0])
        except ValueError:
            nums = {}
    boxes = re.findall(r"\[([0-9.]+), ([0-9.]+), ([0-9.]+), ([0-9.]+)\]", json.dumps(nums))
    want = px([306, -245, 445])
    got = None
    for bx in boxes:
        x1, y1, x2, y2 = map(float, bx)
        got = [(x1 + x2) / 2, (y1 + y2) / 2]
        break
    check(got is not None and math.dist(got, want) < 4, "4: view_proportions puts the box's middle where the lens definition does (%s vs %s)" % (got, [round(x, 1) for x in want]), t[:600])
    t, err = call("reference_image", op="camera", pairs=pairs[:3], image_size=[vw, vh])
    check(err and "at least 4" in t, "4: three pairs without the lens: refused, saying how many", t)
    clear()

    # 5. dn.delete and dn.mesh's reasons.
    t, err = code("const a = dn.box([0,0,0],[5,5,5]), b = dn.box([10,0,0],[15,5,5]); dn.delete([a, b]); return dn.objects().length;")
    check(not err and returned(t) == 0, "5: dn.delete removes the objects", t[-300:])
    t, err = code("return dn.mesh([[0,0,0],[1,0,0],[1,1,0],[0,1,0],[0,0,1],[5,5,5]], [[0,1,2],[0,2,3],[0,1,4],[1,0,4],[2,2,3]]).id;")
    check("no area or a corner twice" in t and ("non-manifold" in t or "turned over" in t), "5: dn.mesh says what is wrong, counted and where", t[-600:])
    clear()

    # 6. Symmetry Axis=X typed as one line turns symmetry editing on (it waited for Enter and the next command cancelled
    # it); then Scale and Move on picked SubD faces move the other side too (card 39X's chair came out lopsided).
    run("SubDBox -2,-2,0 2,2,0 4")
    sid = objects()[-1]["id"]
    t, err = run("Symmetry Axis=X")
    check(not err and "Symmetry X" in t and "running: (none)" in t, "6: run_command Symmetry Axis=X turns it on at once", t[-300:])
    call("select_parts", id=sid, where={"normal": [1, 0, 0]}, mode="set")
    run("ExtrudeSubD 2")
    call("select_parts", id=sid, where={"normal": [1, 0, 0]}, mode="set")
    run("Scale 4,0,2 0.5")
    call("select_parts", id=sid, where={"normal": [1, 0, 0]}, mode="set")
    run("Move 0,0,0 0,0,0.5")
    t, err = code("return dn.vertices(%d).map(p => p.point || p.at || p);" % sid)
    pts = returned(t) or []
    mirrored = bool(pts) and all(any(math.dist([-p[0], p[1], p[2]], q) < 1e-6 for q in pts) for p in pts)
    check(mirrored, "6: after ExtrudeSubD, Scale and Move on the right side's faces the SubD is still mirrored in x", t[-400:])
    run("Symmetry Axis=Off")
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
