# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 72E (docs/commands/batch72_node_ecosystem.md "72E"): origami nodes live through MCP, in a test instance of its own
(socket /tmp/f72e.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog
stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless, Modeling: describe_node answers the fold.* guides; a Miura-ori folded through op=build answers its Worst Hinge
and Stopped By; a Crease Mesh checks a pattern (Flat Foldable, Rigid); Thick Panels, Crease Hinges and an Unfold Drawing with
glue tabs come out of op=build.
With --shots DIR: a window instance draws a folded diagonal-grid pendant with knuckle hinges (jewelry scale), a Yoshimura
lampshade (Wrap), a folded-plate Miura roof of thick panels, a Miura folding at four Fold values, and the unfold drawing
with tabs (form72e_*.png), each shaded and zoomed to fit.
    python3 tests/mcp/test_origami_72e_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn72e-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f72e.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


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


def node_id(text, name):
    """The id op=build gave the node of this name (its answer's names line)."""
    mo = re.search(r"names: (\{.*?\})", text)
    try:
        return json.loads(mo.group(1)).get(name) if mo else None
    except ValueError:
        return None


def answer_json(text):
    """The answer as JSON, or its 'key: value' lines (values as JSON where they are)."""
    try:
        whole = json.loads(text)
        if isinstance(whole, dict):
            return whole
    except ValueError:
        pass
    out = {}
    for line in text.splitlines():
        mo = re.match(r"^([a-z_A-Z]+): (.*)$", line.strip())
        if not mo:
            continue
        try:
            out[mo.group(1)] = json.loads(mo.group(2))
        except ValueError:
            out[mo.group(1)] = mo.group(2)


def number(text):
    """The first value of an op=data answer (its JSON branches), else the first number in it."""
    try:
        return float(json.loads(text)["branches"][0]["values"][0])
    except (ValueError, KeyError, IndexError, TypeError):
        pass
    part = text.split("items")[-1] if "items" in text else text
    mo = re.search(r"-?\d+\.?\d*(?:e-?\d+)?", part)
    return float(mo.group(0)) if mo else None


# ---- the graphs
def miura(fold=0.6, at="0,0,0", cols=6, rows=6, w=10, h=10, angle=70, name=""):
    return ([{"name": "p" + name, "kind": "fold.miura", "set": {"Columns": cols, "Rows": rows, "Width": w, "Height": h, "Angle": angle, "Plane": at}},
             {"name": "f" + name, "kind": "fold.fold", "set": {"Fold": fold}}],
            ["p%s.Mesh -> f%s.Mesh" % (name, name), "p%s.Mountain -> f%s.Mountain" % (name, name), "p%s.Valley -> f%s.Valley" % (name, name),
             "p%s.Facets -> f%s.Facets" % (name, name)])


def pendant():
    """Jewelry: a diagonal grid (pleated hypar) 40 mm across folded into a saddle, its panels 0.6 mm thick with knuckles."""
    return ([{"name": "p", "kind": "fold.diagrid", "set": {"Rings": 5, "Size": 40}},
             {"name": "f", "kind": "fold.fold", "set": {"Fold": 0.55, "Iterations": 3000}},
             {"name": "t", "kind": "fold.thick", "set": {"Thickness": 0.6, "Gap": 0.4}},
             {"name": "k", "kind": "fold.hinge", "set": {"Style": "Knuckles", "Size": 0.6, "Count": 2, "Gap": 0.4}}],
            ["p.Mesh -> f.Mesh", "p.Mountain -> f.Mountain", "p.Valley -> f.Valley", "p.Facets -> f.Facets",
             "f.Folded -> t.Mesh", "f.Mountain -> t.Mountain", "f.Valley -> t.Valley",
             "f.Folded -> k.Mesh", "f.Mountain -> k.Mountain", "f.Valley -> k.Valley"])


def lampshade():
    """A Yoshimura sheet 16 x 3 (320 mm round, 75 mm tall) rolled into a tube (Wrap), stood up: a lampshade."""
    return ([{"name": "p", "kind": "fold.yoshimura", "set": {"Columns": 16, "Rows": 3, "Width": 20, "Height": 25}},
             {"name": "f", "kind": "fold.fold", "set": {"Fold": 0.5, "Wrap": True, "Iterations": 4000}},
             {"name": "up", "kind": "xf.rotate.axis", "set": {"Angle": 90, "Axis": "1,0,0"}}],
            ["p.Mesh -> f.Mesh", "p.Mountain -> f.Mountain", "p.Valley -> f.Valley", "p.Facets -> f.Facets", "f.Folded -> up.Geometry"])


def roof():
    """A folded-plate roof: a Miura-ori 8 x 3 of 3 m x 2.5 m panels, folded part way, 120 mm thick panels."""
    nodes, links = miura(0.35, cols=8, rows=3, w=3000, h=2500, angle=75)
    nodes.append({"name": "t", "kind": "fold.thick", "set": {"Thickness": 120, "Gap": 30, "Side": "Bottom"}})
    links += ["f.Folded -> t.Mesh", "f.Mountain -> t.Mountain", "f.Valley -> t.Valley"]
    return nodes, links


def sequence():
    """One Miura-ori at Fold 0, 0.3, 0.6 and 0.9, side by side: the slider."""
    nodes, links = [], []
    for k, fold in enumerate((0.0, 0.3, 0.6, 0.9)):
        n, l = miura(fold, at="%d,0,0" % (k * 80), name=str(k))
        nodes += n
        links += l
    return nodes, links


def drawing():
    """The unfold drawing of a waterbomb sheet with glue tabs on the left and bottom."""
    return ([{"name": "p", "kind": "fold.waterbomb", "set": {"Columns": 4, "Rows": 4}},
             {"name": "u", "kind": "fold.unfold", "set": {"Tabs": "All", "Tab Width": 3}}],
            ["p.Mesh -> u.Mesh", "p.Mountain -> u.Mountain", "p.Valley -> u.Valley", "p.Facets -> u.Facets"])


try:
    start("h", "Modeling", True)
    for kind in ("fold.miura", "fold.yoshimura", "fold.waterbomb", "fold.diagrid", "fold.crease", "fold.fold", "fold.thick",
                 "fold.hinge", "fold.unfold"):
        t, err = call("describe_node", kind=kind)
        check(not err and kind in t and len(t) > 200, "describe_node " + kind, t[:400])
    t, err, took = build(*miura(0.6), clear=True)
    check(not err and node_id(t, "f") is not None, "Miura-ori folded through op=build (%.2f s)" % took, t[:1500])
    t, err = call("nodes", op="data", id="f", port="Worst Hinge")
    worst = number(t)
    check(not err and worst is not None and worst < 0.01, "Worst Hinge of the rigid Miura: %s degrees" % worst, t[:600])
    t, err = call("nodes", op="data", id="f", port="Stopped By")
    check(not err and ("rest" in t or "iterations" in t or "time" in t), "Stopped By answered", t[:600])
    print("   stopped by: " + t.replace("\n", " ")[:200])
    t, err, took = build([{"name": "p", "kind": "fold.miura"}, {"name": "c", "kind": "fold.crease"}],
                         ["p.Mesh -> c.Mesh", "p.Mountain -> c.Mountain", "p.Valley -> c.Valley"], clear=True)
    check(not err, "Crease Mesh on a Miura-ori (%.2f s)" % took, t[:800])
    t, err = call("nodes", op="data", id="c", port="Flat Foldable")
    check(not err and "true" in t.lower() and "false" not in t.lower(), "every inner vertex flat-foldable", t[:600])
    t, err = call("nodes", op="data", id="c", port="Maekawa")
    check(not err and re.search(r"\b2\b", t) is not None, "Maekawa answered (+-2)", t[:600])
    t, err, took = build(*pendant(), clear=True)
    check(not err, "pendant: diagonal grid, fold, thick panels, knuckles (%.2f s)" % took, t[:1500])
    for port, node in (("Panels", "t"), ("Hinges", "k")):
        t, err = call("nodes", op="data", id=node, port=port)
        check(not err and ("Mesh" in t or "Brep" in t or "mesh" in t), "%s answered" % port, t[:400])
    t, err, took = build(*drawing(), clear=True)
    check(not err, "unfold drawing with tabs (%.2f s)" % took, t[:1200])
    t, err = call("nodes", op="data", id="u", port="Tabs")
    check(not err and ("Curve" in t or "curve" in t), "Tabs answered", t[:400])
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
            build([], [], clear=True)
            call("run_command", command="SelNone")
            call("run_command", command="SetDisplayMode Mode=" + mode)
            call("run_command", command="Zoom Extents")
            time.sleep(1.0)
            r = ask({"cmd": "screenshot", "view": view})
            if r.get("png"):
                p = os.path.join(shots, "form72e_%s.png" % name)
                open(p, "wb").write(base64.b64decode(r["png"]))
                print("   picture: " + p)
            check(bool(r.get("png")), "picture " + name, r.get("error"))
            call("run_command", command="SelAll")
            call("run_command", command="Delete")

        picture("pendant", pendant(), [("t", "Panels"), ("k", "Hinges")])
        picture("lampshade", lampshade(), [("up", "Geometry")])
        picture("roof", roof(), [("t", "Panels")])
        picture("sequence", sequence(), [("f%d" % k, "Folded") for k in range(4)])
        picture("drawing", drawing(), [("u", "Outline"), ("u", "Mountain"), ("u", "Valley"), ("u", "Facets"), ("u", "Tabs")],
                mode="Wireframe", view="Top")
        stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
