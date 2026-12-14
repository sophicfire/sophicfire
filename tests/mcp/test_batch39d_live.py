# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39D (docs/commands/batch39_plan.md): the Python script node's dn, live in a test instance of DNURBS of its own
(own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops the
instance above 1.5 GB or when one call takes more than 90 s.

- the guide (get_guide nodes) says to build script.js by default and Python only when the graph has Python nodes or the
  user asks; describe_node script / script.js say the same;
- the guide's two examples, copied as they are, build and compute: the JavaScript one without a question, the Python one
  after the user's one yes; both give the same middle point, normal and distance;
- a Python error names the user's line, and the instance goes on answering.

    python3 tests/mcp/test_batch39d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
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

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn39d-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dn39d-", dir="/tmp")  # short: a socket path has a length limit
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
        self.inst, self.peak, self.killed, self.call_started = inst, 0.0, "", None
        self.stop_flag = False
        threading.Thread(target=self.loop, daemon=True).start()

    def rss(self):
        try:
            return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
        except (subprocess.CalledProcessError, ValueError, AttributeError):
            return 0.0

    def loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


class Session:
    def __init__(self):
        self.inst = evallib.Instance(app, sock, scratch, tier="Full").start()
        self.dog = Watchdog(self.inst)
        self.m = evallib.Mcp(app, sock, scratch)

    def close(self):
        self.dog.stop_flag = True
        self.m.close()
        self.inst.stop()

    def call(self, tool, **args):
        self.dog.call_started = time.time()
        try:
            r = self.m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        return text

    def ctl(self, req):
        return evallib.ask(sock, req, timeout=20)

    def answered(self, tool, button, **args):
        """Calls a tool that may ask the user, answering the question with `button` as the user would (at most 20 s
        looking for it). Returns (the tool's answer, the question's text or None when no question came)."""
        seen = {}
        done = threading.Event()

        def answer():
            end = time.time() + 20
            while time.time() < end and not done.is_set():
                try:
                    wins = self.ctl({"cmd": "windows"}).get("windows", [])
                except OSError:
                    wins = []
                ask = [w for w in wins if w.get("modal") and w.get("name") == "mcpAsk"]
                if ask:
                    seen["text"] = json.dumps(ask[0].get("controls", ""), ensure_ascii=False)
                    seen["press"] = self.ctl({"cmd": "press", "window": "mcpAsk", "target": button})
                    return
                time.sleep(0.2)

        t = threading.Thread(target=answer)
        t.start()
        try:
            text = self.call(tool, **args)
        finally:
            done.set()
            t.join()
        return text, seen.get("text")


def guide_example(line_start, op="build"):
    """The first {"op": ...} request of this op in the nodes guide's line that starts so, as the guide gives it."""
    guide = json.load(open(os.path.join(ROOT, "data", "mcp", "modeling_guide.json")))
    nodes = [t for t in guide["topics"] if t.get("name") == "nodes"][0]
    for x in nodes["steps"]:
        if x.startswith(line_start):
            at = x.index('{"op": "%s"' % op)
            return json.JSONDecoder().raw_decode(x[at:])[0]
    raise SystemExit("no guide line starting " + line_start)


def outputs(state, name):
    """The "out" list of the node built as `name` in nodes op=state's answer (one JSON object a line)."""
    for line in state.splitlines():
        if line.startswith("{"):
            try:
                o = json.loads(line)
            except ValueError:
                continue
            if o.get("props", {}).get("name") == name:
                return o
    return {}


def numbers(text):
    return [float(x) for x in re.findall(r"-?\d+(?:\.\d+)?(?:e-?\d+)?", text)]


def python_left():
    """python3 processes still running a script under the instance. Card 40A: a few idle workers stay (children of the
    instance, waiting for the next run); what they fork to run a script (their children) must be gone."""
    out = subprocess.run(["ps", "-axo", "pid=,ppid=,command="], capture_output=True, text=True).stdout
    pid = str(s.inst.proc.pid)
    workers = [l.split()[0] for l in out.splitlines() if l.split()[1:2] == [pid] and "python" in l]
    return [l for l in out.splitlines() if l.split()[1:2] and l.split()[1] in workers] + (workers[4:] if len(workers) > 4 else [])


s = Session()
try:
    # ---- 1. which language the guide and describe_node tell an AI to write
    g = s.call("get_guide", topic="nodes")
    check("build script.js by default" in g and "the user asks for Python" in g and "dn.surface_at" in g,
          "get_guide nodes: script.js by default, Python when the graph has Python nodes or the user asks; dn in Python", g[-3000:])
    d = s.call("describe_node", kind="script")
    check("only when the user's" in d and "dn.closest_point(x, p)" in d and "in one call" in d, "describe_node script: when to write Python, its dn", d[:1500])
    d = s.call("describe_node", kind="script.js")
    check("build by default" in d and "dn.surfaceAt" in d, "describe_node script.js: the default", d[:1500])

    # ---- 2. the guide's two examples, as they are
    js = guide_example("JavaScript script nodes")
    t, q = s.answered("nodes", "No", clear=True, **js)
    check(q is None and not t.startswith("error"), "the JavaScript example builds with no question", (t[:1500], q))
    jo = outputs(s.call("nodes", op="state"), "js")
    py = guide_example("Which script language")
    t, q = s.answered("nodes", "No", clear=True, **py)
    check(q is None and not t.startswith("error"), "the Python example, call 1 (the node and its ports): no question", (t[:1500], q))
    t, q = s.answered("nodes", "Yes", **guide_example("Which script language", "script"))
    check(q is not None and not t.startswith("error"), "the Python example, call 2 (its code): one question, Yes", (t[:1500], q))
    po = outputs(s.call("nodes", op="state"), "py")
    print("     js:", jo.get("out"), jo.get("error", ""))
    print("     py:", po.get("out"), po.get("error", ""))
    want = ["mid:Point: 0,0,0", "n:Vector: 0,0,1", "near:Number: 7"]
    check(not jo.get("error") and all(w in jo.get("out", []) for w in want), "JavaScript: middle point, normal, 7", jo)
    check(not po.get("error") and all(w in po.get("out", []) for w in want), "Python: the same middle point, normal, 7", po)

    # ---- 3. a Python error names the user's line; nothing is left running
    t, q = s.answered("nodes", "Yes", op="script", id="py", code="mid = (0, 0, 0)\nn = dn.surface_at(s, 'half', 0.5)\n")
    e = outputs(s.call("nodes", op="state"), "py").get("error", "")
    check(e.startswith("line 2:") and "surface_at: u is a number" in e, "a wrong argument: the error names line 2", e)
    t, q = s.answered("nodes", "Yes", op="script", id="py", code="x = 1\ny = dn.surface_at(p, 0, 0)\n")
    e = outputs(s.call("nodes", op="state"), "py").get("error", "")
    check(e.startswith("line 2:") and "the first argument is a geometry" in e, "a point where a surface is wanted: line 2", e)
    t, q = s.answered("nodes", "Yes", op="script", id="py", code="x = 1\ny = 2\nraise ValueError('no wall here')\n")
    e = outputs(s.call("nodes", op="state"), "py").get("error", "")
    check(e.startswith("line 3:") and "no wall here" in e, "an exception of the code's own: line 3", e)
    time.sleep(0.5)
    left = python_left()
    check(not left, "no python3 left running under the instance", left)
    check(s.ctl({"cmd": "state"}).get("ok"), "the instance still answers")
finally:
    print("peak %.0f MB%s" % (s.dog.peak, (", killed: " + s.dog.killed) if s.dog.killed else ""))
    s.close()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
