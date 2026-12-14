# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59C (docs/commands/batch59_curved_architecture.md, 59C 曲面体块变成建筑): masses that are not upright boxes made
into buildings, live, through MCP as an AI client does it: 59A's twisted tower, leaning block and pixel block, a SubD
blob, a ramp-roofed house, each made with MassForm (or SubDBox) and turned into a building with BuildingFromMass; the
answers read back (storeys, sloped facades, walkable roof), pictures taken, the orbit bench and the memory peak
watched; then a mass edited (made taller with Scale1D) and the building seen to follow a second later. A test instance
of its own (socket /tmp/sf59c.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched);
a watchdog stops it above 1.5 GB, when one call takes more than 90 s or after 90 s without a call.

    python3 tests/mcp/test_building_59c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn59c-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf59c.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after IDLE_S without a call."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        self.last = time.time()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            now = time.time()
            over = self.call_started and now - self.call_started > LIMIT_S
            idle = not self.call_started and now - self.last > IDLE_S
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
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]
    return text, bool(res.get("isError"))


def run(line):
    return call("run_command", command=line)[0]


def shot(name):
    dog.call_started = time.time()
    try:
        r = evallib.ask(sock, {"cmd": "screenshot"}, timeout=60)
    finally:
        dog.call_started = None
        dog.last = time.time()
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def view(eye, target, lens=35, zoom=True):
    run("SelNone")
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    if zoom:
        run("ZoomExtents")
    time.sleep(1.2)


def clear():
    run("Show")
    run("SelAll")
    run("Delete")
    run("ClearUndo Yes")  # the deleted buildings would stay in the undo history: each scene's memory on its own (MEM1: bare ClearUndo waited for its Enter and the next command cancelled it)
    try:
        mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(inst.proc.pid)]).strip() or 0) / 1024.0
        print("     memory after the scene: %.0f MB (peak so far %.0f MB)" % (mb, dog.peak))
    except (subprocess.CalledProcessError, ValueError):
        pass


def footprint(x0, y0, x1, y1):
    run("Rectangle %d,%d,0 %d,%d,0" % (x0, y0, x1, y1))
    return objects()[-1]["id"]


def mass(fp, line):
    before = {o["id"] for o in objects()}
    call("select", ids=[fp])
    t = run("MassForm " + line + " DeleteInput=Yes")
    return t, [o for o in objects() if o["id"] not in before]


def building(ids, line=""):
    before = {o["id"] for o in objects()}
    call("select", ids=ids)
    t0 = time.time()
    t = run("BuildingFromMass " + (line or "Enter"))
    dt = time.time() - t0
    return t, [o for o in objects() if o["id"] not in before], dt


def bench(name):
    b = evallib.ask(sock, {"cmd": "bench", "frames": 60}, timeout=80)
    dog.last = time.time()
    benches[name] = str(b.get("result", b))[:300]


