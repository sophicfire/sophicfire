# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 72D (docs/commands/batch72_node_ecosystem.md "72D"): the physics goal library live through MCP, in a test instance
of its own (socket /tmp/f72d.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless, Modeling: a hanging net on a Live Solver; nodes op=physics action=step steps=N runs N iterations and answers the
residuals per goal kind and why it stopped; action=grab near=[x,y,z] target=[x,y,z] steps=N pulls the nearest particle
there (the net follows); release lets it go back. A Solver graph of the new goals (Developable, Mesh Check) answers its
Residuals and Stopped By.
With --shots DIR: a window instance draws a form-found shell, planarized facade panels with the planarity colours (before
and after), a developable strip and a folded plate (form72d_*.png), each shaded and zoomed to fit.
    python3 tests/mcp/test_physics_goals_72d_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn72d-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f72d.sock"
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
    return out


def net(solver_kind, force="0,0,-0.01", width=8, count=8):
    """A net held at its corners, every vertex loaded."""
    return ([{"name": "m", "kind": "mesh.plane", "set": {"Width": width, "Height": width, "Width Count": count, "Height Count": count}},
             {"name": "sp", "kind": "phys.meshsprings", "set": {"Factor": 0.9}},
             {"name": "an", "kind": "phys.anchor", "set": {"Hard": True}},
             {"name": "ld", "kind": "phys.load", "set": {"Force": force}},
             {"name": "lv", "kind": solver_kind}],
            ["m.Mesh -> sp.Mesh", "sp.Corners -> an.Point", "m.Mesh -> ld.Points", "sp.Goals -> lv.Goals", "an.Goal -> lv.Goals 2", "ld.Goal -> lv.Goals 3"])


# ---- the pictures' graphs
def shell():
    """A shell found by hanging a net upside down: a 14 x 14 net, every edge point held, loaded upwards."""
    return ([{"name": "m", "kind": "mesh.plane", "set": {"Width": 12, "Height": 12, "Width Count": 14, "Height Count": 14}},
             {"name": "sp", "kind": "phys.meshsprings", "set": {"Factor": 0.7}},
             {"name": "an", "kind": "phys.anchor", "set": {"Hard": True}},
             {"name": "ld", "kind": "phys.load", "set": {"Force": "0,0,0.08"}},
             {"name": "sm", "kind": "phys.smooth", "set": {"Strength": 0.05}},
             {"name": "s", "kind": "phys.solver"}],
            ["m.Mesh -> sp.Mesh", "sp.Naked -> an.Point", "m.Mesh -> ld.Points", "m.Mesh -> sm.Mesh",
             "sp.Goals -> s.Goals", "an.Goal -> s.Goals 2", "ld.Goal -> s.Goals 3", "sm.Goals -> s.Goals 4"])


def facade():
    """A doubly curved net (hung from its corners) as facade panels: its planarity colours as it is (moved aside) and after
    Planarize with springs keeping its shape."""
    return ([{"name": "m", "kind": "mesh.plane", "set": {"Width": 10, "Height": 10, "Width Count": 10, "Height Count": 10}},
             {"name": "sp", "kind": "phys.meshsprings", "set": {"Factor": 0.85}},
             {"name": "an", "kind": "phys.anchor", "set": {"Hard": True}},
             {"name": "ld", "kind": "phys.load", "set": {"Force": "0,0,-0.02"}},
             {"name": "hang", "kind": "phys.solver"},
             {"name": "before", "kind": "phys.mesh.check", "set": {"Tolerance": 0.002}},
             {"name": "aside", "kind": "xf.move", "set": {"Motion": "-12,0,0"}},
             {"name": "keep", "kind": "phys.meshsprings", "set": {"Factor": 1, "Strength": 0.2}},
             {"name": "an2", "kind": "phys.anchor", "set": {"Hard": True}},
             {"name": "flat", "kind": "phys.planarize"},
             {"name": "s", "kind": "phys.solver"},
             {"name": "after", "kind": "phys.mesh.check", "set": {"Tolerance": 0.002}}],
            ["m.Mesh -> sp.Mesh", "sp.Corners -> an.Point", "m.Mesh -> ld.Points", "sp.Goals -> hang.Goals", "an.Goal -> hang.Goals 2",
             "ld.Goal -> hang.Goals 3", "hang.Geometry -> before.Mesh", "before.Coloured Faces -> aside.Geometry",
             "hang.Geometry -> keep.Mesh", "keep.Corners -> an2.Point", "hang.Geometry -> flat.Mesh",
             "keep.Goals -> s.Goals", "an2.Goal -> s.Goals 2", "flat.Goals -> s.Goals 3", "s.Geometry -> after.Mesh"])


def strip():
    """A strip hung from its corners (curved both ways), then made developable with soft springs keeping its size."""
    return ([{"name": "m", "kind": "mesh.plane", "set": {"Width": 16, "Height": 3, "Width Count": 16, "Height Count": 3}},
             {"name": "sp", "kind": "phys.meshsprings", "set": {"Factor": 0.9}},
             {"name": "an", "kind": "phys.anchor", "set": {"Hard": True}},
             {"name": "ld", "kind": "phys.load", "set": {"Force": "0,0.004,-0.01"}},
             {"name": "hang", "kind": "phys.solver"},
             {"name": "keep", "kind": "phys.meshsprings", "set": {"Factor": 1, "Strength": 0.05}},
             {"name": "an2", "kind": "phys.anchor", "set": {"Hard": True}},
             {"name": "dev", "kind": "phys.developable"},
             {"name": "s", "kind": "phys.solver"},
             {"name": "check", "kind": "phys.mesh.check"}],
            ["m.Mesh -> sp.Mesh", "sp.Corners -> an.Point", "m.Mesh -> ld.Points", "sp.Goals -> hang.Goals", "an.Goal -> hang.Goals 2",
             "ld.Goal -> hang.Goals 3", "hang.Geometry -> keep.Mesh", "keep.Corners -> an2.Point", "hang.Geometry -> dev.Mesh",
             "keep.Goals -> s.Goals", "an2.Goal -> s.Goals 2", "dev.Goals -> s.Goals 3", "s.Geometry -> check.Mesh"])


def plate():
    """A folded plate: a 12 x 4 plate of six panels, creases across it folded +60 / -60 alternately, panels kept flat and
    their size, one end held."""
    nodes = [{"name": "m", "kind": "mesh.plane", "set": {"Width": 12, "Height": 4, "Width Count": 6, "Height Count": 1}},
             {"name": "h", "kind": "phys.hinges", "set": {"Angles": "60;-60;60;-60;60"}},
             {"name": "sp", "kind": "phys.meshsprings", "set": {"Factor": 1, "Strength": 10}},
             {"name": "flat", "kind": "phys.planarize", "set": {"Strength": 10}},
             {"name": "a1", "kind": "phys.anchor", "set": {"Point": "-6,-2,0;-6,2,0", "Hard": True}},
             {"name": "s", "kind": "phys.solver"}]
    links = ["m.Mesh -> h.Mesh", "m.Mesh -> sp.Mesh", "m.Mesh -> flat.Mesh", "h.Goals -> s.Goals", "sp.Goals -> s.Goals 2",
             "flat.Goals -> s.Goals 3", "a1.Goal -> s.Goals 4"]
    for k, x in enumerate((-4, -2, 0, 2, 4)):
        nodes.append({"name": "c%d" % k, "kind": "crv.line", "set": {"Start": "%d,-2,0" % x, "End": "%d,2,0" % x}})
        links.append("c%d.Line -> h.Edges" % k)
    return nodes, links


try:
    start("h", "Modeling", True)
    # ---- a Live Solver run N steps through MCP, its residuals read, a particle grabbed
    t, err, took = build(*net("phys.live"), clear=True)
    lv = node_id(t, "lv")
    check(not err and lv is not None, "a hanging net on a Live Solver (id %s)" % lv, t[:1200])
    t, err = call("nodes", op="physics", id=lv, action="step", steps=4000)
    a = answer_json(t)
    kinds = [r.get("kind") for r in a.get("residuals", [])]
    check(not err and a.get("stopped_by") in ("rest", "steps") and "Length" in kinds and "Anchor" in kinds,
          "physics action=step steps=4000: stopped by %s after %s, residuals %s" % (a.get("stopped_by"), a.get("steps_run"), kinds), t[:1500])
    low = a.get("lowestZ", 0)
    check(low < -1, "the net hangs (lowest z %.3f)" % low)
    t, err = call("nodes", op="physics", id=lv, action="grab", near=[0, 0, low], target=[0, 0, 2], steps=4000)
    a = answer_json(t)
    grabs = a.get("grabs", [])
    at = grabs[0]["at"] if grabs else [9, 9, 9]
    check(not err and len(grabs) == 1 and abs(at[2] - 2) < 0.1 and a.get("highestZ", 0) > 1.5,
          "grab near the lowest point, pulled to z 2: it is at %s and the net follows (highest %.3f, worst residual %.3g)"
          % ([round(x, 3) for x in at], a.get("highestZ", 0), a.get("worst_residual", -1)), t[:1500])
    t, err = call("nodes", op="physics", id=lv, action="release", steps=4000)
    a = answer_json(t)
    check(not err and not a.get("grabs") and abs(a.get("lowestZ", 0) - low) < 0.01, "release: the net hangs again (lowest %.3f)" % a.get("lowestZ", 0), t[:800])
    # ---- the new goals through a Solver: Residuals and Stopped By in the answer
    t, err, took = build(*strip(), clear=True)
    check(not err and "Developable:" in t and "rest: after" in t, "developable strip through op=build: Residuals and Stopped By answered (%.2f s)" % took, t[:2500])
    t, err = call("nodes", op="data", id="check", port="Worst Defect")
    mo = re.search(r"-?\d+\.?\d*(e-?\d+)?", t.split("items")[-1] if "items" in t else t)
    check(not err and "Worst Defect" in t or mo is not None, "Mesh Check's Worst Defect read", t[:600])
    print("   worst defect answer: " + t.replace("\n", " ")[:300])
    t, err, took = build(*plate(), clear=True)
    check(not err and "Hinge: 5 goals" in t and "rest: after" in t, "folded plate through op=build (%.2f s)" % took, t[:2500])
    stop_instance()

    # ---- a window, for the pictures
    if shots:
        os.makedirs(shots, exist_ok=True)
        start("w", "Modeling", False)

        def picture(name, graph, show, mode="Shaded", view="Perspective"):
            """show: {node name: output to bake}."""
            t, err, took = build(*graph, clear=True)
            check(not err, "window: %s (%.2f s)" % (name, took), t[:600])
            ids = json.loads(re.search(r"names: (\{.*?\})", t).group(1))
            # The results baked (with their colours) so Zoom Extents frames them; the previews off; deleted after the
            # picture.
            for n, out in show.items():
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
                p = os.path.join(shots, "form72d_%s.png" % name)
                open(p, "wb").write(base64.b64decode(r["png"]))
                print("   picture: " + p)
            check(bool(r.get("png")), "picture " + name, r.get("error"))
            call("run_command", command="SelAll")
            call("run_command", command="Delete")

        picture("shell", shell(), {"s": "Geometry"})
        # The planarity colours show in the Rendered display (object colours on the faces).
        picture("facade", facade(), {"aside": "Geometry", "after": "Coloured Faces"}, mode="Rendered")
        picture("strip", strip(), {"s": "Geometry"})
        picture("plate", plate(), {"s": "Geometry"})
        stop_instance()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
