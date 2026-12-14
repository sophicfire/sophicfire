# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 45E (docs/commands/procedural_architecture.md, 地图导入): ImportOSM and the Import OSM node live, on the made-up
test map tests/data/osm_45e_site.osm. Imports it round one new building, checks layers, user text and the earth
location, asks before replacing a location, draws a diagram sheet with the imported context, runs a sun analysis with
the imported buildings as surroundings, and builds the node. A test instance of its own (socket /tmp/sf45e.sock,
scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB or
when one call takes more than 90 s.

    python3 tests/mcp/test_batch45e_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn45e-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf45e.sock"
site = os.path.abspath(os.path.join(HERE, "..", "data", "osm_45e_site.osm"))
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
    for c in res.get("content", []):
        if c.get("type") == "image" and args.get("_save"):
            pass
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]


def ctl(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def shot(name, view=None):
    req = {"cmd": "screenshot"}
    if view:
        req["view"] = view
    r = ctl(req, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def scene_objects():
    out = []
    for line in call("get_scene").splitlines():
        line = line.strip()
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


try:
    # ---- one new building in the middle of the site (millimetres), then the map round it
    t = call("run_command", command="Box 70000,30000,0 110000,70000,0 30000")
    check("rror" not in t, "a new building (Box 40 x 40 x 30 m)", t)
    t = call("run_command", command="ImportOSM Clip=Radius Radius=240 \"%s\"" % site)
    check("Imported 5 buildings" in t and "earth location is now 31.230000, 121.470000" in t, "ImportOSM: 5 buildings in 240 m, the location set", t)
    objs = scene_objects()
    by_layer = {}
    for o in objs:
        by_layer[o.get("layer")] = by_layer.get(o.get("layer"), 0) + 1
    print("     objects by layer:", by_layer)
    for name in ["Buildings", "Roads", "Road Areas", "Water", "Green"]:
        check(by_layer.get(name, 0) > 0, "layer %s has objects" % name, by_layer)
    check(by_layer.get("Buildings") == 5, "5 buildings on Buildings", by_layer)
    court = [o for o in objs if o.get("name") == "Courtyard House"]
    check(len(court) == 1 and abs(court[0]["size"][2] - 15000) < 1, "Courtyard House: one mass, 15 m tall", court)
    t = call("run_command", command="EarthAnchorPoint")
    check("Latitude=31.230000" in t and "Longitude=121.470000" in t, "EarthAnchorPoint shows the map's origin", t)
    call("send_input", key="Escape")

    # ---- again: the location is set, so it asks; Keep places the map round the existing location
    t = call("run_command", command="ImportOSM Buildings=Yes Roads=No RoadAreas=No Water=No Green=No \"%s\"" % site)
    check("already on earth" in t, "second import asks before replacing the location", t)
    t = call("send_input", text="Keep")
    check("Placed round the model's earth location" in t and "Imported 6 buildings" in t, "Keep: placed round the model's location", t)
    call("undo")

    # ---- a broken file is refused with its line; no path given: the command asks for one
    bad = os.path.join(scratch, "broken.osm")
    with open(bad, "w") as f:
        f.write("<osm version='0.6'>\n <node id='1' lat='31.2' lon='121.4'/>\n <way id='2'><nd ref='1'/>\n</osm>\n")
    t = call("run_command", command="ImportOSM \"%s\"" % bad)
    check("Cannot import the map" in t and "line 4" in t and "does not close <way>" in t, "a malformed file is refused with its line", t)
    t = call("run_command", command="ImportOSM")
    check("OpenStreetMap file (.osm) to import" in t and "Clip=" in t, "ImportOSM alone asks for the file (options shown)", t)
    call("send_input", key="Escape")

    # ---- the viewport
    call("run_command", command="SelNone")
    call("set_camera", view="Perspective", eye=[-220000, -330000, 210000], target=[0, 0, 0], lens=40)
    check(shot("45e_import_persp", "Perspective"), "screenshot of the imported site")
    call("set_camera", view="Perspective", eye=[20000, -90000, 70000], target=[60000, 30000, 8000], lens=35)
    check(shot("45e_import_close", "Perspective"), "close screenshot")

    # ---- a diagram sheet: the new building with the imported context
    t = call("diagram", op="draw", source="model", view="axon", export=os.path.join(shots, "45e_diagram.png"))
    check(os.path.exists(os.path.join(shots, "45e_diagram.png")), "diagram sheet exported", t[:1500])
    print("     diagram answer:", t[:700].replace("\n", " "))

    # ---- sun analysis with the imported buildings as the surroundings
    bid = 1  # the Box, the first object
    t = call("diagram", op="analysis", ids=[bid], analyses=["sun"], context_layer="Buildings", export=os.path.join(shots, "45e_analysis_sun.png"))
    check("rror" not in t[:200] and os.path.exists(os.path.join(shots, "45e_analysis_sun.png")), "sun analysis with context_layer=Buildings", t[:1500])
    print("     analysis answer:", t[:900].replace("\n", " "))

    # Its user text, read back through the node editor (Query Model Objects -> User Text).
    call("nodes", op="build", clear=True, nodes=[
        {"name": "q", "kind": "model.objects", "set": {"Name": "Courtyard House"}},
        {"name": "ut", "kind": "model.usertext"}], links=["q.Objects -> ut.Object"])
    st = ctl({"cmd": "nodes", "op": "state"})
    ut = [n["id"] for n in st.get("nodes", []) if n.get("kind") == "model.usertext"]
    kv = {}
    if ut:
        ks = ctl({"cmd": "nodes", "op": "data", "id": ut[0], "port": "Keys"})
        vs = ctl({"cmd": "nodes", "op": "data", "id": ut[0], "port": "Values"})
        k1 = [v for b in ks.get("branches", []) or [] for v in b.get("values", []) or []]
        v1 = [v for b in vs.get("branches", []) or [] for v in b.get("values", []) or []]
        kv = dict(zip(k1, v1))
    print("     courtyard user text:", {k: kv[k] for k in list(kv)[:12]})
    check(kv.get("levels") == "5" and kv.get("height") == "15" and kv.get("type") == "apartments" and kv.get("Diagram.Role") == "context"
          and kv.get("osm:id") == "relation/3001", "Courtyard House user text: levels 5, height 15, type, osm:id, diagram role", kv)
    call("nodes", op="clear")
    # ---- the node
    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "map", "kind": "arch.osm", "set": {"File": site, "Clip": "box", "Box Width": 300000, "Box Depth": 300000}},
    ], links=[])
    check("rror" not in t[:300], "node graph with Import OSM built", t[:1500])
    st = ctl({"cmd": "nodes", "op": "state"})
    nid = [n["id"] for n in st.get("nodes", []) if n.get("kind") == "arch.osm"]
    if nid:
        counts = {}
        for port in ["Buildings", "Footprints", "Roads", "Road Areas", "Water", "Green", "Latitude"]:
            r = ctl({"cmd": "nodes", "op": "data", "id": nid[0], "port": port})
            counts[port] = sum(len(b.get("values", []) or []) for b in r.get("branches", []) or []) or r.get("count", 0)
        print("     node outputs:", counts)
        check(counts.get("Buildings", 0) >= 5 and counts.get("Roads", 0) >= 3, "node outputs buildings and roads", counts)
    else:
        check(False, "the arch.osm node is in the graph", st)
    t = call("describe_node", kind="arch.osm")
    check("Import OSM" in t or "arch.osm" in t, "describe_node arch.osm", t[:500])
    print("peak MB %.0f" % dog.peak)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
