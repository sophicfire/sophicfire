# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 41A (docs/commands/batch41_plan.md): batch-40 leftovers seen by an MCP client. Live in a test instance of its own
(own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it
above 1.5 GB or when one call takes more than 90 s.

- nodes op=prop key=wire.<input> value=faint|hidden|normal sets how the wire into that input is drawn: state marks it
  [wire=faint] / [wire=hidden], normal takes the mark away; one undo step each; a wrong
  input or value is refused and says what there is;
- nodes op=savekind language=javascript writes a real node kind file (.dnnode, "language": "javascript"), not a saved
  subnet; the kind is found and computes in a build.

    python3 tests/mcp/test_batch41a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn41a-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dn41a-", dir="/tmp")  # short: a socket path has a length limit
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


def rows(text):
    out = []
    for line in text.splitlines():
        try:
            out.append(json.loads(line))
        except ValueError:
            pass
    return out


def expr_inputs():
    st = call("nodes", op="state")
    e = next((r for r in rows(st) if r.get("kind") == "expression"), {})
    ins = e.get("in", [])
    return next((s for s in ins if s.startswith("x:")), ""), next((s for s in ins if s.startswith("y:")), ""), e


try:
    t = call("nodes", op="build", clear=True,
             nodes=[{"name": "a", "kind": "number", "set": {"Value": 2}}, {"name": "b", "kind": "number", "set": {"Value": 5}},
                    {"name": "e", "kind": "expression", "set": {"Expression": "x+y"}}],
             links=["a.Value -> e.x", "b.Value -> e.y"])
    check(not t.startswith("error"), "build: two numbers into an Expression", t[:600])
    x, y, e0 = expr_inputs()

    t = call("nodes", op="prop", id="e", key="wire.x", value="faint")
    check(not t.startswith("error"), "prop wire.x=faint accepted", t[:600])
    x, y, e1 = expr_inputs()
    check(x.endswith("[wire=faint]") and "wire=" not in y, "state marks x [wire=faint], y not", (x, y))
    t = call("nodes", op="prop", id="e", key="wire.x", value="hidden")
    x, y, e2 = expr_inputs()
    check(x.endswith("[wire=hidden]"), "then hidden: [wire=hidden]", x)
    t = call("nodes", op="undo")
    x, y, _ = expr_inputs()
    check(x.endswith("[wire=faint]"), "one undo: back to faint", x)
    t = call("nodes", op="prop", id="e", key="wire.x", value="normal")
    x, y, _ = expr_inputs()
    check("wire=" not in x and "<- " in x, "normal: no mark, still linked", x)
    t = call("nodes", op="prop", id="e", key="wire.q", value="hidden")
    check(t.startswith("error") and "x" in t and "y" in t, "a wrong input: refused, the inputs named", t[:400])
    t = call("nodes", op="prop", id="e", key="wire.y", value="dotted")
    check(t.startswith("error") and "faint" in t and "hidden" in t, "a wrong value: refused, the values named", t[:400])

    # A JavaScript kind saved as a real node kind file.
    t = call("nodes", op="savekind", name="Line Of Points", description="n points along x", language="javascript",
             inputs="n:Integer", outputs="pts:Point", code="pts = []; for (let i = 0; i < n; i++) pts.push([i, 0, 0]);")
    kind = re.search(r"(user:My Nodes/[A-Za-z_]+)", t)
    check(kind is not None and not t.startswith("error"), "savekind javascript: saved", t[:600])
    folder = os.path.join(scratch, "settings", "nodes")
    path = os.path.join(folder, "Line_Of_Points.dnnode")
    text = open(path, encoding="utf-8").read() if os.path.exists(path) else ""
    check('"language": "javascript"' in text and '"format": "dnurbs-node-kind"' in text and '"subnet"' not in text,
          "its file is a node kind file of JavaScript, not a saved subnet", text[:600])
    if kind:
        t = call("nodes", op="build", clear=True, nodes=[{"name": "n", "kind": "number", "set": {"Value": 6}},
                                                         {"name": "line", "kind": kind.group(1)}], links=["n.Value -> line.n"])
        check(not t.startswith("error") and "Point x6" in t, "the kind computes in a build: 6 points", t[:1500])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
