# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 37F (docs/commands/batch37_plan.md, "37F 做完"): run_code through MCP, in a test instance of DNURBS of its own
(own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched), at the Modeling
permission. A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

The tools listed; describe_script_api by name and by words; a script as one undo step; an error with its line taken
back whole; a dry run; the sandbox (a file command refused, a loop stopped by the time limit, DNURBS still answering);
every example of describe_script_api run in the app (those needing the window too: intents, architecture, nodes,
check, other tools); dn.intent inside a script joining its one undo step; a parametric script saved, run again with
new values (replacing its last run) and listed; run_code as a plan step; get_guide topic code.

    python3 tests/mcp/test_code_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "ev" + "al"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn37f-")
sock = os.path.join(tempfile.gettempdir(), "dn37f-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
calls = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail).replace("\n", "\n     ")))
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
        except (subprocess.CalledProcessError, ValueError):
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


inst = evallib.Instance(app, sock, scratch).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    global calls
    calls += 1
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def scene():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def clear():
    ids = [o["id"] for o in scene()]
    if ids:
        call("select", ids=ids)
        call("run_command", command="Delete")


def example_of(name):
    """The example script describe_script_api gives for a function (the lines under 'Example')."""
    text, _ = call("describe_script_api", name=name)
    lines = text.split("\n")
    for i, l in enumerate(lines):
        if l.strip().startswith("Example"):
            return "\n".join(x[4:] if x.startswith("    ") else x for x in lines[i + 1:]).rstrip()
    return ""


