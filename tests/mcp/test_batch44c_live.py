# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 44C (docs/commands/nodes_attributes.md, "测量场"): the measure fields through MCP `nodes`. Live in a test instance
of its own (socket /tmp/sf44c.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched); a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

- describe_node gives each measure kind's guide, and attr.code's names the Other input and @@;
- op=build: Thickness Field on a box, Element Code reading it through Other (@@thickness), op=data attributes=true;
- the three examples open with op=example, compute without problems; a screenshot of each goes to the scratch folder.

    python3 tests/mcp/test_batch44c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn44c-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf44c.sock"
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


try:
    for k in ("measure.distance", "measure.geodesic", "measure.thickness", "measure.curvature", "measure.visibility", "measure.facing", "measure.size"):
        t = call("describe_node", kind=k)
        check("example" in t.lower() and not t.startswith("error"), "describe_node " + k, t[:400])
    t = call("describe_node", kind="attr.code")
    check("@@" in t and "Other" in t, "describe_node attr.code names Other and @@", t[-600:])

    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "box", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "10,10,3"}},
        {"name": "t", "kind": "measure.thickness", "set": {"Domain": "face"}},
        {"name": "p", "kind": "mesh.plane", "set": {"Width Count": 4, "Height Count": 4}},
        {"name": "code", "kind": "attr.code", "set": {"Domain": "face", "Code": "@t = @@thickness\n@thin:group = @t < 5"}}],
        links=["box.Box -> t.Geometry", "p.Mesh -> code.Geometry", "t.Geometry -> code.Other"])
    check(not t.startswith("error"), "build: thickness, then Element Code reading it through Other", t[:800])
    d = call("nodes", op="data", id="t", port="Values")
    check("3" in d and "10" in d, "thickness of a 10 x 10 x 3 box: 3 and 10", d[:600])
    d = call("nodes", op="data", id="code", port="Geometry", attributes=True, domain="face")
    check("thin" in d and "t" in d, "op=data attributes=true shows @t and the group thin", d[:900])
    pr = call("nodes", op="problems")
    check("error" not in pr.lower() or "errors: 0" in pr.lower(), "no problems", pr[:600])

    for key in ("measure_windows_park", "measure_facade_visibility", "measure_shell_curvature"):
        t = call("nodes", op="example", name=key)
        check(not t.startswith("error"), "example %s opens" % key, t[:400])
        pr = call("nodes", op="problems")
        check("errors: 1" not in pr and "level\":\"error" not in pr and "level\":\"warning" not in pr, "example %s: no problems" % key, pr[:600])
        evallib.ask(sock, {"cmd": "view", "name": "Perspective", "action": "camera", "fit": "all"}, timeout=30)
        time.sleep(1.0)
        check(shot("shot_" + key, "Perspective"), "screenshot of %s" % key)
        shot("window_" + key)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
