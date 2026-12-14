# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 43C (docs/commands/nodes_loops.md): For Each, Branch and the Loop through MCP `nodes`. Live in a test instance of
its own (socket /tmp/sf43c.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched);
a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

- op=build makes a foreach (Pieces "1;2;3", inside loop.piece) and a branch (inside branch.choose) in one request;
- op=subnet block=foreach packs nodes into a For Each;
- prop subnet.show=N keeps a loop's iteration N inside; op=enter and op=data read it;
- an error inside a For Each is in op=problems with the piece;
- the three example graphs open with op=example and compute without problems.

    python3 tests/mcp/test_batch43c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn43c-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/sf43c.sock"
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


try:
    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "each", "kind": "foreach", "set": {"Pieces": "1;2;3"}, "inside": {
            "nodes": [{"name": "p", "kind": "loop.piece"},
                      {"name": "sq", "kind": "maths.evaluate", "set": {"Expression": "v * v"}},
                      {"name": "out", "kind": "subnet.out", "port": "Sq"}],
            "links": ["p.Piece -> sq.v", "sq.Result -> out.Value"]}},
        {"name": "pick", "kind": "branch", "set": {"Condition": True}, "inside": {
            "nodes": [{"name": "a", "kind": "subnet.in", "port": "A"},
                      {"name": "dbl", "kind": "maths.evaluate", "set": {"Expression": "a * 2"}},
                      {"name": "neg", "kind": "maths.evaluate", "set": {"Expression": "-a"}},
                      {"name": "ch", "kind": "branch.choose"},
                      {"name": "out", "kind": "subnet.out", "port": "B"}],
            "links": ["a.Value -> dbl.a", "a.Value -> neg.a", "dbl.Result -> ch.If True", "neg.Result -> ch.If False", "ch.Value -> out.Value"]}},
        {"name": "show", "kind": "panel"}],
        links=["each.Sq -> pick.A", "pick.B -> show.Data"])
    check(not t.startswith("error"), "build: a foreach into a branch", t[:800])
    d = call("nodes", op="data", id="pick", port="B")
    check("2" in d and "8" in d and "18" in d, "branch gives 2, 8, 18 (squares doubled)", d[:800])

    # The other side.
    t = call("nodes", op="set", id="pick", port="Condition", value="false")
    d = call("nodes", op="data", id="pick", port="B")
    check("-9" in d and "-4" in d, "Condition false: the other side (-1, -4, -9)", d[:800])

    # Pack two nodes into a For Each.
    t = call("nodes", op="build", clear=True, nodes=[{"name": "n", "kind": "number", "set": {"Value": 3}},
                                                     {"name": "e", "kind": "expression", "set": {"Expression": "x + 1"}}],
             links=["n.Value -> e.x"])
    t = call("nodes", op="subnet", ids=["e"], name="Plus One", block="foreach")
    check(not t.startswith("error") and "foreach:" in t, "op=subnet block=foreach", t[:800])
    t = call("nodes", op="subnet", ids=["n"], block="sometimes")
    check(t.startswith("error") and "foreach" in t, "a wrong block word is refused", t[:400])

    # A loop: keep iteration 2's inside, read it.
    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "halve", "kind": "loop", "set": {"Max Iterations": 6, "V": 64}, "inside": {
            "nodes": [{"name": "vi", "kind": "subnet.in", "port": "V"}, {"name": "vo", "kind": "subnet.out", "port": "V"},
                      {"name": "h", "kind": "maths.evaluate", "set": {"Expression": "v / 2"}}],
            "links": ["vi.Value -> h.v", "h.Result -> vo.Value"]}}])
    check(not t.startswith("error"), "build: a halving loop", t[:600])
    t = call("nodes", op="prop", id="halve", key="subnet.show", value="2")
    check(not t.startswith("error"), "prop subnet.show=2 accepted", t[:600])
    t = call("nodes", op="enter", id="halve")
    check(not t.startswith("error"), "op=enter the loop", t[:600])
    d = call("nodes", op="data", id="h", port="Result")
    check("8" in d and "1\n" not in d, "inside shows iteration 2 (64/2/2/2 = 8)", d[:600])
    call("nodes", op="exit")

    # An error inside a For Each: the problems list names the piece and the node.
    t = call("nodes", op="build", clear=True, nodes=[
        {"name": "rings", "kind": "foreach", "set": {"Pieces": "1;0;2"}, "inside": {
            "nodes": [{"name": "p", "kind": "loop.piece"}, {"name": "c", "kind": "crv.circle"},
                      {"name": "o", "kind": "subnet.out", "port": "C"}],
            "links": ["p.Piece -> c.Radius", "c.Circle -> o.Value"]}}])
    pr = call("nodes", op="problems")
    check("Piece 1" in pr, "problems: Piece 1 and the circle", pr[:1200])

    for key, want in (("loop_setback_tower", "20"), ("loop_facade_split", "16"), ("loop_growth", "")):
        t = call("nodes", op="example", name=key)
        check(not t.startswith("error"), "example %s opens" % key, t[:400])
        pr = call("nodes", op="problems")
        check("errors: 1" not in pr and "level\":\"error" not in pr and "level\":\"warning" not in pr, "example %s: no problems" % key, pr[:600])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
