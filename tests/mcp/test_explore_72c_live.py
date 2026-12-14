# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 72C (docs/commands/batch72_node_ecosystem.md "72C"): exploring a design space through MCP's explore tool, live in a
test instance of its own (socket /tmp/f72c.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless, Modeling: a small mass built with nodes op=build (width, depth, floors; floor area to make large, facade area to
make small, the plan depth as a metric, the box shown); explore op=run finds the Pareto front and answers representatives
with a sheet of thumbnails; op=pick marks two, the next Pareto round starts from them; an interactive generation, picks
bred into the next; op=list with a filter; op=cluster; op=restore switches the model; op=to_options makes design options
(design_options lists them); op=to_asset saves an asset (assets op=find finds it). At Read Only, list answers and run is
refused.
With --shots DIR: a window instance for the pictures (form72c_*.png): the Pareto scatter and parallel coordinates, the
interactive generation's thumbnails, the catalogue in clusters.
    python3 tests/mcp/test_explore_72c_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn72c-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f72c.sock"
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


def call_full(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    images = [c.get("data") for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def call(tool, **args):
    t, err, _ = call_full(tool, **args)
    return t, err


def ask(req, timeout=None):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout or LIMIT_S + 10)
    finally:
        dog.call_started = None


def save_png(b64, name):
    p = os.path.join(shots, name)
    open(p, "wb").write(base64.b64decode(b64))
    print("   picture: " + p, flush=True)
    return p


MASS = ([{"name": "W", "kind": "slider", "set": {"Min": 10, "Max": 60, "Value": 30}, "props": {"name": "W", "slider.decimals": "1"}},
         {"name": "D", "kind": "slider", "set": {"Min": 10, "Max": 40, "Value": 20}, "props": {"name": "D", "slider.decimals": "1"}},
         {"name": "F", "kind": "slider", "set": {"Min": 2, "Max": 20, "Value": 6}, "props": {"name": "F", "slider.decimals": "0"}},
         {"name": "genome", "kind": "list"},
         {"name": "area", "kind": "expression", "set": {"Expression": "x * y * z"}, "props": {"name": "Area"}},
         {"name": "facade", "kind": "expression", "set": {"Expression": "2 * (x + y) * z * 3.5"}, "props": {"name": "Facade"}},
         {"name": "depth", "kind": "expression", "set": {"Expression": "min(x, y)"}, "props": {"name": "Depth"}},
         {"name": "hx", "kind": "expression", "set": {"Expression": "x / 2"}},
         {"name": "hy", "kind": "expression", "set": {"Expression": "x / 2"}},
         {"name": "hz", "kind": "expression", "set": {"Expression": "x * 1.75"}},
         {"name": "box", "kind": "sf.center_box"},
         {"name": "solver", "kind": "solver.evolve"}],
        ["W.Value -> genome.A", "D.Value -> genome.B", "F.Value -> genome.C",
         "W.Value -> area.x", "D.Value -> area.y", "F.Value -> area.z",
         "W.Value -> facade.x", "D.Value -> facade.y", "F.Value -> facade.z",
         "W.Value -> depth.x", "D.Value -> depth.y",
         "W.Value -> hx.x", "D.Value -> hy.x", "F.Value -> hz.x",
         "hx.Result -> box.X", "hy.Result -> box.Y", "hz.Result -> box.Z",
         "genome.List -> solver.Genome", "area.Result -> solver.Fitness", "facade.Result -> solver.Fitness",
         "depth.Result -> solver.Metrics", "box.Box -> solver.Show"])
OBJECTIVES = [{"name": "Area", "goal": "max"}, {"name": "Facade", "goal": "min"}]


def ids_in(text):
    return [int(x) for x in re.findall(r"^\s*#(\d+) ", text, re.M)]


def build_mass():
    t, err = call("nodes", op="build", nodes=MASS[0], links=MASS[1], clear=True)
    check(not err, "the mass graph through nodes op=build", t[:800])
    # Previews off, but the box: the model shows the mass.
    for n in ("area", "facade", "depth", "hx", "hy", "hz"):
        call("nodes", op="preview", id=n, on=False)
    return t


try:
    start("h", "Modeling", True)
    build_mass()
    # ---- the Pareto front, representatives with a sheet of thumbnails
    t0 = time.time()
    t, err, images = call_full("explore", op="run", mode="pareto", objectives=OBJECTIVES, population=24, generations=15, show=4, seed=3)
    took = time.time() - t0
    check(not err and "Pareto front (" in t and "representative solutions" in t, "explore op=run: the Pareto front and representatives", t[:1500])
    check(len(images) == 1, "a sheet of thumbnails with the answer")
    reps = ids_in(t.split("representative solutions")[1]) if "representative solutions" in t else []
    check(len(reps) == 4, "four representatives", t[-1200:])
    front_lines = re.findall(r"^\s+#\d+ .*front.*$", t, re.M)
    check(len(front_lines) >= 5, "the front has %d members" % len(front_lines))
    print("   pareto run %.2f s" % took)
    # ---- the user's picks: the next round starts from them
    t, err = call("explore", op="pick", ids=reps[:2])
    check(not err and "2 picked" in t, "op=pick marks two (a Pareto round: not bred)", t[:600])
    t, err = call("explore", op="list", picked=True, image=False)
    check(not err and set(ids_in(t)) == set(reps[:2]), "op=list picked=true lists them", t[:800])
    t, err = call("explore", op="run", mode="pareto", population=16, generations=6, show=3, seed=4)
    check(not err and "round 2" in t, "a second Pareto round from the picks", t[:600])
    # ---- interactive
    t, err, images = call_full("explore", op="run", mode="interactive", count=8, from_picks=False, seed=5)
    gen0 = ids_in(t.split("solutions:")[1]) if "solutions:" in t else []
    check(not err and len(gen0) == 8 and len(images) == 1, "op=run mode=interactive: 8 candidates and their sheet", t[:1200])
    t, err, images = call_full("explore", op="pick", ids=gen0[:2])
    bred = ids_in(t.split("solutions:")[1]) if "solutions:" in t else []
    check(not err and "Bred from" in t or "bred from" in t, "op=pick breeds the next generation", t[:1200])
    check(len(bred) >= 6 and set(gen0[:2]) <= set(bred), "the next generation keeps the picks and adds children (%d)" % len(bred), t[:800])
    # ---- list with a filter, cluster
    t, err = call("explore", op="list", filter="Area > 5000", limit=100, image=False)
    areas = [float(x) for x in re.findall(r"Area ([0-9.e+]+) \(max\)", t)]
    check(not err and areas and all(a > 5000 for a in areas), "op=list filter=\"Area > 5000\": %d entries, all over 5000" % len(areas), t[:800])
    t, err = call("explore", op="list", filter="Height > 3")
    check(err and "no column Height" in t, "an unknown column is said", t[:300])
    t, err, images = call_full("explore", op="cluster", k=3)
    check(not err and "3 clusters" in t and len(ids_in(t)) == 3 and len(images) == 1, "op=cluster k=3: one solution a cluster", t[:900])
    # ---- restore, design options, asset
    target = reps[1]
    t, err = call("explore", op="restore", id=target)
    check(not err and ("Switched to solution #%d" % target) in t, "op=restore switches the graph", t[:500])
    scene, _ = call("get_scene")
    t, err = call("explore", op="to_options", ids=reps[:2], group="Mass")
    check(not err and "2 solutions saved as design options of Mass" in t, "op=to_options: two design options", t[:500])
    t, err = call("design_options", op="list")
    check(not err and "Mass" in t and ("S%d" % reps[0]) in t and ("S%d" % reps[1]) in t, "design_options lists the group Mass", t[:900])
    t, err = call("explore", op="to_asset", id=target, name="Explored mass")
    check(not err and "user:" in t, "op=to_asset saves an asset", t[:400])
    t, err = call("assets", op="find", query="explore")
    check(not err and "Explored mass" in t, "assets op=find finds it", t[:600])
    stop_instance()

    # ---- Read Only: list answers, run is refused
    start("r", "Read", True)
    build_err = call("nodes", op="build", nodes=MASS[0], links=MASS[1], clear=True)[1]
    t, err = call("explore", op="list")
    check(not err or "no Evolutionary Solver" in t, "Read Only: op=list answers", t[:300])
    t, err = call("explore", op="run")
    check(err and "Read Only" in t, "Read Only: op=run is refused", t[:300])
    stop_instance()

    # ---- a window, for the pictures
    if shots:
        os.makedirs(shots, exist_ok=True)
        start("w", "Modeling", False)
        build_mass()
        t, err, images = call_full("explore", op="run", mode="pareto", objectives=OBJECTIVES, population=32, generations=25, show=4, seed=3, chart=True)
        check(not err and len(images) == 2, "window: the front with its chart", t[:400])
        reps = ids_in(t.split("representative solutions")[1]) if "representative solutions" in t else []
        # The window's first showing answers the request early (as any window opened during a request): show it first.
        ask({"cmd": "explore", "op": "ui", "tab": "pareto", "size": [1180, 720]})
        time.sleep(1.0)
        r = ask({"cmd": "explore", "op": "ui", "tab": "pareto", "click": reps[1] if len(reps) > 1 else 1, "grab": True})
        check(r.get("ok") and r.get("png"), "window: the Pareto tab, a point clicked", json.dumps(r)[:400])
        if r.get("png"):
            save_png(r["png"], "form72c_pareto.png")
        if images:
            save_png(images[0], "form72c_pareto_representatives.png")
        t, err, images = call_full("explore", op="run", mode="interactive", count=12, from_picks=False, seed=8)
        gen0 = ids_in(t.split("solutions:")[1]) if "solutions:" in t else []
        for x in gen0[:3]:
            ask({"cmd": "explore", "op": "ui", "tab": "interactive", "pick": x})
        r = ask({"cmd": "explore", "op": "ui", "tab": "interactive", "grab": True})
        check(r.get("ok") and r.get("png"), "window: the interactive generation with three picked", r.get("error"))
        if r.get("png"):
            save_png(r["png"], "form72c_interactive.png")
        t, err = call("explore", op="pick", ids=gen0[:3])
        r = ask({"cmd": "explore", "op": "ui", "tab": "interactive", "grab": True})
        if r.get("png"):
            save_png(r["png"], "form72c_interactive_bred.png")
        t, err, images = call_full("explore", op="cluster", k=4)
        r = ask({"cmd": "explore", "op": "ui", "tab": "catalogue", "grab": True})
        check(r.get("ok") and r.get("png"), "window: the catalogue in clusters", r.get("error"))
        if r.get("png"):
            save_png(r["png"], "form72c_catalogue.png")
        if images:
            save_png(images[0], "form72c_clusters_sheet.png")
        stop_instance()
except Exception as e:  # noqa: BLE001
    import traceback
    traceback.print_exc()
    check(False, "the test ran to the end", repr(e))
    try:
        stop_instance()
    except Exception:  # noqa: BLE001
        pass

print("%s explore_72c_live (%d failed)" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