try:
    r = m.rpc("tools/list", {})
    names = [t["name"] for t in r.get("result", {}).get("tools", [])]
    check("run_code" in names and "describe_script_api" in names, "tools/list has run_code and describe_script_api")
    init = m.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "dn37f"}})
    check("run_code runs a JavaScript script" in json.dumps(init), "the connect instructions have the code paragraph")

    # ---- describe_script_api
    t, err = call("describe_script_api", name="dn.loft")
    check(not err and "dn.loft(curves" in t and "Example" in t, "describe_script_api name=dn.loft", t[:300])
    t, err = call("describe_script_api", query="round the edges")
    check(not err and "dn.fillet" in t.split("\n")[1], "describe_script_api query finds fillet first", t[:300])
    t, err = call("describe_script_api")
    check("## transforms" in t and "dn.box(min, max)" in t, "describe_script_api lists every function by group")

    # ---- one undo step
    clear()
    t, err = call("run_code", code="for (let i = 0; i < 5; i++) dn.box([i * 30, 0, 0], [i * 30 + 20, 20, 10 + i * 5]);\nreturn 'five';")
    check(not err and t.count("new: id") == 5 and "closed" in t and 'returned: "five"' in t and "[AI] code" in t, "five boxes in one call", t)
    check(len(scene()) == 5, "the model has the five boxes")
    t, err = call("undo")
    check(len(scene()) == 0, "one undo takes the whole script back", t)
    t, err = call("redo")
    check(len(scene()) == 5, "redo brings it back")

    # ---- an error: taken back whole, with its line
    before = len(scene())
    t, err = call("run_code", code="dn.sphere([0, 0, 100], 5);\ndn.sphere([0, 0, 120], 5);\ndn.fillet(999, [0], 1);\n")
    check(err and "line 3" in t and "taken back" in t and len(scene()) == before, "an error on line 3 takes the script back", t)
    t, err = call("run_code", code="let a = ;")
    check(err and "SyntaxError" in t and len(scene()) == before, "a syntax error is told", t)

    # ---- dry run
    t, err = call("run_code", code="for (let i = 0; i < 3; i++) dn.sphere([0, 50 + 30 * i, 0], 10);", dry_run=True)
    check(not err and "dry run" in t and t.count("new: id") == 3 and len(scene()) == before, "dry_run reports and takes back", t)

    # ---- the sandbox
    target = os.path.join(scratch, "x.3dm")
    t, err = call("run_code", code="dn.command('Export %s');" % target)
    check(err and "files" in t and not os.path.exists(target), "a file command is refused", t)
    t, err = call("run_code", code="dn.command('RunPythonScript');")
    check(err and "not offered" in t, "RunPythonScript is refused", t)
    t0 = time.time()
    t, err = call("run_code", code="dn.box([0,0,500],[1,1,501]);\nwhile (true) {}", seconds=1)
    check(err and "time limit" in t and time.time() - t0 < 10 and len(scene()) == before, "the time limit stops a loop and takes it back", t)
    st = evallib.ask(sock, {"cmd": "state"})
    check(st.get("ok") and not st.get("running"), "DNURBS still answers after the stopped script")

    # ---- every example, in the app (window ones included)
    t, _ = call("describe_script_api")
    funcs = []
    for line in t.split("\n"):
        mm = re.match(r"- (?:dn\.)?([A-Za-z0-9_.]+)\(", line)
        if mm:
            funcs.append(mm.group(1).split(".")[0] if mm.group(1).startswith("arch.") else mm.group(1))
    bad = []
    for name in funcs:
        code = example_of(name)
        if not code:
            bad.append("%s: no example" % name)
            continue
        clear()
        t, err = call("run_code", code=code)
        if err:
            bad.append("%s: %s" % (name, t.split("\n")[0]))
    check(len(funcs) > 55 and not bad, "every example runs in the app (%d functions)" % len(funcs), "\n".join(bad))

    # ---- an intent inside a script joins its one undo step
    clear()
    n0 = len(scene())
    t, err = call("run_code", code="const b = dn.box([0, 0, 0], [40, 40, 20]);\n"
                                   "const f = dn.faces(b, {where: {normal: [0, 0, 1]}})[0].index;\n"
                                   "const h = dn.intent({op: 'hole', on: {id: b.id, face: f}, diameter: 6, through: true});\n"
                                   "return [dn.get(h).faces, dn.get(b.id) ? 1 : 0];")
    check(not err and "returned:" in t, "dn.intent in a script", t)
    after = len(scene())
    call("undo")
    check(len(scene()) == n0 and after > n0, "one undo takes the script and its intent back")

    # ---- dn.check
    t, err = call("run_code", code="const b = dn.box([0, 0, 0], [10, 10, 10]);\nconst r = dn.check({ids: [b.id], expect: {size: [10, 10, 10], closed: true}});\nreturn r.pass;")
    check(not err and "returned: true" in t, "dn.check gives pass", t)

    # ---- a parametric script
    clear()
    code = ("for (let i = 0; i < params.floors; i++)\n"
            "  dn.rotate(dn.box([-10, -10, i * 4], [10, 10, i * 4 + 3]), i * params.twist, {center: [0, 0, 0]});\n"
            "return params.floors;")
    t, err = call("run_code", code=code, save_as="tower", params={"floors": {"value": 6, "min": 1, "max": 40, "step": 1}, "twist": 5})
    check(not err and t.count("new: id") == 6 and "saved as script tower" in t, "save_as runs and keeps the script", t)
    t, err = call("run_code", script="tower", params={"floors": 10})
    rows = scene()
    check(not err and t.count("new: id") == 10 and len(rows) == 10 and "(the saved script's last run)" in t, "script=tower floors=10 replaces the 6", t)
    t, err = call("run_code", script="tower", params={"floors": 99})
    check(not err and "above its max" in t and len(scene()) == 40, "a value above max is held to max", t[:300])
    call("undo")
    check(len(scene()) == 10, "one undo goes back to the 10-floor run")
    t, err = call("run_code", list=True)
    check("tower" in t and "floors" in t, "list shows the saved script", t)
    t, err = call("run_code", script="tower", params={"storeys": 3})
    check(err and "no parameter storeys" in t, "an unknown parameter is refused", t)

    # ---- a plan step
    clear()
    t, err = call("plan", mode="run", calls=[{"tool": "run_code", "code": "dn.box([0, 0, 0], [10, 10, 10]); dn.box([20, 0, 0], [30, 10, 10]);"},
                                             {"tool": "run_command", "command": "Sphere 50,0,0 5"}])
    check(not err and len(scene()) == 3, "run_code as a plan step", t[:400])
    call("undo")
    check(len(scene()) == 0, "one undo takes the plan with its script back")

    # ---- the guide
    t, err = call("get_guide", topic="code")
    check(not err and "run_code" in t and "intent" in t and "node" in t, "get_guide topic code", t[:200])
finally:
    print("calls: %d; peak memory %.0f MB%s" % (calls, dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
