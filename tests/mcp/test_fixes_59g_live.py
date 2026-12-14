# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59G (docs/commands/batch59_curved_architecture.md "59G 打分后补修"), live through MCP: the arguments AI clients
guessed in scoring 59E-2 read as meant (screenshot zoom= / camera=, set_camera direction= / from= / to=, intent text=
with no op=), screenshot from=, a view of nothing framed and shot again, get_guide of a word; the cultural centre low
at both ends in one call and read_building reading it; BuildingFromMass on a FlowLoft solid; one pixel cell building
the whole block; the walkable roof railed round its open edge. A test instance of its own (socket /tmp/sf59g.sock,
scratch settings and Claude Desktop config); a watchdog stops it above 1.5 GB, when one call takes more than 120 s
or after 90 s without a call. Pictures go to the shots folder (never committed).

    python3 tests/mcp/test_fixes_59g_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn59g-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf59g.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 120, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    sys.stdout.flush()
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
                print("watchdog: killed (%.0f MB, over %s, idle %s)" % (mb, bool(over), idle))
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call_full(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    images = [c.get("data", "") for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def call(tool, **args):
    t, e, _ = call_full(tool, **args)
    return t, e


def run(line):
    return call("run_command", command=line)[0]


def scene():
    t, _ = call("get_scene")
    return [json.loads(l) for l in t.splitlines() if l.strip().startswith("{")]


def shot(name, view="Perspective"):
    t, e, imgs = call_full("screenshot", view=view, **{"from": "SE"})
    if imgs:
        with open(os.path.join(shots, name), "wb") as f:
            f.write(base64.b64decode(imgs[0]))
    return bool(imgs)


def clear(units="Millimeters"):
    run("SelAll")
    run("Delete")
    run("ClearUndo Yes")
    run("Units Scale=No " + units)


try:
    # ---- the arguments scoring 59E-2's clients guessed, read as meant (said), and from= in one call
    clear()
    t, e = call("intent", op="mass", ops="twist 30", size=[24000, 24000], at=[200000, 200000], height=60000, storeys=20)
    check(not e and "check curved (already run)" in t, "intent op=mass answers with the curved check's summary", t[:1200])
    t, e, imgs = call_full("screenshot", view="Perspective")
    check(bool(imgs) and "framed it (fit=true) and shot again" in t, "a screenshot of a view showing nothing of the model frames it and shoots again", t)
    t, e, imgs = call_full("screenshot", view="Perspective", zoom="extents")
    check(not e and bool(imgs) and "zoom= read as fit=true" in t, "screenshot zoom= is read as fit=true (said)", t)
    t, e, imgs = call_full("screenshot", view="Perspective", camera="SW")
    check(not e and bool(imgs) and "read as from=" in t, "screenshot camera=\"SW\" is read as from=\"SW\"", t)
    cam, e = call("get_camera", view="Perspective")
    d = json.loads(cam).get("direction", [0, 0, 0]) if cam.strip().startswith("{") else [0, 0, 0]
    check(d[0] > 0.3 and d[1] > 0.3 and d[2] < -0.2, "from=SW looks north-east and down", cam[:400])
    if imgs:
        with open(os.path.join(shots, "59g_from_sw.png"), "wb") as f:
            f.write(base64.b64decode(imgs[0]))
    t, e = call("set_camera", view="Perspective", direction=[-1, 1, -0.7])
    check(not e and "direction looked along" in t, "set_camera direction=[x, y, z] is read as the eye back from the target, framed", t[:400])
    t, e = call("set_camera", view="Perspective", **{"from": [0, -50000, 30000], "to": [0, 0, 0]})
    check(not e and "read as eye=" in t, "set_camera from=/to= points read as eye/target", t[:400])
    t, e = call("intent", text="像素堆叠的住宅", size=[30000, 10000], at=[0, 0], height=15000, dry_run=True)
    check("read as say=" in t and "op=mass" in t, "intent text= and no op= read as say= op=mass", t[:600])
    t, e = call("get_guide", topic="pixel")
    check(not e and "curved_buildings" in t, "get_guide topic=pixel gives the topic that covers it", t[:300])

    # ---- the cultural centre: low at both ends, high in the middle, built on in one call; read_building reads it
    clear()
    t, e = call("intent", op="mass", say="一个流动的文化中心，光顺流动的形体，两头收低，中间鼓起，往一边飘，60 x 35 m，18 m 高", size=[60000, 35000], at=[0, 0, 0], building=True)
    check(not e and "ends=0.4" in t and "building (BuildingFromMass" in t, "the flowing cultural centre in one call (ends=0.4, no question back)", t[:1500])
    t, e = call("read_building")
    check(not e and "mass_buildings" in t and "curtain wall" in t and "levels: 0" not in t, "read_building reads the BuildingFromMass building (storeys, curtain wall)", t[:1500])
    shot("59g_flowing_centre.png")

    # ---- a FlowLoft solid of arched sections is built on directly (no mesh)
    clear()
    ids = []
    for x, h, w, cy in ((0, 8000, 24000, 14500), (15000, 15000, 32000, 18500), (30000, 18000, 34000, 18000), (45000, 15000, 30000, 18000), (60000, 7000, 21000, 21500)):
        import math
        pts = ["%g,%g,%g" % (x, cy + 0.5 * w * math.cos(math.pi * k / 24), h * math.sin(math.pi * k / 24)) for k in range(25)]
        run("Polyline " + " ".join(pts + [pts[0]]))
        ids.append(max(o["id"] for o in scene()))
    call("select", ids=ids)
    t = run("FlowLoft Cap=Yes")
    loft = max(o["id"] for o in scene() if o.get("kind") == "Brep")
    t, e = call("intent", op="mass", host=[loft], building=True, function="public")
    check(not e and "building (BuildingFromMass" in t and "no plan at its foot" not in t, "BuildingFromMass builds on a closed FlowLoft solid", t[:1200])
    shot("59g_flowloft_building.png")

    # ---- one pixel cell given: the whole block
    clear()
    t, e = call("intent", op="mass", ops="pixel 5000 rule=view/sun by=void toward=S seed=4", size=[30000, 10000], height=15000, storey_height=5000)
    cells = [o["id"] for o in scene() if str(o.get("name", "")).startswith("Mass / cell")]
    t, e = call("intent", op="mass", host=cells[:1], building=True, function="residential", floors=False)
    check(not e and "rest of its block" in t, "one pixel cell given: the whole block is the building", t[:1200])

    # ---- the walkable roof: headroom on the storeys, railings round the whole open edge
    clear()
    t, e = call("intent", op="mass", ops="ramp 1:12 toward=N low=4000", size=[24000, 60000], at=[0, 0, 0], height=9000, building=True, function="residential")
    t, e = call("check", checks=["curved"], curved={"walkable": True})
    check("FAIL" not in t.split("\n")[0] and "open edge (100 %)" in t and "attic band" in t, "the walkable-roof house passes check curved (railed all round, the attic band apart)", t[:1600])
    shot("59g_walkable_housing.png")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
