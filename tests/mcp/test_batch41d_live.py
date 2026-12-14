# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 41D (docs/commands/diagram.md, section 10): the node graph's analysis layers reach the Diagram command. Live in a
test instance of its own (own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched); a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

- Sun Position + Sun Path + Sight Lines wired to Sun Diagram and Sight Diagram (Environment pack) compute;
- `Diagram Source=Analysis Export=...svg` writes two sheets over the model's box, checks all good;
- a changed hour changes the written drawing (the sun's place), so the drawing follows the parameters;
- HeatMap=Yes writes the plain version; with no diagram node in the graph the command says what to connect;
- MCP's `diagram` tool (41C) draws the same sheets with source=analysis (and refuses view=section for them).

    python3 tests/mcp/test_batch41d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn41d-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dn41d-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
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
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)


def export(name, extra=""):
    path = os.path.join(scratch, name)
    if os.path.exists(path):
        os.remove(path)
    t = ""
    for _ in range(20):  # the graph computes in the background: wait for its pass (at most 10 s)
        t = call("run_command", command="Diagram Source=Analysis %sExport=%s" % (extra, path))
        if "still computing" not in t:
            break
        time.sleep(0.5)
    return t, (open(path, encoding="utf-8").read() if os.path.exists(path) else "")


try:
    t = call("run_command", command="Box 0,0,0 20,20,0 25")
    check("error" not in t.lower()[:40], "a box in the model", t[:400])
    t, svg = export("none.svg")
    check(svg == "" and ("Diagram" in t), "no diagram node yet: nothing written, it says what to connect", t[:600])
    env = "native:Environment/"
    t = call("nodes", op="build", clear=True,
             nodes=[{"name": "pos", "kind": env + "sun.position", "set": {"Hour": 10, "Month": 3, "Day": 21}},
                    {"name": "path", "kind": env + "sun.path", "set": {"Start Month": 3, "Start Day": 21, "End Month": 3, "End Day": 21}},
                    {"name": "sun", "kind": env + "diagram.sun"},
                    {"name": "sight", "kind": env + "view.lines", "set": {"Points": "-20,-30,1.6", "Targets": "40,60,1.6"}},
                    {"name": "dsight", "kind": env + "diagram.sight"}],
             links=["pos.Vector -> sun.Sun", "path.Day Arcs -> sun.Day Arcs", "path.Points -> sun.Sun Points",
                    "sight.Visible -> dsight.Visible", "sight.Blocked -> dsight.Blocked"])
    check(not t.startswith("error") and "error" not in t.lower(), "build: sun and sight analysis wired to diagram nodes", t[:1500])
    t, svg10 = export("h10.svg")
    check("2 analysis sheets" in t and "all good" in t, "Diagram Source=Analysis: 2 sheets, checks all good", t[:600])
    check("SUN" in svg10 and "SIGHT" in svg10, "the SVG has both sheets' titles", svg10[:300])
    t = call("nodes", op="set", id="pos", port="Hour", value="15")
    check(not t.startswith("error"), "hour set to 15", t[:400])
    t, svg15 = export("h15.svg")
    check(svg15 and svg15 != svg10, "the drawing follows the hour (the SVG changed)", t[:400])
    t, heat = export("heat.svg", "HeatMap=Yes ")
    check(heat and heat != svg15 and "all good" in t, "HeatMap=Yes writes the plain version", t[:400])
    mpath = os.path.join(scratch, "mcp.svg")
    t = call("diagram", source="analysis", export=mpath, image=False)
    check(t.startswith("2 tile(s)") and "SUN" in t and "SIGHT" in t and os.path.exists(mpath), "MCP diagram source=analysis: 2 tiles, exported", t[:600])
    check("checks: all good" in t and "style lineage" in t, "its checks pass, the style named", t[:600])
    t = call("diagram", source="analysis", view="section", image=False)
    check("axon or plan" in t, "source=analysis with view=section is refused plainly", t[:400])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