benches = {}
try:
    run("Shaded")
    run("MaxViewport")
    # ---- live: a leaning block made taller follows a second later
    t, made = mass(footprint(0, 0, 30000, 18000), "Ops=lean=12,toward=E,from=3 Height=31500 StoreyHeight=3500")
    mid = made[0]["id"]
    t, parts, dt = building([mid], "Structure=None")
    n0 = len(parts)
    check("storeys" in t, "live: built", t)
    view([-45000, -75000, 40000], [18000, 9000, 22000], 35)
    check(shot("59c_live_before"), "picture: before the edit")
    run("Show")
    call("select", ids=[mid])
    t = run("Scale1D 0,0,0 1.35 0,0,1")
    run("SelNone")
    after = None
    for _ in range(40):  # at most 20 s: the redo comes a second after the last change
        time.sleep(0.5)
        objs = objects()
        names = [o.get("name", "") for o in objs]
        if sum(1 for x in names if x.startswith("Building / 12F")) > 0:
            after = objs
            break
    check(after is not None, "live: the building followed the taller mass (12 storeys now)")
    call("select", ids=[mid])
    run("Hide")
    view([-45000, -75000, 52000], [18000, 9000, 28000], 35)
    check(shot("59c_live_after"), "picture: after the edit")
    clear()
    # ---- 59A's twisted tower: a 26 m square with 3 m corners, 90 degrees over 16 storeys, tapering to 0.8
    t, made = mass(footprint(0, 0, 26000, 26000), "Ops=round=3000;twist=90;taper=0.8 Height=60000 StoreyHeight=3750")
    check("MassForm: 1 pieces" in t, "twisted tower mass", t)
    t, parts, dt = building([made[0]["id"]], "Structure=None")
    check("BuildingFromMass:" in t and "the mass's own surface" in t, "twisted tower built on its own surface (%.1f s, %d objects)" % (dt, len(parts)), t)
    print("     " + t[:500])
    view([-80000, -95000, 70000], [13000, 13000, 45000], 35)
    check(shot("59c_twisted_tower"), "picture: twisted tower")
    bench("twisted tower building")
    view([-22000, -30000, 52000], [8000, 6000, 46000], 35, zoom=False)
    check(shot("59c_twisted_tower_close"), "picture: twisted tower, close")
    clear()
    # ---- 59A's leaning block: 36 x 20, leaning 14 degrees east from the 5th storey; with its structure (frame + skin)
    t, made = mass(footprint(0, 0, 36000, 20000), "Ops=lean=14,toward=E,from=5 Height=60000 StoreyHeight=4000")
    check("MassForm: 1 pieces" in t, "leaning block mass", t)
    t, parts, dt = building([made[0]["id"]])
    check("Structure:" in t and "sloped" in t, "leaning block built, with a structure (%.1f s)" % dt, t)
    print("     " + t[:500])
    view([-50000, -95000, 45000], [24000, 10000, 28000], 35)
    check(shot("59c_leaning_block"), "picture: leaning block")
    clear()
    # ---- 59A's pixel block: 60 x 18, 8 storeys of 3 m in 6 m cells; all the cells one building
    t, made = mass(footprint(0, 0, 60000, 18000), "Ops=pixel=6000,rule=random/push/sun,share=0.18,seed=5,toward=S Height=24000 StoreyHeight=3000")
    check(len(made) > 80, "pixel block: %d cells" % len(made), t)
    t, parts, dt = building([o["id"] for o in made], "Structure=None")
    check("BuildingFromMass:" in t and "storeys" in t, "pixel block built as one building (%.1f s)" % dt, t)
    print("     " + t[:500])
    view([-45000, -65000, 40000], [30000, 9000, 15000], 35)
    check(shot("59c_pixel_block"), "picture: pixel block")
    bench("pixel block building")
    clear()
    # ---- a SubD blob museum: a 60 x 40 x 24 SubD box made smooth; the SubD stays a SubD
    before = {o["id"] for o in objects()}
    t = run("SubDBox XFaces=3 YFaces=2 ZFaces=1 0,0,0 60000,40000,0 24000")
    made = [o for o in objects() if o["id"] not in before]
    check(len(made) == 1, "SubD blob made", t)
    t, parts, dt = building([made[0]["id"]], "Function=office Structure=None")
    check("BuildingFromMass:" in t and "curved" in t, "SubD blob built (%.1f s)" % dt, t)
    print("     " + t[:500])
    view([-60000, -80000, 45000], [30000, 20000, 9000], 35)
    check(shot("59c_subd_blob"), "picture: SubD blob")
    view([-8000, -26000, 12000], [12000, 2000, 8000], 35, zoom=False)
    check(shot("59c_subd_blob_close"), "picture: SubD blob, flat panes on the curved wall")
    clear()
    # ---- a ramp-roofed house: 16 x 30, rising north at 1:12 from 4 m; walkable, railings along it
    t, made = mass(footprint(0, 0, 16000, 30000), "Ops=ramp=1:12,toward=N,low=4000 Height=6500 StoreyHeight=3000")
    check("MassForm: 1 pieces" in t, "ramp house mass", t)
    t, parts, dt = building([made[0]["id"]], "Structure=None")
    check("walkable" in t, "ramp house: the roof is its own top, walkable with railings (%.1f s)" % dt, t)
    print("     " + t[:500])
    view([-26000, -22000, 16000], [8000, 15000, 3000], 35)
    check(shot("59c_ramp_house"), "picture: ramp house")
    clear()
    # ---- 59B's forms: a FlowBlob museum, a FlowLoft mass, a FlowRibbon pavilion, a ShellRoof (results noted; a thin
    # band or an open shell is no mass a building stands in, and is said so)
    before = {o["id"] for o in objects()}
    run("Box 0,0,0 40000,14000,0 10000")
    run("Box 26000,0,0 40000,36000,0 10000")
    blocks = [o["id"] for o in objects() if o["id"] not in before]
    call("select", ids=blocks)
    t = run("FlowBlob Enter")
    made = [o for o in objects() if o["id"] not in before and o["id"] not in blocks]
    call("select", ids=blocks)
    run("Hide")
    check(len(made) == 1, "59B FlowBlob made", t)
    if made:
        t, parts, dt = building([made[0]["id"]], "Function=office Structure=None")
        print("     59B blob museum: " + t[:400])
        check("storeys" in t, "59B FlowBlob museum built (%.1f s)" % dt, t)
        view([-40000, -60000, 40000], [20000, 18000, 5000], 35)
        check(shot("59c_59b_blob_museum"), "picture: 59B blob museum")
    clear()
    before = {o["id"] for o in objects()}
    run("Rectangle 0,0,0 30000,18000,0")
    run("Ellipse 15000,9000,12000 29000,9000,12000 15000,17000,12000")
    run("Circle 16000,10000,26000 5000")
    secs = [o["id"] for o in objects() if o["id"] not in before]
    call("select", ids=secs)
    t = run("FlowLoft Enter")
    made = [o for o in objects() if o["id"] not in before and o["id"] not in secs]
    call("select", ids=secs)
    run("Hide")
    check(len(made) == 1, "59B FlowLoft made", t)
    if made:
        t, parts, dt = building([made[0]["id"]], "Structure=None")
        print("     59B flow loft: " + t[:400])
        check("storeys" in t, "59B FlowLoft mass built (%.1f s)" % dt, t)
        view([-35000, -50000, 35000], [15000, 9000, 12000], 35)
        check(shot("59c_59b_flow_loft"), "picture: 59B flow loft")
    clear()
    before = {o["id"] for o in objects()}
    run("InterpCrv 0,0,0 14000,0,300 24000,0,4000 27000,0,10000 36000,0,13000 50000,0,11500 60000,0,5000 66000,0,0 Enter")
    crv = [o["id"] for o in objects() if o["id"] not in before]
    call("select", ids=crv)
    t = run("FlowRibbon Width=12000 EndWidth=20000 Thickness=400")
    made = [o for o in objects() if o["id"] not in before and o["id"] not in crv]
    if made:
        t, parts, dt = building([made[0]["id"]], "Structure=None")
        if "running: BuildingFromMass" in t:
            t += run("Escape")
        print("     59B ribbon: " + t[-300:])
        check("no storey fits" in t or "select a mass" in t or "storeys" in t, "59B FlowRibbon (a 0.4 m band): answered", t)
    clear()
    before = {o["id"] for o in objects()}
    for pt in ("0,0,0", "30000,0,0", "32000,26000,0", "-2000,24000,0"):
        run("Point " + pt)
    pts = [o["id"] for o in objects() if o["id"] not in before]
    call("select", ids=pts)
    t = run("ShellRoof Height=8000 Nudge=60")
    made = [o for o in objects() if o["id"] not in before and o["id"] not in pts]
    if made:
        t, parts, dt = building([made[0]["id"]], "Structure=None")
        if "running: BuildingFromMass" in t:
            t += run("Escape")
        print("     59B shell roof: " + t[-300:])
        check("select a mass" in t, "59B ShellRoof (an open surface): refused with the reason", t)
    clear()
    for k, v in benches.items():
        print("     bench %s: %s" % (k, v))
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
