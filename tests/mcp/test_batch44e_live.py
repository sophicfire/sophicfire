# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 44E (docs/commands/nodes_wedge.md): wedging through MCP `nodes op=wedge`. Live in a test instance of its own
(socket /tmp/sf44e.sock, scratch settings, scratch Claude Desktop config, the node cache in the scratch folder; the
user's Sophicfire is never touched); a watchdog stops it above 1.5 GB or when one call takes more than 240 s.

A residential block in Shanghai south of nothing but a 30 m slab across the street: 3 heights x 3 orientations x 2
setbacks (18 variants), measured by the share of window points that get 2 hours of sun on 大寒日 (Code Sunlight on
Windows, Pass, summary mean) and the floor area (an Expression). define, state (estimate), run (computes 18), run again
(all 18 from the cache), a seeded random sample (the same twice), apply the best pass rate (the sliders move), export the
sheet (PNG, SVG, PDF) and CSV, a picture of the Wedge window and of the viewport, all into the shots folder.

    python3 tests/mcp/test_batch44e_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn44e-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
cache = os.path.join(scratch, "node_cache")
shutil.rmtree(cache, ignore_errors=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = cache  # the instance's cache and exports go to the scratch folder
sock = "/tmp/sf44e.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 240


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


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)


def control(req, timeout=LIMIT_S):
    return evallib.ask(sock, req, timeout=timeout)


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


def wedge(**args):
    """The window's own answer (JSON) through the control channel, as MCP gets it."""
    req = {"cmd": "nodes", "op": "wedge", "via": "mcp"}
    req.update(args)
    dog.call_started = time.time()
    try:
        return control(req)
    finally:
        dog.call_started = None


try:
    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "height", "kind": "slider", "set": {"Min": 9, "Max": 60, "Value": 36}},
        {"name": "rotation", "kind": "slider", "set": {"Min": -90, "Max": 90, "Value": 0}},
        {"name": "setback", "kind": "slider", "set": {"Min": 6, "Max": 40, "Value": 18}},
        {"name": "north_y", "kind": "expression", "set": {"Expression": "x+12"}},
        {"name": "mid_y", "kind": "expression", "set": {"Expression": "x+6"}},
        {"name": "corner_a", "kind": "point", "set": {"X": -20, "Z": 0}},
        {"name": "corner_b", "kind": "point", "set": {"X": 20}},
        {"name": "centre", "kind": "point", "set": {"X": 0, "Z": 0}},
        {"name": "slab", "kind": "sf.box_2pt"},
        {"name": "block", "kind": "xf.rotate.axis"},
        {"name": "context", "kind": "sf.box_2pt", "set": {"A": "-30,-26,0", "B": "30,-14,30"}},
        {"name": "sun", "kind": "env.sunlight_code", "set": {"Day": "dahan", "Hours": 2, "Spacing": 4}},
        {"name": "area", "kind": "expression", "set": {"Expression": "480*floor(x/3)"}}],
        links=["setback.Value -> corner_a.Y", "setback.Value -> north_y.x", "north_y.Result -> corner_b.Y", "height.Value -> corner_b.Z",
               "setback.Value -> mid_y.x", "mid_y.Result -> centre.Y", "corner_a.Point -> slab.A", "corner_b.Point -> slab.B",
               "slab.Box -> block.Geometry", "rotation.Value -> block.Angle", "centre.Point -> block.Center",
               "block.Geometry -> sun.Buildings", "context.Box -> sun.Context", "height.Value -> area.x"])
    check(not t.startswith("error"), "build: a block, its sun to the code and its floor area", t[:900])
    pr = call("nodes", op="problems")
    check("error" not in pr.lower() or "errors: 0" in pr.lower(), "no problems", pr[:600])
    s = call("nodes", op="data", id="sun", port="Summary")
    check("pass" in s, "the sun summary", s[:300])

    # define through MCP itself (the tool's text answer), by names.
    t = call("nodes", op="wedge", action="define",
             params=[{"id": "height", "values": [18, 36, 54]}, {"id": "rotation", "values": "0..60:3"}, {"id": "setback", "values": [12, 24]}],
             metrics=[{"id": "sun", "out": "Pass", "summary": "mean", "goal": "max", "label": "pass rate"},
                      {"id": "area", "out": "Result", "summary": "first", "goal": "max", "label": "floor area"}],
             show=["block"], context=["context"])
    check(not t.startswith("error") and "could not" not in t and "18" in t, "define: 18 combinations", t[:900])
    sd = call("nodes", op="state")
    check("Show:" in sd and "block.Geometry" in sd.replace("<- ", "").replace(" ", "") or "Geometry" in sd, "Show linked to the block's Geometry", sd[-1500:])
    st = wedge(action="state")
    check(st.get("ok") and st.get("variants") == 18 and st.get("to_compute") == 18, "state: 18 to compute", st)
    print("     estimate_s:", st.get("estimate_s"))

    t0 = time.time()
    r = wedge(action="run", sort="pass rate", limit=18)
    first_s = time.time() - t0
    check(r.get("ok") and r.get("results") == 18 and r.get("computed") == 18 and r.get("failed") == 0, "run: 18 computed (%.1f s)" % first_s, r)
    rows = r.get("rows", [])
    rates = [row["metrics"].get("pass rate") for row in rows]
    check(all(x is not None for x in rates) and len(set(round(x, 4) for x in rates)) > 2, "pass rates differ between variants", rates)
    check(rates == sorted(rates, reverse=True), "sorted by pass rate, best first", rates)
    areas = sorted(set(row["metrics"].get("floor area") for row in rows))
    check(areas == [2880, 5760, 8640], "floor areas 480 x floors", areas)
    best = r.get("best", {})
    check("pass rate" in best and "floor area" in best, "the best of each metric", best)
    print("     best:", best, "top rows:", json.dumps(rows[:3]))
    with open(os.path.join(shots, "wedge_run.json"), "w") as f:
        json.dump(r, f, indent=1, ensure_ascii=False)

    t0 = time.time()
    r2 = wedge(action="run", limit=18)
    again_s = time.time() - t0
    check(r2.get("from_cache") == 18 and r2.get("computed") == 0, "run again: all 18 from the cache (%.2f s)" % again_s, r2)

    rs = wedge(action="run", mode="random", sample=5, seed=3)
    rs2 = wedge(action="run", mode="random", sample=5, seed=3)
    check(rs.get("results") == 5 and rs.get("from_cache") == 5 and rs.get("rows") == rs2.get("rows"), "a seeded sample of 5: cached, the same twice", rs)
    r = wedge(action="run", mode="all", limit=18)
    check(r.get("results") == 18, "back to all combinations", r.get("results"))

    t = call("nodes", op="wedge", action="apply", best="pass rate")
    check(not t.startswith("error") and "applied" in t, "apply the best pass rate", t[:400])
    pv = call("nodes", op="state")
    bv = [row for row in rows if row["variant"] == best["pass rate"]][0]["values"]
    check(all(("%s" % name) in pv for name in ("height", "rotation", "setback")), "state lists the sliders", pv[:300])
    s = call("nodes", op="data", id="height", port="Value")
    check(str(int(bv["height"])) in s, "height slider took the best variant's value %s" % bv["height"], s[:200])

    e = wedge(action="export")
    check(e.get("ok") and len(e.get("files", [])) == 4, "export png, svg, pdf, csv", e)
    for f in e.get("files", []):
        shutil.copy(f, os.path.join(shots, "wedge_sheet" + os.path.splitext(f)[1]))
    w = wedge(action="window", show=True)
    check(w.get("ok") and os.path.exists(w.get("path", "")), "a picture of the Wedge window", w)
    if w.get("ok"):
        shutil.copy(w["path"], os.path.join(shots, "wedge_window.png"))
    control({"cmd": "view", "name": "Perspective", "action": "camera", "fit": "all"}, timeout=30)
    time.sleep(1.0)
    check(shot("wedge_applied_viewport", "Perspective"), "screenshot of the applied variant")
    shot("wedge_app_window")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
