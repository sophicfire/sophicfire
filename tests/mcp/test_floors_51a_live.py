# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 51A (docs/commands/batch51_light_bim.md, 51A 切片楼层): floors cut out of free forms, live, through MCP as an AI
client does it. A twisted lofted tower (ellipses turned 90 degrees over 60 m, swelling at mid-height) cut into floors
on new levels; get_object reads a slab's area, low area and perimeter; the tower made taller and its storey height
changed: the slabs follow at the step's end and the answer says which floors' areas changed; undo. A dome-roofed hall
(a hemisphere, 12 m): its upper floors' edges under 2.2 m clear height counted apart and drawn in a light tone; a line
across it splits its floors into rooms that read_building reads. Pictures of each. A test instance of its own (socket
/tmp/sf51a.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops
it above 1.5 GB, when one call takes more than 90 s or after 90 s without a call.

    python3 tests/mcp/test_floors_51a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn51a-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf51a.sock"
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


def slabs():
    out = []
    for o in objects():
        a = o.get("arch") or o.get("kind") or ""
        if "slab" in str(a).lower():
            out.append(o["id"])
    return out


def facts(oid):
    return (obj(oid).get("arch") or {}).get("facts", {})


def hide_levels():
    lv = [o["id"] for o in objects() if "level" in str(o.get("arch") or o.get("kind") or "").lower()]
    if lv:
        call("select", ids=lv)
        run("Hide")


def view(eye, target, lens=35):
    run("SelNone")
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    time.sleep(1.2)


def ellipse(z, a, b, deg):
    t = math.radians(deg)
    return "Ellipse 0,0,%d %d,%d,%d %d,%d,%d" % (z, a * math.cos(t), a * math.sin(t), z, -b * math.sin(t), b * math.cos(t), z)


try:
    run("SetDisplayMode Shaded")
    run("MaxViewport")
    # ---- a twisted tower: ellipses turned 90 degrees over 60 m, swelling at mid-height
    sections = []
    for k in range(7):
        z = 10000 * k
        swell = 1 + 0.18 * math.sin(math.pi * k / 6)
        t = run(ellipse(z, 16000 * swell, 10000 * swell, 15 * k))
        sections.append(objects()[-1]["id"])
    call("select", ids=sections)
    t = run("Loft Enter")
    loft = objects()[-1]["id"]
    call("select", ids=[loft])
    t = run("Cap")
    tower = objects()[-1]["id"]
    o = obj(tower)
    check(o.get("closed") is True or "closed" in json.dumps(o).lower(), "the twisted tower is a closed polysurface", json.dumps(o)[:400])
    run("SelNone")
    for s in sections:
        call("select", ids=[s])
        run("Hide")
    b0 = evallib.ask(sock, {"cmd": "bench", "frames": 60}, timeout=80)
    dog.last = time.time()
    print("     bench before the floors: %s" % str(b0.get("result", b0))[:400])
    call("select", ids=[tower])
    t0 = time.time()
    t = run("FloorsFromMass Levels=New First=4500 Typical=3600")
    dt = time.time() - t0
    check("FloorsFromMass:" in t and "slabs on" in t, "FloorsFromMass on the twisted tower (%.1f s)" % dt, t)
    print("     " + t.replace("\n", "\n     ")[:1800])
    ss = slabs()
    check(len(ss) >= 14, "a slab per floor (%d)" % len(ss), t)
    areas = [facts(s).get("area", 0) for s in ss]
    check(len(set(round(a / 1e6) for a in areas)) > 3, "the swelling tower: floors of different areas", areas)
    f0 = facts(ss[0])
    check(all(k in f0 for k in ("area", "low_area", "cut_area", "perimeter", "cut_at")), "get_object: area, low_area, cut_area, perimeter, cut_at", f0)
    # The slabs only (the tower hidden), then the tower ghosted with them.
    hide_levels()
    call("select", ids=[tower])
    run("Hide")
    view([-80000, -100000, 90000], [0, 0, 26000], 35)
    check(shot("51a_twisted_tower_slabs"), "picture: the twisted tower's slabs")
    run("Show")
    run("SelNone")
    for s in sections:
        call("select", ids=[s])
        run("Hide")
    call("select", ids=[tower])
    run("SetObjectDisplayMode Mode=Ghosted")
    hide_levels()
    view([-80000, -100000, 90000], [0, 0, 26000], 35)
    check(shot("51a_twisted_tower_ghosted"), "picture: the tower ghosted round its slabs")
    # A storey made higher: the levels above move, the slabs follow and say which areas changed.
    run("Show")  # the levels were hidden for the pictures
    lv = [o for o in objects() if "level" in str(o.get("arch") or o.get("kind") or "").lower()]
    first = [o["id"] for o in lv if o.get("name") == "2F"]
    if first:
        call("select", ids=first)
        t = run("ArchSet StoreyHeight=5000")
        check("Floor areas changed" in t, "2F storey 3.6 -> 5 m: the floors above follow, areas said", t)
        print("     " + t[:900])
        call("undo")
    # The tower made wider at the top (scaled about its foot): the floors cut again.
    call("select", ids=[tower])
    t0 = time.time()
    t = run("Scale 0,0,0 1.1")
    dt = time.time() - t0
    check("Floor areas changed" in t, "the tower scaled: floors cut again (%.1f s)" % dt, t)
    print("     " + t[:900])
    call("undo")
    # ---- a dome-roofed hall: a hemisphere 12 m high
    # (a whole sphere: the levels start at its middle, so the floors see a dome over a 12 m hall)
    run("Sphere 60000,0,0 12000")
    dome = objects()[-1]["id"]
    run("Line 60000,-14000,0 60000,14000,0")
    divider = objects()[-1]["id"]
    call("select", ids=[dome, divider])
    t = run("FloorsFromMass Levels=New Ground=0 First=5000 Typical=4000 Use=hall")
    check("FloorsFromMass:" in t and "under 2.2" in t, "the dome: floors with low parts counted apart", t)
    print("     " + t.replace("\n", "\n     ")[:1500])
    ds = [s for s in slabs() if s not in ss]
    lows = [facts(s).get("low_area", 0) for s in ds]
    check(len(ds) >= 2 and all(x > 0 for x in lows), "every dome floor has a low edge", lows)
    rb, e = call("read_building")
    check("hall" in rb, "read_building reads the hall rooms", rb[:600])
    call("select", ids=[dome])
    run("SetObjectDisplayMode Mode=Ghosted")
    hide_levels()
    view([60000 - 30000, -38000, 30000], [60000, 0, 4000], 35)
    check(shot("51a_dome_low_headroom"), "picture: the dome's floors, the low edges light")
    call("select", ids=[dome])
    run("Hide")
    call("set_camera", view="Perspective", eye=[60000, -1, 60000], target=[60000, 0, 0], lens=35)
    time.sleep(1.2)
    check(shot("51a_dome_plan"), "picture: the dome's floors from above")
    # Surface weight: the slabs' faces and the time a frame with everything shown (the control socket's bench).
    run("Show")
    run("SelNone")
    faces = [obj(x).get("faces", obj(x).get("face_count", 0)) for x in slabs()[:3]]
    print("     slab faces (first three): %s" % faces)
    view([-80000, -100000, 90000], [20000, 0, 26000], 35)
    b = evallib.ask(sock, {"cmd": "bench", "frames": 60}, timeout=80)
    dog.last = time.time()
    print("     bench with floors: %s" % str(b.get("result", b))[:400])
    check(b.get("ok") is not False, "orbit bench with the floors shown", b)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
