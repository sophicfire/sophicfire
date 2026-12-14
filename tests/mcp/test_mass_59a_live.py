# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59A (docs/commands/batch59_curved_architecture.md, 59A 体块形操作): masses that are not upright boxes, live,
through MCP as an AI client does it: a footprint drawn, MassForm run with its operations, the result read back and
pictured. A twisted tower (rounded corners, 90 degrees over 40 storeys, tapering), a leaning block, a pyramid pull
(a corner pulled up from a low end), a pixel-stacked housing block with coloured cells, stacked boxes turned against
each other, and a snake with a walkable ramp roof; refusals said with the reason; face counts and the orbit bench for
weight. A test instance of its own (socket /tmp/sf59a.sock, scratch settings and Claude Desktop config; the user's
Sophicfire is never touched); a watchdog stops it above 1.5 GB, when one call takes more than 90 s or after 90 s
without a call.

    python3 tests/mcp/test_mass_59a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn59a-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf59a.sock"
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


def obj(oid):
    t, e = call("get_object", id=oid)
    i = t.find("{")
    try:
        return json.loads(t[i:]) if i >= 0 else {}
    except ValueError:
        return {}


def view(eye, target, lens=35):
    run("SelNone")
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    run("ZoomExtents")  # the whole mass in the frame, seen from that side
    time.sleep(1.2)


def clear():
    run("SelAll")
    run("Delete")


def footprint(x0, y0, x1, y1):
    run("Rectangle %d,%d,0 %d,%d,0" % (x0, y0, x1, y1))
    return objects()[-1]["id"]


def mass(fp, line):
    before = {o["id"] for o in objects()}
    call("select", ids=[fp])
    t0 = time.time()
    t = run("MassForm " + line)
    dt = time.time() - t0
    made = [o for o in objects() if o["id"] not in before]
    call("select", ids=[fp])
    run("Hide")
    return t, made, dt


bench = {}
try:
    run("Shaded")
    run("MaxViewport")
    # ---- a twisted tower: a 26 m square with 3 m corners, 90 degrees over 40 storeys, tapering to 0.8
    fp = footprint(0, 0, 26000, 26000)
    t, made, dt = mass(fp, "Ops=round=3000;twist=90;taper=0.8 Height=150000 StoreyHeight=3750")
    check("MassForm: 1 pieces" in t, "twisted tower made (%.1f s)" % dt, t)
    o = obj(made[0]["id"]) if made else {}
    check("closed" in json.dumps(o).lower(), "the twisted tower is a closed polysurface", json.dumps(o)[:400])
    print("     " + t[:600])
    view([-120000, -150000, 110000], [13000, 13000, 70000], 35)
    check(shot("59a_twisted_tower"), "picture: twisted tower")
    b = evallib.ask(sock, {"cmd": "bench", "frames": 60}, timeout=80)
    dog.last = time.time()
    bench["twisted tower"] = str(b.get("result", b))[:300]
    clear()
    # ---- a leaning block: 36 x 20, leaning 14 degrees east from the 5th storey
    fp = footprint(0, 0, 36000, 20000)
    t, made, dt = mass(fp, "Ops=lean=14,toward=E,from=5 Height=60000 StoreyHeight=4000")
    check("MassForm: 1 pieces" in t, "leaning block made (%.1f s)" % dt, t)
    view([-60000, -110000, 50000], [24000, 10000, 26000], 35)
    check(shot("59a_leaning_block"), "picture: leaning block")
    clear()
    # ---- a pyramid pull: 90 x 60, the north-east corner pulled up to 110 m from 8 m at the far corner
    fp = footprint(0, 0, 90000, 60000)
    t, made, dt = mass(fp, "Ops=pull=8000,toward=NE Height=110000 StoreyHeight=3500")
    check("MassForm: 1 pieces" in t and "pull toward NE" in t, "pyramid pull made (%.1f s)" % dt, t)
    print("     " + t[:600])
    view([-90000, -140000, 90000], [45000, 30000, 30000], 35)
    check(shot("59a_pyramid_pull"), "picture: pyramid pull")
    clear()
    # ---- pixel-stacked housing: 60 x 18, 12 storeys of 3 m, 6 m cells, some taken out at random, some pushed, terraces
    fp = footprint(0, 0, 60000, 18000)
    t, made, dt = mass(fp, "Ops=pixel=6000,rule=random/push/sun,share=0.18,seed=5,toward=S Height=36000 StoreyHeight=3000")
    check("pieces" in t and len(made) > 80, "pixel block made: %d cells (%.1f s)" % (len(made), dt), t)
    coloured = sum(1 for x in made if (obj(x["id"]).get("color") or obj(x["id"]).get("colour")))
    print("     " + t[:700])
    view([-50000, -70000, 45000], [30000, 9000, 15000], 35)
    run("Rendered")  # the cells' own colours on their faces
    time.sleep(1.0)
    check(shot("59a_pixel_housing"), "picture: pixel housing")
    run("Shaded")
    b = evallib.ask(sock, {"cmd": "bench", "frames": 60}, timeout=80)
    dog.last = time.time()
    bench["pixel block (%d cells)" % len(made)] = str(b.get("result", b))[:300]
    clear()
    # ---- stacked boxes: 50 x 16, five boxes of three storeys turned 14 degrees each way in turn, slid
    fp = footprint(0, 0, 50000, 16000)
    t, made, dt = mass(fp, "Ops=stack=5,angle=14,shift=7000 Height=52500 StoreyHeight=3500")
    check("MassForm: 5 pieces" in t, "stacked boxes made (%.1f s)" % dt, t)
    print("     " + t[:600])
    view([-60000, -80000, 55000], [25000, 8000, 24000], 35)
    check(shot("59a_stacked_boxes"), "picture: stacked boxes")
    clear()
    # ---- a snake with a walkable ramp: 160 m long, 14 m wide, one and a half waves, rising east at 1:14
    fp = footprint(0, 0, 160000, 70000)
    t, made, dt = mass(fp, "Ops=path=14000,shape=snake,length=160000,amplitude=18000,waves=1.5;ramp=1:14,toward=E Height=22000 StoreyHeight=3000")
    check("MassForm: 1 pieces" in t and "walkable" in t and "not walkable" not in t, "snake with a walkable ramp (%.1f s)" % dt, t)
    print("     " + t[:600])
    view([-60000, -110000, 70000], [80000, 35000, 6000], 35)
    check(shot("59a_snake_ramp"), "picture: snake with a ramp")
    clear()
    # ---- refusals with reasons
    fp = footprint(0, 0, 20000, 12000)
    call("select", ids=[fp])
    t = run("MassForm Ops=bend=170,toward=E Height=20000")
    check("fold" in t or "180" in t or "tighter" in t, "a bend tighter than the block: refused with the reason", t)
    call("select", ids=[fp])
    t = run("MassForm Ops=twist=60,per=storey Height=20000")
    check("shear apart" in t, "60 degrees a storey: refused", t)
    call("select", ids=[fp])
    t = run("MassForm Ops=spin=3")
    check("not a mass operation" in t, "a wrong op named", t)
    for k, v in bench.items():
        print("     bench %s: %s" % (k, v))
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
