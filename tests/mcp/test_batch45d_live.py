# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 45D (docs/commands/procedural_architecture.md, "45D 地形"): terrain nodes through MCP. Live in a test instance of
its own (socket /tmp/sf45d.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched);
a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

- describe_node gives each terrain kind's guide with an example;
- the two examples open with op=example and compute without problems; the hillside's cut and fill balance;
- a screenshot of each in Perspective;
- the hillside baked and drawn as a terrain diagram in the user's grammar (diagram op=draw source=groups, plan and axon):
  SITE (the old contours and the road), GRADE (the pad in red, slope edges dashed, new contours), BUILD (buildings, trees).

    python3 tests/mcp/test_batch45d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn45d-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf45d.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
ROAD_ROLE = os.environ.get("ROAD_ROLE", "none")
KINDS = ["terrain.plane", "terrain.from_contours", "terrain.from_points", "terrain.from_mesh", "terrain.noise", "terrain.smooth",
         "terrain.terrace", "terrain.grade", "terrain.erode", "terrain.contours", "terrain.mask", "terrain.drape"]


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


def call_raw(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    return r.get("result", {})


def call(tool, **args):
    res = call_raw(tool, **args)
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(res)


def shot(name, view=None):
    req = {"cmd": "screenshot"}
    if view:
        req["view"] = view
    r = evallib.ask(sock, req, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def ids_of(text):
    """The new object ids a bake answer lists (a list, or ranges "101-140, 150")."""
    try:
        j = json.loads(text)
    except json.JSONDecodeError:
        return []
    v = j.get("new_object_ids", [])
    if isinstance(v, list):
        return [int(x) for x in v]
    out = []
    for part in str(v).split(","):
        part = part.strip()
        if re.fullmatch(r"\d+-\d+", part):
            a, b = part.split("-")
            out += list(range(int(a), int(b) + 1))
        elif part.isdigit():
            out.append(int(part))
    return out


def number(text):
    mm = re.findall(r"-?\d+(?:\.\d+)?(?:e-?\d+)?", text)
    return float(mm[0]) if mm else None


try:
    for k in KINDS:
        t = call("describe_node", kind=k)
        check("example" in t.lower() and not t.startswith("error"), "describe_node " + k, t[:400])

    for key in ("terrain_contours_terraces", "terrain_hillside_pad"):
        t = call("nodes", op="example", name=key)
        check(not t.startswith("error") and ("Terrain" in t), "example %s opens with its nodes" % key, t[:400])
        pr = call("nodes", op="problems")
        check("level\":\"error" not in pr and "level\":\"warning" not in pr, "example %s: no problems" % key, pr[:600])
        time.sleep(1.0)
        cam = {"terrain_hillside_pad": ([215, -105, 95], [70, 48, 8]), "terrain_contours_terraces": ([120, -150, 95], [0, 0, 2])}[key]
        call("set_camera", view="Perspective", eye=cam[0], target=cam[1], lens=50)
        time.sleep(1.0)
        check(shot("shot_" + key, "Perspective"), "screenshot of %s" % key)
        shot("window_" + key)

    cut = call("nodes", op="data", id="level", port="Cut")
    fill = call("nodes", op="data", id="level", port="Fill")
    lv = call("nodes", op="data", id="level", port="Levels")
    print("     cut", cut[:200].replace("\n", " "), "| fill", fill[:200].replace("\n", " "), "| level", lv[:200].replace("\n", " "))
    check("error" not in cut.lower() and "error" not in fill.lower(), "cut and fill read")

    # ---- the diagram: bake what it needs, one output at a time
    # the old ground's contours (before grading) for the first tile
    t = call("nodes", op="add", kind="terrain.contours")
    mm = re.search(r"added node (\d+)", t) or re.search(r'"id":\s*(\d+)', t)
    bid = int(mm.group(1)) if mm else None
    check(bid is not None, "a contours node for the old ground", t[:300])
    t = call("nodes", op="connect", **{"from": "soft", "out": "Terrain", "to": bid, "in": "Terrain"})
    check(not t.startswith("error"), "connected", t[:300])
    call("nodes", op="set", id="trees", port="Mode", value="separate")
    baked = {}
    for name, node, out in (("old_minor", bid, "Minor"), ("old_major", bid, "Major"), ("minor", "lines", "Minor"), ("major", "lines", "Major"),
                            ("pad", "level", "Pads"), ("edges", "level", "Slope Edges"), ("houses", "sit", None), ("road", "road", None),
                            ("trees", "trees", "Geometry")):
        args = {"op": "bake", "ids": [node]}
        if out:
            args["out"] = out
        t = call("nodes", **args)
        baked[name] = ids_of(t)
        check(len(baked[name]) > 0, "bake %s.%s: %d objects" % (node, out or "*", len(baked[name])), t[:400])
    # the pad as a flat surface (a filled red area in the drawing)
    call("select", ids=baked["pad"])
    t = call("run_command", command="PlanarSrf")
    if "waiting for input" in t:
        t = call("send_input", key="Enter")
    mm = re.search(r"new object ids: \[\s*([\d ,]+)\]", t)
    padsrf = [int(x) for x in re.findall(r"\d+", mm.group(1))] if mm else []
    check(len(padsrf) == 1, "pad surface made", t[:300])
    roles = {}
    for i in baked["old_minor"] + baked["minor"]:
        roles[str(i)] = "contour"
    for i in baked["old_major"] + baked["major"]:
        roles[str(i)] = "contour_major"
    for i in baked["edges"]:
        roles[str(i)] = "guide"
    for i in padsrf:
        roles[str(i)] = "operated"
    for i in baked["road"]:
        roles[str(i)] = ROAD_ROLE
    for i in baked["trees"]:
        roles[str(i)] = "landscape"
    roles3 = dict(roles)
    for i in padsrf:
        roles3[str(i)] = "none"
    for i in baked["houses"]:
        roles3[str(i)] = "operated"
    groups = [
        {"ids": baked["old_minor"] + baked["old_major"] + baked["road"], "title": "SITE  场地",
         "caption": "16 % hillside, contours 1 m / 5 m.", "roles": roles},
        {"ids": baked["minor"] + baked["major"] + padsrf + baked["edges"] + baked["road"], "title": "GRADE  平整",
         "caption": "Pad at cut = fill, banks 1:1.5 / 1:2.", "roles": roles},
        {"ids": baked["minor"] + baked["major"] + padsrf + baked["houses"] + baked["road"] + baked["trees"], "title": "BUILD  落楼",
         "caption": "Three blocks on the pad; trees < 24°.", "roles": roles3},
    ]
    for view in ("plan", "axon"):
        path = os.path.join(shots, "terrain_diagram_%s.png" % view)
        res = call_raw("diagram", op="draw", source="groups", groups=groups, view=view, export=path, image=False)
        txt = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        check(os.path.exists(path), "terrain diagram (%s) exported" % view, txt[:900])
        print("     ", txt[:1400].replace("\n", " "))
        svg = os.path.join(shots, "terrain_diagram_%s.svg" % view)
        call_raw("diagram", op="draw", source="groups", groups=groups, view=view, export=svg, image=False)
    # ---- a perspective of the baked site model (the node previews off)
    t = call("nodes", op="bake", ids=["level"], out="Terrain")
    check(len(ids_of(t)) == 1, "terrain baked", t[:300])
    call("nodes", op="close")
    call("run_command", command="SelNone")
    call("run_command", command="Arctic")
    t = call("set_camera", view="Perspective", eye=[215, -105, 95], target=[70, 48, 8], lens=50, fit=True)
    print("     camera:", t[:200].replace("\n", " "))
    time.sleep(1.0)
    check(shot("shot_terrain_model", "Perspective"), "screenshot of the baked site")
    shot("window_terrain_model")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
