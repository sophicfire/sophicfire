# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 45C (docs/commands/procedural_architecture.md, 45C): buildings by rule through MCP, live in a test instance of its
own (socket /tmp/sf45c.sock, scratch settings, scratch Claude Desktop config, the node cache in the scratch folder; the
user's Sophicfire is never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

For each of the three examples (arch_building_tower, arch_building_office, arch_building_block): open it in a model in
metres, check it computes clean and its parts carry their attributes, bake every part on its Building::* layers, take a
perspective screenshot, then draw the diagram set: an exploded axon by floor, a programme stack (from the storey volumes)
and a section perspective. On the tower: the national-standard facade sunlight and the facade radiation (42A).

    python3 tests/mcp/test_batch45c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn45c-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
only = sys.argv[4].split(",") if len(sys.argv) > 4 else None
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
cache = os.path.join(scratch, "node_cache")
shutil.rmtree(cache, ignore_errors=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = cache
sock = "/tmp/sf45c.sock"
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


def call(tool, **args):
    save = args.pop("_save", None)
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    for c in res.get("content", []):
        if c.get("type") == "image" and save:
            with open(os.path.join(shots, save), "wb") as f:
                f.write(base64.b64decode(c["data"]))
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]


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


PARTS = ["Slabs", "Walls", "Glass", "Frames", "Balconies", "Canopies", "Roof", "Cores"]
EXAMPLES = [("arch_building_tower", "tower", "residential point tower"),
            ("arch_building_office", "office", "slab office"),
            ("arch_building_block", "block", "perimeter block")]
# A three-quarter view from the south-west for each (the examples' own coordinates, metres).
CAMERAS = {"tower": ([-92, -128, 30], [0, 0, 27], 40),
           "office": ([-58, -92, 26], [4, 0, 13], 35),
           "block": ([-75, -120, 95], [87, 67, 6], 35)}

try:
    if only and "handmade" in only:
        # Hand-made masses: a round tower (faceted a bay a facet) and a leaning slab (cut storey by storey).
        call("run_command", command="Units Scale=No Meters")
        t = call("nodes", op="build", nodes=[
            {"name": "round", "kind": "sf.cylinder", "set": {"Radius": "14", "Length": "45"}},
            {"name": "plan", "kind": "curve.rect", "set": {"X Size": "30", "Y Size": "14", "Plane": "50,-10,0"}},
            {"name": "srf", "kind": "sf.boundary"},
            {"name": "lean", "kind": "sf.extrude", "set": {"Direction": "10,0,26"}},
            {"name": "masses", "kind": "list"},
            {"name": "houses", "kind": "arch.building", "set": {"Metre": "1", "Function": "residential"}}],
            links=["plan.Rectangle -> srf.Curves", "srf.Surfaces -> lean.Base", "round.Cylinder -> masses.A", "lean.Extrusion -> masses.B",
                   "masses.List -> houses.Masses"])
        check(not t.startswith("error"), "build the hand-made masses", t[:600])
        pr = call("nodes", op="problems")
        check("error" not in pr.lower() or "errors: 0" in pr.lower(), "hand-made: no problems", pr[:800])
        for port in PARTS:
            call("nodes", op="bake", ids=["houses"], out=port)
        for n in ("round", "lean", "houses", "srf", "plan", "masses"):
            call("nodes", op="preview", ids=[n], on=False)
        call("run_command", command="SelNone")
        call("nodes", op="select", ids=[])
        control({"cmd": "view", "name": "Perspective", "action": "camera", "eye": [-60, -110, 40], "target": [30, 0, 20], "lens": 35}, timeout=30)
        call("run_command", command="Arctic")
        time.sleep(1.0)
        check(shot("handmade_persp", "Perspective"), "hand-made masses: perspective")
    for key, node, title in EXAMPLES:
        if only and node not in only:
            continue
        call("run_command", command="New")
        call("run_command", command="Units Scale=No Meters")
        t0 = time.time()
        t = call("nodes", op="example", name=key)
        dt = time.time() - t0
        check(not t.startswith("error"), "open %s (%.1f s)" % (key, dt), t[:600])
        pr = call("nodes", op="problems")
        check("error" not in pr.lower() or "errors: 0" in pr.lower(), "%s: no problems" % key, pr[:800])
        for port in ("Buildings", "GFA", "Storeys", "Heights"):
            print("     %s.%s:" % (node, port), call("nodes", op="data", id=node, port=port)[:200].replace("\n", " "), flush=True)
        a = call("nodes", op="data", id=node, port="Walls", attributes=True, count=2)
        check("orientation" in a and "storey" in a and "facade" in a, "%s: walls carry storey, orientation, facade" % key, a[:600])
        # Bake every part on its own layers (the parts carry their Building::* layer), the storey volumes on theirs.
        before = set(o["id"] for o in objects())
        for port in PARTS:
            call("nodes", op="bake", ids=[node], out=port)
        parts = [o["id"] for o in objects() if o["id"] not in before]
        before2 = set(o["id"] for o in objects())
        call("nodes", op="bake", ids=[node], out="Floors")
        floors = [o["id"] for o in objects() if o["id"] not in before2]
        check(len(parts) > 20 and len(floors) > 3, "%s: baked %d parts and %d floors" % (key, len(parts), len(floors)))
        layers = call("run_command", command="-Layer")
        # Hide the node preview, show the baked model.
        call("nodes", op="preview", ids=[node], on=False)
        call("run_command", command="-Layer Off Building::Floors")
        call("run_command", command="SelNone")
        call("nodes", op="select", ids=[])
        eye, target, lens = CAMERAS[node]
        control({"cmd": "view", "name": "Perspective", "action": "camera", "eye": eye, "target": target, "lens": lens}, timeout=30)
        call("run_command", command="Arctic")
        time.sleep(1.0)
        check(shot("%s_persp" % node, "Perspective"), "%s: perspective screenshot (Arctic)" % key)
        call("run_command", command="Shaded")
        time.sleep(1.0)
        shot("%s_persp_shaded" % node, "Perspective")
        # The diagram set: exploded axon by floor, programme stack (storey volumes), section perspective. The pieces are
        # named "Building 3 / 2F / wall": the exploded axon takes the storeys that tell the story (the tower: the lobby,
        # two typical floors, the stepped crown and the roof, each moved to a layer named after its floor; the block: one
        # building), without glass and frames.
        out = os.path.join(shots, "%s_exploded.png" % node)
        objs = objects()
        keep_parts = ("slab", "wall", "core", "roof", "balcony", "canopy")
        if node in ("tower", "office"):
            floors_shown = ["1F", "2F", "3F", "16F", "17F", "18F", "RF"] if node == "tower" else ["1F", "2F", "3F", "7F", "8F", "RF"]
            chosen = []
            for fl in floors_shown:
                ids = [o["id"] for o in objs if o.get("name", "").startswith("Building 1 / %s / " % fl) and o["name"].split(" / ")[2] in keep_parts]
                if ids:
                    call("select", ids=ids)
                    call("run_command", command="ChangeLayer New %s" % fl)
                    chosen += ids
            call("select", ids=chosen)
            t = call("diagram", op="draw", source="selection", kind="exploded", explode_by="layer", gap=2.4, export=out)
        else:
            which = "Building 2 / "
            ids = [o["id"] for o in objs if o.get("name", "").startswith(which) and o["name"].split(" / ")[2] in keep_parts]
            call("select", ids=ids)
            t = call("diagram", op="draw", source="selection", kind="exploded", explode_by="floor", gap=2.4, export=out)
        check(os.path.exists(out), "%s: exploded axon by floor" % key, t[:600])
        print("     exploded:", t[:300].replace("\n", " "), flush=True)
        call("run_command", command="SelNone")
        call("run_command", command="-Layer On Building::Floors")
        call("select", ids=floors)
        out = os.path.join(shots, "%s_program.png" % node)
        # The floor height the stack counts storeys by: between the lowest and the highest storey.
        fh = {"tower": 3.6, "office": 4.4, "block": 4.0}[node]
        t = call("diagram", op="draw", source="selection", kind="program_stack", floor_height=fh, export=out)
        check(os.path.exists(out), "%s: programme stack" % key, t[:600])
        print("     programme:", t[:400].replace("\n", " "), flush=True)
        call("run_command", command="-Layer Off Building::Floors")
        call("run_command", command="SelNone")
        out = os.path.join(shots, "%s_section.png" % node)
        t = call("diagram", op="draw", source="model", kind="section_perspective", export=out)
        check(os.path.exists(out), "%s: section perspective" % key, t[:600])
        if node == "office":
            # The same slab under other rules: homes with a hip roof (45A), balconies south, no setback.
            call("run_command", command="SelAll")
            call("run_command", command="Delete")
            t = call("nodes", op="set", id=node, port="Function", value="residential")
            for inp, val in (("Roof", "hip"), ("Setback Above", "0"), ("Storeys", "6")):
                call("nodes", op="set", id=node, port=inp, value=val)
            pr = call("nodes", op="problems")
            check("error" not in pr.lower() or "errors: 0" in pr.lower(), "office → homes with a hip roof: no problems", pr[:600])
            for port in PARTS:
                call("nodes", op="bake", ids=[node], out=port)
            call("run_command", command="SelNone")
            control({"cmd": "view", "name": "Perspective", "action": "camera", "eye": [-58, -92, 22], "target": [4, 0, 11], "lens": 35}, timeout=30)
            call("run_command", command="Arctic")
            time.sleep(1.0)
            check(shot("slab_homes_hip_persp", "Perspective"), "homes with a hip roof: perspective")
        if node == "block":
            # Closer: the street corner at eye height of a third-floor window.
            control({"cmd": "view", "name": "Perspective", "action": "camera", "eye": [-22, -30, 14], "target": [40, 30, 9], "lens": 28}, timeout=30)
            call("run_command", command="Arctic")
            time.sleep(1.0)
            check(shot("block_street_persp", "Perspective"), "block: street corner perspective")
        if node == "tower":
            # Facade sunlight (national standard, 大寒 2 h) and radiation on the tower's mass.
            bm = set(o["id"] for o in objects())
            call("nodes", op="bake", ids=["mass"], out="Box")
            mass = [o["id"] for o in objects() if o["id"] not in bm]
            out = os.path.join(shots, "tower_sun.png")
            t = call("diagram", op="analysis", ids=mass, analyses=["sunlight_code", "facade_radiation"], sunlight_day="dahan", sunlight_hours=2,
                     floor_height=3.0, export=out)
            got = [f for f in os.listdir(shots) if f.startswith("tower_sun")]
            check(len(got) >= 1, "tower: facade sunlight and radiation", t[:800])
            print("     sunlight:", t[:900].replace("\n", " "), flush=True)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
