# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59F (docs/commands/batch59_curved_architecture.md, 59F 幕墙): curtain walls as the default facade of tall, large,
public and curved buildings, live through MCP as an AI client does it: 59B's FlowLoft mass, 59A's twisted tower, a
30-storey office box and a SubD blob museum each made into a building with BuildingFromMass (a curtain wall by Auto);
the answers read back (the facade chosen and why, the panels by kind), pictures taken, the orbit bench before (windows)
and after (curtain wall) on the 16-storey twisted tower, the panel kinds coloured (PanelColours=Yes), the FlowLoft's
top storey seen close (no core or stair standing out of the sloping wall). A test instance of its own (socket
/tmp/sf59f.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops
it above 1.5 GB, when one call takes more than 90 s or after 90 s without a call.

    python3 tests/mcp/test_curtainwall_59f_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn59f-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf59f.sock"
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


def shot(name, rendered=True):
    """A picture in Shaded, and (rendered) one in Rendered display (the objects' own colours) as name_rendered."""
    ok = shot1(name)
    if rendered:
        run("Rendered")
        time.sleep(1.0)
        ok = shot1(name + "_rendered") and ok
        run("Shaded")
    return ok


def shot1(name):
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
    run("ClearUndo Yes")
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


def remove(objs):
    if objs:
        call("select", ids=[o["id"] for o in objs])
        run("Delete")
        run("ClearUndo Yes")
    run("Show")  # the mass, hidden once built on


def bench(name):
    b = evallib.ask(sock, {"cmd": "bench", "frames": 60}, timeout=80)
    dog.last = time.time()
    benches[name] = str(b.get("result", b))[:300]


benches = {}
try:
    run("Shaded")
    run("MaxViewport")
    # ---- 59B's FlowLoft (rectangle, ellipse 12 m up, circle 26 m up): residential, not an upright box: a curtain wall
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
        loft = made[0]["id"]
        t, parts, dt = building([loft], "Structure=None")
        print("     flow loft: " + t[:600])
        check("a curtain wall (the mass is not an upright box)" in t, "FlowLoft: a curtain wall by Auto (%.1f s)" % dt, t)
        check("stand out of the mass" not in t, "FlowLoft: nothing inside stands out of the mass", t)
        view([-35000, -50000, 35000], [15000, 9000, 12000], 35)
        check(shot("59f_flow_loft"), "picture: FlowLoft curtain wall")
        view([-9000, -16000, 34000], [15000, 9000, 22000], 35, zoom=False)
        check(shot("59f_flow_loft_top_after"), "picture: FlowLoft top storey (after)")
        remove(parts)
        call("select", ids=secs)
        run("Hide")
        t, parts, dt = building([loft], "Facade=Windows Structure=None")
        check("storeys" in t and "a curtain wall (" not in t and "stand out of the mass" not in t, "FlowLoft with windows: built, nothing inside stands out", t)
        view([-9000, -16000, 34000], [15000, 9000, 22000], 35, zoom=False)
        check(shot("59f_flow_loft_top_windows_after"), "picture: FlowLoft top storey with windows (after)")
    clear()
    # ---- 59A's twisted tower, 16 storeys: windows (59C2) against the curtain wall: weight and orbit
    t, made = mass(footprint(0, 0, 26000, 26000), "Ops=round=3000;twist=90;taper=0.8 Height=60000 StoreyHeight=3750")
    check("MassForm: 1 pieces" in t, "twisted tower mass", t)
    tower = made[0]["id"]
    t, parts, dt = building([tower], "Facade=Windows Structure=None")
    check("BuildingFromMass:" in t, "twisted tower with windows (59C2's look, %.1f s)" % dt, t)
    print("     windows: " + t[:300])
    view([-80000, -95000, 70000], [13000, 13000, 45000], 35)
    bench("twisted tower 16 storeys, windows (before)")
    remove(parts)
    t, parts, dt = building([tower], "Structure=None")
    check(any("glass curtain-" in o.get("name", "") for o in parts), "twisted tower: a curtain wall by Auto (%.1f s, %d objects)" % (dt, len(parts)), t)
    print("     curtain wall: " + t[:600])
    view([-80000, -95000, 70000], [13000, 13000, 45000], 35)
    check(shot("59f_twisted_tower"), "picture: twisted tower")
    bench("twisted tower 16 storeys, curtain wall (after)")
    view([-22000, -30000, 52000], [8000, 6000, 46000], 35, zoom=False)
    check(shot("59f_twisted_tower_close"), "picture: twisted tower, close")
    remove(parts)
    t, parts, dt = building([tower], "Structure=None PanelColours=Yes")
    view([-22000, -30000, 52000], [8000, 6000, 46000], 35, zoom=False)
    check(shot("59f_twisted_panel_kinds"), "picture: twisted tower panels by kind (flat blue, cold-bent amber, curved red)")
    clear()
    # ---- a 30-storey office tower, 42 x 30 m, with its structure (the 52D card counts the curtain wall's panels)
    before = {o["id"] for o in objects()}
    run("Box 0,0,0 42000,30000,0 120000")
    made = [o for o in objects() if o["id"] not in before]
    t, parts, dt = building([made[0]["id"]], "Function=office Structure=None")
    check("a curtain wall (" in t and "storeys" in t, "office tower: a curtain wall (%.1f s)" % dt, t)
    print("     office tower: " + t[:500])
    view([-70000, -110000, 70000], [21000, 15000, 55000], 35)
    check(shot("59f_office_tower"), "picture: 30-storey office tower")
    view([-6000, -16000, 9000], [12000, 2000, 6000], 35, zoom=False)
    check(shot("59f_office_tower_base"), "picture: office tower base, close")
    # card 48D: the same tower's mullions on a phi armature with rebated squares (stronger lines, not symmetric)
    remove(parts)
    t, parts, dt = building([made[0]["id"]], "Function=office Structure=None Division=Dynamic Root=phi Armature=rebated")
    check("a curtain wall (" in t, "office tower: dynamic symmetry division (%.1f s)" % dt, t)
    view([-70000, -110000, 70000], [21000, 15000, 55000], 35)
    check(shot("59f_office_tower_dynamic"), "picture: office tower, mullions on a phi armature")
    clear()
    # ---- a SubD blob museum (60 x 40 x 24), public: curved both ways; panel kinds coloured
    before = {o["id"] for o in objects()}
    t = run("SubDBox XFaces=3 YFaces=2 ZFaces=1 0,0,0 60000,40000,0 24000")
    made = [o for o in objects() if o["id"] not in before]
    check(len(made) == 1, "SubD blob made", t)
    if made:
        blob = made[0]["id"]
        t, parts, dt = building([blob], "Function=public Structure=None")
        check("a curtain wall" in t, "SubD museum: a curtain wall (%.1f s)" % dt, t)
        print("     museum: " + t[:600])
        view([-60000, -80000, 45000], [30000, 20000, 9000], 35)
        check(shot("59f_subd_museum"), "picture: SubD museum")
        remove(parts)
        t, parts, dt = building([blob], "Function=public Structure=None PanelColours=Yes")
        view([-8000, -26000, 16000], [14000, 4000, 12000], 35, zoom=False)
        check(shot("59f_subd_museum_panel_kinds"), "picture: SubD museum panels by kind")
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
