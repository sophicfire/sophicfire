# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 62C (docs/commands/batch62_live_modeling.md "62C"): live parameters and kept relations through MCP, live in a test
instance of its own (socket /tmp/f62c.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.
params (define, set, drive, link to history values, transforms and modifier values, list with what each affects, a cycle
refused), relations op=keep / list_kept / release, a three-storey building following 层高 in one undo step, a door
following 开合, a part kept on a box's top when it is pushed taller, MorphBlend at 0.3.
With --shots DIR it saves the pictures (form62c_*.png), each shaded in Perspective after ZoomExtents.
    python3 tests/mcp/test_params_62c_live.py [app] [scratch folder] [--shots DIR]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn62c-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f62c.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


class Watchdog:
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
                print("WATCHDOG: killing the instance (%.0f MB, call running %s)" % (mb, over), flush=True)
                self.inst.proc.kill()
            time.sleep(0.25)


# One instance with a window (the pictures need one); Modeling permission.
inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=shots is None).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def ask(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def newest_id():
    objs = objects()
    return max(o["id"] for o in objs) if objs else 0


def box_of(i):
    for o in objects():
        if o["id"] == i:
            return o.get("box") or o
    return None


def zmin(i):
    b = box_of(i)
    return b["min"][2] if b and "min" in b else None


def run(line):
    t, e = call("run_command", command=line)
    return t, e


def picture(name):
    if not shots:
        return
    run("SelNone")
    run("ZoomExtents")
    r = ask({"cmd": "screenshot", "view": "Perspective", "display": "shaded"})
    check(r.get("ok"), "picture " + name, str(r.get("error")))
    if r.get("png"):
        os.makedirs(shots, exist_ok=True)
        path = os.path.join(shots, name)
        with open(path, "wb") as f:
            f.write(base64.b64decode(r["png"]))
        print("   picture: " + path, flush=True)


def clear():
    run("SelAll")
    run("Delete")


def box(x0, y0, z0, x1, y1, h):
    run("Box %g,%g,%g %g,%g,%g %g" % (x0, y0, z0, x1, y1, z0, h))
    return newest_id()


try:
    names = [t["name"] for t in m.rpc("tools/list", {}).get("result", {}).get("tools", [])]
    check("params" in names, "tools/list has params")
    check("Live parameters (card 62C)" in m.instructions, "the instructions say to change a parameter rather than the geometry")

    # ---- the building: four columns (history), three slabs and three windows (transforms), the windows repeated by a
    # modifier whose spacing follows 柱距.
    t, e = call("params", op="define", name="层高", value=3600)
    check(not e, "define 层高", t[:300])
    t, e = call("params", op="define", name="柱距", value=8400)
    circles = []
    for x in (0, 8400):
        for y in (0, 8400):
            run("Circle %d,%d,0 300" % (x, y))
            circles.append(newest_id())
    run("History Record=Yes")
    call("select", ids=circles)
    t, e = run("ExtrudeCrv 10800")
    columns = [o["id"] for o in objects() if o["id"] not in circles]
    check(len(columns) == 4, "four columns extruded with history", t[:300])
    for c in columns:
        t, e = call("params", op="link", id=c, history="distance", expr="层高 * 3")
        check(not e, "column %d's height = 层高 * 3" % c, t[:400])
    slabs, windows = [], []
    for k in (1, 2, 3):
        s = box(-600, -600, 3600 * k - 200, 9000, 9000, 200)
        slabs.append(s)
        t, e = call("params", op="link", id=s, transform="z", expr="层高 * %d - 200" % k)
        check(not e, "slab %d's level = 层高 * %d" % (s, k), t[:300])
    for k in (0, 1, 2):
        w = box(900, -400, 3600 * k + 900, 2300, -300, 1500)
        t, e = call("modifiers", op="add", id=w, type="Repeat", params={"Count": 3, "Spacing": 2800, "Axis": 0})
        check(not e, "window %d repeated" % w, t[:300])
        t, e = call("params", op="link", id=w, transform="z", expr="层高 * %d + 900" % k)
        check(not e, "window %d's sill = 层高 * %d + 900" % (w, k), t[:300])
        t, e = call("params", op="link", id=w, modifier="m1.Spacing", expr="柱距 / 3")
        check(not e, "window %d's spacing = 柱距 / 3" % w, t[:300])
        windows.append(w)
    t, e = call("params", op="list")
    check(not e and "层高 = 3600" in t and "affects objects" in t, "op=list names what each parameter affects", t[:900])
    picture("form62c_building_3600.png")
    before = call("get_state")[0]
    t, e = call("params", op="set", name="层高", value=4500)
    print("   " + t.replace("\n", "\n   ")[:1200])
    check(not e and "objects changed" in t, "op=set 层高 = 4500", t[:600])
    check(all(abs((zmin(w) or 0) - (4500 * k + 900)) < 1e-6 for k, w in enumerate(windows)), "the windows follow", [zmin(w) for w in windows])
    check(all(abs((zmin(s) or 0) - (4500 * (k + 1) - 200)) < 1e-6 for k, s in enumerate(slabs)), "the slabs follow", [zmin(s) for s in slabs])
    tops = [box_of(c)["max"][2] for c in columns]
    check(all(abs(z - 13500) < 1e-6 for z in tops), "the columns follow (history)", tops)
    picture("form62c_building_4500.png")
    t, e = call("undo")
    check(all(abs((zmin(w) or 0) - (3600 * k + 900)) < 1e-6 for k, w in enumerate(windows)) and
          all(abs(box_of(c)["max"][2] - 10800) < 1e-6 for c in columns), "one undo takes it all back", t[:200])
    t, e = call("redo")
    t, e = call("params", op="define", name="层高", expr="柱高 / 3")
    check(e and "no parameter" in t, "an expression with an unknown name is refused", t[:300])
    call("params", op="define", name="柱高", expr="层高 * 3")
    t, e = call("params", op="define", name="层高", expr="柱高 / 3")
    check(e and "cycle" in t and "层高" in t and "柱高" in t, "a cycle is refused and names its parameters", t[:300])
    clear()

    # ---- the door.
    # A wall with the doorway (fixed, so the pictures keep one frame), the leaf, a hinge leaf and the handle on the
    # side the view looks at; the handle's lever turns about its spindle (its own y axis) and follows the leaf.
    for x0, x1, z0, h in ((-1500, -20, 0, 2600), (920, 2400, 0, 2600), (-20, 920, 2120, 480)):
        box(x0, -200, z0, x1, -10, h)
    door = box(0, 0, 0, 900, 40, 2100)
    hinge = box(-20, -10, 1000, 80, 0, 120)
    handle = box(720, -30, 1000, 860, 0, 30)
    call("params", op="define", name="开合", value=0)
    for n, pts in (("门角", [[0, 0], [0.5, 30], [1, 90]]), ("铰链角", [[0, 0], [0.5, 30], [1, 90]]), ("把手角", [[0, 0], [0.5, -45], [1, 0]])):
        t, e = call("params", op="drive", name=n, **{"from": "开合"}, points=pts)
        check(not e, "drive " + n, t[:300])
    t1 = call("params", op="link", id=door, transform="rotate", pivot=[0, 0, 0], expr="门角")
    t2 = call("params", op="link", id=hinge, transform="rotate", pivot=[0, 0, 0], expr="铰链角")
    t3 = call("params", op="link", id=handle, transform="rotate", axis="y", pivot=[840, -15, 1015], expr="把手角")
    check(not (t1[1] or t2[1] or t3[1]), "door, hinge and handle linked", (t1[0][:200], t2[0][:200], t3[0][:200]))
    t, e = call("relations", op="keep", ids=[handle, door], relation="follow")
    check(not e and "kept as C" in t, "the handle follows the door", t[:300])
    for v in (0, 0.5, 1):
        t, e = call("params", op="set", name="开合", value=v)
        check(not e, "开合 = %g" % v, t[:300])
        picture("form62c_door_%s.png" % str(v).replace(".", "_"))
    b = box_of(door)
    check(abs(b["max"][1] - 900) < 1e-6 and abs(b["min"][0] + 40) < 1e-6, "open (90): the leaf points along y", b)
    clear()

    # ---- the mate.
    base = box(0, 0, 0, 10000, 10000, 5000)
    part = box(2000, 3000, 5000, 4000, 5000, 2000)
    t, e = call("relations", op="keep", ids=[part, base])
    check(not e and "bottom" in t and "top" in t, "relations op=keep: the part's bottom on the box's top", t[:400])
    picture("form62c_mate_before.png")
    t, e = call("push_face", id=base, faces=["top"], distance=3000, boolean="none")
    check(not e, "the box pushed taller", t[:300])
    check(abs((zmin(part) or 0) - 8000) < 1e-6, "the part followed up", zmin(part))
    picture("form62c_mate_after.png")
    t, e = call("relations", op="list_kept")
    check(not e and "holds" in t, "op=list_kept: it holds", t[:300])
    t, e = call("relations", op="release", constraint="C2")
    check(not e and "released 1" in t, "op=release", t[:300])
    clear()

    # ---- MorphBlend at 0.3: a box-like SubD 30 % of the way to a tall twisted one (its own copies either side).
    run("SubDBox 0,0,0 4000,4000,0 4000")
    a = newest_id()
    run("SubDBox 0,0,0 4000,4000,0 9000")
    b = newest_id()
    call("modifiers", op="add", id=b, type="Twist", params={"Degrees": 120})
    call("modifiers", op="collapse", id=b)
    call("select", ids=[a])
    run("Copy 0,0,0 -7000,0,0 Enter")
    call("select", ids=[b])
    run("Copy 0,0,0 7000,0,0 Enter")
    t, e = call("modifiers", op="add", id=a, type="MorphBlend", params={"Target": "#%d" % b, "Weight": 0.3})
    check(not e and "MorphBlend" in t and "problem" not in t, "MorphBlend toward the twisted one at 0.3", t[:500])
    call("select", ids=[b])
    run("Hide")
    hb = box_of(a)
    check(hb and 4000 < hb["max"][2] < 9000, "between the two heights", hb)
    picture("form62c_morphblend_0_3.png")
finally:
    try:
        m.close()
    finally:
        dog.stop_flag = True
        print("   peak memory %.0f MB" % dog.peak, flush=True)
        inst.quit()
        inst.stop()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
