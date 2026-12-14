# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 72H (docs/commands/batch72_node_ecosystem.md "72H"): the generative nodes live through MCP, in a test instance of
its own (socket /tmp/f72h.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched).
A watchdog stops it above 3 GB or when one call takes more than 120 s. One instance at a time.
Headless, Modeling: describe_node for the new kinds, then graphs built with nodes op=build (an aggregation of two parts
towards an attractor, phyllotaxis seeds with a fern and a dragon curve, crawlers and a flock on a surface, a conformal
lattice in a torus and a graded gyroid in a block), each answering without an error and with the outputs it should have.
With --shots DIR: a window instance draws them (form72h_*.png), shaded and zoomed to fit.
    python3 tests/mcp/test_generative_72h_live.py [app] [scratch folder] [--shots DIR]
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

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn72h-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f72h.sock"
failed = 0
LIMIT_MB, LIMIT_S = 3000, 120
KINDS = ["agg.aggregate", "gen.phyllotaxis", "gen.ifs", "gen.attractor", "agent.flock", "agent.crawl", "agent.bundle", "lattice.conformal",
         "sdf.tpms_infill", "tween.curves", "tween.meshes", "tween.values", "shape.rect_area", "shape.ellipse_area", "numbers.share",
         "numbers.round_to", "model.objects_by_key", "model.bake_file"]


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


inst = dog = m = None


def start(sub, tier, headless):
    global inst, dog, m
    folder = os.path.join(scratch, sub)
    inst = evallib.Instance(app, sock, folder, tier=tier, headless=headless).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, folder)
    return folder


def stop_instance():
    try:
        m.close()
    finally:
        dog.stop_flag = True
        print("   peak memory %.0f MB" % dog.peak, flush=True)
        if inst.headless:
            inst.quit()
        inst.stop()


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def ask(req, timeout=None):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout or LIMIT_S + 10)
    finally:
        dog.call_started = None


def build(nodes, links, **more):
    t0 = time.time()
    t, err = call("nodes", op="build", nodes=nodes, links=links, **more)
    return t, err, time.time() - t0


def count_of(node, port):
    t, err = call("nodes", op="data", id=node, port=port)
    mo = re.search(r'"count"\s*:\s*(\d+)', t) or re.search(r"(\d+) items?", t)
    return (int(mo.group(1)) if mo else -1), t


# ---- the graphs
def aggregation():
    """Bricks and cubes joined by rules, growing towards a point up and to the side, kept out of each other."""
    return ([{"name": "a", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "3,1,1"}},
             {"name": "b", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "1,1,1"}},
             {"name": "w", "kind": "list.weave", "set": {}},
             {"name": "g", "kind": "agg.aggregate", "set": {"Count": 140, "Mode": "Field", "Names": "Brick;Cube", "Rules": "Brick*>Brick*;Brick*>Cube*;Cube*>Brick*",
                                                            "Attractors": "14,10,14", "Seed": 5}}],
            ["a.Box -> w.A", "b.Box -> w.B", "w.List -> g.Parts"])


def patterns():
    """A sunflower head of seeds sized by their gaps, a fern and a dragon curve beside it."""
    return ([{"name": "p", "kind": "gen.phyllotaxis", "set": {"Count": 700, "Spacing": 0.5}},
             {"name": "k", "kind": "math.multiply", "set": {"B": 0.7}},
             {"name": "s", "kind": "sf.sphere"},
             {"name": "f", "kind": "gen.ifs", "set": {"Preset": "Fern", "Count": 60000, "Size": 26, "Plane": "16,-13,0"}},
             {"name": "d", "kind": "gen.ifs", "set": {"Preset": "Dragon", "Iterations": 12, "Size": 22, "Plane": "-42,-8,0"}}],
            ["p.Points -> s.Base", "p.Sizes -> k.A", "k.Result -> s.Radius"])


def agents():
    """Crawlers following each other's trail over a wavy roof surface, grown into ridges; a flock on a sphere beside it."""
    return ([{"name": "c1", "kind": "crv.interp", "set": {"Points": "0,0,0;10,0,4;20,0,1;30,0,3"}},
             {"name": "c2", "kind": "crv.interp", "set": {"Points": "0,12,3;10,12,0;20,12,5;30,12,2"}},
             {"name": "c3", "kind": "crv.interp", "set": {"Points": "0,24,1;10,24,5;20,24,1;30,24,4"}},
             {"name": "l", "kind": "sf.loft"},
             {"name": "c", "kind": "agent.crawl", "set": {"Count": 400, "Steps": 500, "Step Length": 0.12, "Decay": 0.02, "Sensor Distance": 0.9,
                                                          "Turn Angle": 30, "Wander": 6, "Thickness": 0.12, "Seed": 2}},
             {"name": "ball", "kind": "sf.sphere", "set": {"Base": "45,12,6", "Radius": 6}},
             {"name": "fl", "kind": "agent.flock", "set": {"Count": 60, "Steps": 260, "Speed": 0.18, "Radius": 2.5, "Alignment": 1.4, "Thickness": 0.1}}],
            ["c1.Curve -> l.Curves", "c2.Curve -> l.Curves", "c3.Curve -> l.Curves", "l.Surface -> c.Mesh", "ball.Sphere -> fl.Mesh"])


