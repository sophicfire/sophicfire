# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 40M (docs/commands/batch40_plan.md): a hidden wire is still a wire for MCP clients. Live in a test instance of its
own (own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched); a watchdog
stops it above 1.5 GB or when one call takes more than 90 s.

- a graph file whose Expression node has its x input's wire hidden (props "wire.x": "hidden") and two view bookmarks
  loads (the graph reader passes over "bookmarks");
- nodes op=state writes that input "x:... <- 1.Value [wire=hidden]", the other input without the mark.

    python3 tests/mcp/test_batch40m_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn40m-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dn40m-", dir="/tmp")  # short: a socket path has a length limit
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


graph = {
    "format": "dnurbs-nodes", "version": 3,
    "nodes": [
        {"id": 1, "kind": "number", "x": 0, "y": 0},
        {"id": 2, "kind": "number", "x": 0, "y": 120},
        {"id": 3, "kind": "expression", "x": 300, "y": 0, "props": {"wire.x": "hidden"}},
    ],
    "links": [{"from": 1, "out": "Value", "to": 3, "in": "x"}, {"from": 2, "out": "Value", "to": 3, "in": "y"}],
    "bookmarks": [{"slot": 1, "path": [], "x": 150, "y": 60, "zoom": 0.8}, {"slot": 3, "path": [], "x": 0, "y": 0, "zoom": 1.5}],
}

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


try:
    path = os.path.join(scratch, "hidden_wire.dnnodes")
    with open(path, "w") as f:
        json.dump(graph, f)
    text = call("nodes", op="load", path=path)
    check("error" not in text.lower()[:80], "the graph with a hidden wire and bookmarks loads", text[:600])
    state = call("nodes", op="state")
    rows = []  # the answer: a few words, then one node a line
    for line in state.splitlines():
        try:
            rows.append(json.loads(line))
        except ValueError:
            pass
    expr = next((r for r in rows if r.get("kind") == "expression"), {})
    ins = expr.get("in", [])
    x = next((s for s in ins if s.startswith("x:")), "")
    y = next((s for s in ins if s.startswith("y:")), "")
    check("<- 1.Value" in x and x.endswith("[wire=hidden]"), "state: the hidden input still shows its link, marked", ins or state[:1200])
    check("<- 2.Value" in y and "wire=" not in y, "state: the other input without the mark", ins)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
