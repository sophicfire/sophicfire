# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 72G (docs/commands/batch72_node_ecosystem.md "72G"): mesh craft and structural nets live through MCP, in a test
instance of its own (socket /tmp/f72g.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 3 GB or when one call takes more than 90 s. One instance at a time.
Headless, Modeling: graphs of the new nodes built with nodes op=build (weave on a torus knot, crystals, facets, pores and
chain mail on rings, unfold of a quad sphere into flat pieces, a Chebyshev gridshell, stress lines, a reciprocal frame, a
lattice between two skins), each answering without an error and with the outputs it should have.
With --shots DIR: a window instance draws a sculpture skin, jewelry textures, a gridshell, an unfold and the structures
(form72G_*.png), each shaded and zoomed to fit.
    python3 tests/mcp/test_mesh_craft_72g_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn72g-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f72g.sock"
failed = 0
LIMIT_MB, LIMIT_S = 3000, 90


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
    """How many items a node's output has (nodes op=data)."""
    t, err = call("nodes", op="data", id=node, port=port)
    mo = re.search(r'"count"\s*:\s*(\d+)', t) or re.search(r"(\d+) items?", t)
    return (int(mo.group(1)) if mo else -1), t


# ---- the graphs
def skin():
    """Sculpture skin: a torus knot woven with ribbons, and a quad sphere grown with crystals beside it."""
    return ([{"name": "k", "kind": "shape.torusknot", "set": {"Size": 10, "U Count": 160, "V Count": 8, "Tube Radius": 0.35, "Mesh": True}},
             {"name": "w", "kind": "mesh.weave", "set": {"Style": "Continuous"}},
             {"name": "s", "kind": "mesh.sphere_quad", "set": {"Radius": 7, "Count": 6, "Plane": "50,0,0"}},
             {"name": "c", "kind": "mesh.crystallise", "set": {"Height": 2.2, "Inset": 0.2, "Tip": 0.35, "Randomness": 0.7, "Seed": 3}}],
            ["k.Shape -> w.Mesh", "s.Mesh -> c.Mesh"])


def jewel():
    """Jewelry textures on three rings: chiselled facets, pores, chain mail."""
    ring = {"Size": 10, "U Count": 48, "V Count": 12, "Radius": 1, "Tube Radius": 0.22, "Mesh": True}
    return ([{"name": "r1", "kind": "shape.torus", "set": dict(ring)},
             {"name": "f", "kind": "mesh.facet", "set": {"Size": 1.2, "Depth": 1, "Seed": 2}},
             {"name": "r2", "kind": "shape.torus", "set": dict(ring, Plane="26,0,0")},
             {"name": "p", "kind": "mesh.pores", "set": {"Radius": 0.45, "Depth": 0.2, "Spacing": 1.2, "Seed": 4}},
             {"name": "r3", "kind": "shape.torus", "set": dict(ring, Plane="52,0,0", **{"U Count": 36, "V Count": 8})},
             {"name": "ch", "kind": "mesh.weave", "set": {"Style": "Chain"}}],
            ["r1.Shape -> f.Mesh", "r2.Shape -> p.Mesh", "r3.Shape -> ch.Mesh"])


def gridshell():
    """A Chebyshev gridshell of timber laths on a lofted vault."""
    return ([{"name": "c1", "kind": "crv.interp", "set": {"Points": "0,0,0;12,0,7;24,0,0"}},
             {"name": "c2", "kind": "crv.interp", "set": {"Points": "-2,14,0;12,14,10;26,14,0"}},
             {"name": "c3", "kind": "crv.interp", "set": {"Points": "0,28,0;12,28,7;24,28,0"}},
             {"name": "l", "kind": "sf.loft"},
             {"name": "n", "kind": "struct.chebyshev", "set": {"Start": "12,14,10", "Angle": 45, "Length": 1.2, "Count": 40, "Section": "timber_lath"}}],
            ["c1.Curve -> l.Curves", "c2.Curve -> l.Curves", "c3.Curve -> l.Curves", "l.Surface -> n.Surface"])


def unfold():
    """A quad sphere made of flat quads (Planarize Faces), split into pieces that unfold flat, laid out with tabs, cuts and
    folds; the pieces coloured on the sphere beside them."""
    return ([{"name": "s", "kind": "mesh.sphere_quad", "set": {"Radius": 6, "Count": 4, "Plane": "0,0,6"}},
             {"name": "pl", "kind": "mesh.planarize", "set": {"Closeness": 0, "Tolerance": 1e-9, "Iterations": 2000}},
             {"name": "u", "kind": "mesh.unfold", "set": {"Max Angle": 60, "Spacing": 1.5, "Sheet Width": 60}},
             {"name": "aside", "kind": "xf.move", "set": {"Motion": "-16,0,0"}}],
            ["s.Mesh -> pl.Mesh", "pl.Mesh -> u.Mesh", "u.Patches -> aside.Geometry"])


def structures():
    """Stress-line ribs under a slab held at four corner columns, and a reciprocal frame on a dome of quads."""
    return ([{"name": "slab", "kind": "srf.plane", "set": {"Width": 20, "Height": 20}},
             {"name": "t", "kind": "struct.stress_lines", "set": {"Supports": "-10,-10,0;10,-10,0;10,10,0;-10,10,0", "Resolution": 48, "Depth": 0.4}},
             {"name": "dome", "kind": "mesh.sphere_quad", "set": {"Radius": 8, "Count": 4, "Plane": "28,0,0"}},
             {"name": "r", "kind": "struct.reciprocal", "set": {"Engagement": 0.2, "Section": "round_tube"}}],
            ["slab.Surface -> t.Surface", "dome.Mesh -> r.Mesh"])


def lattice():
    """A lattice between a skin and its inner skin (Offset Mesh)."""
    return ([{"name": "a", "kind": "mesh.sphere_quad", "set": {"Radius": 6, "Count": 3}},
             {"name": "b", "kind": "mesh.offset", "set": {"Distance": -1.2}},
             {"name": "l", "kind": "mesh.lattice_between", "set": {"Pattern": "Pyramid", "Radius": 0.12}}],
            ["a.Mesh -> b.Mesh", "a.Mesh -> l.Mesh A", "b.Mesh -> l.Mesh B"])


GRAPHS = [("skin", skin, [("w", "Strands"), ("c", "Mesh")]),
          ("jewel", jewel, [("f", "Mesh"), ("p", "Count"), ("ch", "Strands")]),
          ("gridshell", gridshell, [("n", "Warps"), ("n", "Members")]),
          ("unfold", unfold, [("u", "Flat Pieces"), ("u", "Cuts"), ("u", "Tabs")]),
          ("structures", structures, [("t", "First Lines"), ("t", "Members"), ("r", "Bar Lines")]),
          ("lattice", lattice, [("l", "Struts"), ("l", "Mesh")])]

try:
    start("h", "Modeling", True)
    for name, graph, outs in GRAPHS:
        t, err, took = build(*graph(), clear=True)
        check(not err, "%s built through op=build (%.2f s)" % (name, took), t[:1500])
        ids = json.loads(re.search(r"names: (\{.*?\})", t).group(1)) if re.search(r"names: (\{.*?\})", t) else {}
        for node, port in outs:
            n, raw = count_of(ids.get(node, node), port)
            check(n > 0, "%s: %s.%s has %d items" % (name, node, port, n), raw[:600])
        for mo in re.finditer(r'"warnings?":\s*(\[[^\]]*\]|"[^"]*")', t):
            print("   %s warning: %s" % (name, mo.group(1)[:300]))
    stop_instance()

    # ---- a window, for the pictures
    if shots:
        os.makedirs(shots, exist_ok=True)
        start("w", "Modeling", False)

        def picture(name, graph, show, mode="Shaded", view="Perspective"):
            """show: [(node name, output to bake)]."""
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
                p = os.path.join(shots, "form72G_%s.png" % name)
                open(p, "wb").write(base64.b64decode(r["png"]))
                print("   picture: " + p)
            check(bool(r.get("png")), "picture " + name, r.get("error"))
            call("run_command", command="SelAll")
            call("run_command", command="Delete")

        picture("skin", skin(), [("w", "Mesh"), ("c", "Mesh")], mode="Rendered")
        picture("jewel", jewel(), [("f", "Mesh"), ("p", "Mesh"), ("ch", "Mesh")], mode="Rendered")
        picture("gridshell", gridshell(), [("n", "Members")], mode="Rendered")
        picture("unfold", unfold(), [("u", "Flat Pieces"), ("u", "Cuts"), ("u", "Mountain Folds"), ("u", "Valley Folds"), ("u", "Tabs"), ("aside", "Geometry")],
                mode="Rendered")
        picture("unfold_top", unfold(), [("u", "Flat Pieces"), ("u", "Cuts"), ("u", "Mountain Folds"), ("u", "Valley Folds"), ("u", "Tabs")],
                view="Top")
        picture("structures", structures(), [("slab", "Surface"), ("t", "Members"), ("r", "Members")], mode="Rendered")
        picture("lattice", lattice(), [("l", "Mesh")], mode="Rendered")
        stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