def lattice():
    """A conformal lattice in a torus (struts thick at the skin, thin inside), and a gyroid graded from fine at the skin to
    coarse inside a block."""
    return ([{"name": "t", "kind": "shape.torus", "set": {"Size": 10, "U Count": 64, "V Count": 24, "Radius": 1, "Tube Radius": 0.4, "Mesh": True}},
             {"name": "l", "kind": "lattice.conformal", "set": {"Cell": 2.6, "Layers": 2, "Grade": 1.4, "Pattern": "Octet", "Radius": 0.32, "Inner Radius": 0.14}},
             {"name": "b", "kind": "sf.box_2pt", "set": {"A": "16,-8,-4", "B": "32,8,4"}},
             {"name": "g", "kind": "sdf.tpms_infill", "set": {"Cell": 4, "Inner Cell": 8, "Thickness": 0.35, "Inner Thickness": 0.6, "Skin": 0, "Resolution": 96}},
             {"name": "gm", "kind": "sdf.mesh", "set": {"Resolution": 96, "Keep SDF": False}}],
            ["t.Shape -> l.Solid", "b.Box -> g.Solid", "g.SDF -> gm.SDF"])


GRAPHS = [("aggregation", aggregation, [("g", "Parts"), ("g", "Links")]),
          ("patterns", patterns, [("p", "Points"), ("s", "Sphere"), ("f", "Cloud"), ("d", "Curve")]),
          ("agents", agents, [("c", "Trails"), ("c", "Mesh"), ("fl", "Trails")]),
          ("lattice", lattice, [("l", "Struts"), ("l", "Mesh"), ("gm", "Mesh")])]

try:
    start("h", "Modeling", True)
    for k in KINDS:
        t, err = call("describe_node", kind=k)
        check(not err and k in t, "describe_node " + k, t[:300])
    for name, graph, outs in GRAPHS:
        t, err, took = build(*graph(), clear=True)
        check(not err, "%s built through op=build (%.2f s)" % (name, took), t[:1500])
        ids = json.loads(re.search(r"names: (\{.*?\})", t).group(1)) if re.search(r"names: (\{.*?\})", t) else {}
        for node, port in outs:
            n, raw = count_of(ids.get(node, node), port)
            check(n > 0, "%s: %s.%s has %d items" % (name, node, port, n), raw[:600] + "\n     build: " + t[:1500])
        for mo in re.finditer(r'"warnings?":\s*(\[[^\]]*\]|"[^"]*")', t):
            print("   %s warning: %s" % (name, mo.group(1)[:300]))
    stop_instance()

    if shots:
        os.makedirs(shots, exist_ok=True)
        def picture(name, graph, show, mode="Rendered", view="Perspective"):
            # A fresh window for each picture: the undo history of the one before (meshes of a million faces) is not
            # kept around.
            start("w_" + name, "Modeling", False)
            t, err, took = build(*graph, clear=True)
            check(not err, "window: %s (%.2f s)" % (name, took), t[:600])
            ids = json.loads(re.search(r"names: (\{.*?\})", t).group(1))
            for n, out in show:
                tb, errb = call("nodes", op="bake", ids=[ids[n]], out=out)
                check(not errb, "baked %s.%s" % (n, out), tb[:400])
            for n in ids:
                call("nodes", op="preview", id=ids[n], on=False)
            call("run_command", command="SelNone")
            call("run_command", command="SetDisplayMode Mode=" + mode)
            call("run_command", command="Zoom Extents")
            time.sleep(1.0)
            r = ask({"cmd": "screenshot", "view": view})
            if r.get("png"):
                p = os.path.join(shots, "form72h_%s.png" % name)
                open(p, "wb").write(base64.b64decode(r["png"]))
                print("   picture: " + p)
            check(bool(r.get("png")), "picture " + name, r.get("error"))
            stop_instance()

        picture("aggregation", aggregation(), [("g", "Parts")])
        picture("patterns", patterns(), [("s", "Sphere"), ("f", "Cloud"), ("d", "Curve")], mode="Rendered", view="Top")
        picture("agents", agents(), [("l", "Surface"), ("c", "Mesh"), ("ball", "Sphere"), ("fl", "Mesh")])
        picture("lattice", lattice(), [("l", "Mesh"), ("gm", "Mesh")])
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
