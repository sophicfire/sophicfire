# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 40A (docs/commands/batch40_plan.md): the script nodes live, in a test instance of Sophicfire of its own (own
socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog stops the
instance above 1.5 GB or when one call takes more than 90 s.

- a Python node run item by item over 200 numbers makes a circle each with dn (run_code's dn, from the editor's
  computing thread: the model work goes to the window's thread) and reads its box back;
- a JavaScript node does the same over 200 items (one model and engine for them all);
- the node's time is printed; one python3 worker stays under the instance, none of its forked children; after the
  instance ends, no python3 of it is left.

    python3 tests/mcp/test_batch40a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import os
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


# The 39D live test's session and helpers (its checks run only when it is the main script).
here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn40a-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dn40a-", dir="/tmp")
sock = os.path.join(sockdir, "s.sock")
LIMIT_MB, LIMIT_S = 1500, 90
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


src = open(os.path.join(here, "test_batch39d_live.py")).read()
# Only the classes (Watchdog, Session) and helpers: the part before the 39D checks start.
head = src[: src.index("\ns = Session()")]
ns = {"__file__": os.path.join(here, "test_batch39d_live.py"), "__name__": "live39d"}
saved = sys.argv
sys.argv = [saved[0], app, scratch]
exec(compile(head, "test_batch39d_live.py", "exec"), ns)
sys.argv = saved
ns["sock"] = sock  # this test's own socket
ns["LIMIT_MB"], ns["LIMIT_S"] = LIMIT_MB, LIMIT_S
Session, outputs = ns["Session"], ns["outputs"]


def processes():
    out = subprocess.run(["ps", "-axo", "pid=,ppid=,command="], capture_output=True, text=True).stdout
    return [l.split(None, 2) for l in out.splitlines() if len(l.split(None, 2)) == 3]


s = Session()
inst_pid = s.inst.proc.pid
workers_seen = []
try:
    build = {"op": "build", "nodes": [{"name": "n", "kind": "list.series", "set": {"Start": 0, "Step": 1, "Count": 200}},
                                      {"name": "py", "kind": "script",
                                       "props": {"script.inputs": "x:Integer", "script.outputs": "c:Geometry;r:Number"}},
                                      {"name": "js", "kind": "script.js",
                                       "props": {"script.inputs": "x:Integer", "script.outputs": "c:Geometry;r:Number",
                                                 "script.code": "c = dn.circle([x * 5, 0, 0], 1 + x % 3);\nr = dn.bbox(c).max[0];\n"}}],
             "links": ["n.Series -> py.x", "n.Series -> js.x"]}
    t, q = s.answered("nodes", "No", clear=True, **build)
    check(q is None and not t.startswith("error"), "build: a series of 200, a Python and a JavaScript node", (t[:1500], q))
    t0 = time.time()
    t, q = s.answered("nodes", "Yes", op="script", id="py",
                      code="c = dn.circle((x * 5.0, 0, 0), 1 + x % 3)\nr = dn.bbox(c)['max'][0]\n")
    took = time.time() - t0
    check(q is not None and not t.startswith("error"), "the Python code: one question, Yes", (t[:1500], q))
    st = s.call("nodes", op="state")
    po, jo = outputs(st, "py"), outputs(st, "js")
    print("     py:", str(po.get("out"))[:300], po.get("error", ""), po.get("ms", ""))
    print("     js:", str(jo.get("out"))[:300], jo.get("error", ""), jo.get("ms", ""))
    print("     the Python code's call took %.2f s (question and computing)" % took)

    def count(o, port):
        for line in o.get("out", []):
            if line.startswith(port + ":"):
                return line
        return ""

    check(not po.get("error") and "200" in count(po, "c") and "200" in count(po, "r"), "Python: 200 circles and 200 numbers", po)
    check(not jo.get("error") and "200" in count(jo, "c") and "200" in count(jo, "r"), "JavaScript: 200 circles and 200 numbers", jo)
    check(count(po, "r") == count(jo, "r"), "the same numbers out of both", (count(po, "r"), count(jo, "r")))
    procs = processes()
    workers_seen = [p for p in procs if p[1] == str(inst_pid) and "python" in p[2]]
    kids = [p for p in procs if p[1] in [w[0] for w in workers_seen]]
    print("     workers under the instance:", [w[0] for w in workers_seen])
    check(1 <= len(workers_seen) <= 4 and not kids, "a worker stays (at most 4), none of its children", (workers_seen, kids))
    check(s.ctl({"cmd": "state"}).get("ok"), "the instance still answers")
finally:
    print("peak %.0f MB%s" % (s.dog.peak, (", killed: " + s.dog.killed) if s.dog.killed else ""))
    s.close()
time.sleep(1.5)
left = [p for p in processes() if p[0] in [w[0] for w in workers_seen]]
check(not left, "after the instance ended no worker is left", left)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
