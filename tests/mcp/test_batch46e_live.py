# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 46E (docs/commands/procedural_architecture.md, 46E): the site example live, in a test instance of its own (socket
/tmp/sf46e.sock, scratch settings, scratch Claude Desktop config, the node cache in the scratch folder; the user's
Sophicfire is never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

Opens arch_site_units_46e in a model in metres (the 45E test map draped on a terrain, two pads balanced together, a new
block of flats with unit plans), checks it computes clean, that the flats carry unit, area and storey and that the pads
balance; bakes it and draws the diagram set: the plan of a typical storey with its flats, the exploded axon by floor, an
axon of the site; and a perspective of the site.

    python3 tests/mcp/test_batch46e_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn46e-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
cache = os.path.join(scratch, "node_cache")
shutil.rmtree(cache, ignore_errors=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = cache
sock = "/tmp/sf46e.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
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
                print("WATCHDOG: killing the instance (%.0f MB, call running %s)" % (mb, over), flush=True)
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Full").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call_raw(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    return r.get("result", {})


def call(tool, **args):
    res = call_raw(tool, **args)
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(res)[:2000]


def control(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def shot(name, view=None):
    req = {"cmd": "screenshot"}
    if view:
        req["view"] = view
    r = control(req, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def objects():
    return control({"cmd": "scene"}).get("objects", [])


def bake(node, port):
    before = set(o["id"] for o in objects())
    call("nodes", op="bake", ids=[node], out=port)
    return [o for o in objects() if o["id"] not in before]


try:
    call("run_command", command="New")
    call("run_command", command="Units Scale=No Meters")
    t0 = time.time()
    t = call("nodes", op="example", name="arch_site_units_46e")
    dt = time.time() - t0
    check(not t.startswith("error"), "open arch_site_units_46e (%.1f s)" % dt, t[:600])
    pr = call("nodes", op="problems")
    check("error" not in pr.lower() or "errors: 0" in pr.lower(), "no problems", pr[:900])
    print("     problems:", pr[:900].replace("\n", " "), flush=True)
    for node, port in (("level", "Cut"), ("level", "Fill"), ("level", "Shift"), ("level", "Pad Cut"), ("level", "Pad Fill"), ("streets", "Steepest"),
                       ("flats", "GFA"), ("flats", "Storeys")):
        print("     %s.%s:" % (node, port), call("nodes", op="data", id=node, port=port)[:300].replace("\n", " "), flush=True)
    def first_value(port):
        try:
            return float(json.loads(call("nodes", op="data", id="level", port=port))["branches"][0]["values"][0])
        except (ValueError, KeyError, IndexError, TypeError):
            return None

    c, f = first_value("Cut"), first_value("Fill")
    check(c is not None and f is not None and c > 1 and abs(c - f) <= 1e-3 * max(1.0, c), "pads together: cut %s = fill %s m3" % (c, f))
    a = call("nodes", op="data", id="flats", port="Flats", attributes=True, count=3)
    check("unit" in a and "area" in a and "storey" in a, "flats carry unit, area, storey", a[:700])
    # Bake: the site (draped buildings, streets, road surfaces, water, green, contours, terrain), the building's parts.
    baked = {}
    for node, port in (("context", "Geometry"), ("streets", "Geometry"), ("map", "Road Areas"), ("map", "Water"), ("map", "Green"),
                       ("lines", "Minor"), ("lines", "Major"), ("level", "Terrain")):
        baked[node + "." + port] = bake(node, port)
    parts = {}
    for port in ("Slabs", "Walls", "Glass", "Frames", "Balconies", "Canopies", "Roof", "Cores", "Partitions", "Stairs", "Flats"):
        parts[port] = bake("flats", port)
    check(len(parts["Flats"]) > 20, "baked %d flats" % len(parts["Flats"]))
    for k, v in baked.items():
        print("     baked %s: %d" % (k, len(v)), flush=True)
    call("nodes", op="close")
    call("run_command", command="SelNone")
    # 1. The plan of a typical storey: flats tinted, inner walls, outer walls, cores and stairs of the 5th floor.
    fl = "5F"
    ids = []
    roles = {}
    for port in ("Walls", "Partitions", "Cores", "Stairs", "Flats", "Slabs"):
        for o in parts[port]:
            if o.get("name", "").startswith("Building 1 / %s / " % fl):
                ids.append(o["id"])
                if port == "Flats":
                    roles[str(o["id"])] = "program:res"
                elif port == "Slabs":
                    roles[str(o["id"])] = "none"
    groups = [{"ids": ids, "title": "5F  FLATS  户型", "caption": "Single-loaded: a north corridor, flats facing south; stairs in the cores.", "roles": roles}]
    path = os.path.join(shots, "46e_plan_units.png")
    res = call_raw("diagram", op="draw", source="groups", groups=groups, view="plan", export=path, image=False)
    txt = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    check(os.path.exists(path), "plan of a storey with its flats", txt[:900])
    print("     plan:", txt[:600].replace("\n", " "), flush=True)
    # 2. The exploded axon by floor: the lobby floor, two typical floors and the top, each on a layer named after it.
    objs = objects()
    chosen = []
    keep = ("slab", "wall", "core", "partition", "stair", "unit", "roof", "balcony")
    for f2 in ("1F", "2F", "5F", "9F", "RF"):
        ids2 = [o["id"] for o in objs if o.get("name", "").startswith("Building 1 / %s / " % f2) and o["name"].split(" / ")[2].split(" ")[0] in keep]
        if ids2:
            call("select", ids=ids2)
            call("run_command", command="ChangeLayer New %s" % f2)
            chosen += ids2
    call("select", ids=chosen)
    path = os.path.join(shots, "46e_exploded_by_floor.png")
    t = call("diagram", op="draw", source="selection", kind="exploded", explode_by="layer", gap=3, export=path)
    check(os.path.exists(path), "exploded axon by floor", t[:600])
    print("     exploded:", t[:300].replace("\n", " "), flush=True)
    call("run_command", command="SelNone")
    # 3. An axon of the site: the context quiet, the new building the operation, water and green tinted.
    site = [o["id"] for k, v in baked.items() if k != "level.Terrain" for o in v]
    # The new building: its walls as plain masses, the roof (what shows from above) the operation (walls one storey on
    # another are each covered by the lines of the rest).
    newb = [o["id"] for p in ("Walls", "Roof") for o in parts[p]]
    roles = {str(o["id"]): "operated" for o in parts["Roof"]}
    for o in baked.get("lines.Minor", []):
        roles[str(o["id"])] = "contour"
    for o in baked.get("lines.Major", []):
        roles[str(o["id"])] = "contour_major"
    groups = [{"ids": site + newb, "title": "SITE  场地", "caption": "The 45E block draped on the ground; the new block of flats on its pad.", "roles": roles}]
    for view in ("axon", "plan"):
        path = os.path.join(shots, "46e_site_%s.png" % view)
        res = call_raw("diagram", op="draw", source="groups", groups=groups, view=view, export=path, image=False)
        txt = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        check(os.path.exists(path), "site %s" % view, txt[:900])
        print("     site %s:" % view, txt[:1500].replace("\n", " "), flush=True)
    # A perspective of the baked site.
    call("run_command", command="SelNone")
    call("run_command", command="-Layer Off Building::Units")
    call("run_command", command="Arctic")
    t = call("set_camera", view="Perspective", eye=[-60, -120, 90], target=[60, 70, 10], lens=35)
    time.sleep(1.0)
    check(shot("46e_site_persp", "Perspective"), "site perspective")
    t = call("set_camera", view="Perspective", eye=[20, -10, 45], target=[70, 74, 15], lens=35)
    time.sleep(1.0)
    shot("46e_building_persp", "Perspective")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
