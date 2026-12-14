# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 60C (docs/commands/batch60_ai_reliability.md "60C 原子批量、版本号和严格的参数"), live through MCP:
- batch: six commands with the 4th failing leave the scene exactly as before (every object and its change stamp) and
  the undo history unchanged; the answer names command 4, why, and the revision it is back at; six good ones are one
  undo step (undo once takes them all back); a command waiting for input fails the batch unless its inputs are given
  inline; dry_run reports and leaves the model as it was;
- revision: reading tools say it; after the user changes the model in the window (a request not through MCP), a call
  with the old expected_revision is refused and says what the user changed; the current one is accepted;
- strict arguments: an unknown argument and a wrong type are errors listing the tool's arguments; 59G's guessed
  arguments still read as meant.
A test instance of its own (socket /tmp/sf60c.sock, scratch settings and Claude Desktop config); a watchdog stops it
above 1.5 GB, when one call takes more than 120 s or after 90 s without a call.

    python3 tests/mcp/test_batch_60c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch]
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn60c-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/sf60c.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 120, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    sys.stdout.flush()
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after IDLE_S without a call."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        self.last = time.time()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            now = time.time()
            over = self.call_started and now - self.call_started > LIMIT_S
            idle = not self.call_started and now - self.last > IDLE_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
                print("watchdog: killed (%.0f MB, over %s, idle %s)" % (mb, bool(over), idle))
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
        dog.last = time.time()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def run(line):
    return call("run_command", command=line)[0]


def user(request):
    """A request not through MCP: as the user's own work in the window."""
    dog.last = time.time()
    r = evallib.ask(sock, request)
    evallib.wait_idle(sock)
    return r


def model():
    """Every object with its change stamp, and the undo history's size: what 'exactly as before' compares."""
    sc = evallib.ask(sock, {"cmd": "scene", "stamps": True})
    st = evallib.ask(sock, {"cmd": "state"})
    objs = sorted((json.dumps(o, sort_keys=True) for o in sc.get("objects", [])))
    return objs, st.get("undo", {}).get("steps"), st.get("revision")


def shapes(objs):
    """The objects without their change stamps and selection (an undo stamps what it puts back)."""
    out = []
    for o in objs:
        d = json.loads(o)
        for k in ("stamp", "selected", "changed_by", "made_by"):
            d.pop(k, None)
        out.append(json.dumps(d, sort_keys=True))
    return sorted(out)


def revision_of(text):
    found = re.findall(r"revision: (\d+)", text)
    return int(found[-1]) if found else None


try:
    run("SelAll")
    run("Delete")
    run("ClearUndo Yes")
    run("Box 0,0,0 40,20,0 6")
    run("Sphere 100,0,0 5")

    # ---- batch: six commands, the 4th fails: the scene and the undo history exactly as before
    before = model()
    six = ["Box 200,0,0 10,10,0 5", "Sphere 300,0,0 4", "Line 0,0,50 30,0,50",
           "NoSuchCommandAtAll 1 2 3", "Cylinder 400,0,0 3 9", "Point 500,0,0"]
    t, e = call("batch", commands=six)
    after = model()
    check(e and "command 4 of 6 failed" in t and "NoSuchCommandAtAll" in t, "batch: the 4th of 6 failing is named, with why", t[:1500])
    check(after[0] == before[0], "batch failed: every object and its change stamp exactly as before", (len(before[0]), len(after[0])))
    check(after[1] == before[1], "batch failed: the undo history has the same steps (%s)" % before[1], (before[1], after[1]))
    check(after[2] == before[2] and ("revision %d" % before[2]) in t, "batch failed: back at revision %s and says so" % before[2], t[:600])

    # ---- six good commands: one undo step, undo once takes them all back
    good = ["Box 200,0,0 10,10,0 5", "Sphere 300,0,0 4", "Line 0,0,50 30,0,50", "Circle 0,100,0 7", "Cylinder 400,0,0 3 9", "Point 500,0,0"]
    t, e = call("batch", commands=good)
    done = model()
    check(not e and "batch done: 6 commands as one undo step" in t and "[AI] batch" in t, "batch of 6 good commands: one undo step", t[:800])
    check(len(done[0]) == len(before[0]) + 6 and done[1] == before[1] + 1, "6 new objects, one more undo step", (len(done[0]), done[1], before[1]))
    call("undo")
    check(shapes(model()[0]) == shapes(before[0]), "undo once takes the whole batch back", set(shapes(model()[0])) ^ set(shapes(before[0])))
    base = model()

    # ---- a command waiting for input: refused unless its inputs are inline
    t, e = call("batch", commands=["Point 600,0,0", "Polyline 0,0,0 10,0,0"])
    check(e and "command 2 of 2" in t and "inputs" in t and model()[0] == base[0], "a command left waiting fails the batch, all taken back", t[:1000])
    t, e = call("batch", commands=["Point 600,0,0", {"command": "Polyline", "inputs": ["0,0,0", "10,0,0", "10,10,0", "Enter"]}])
    check(not e and "batch done: 2 commands" in t and len(model()[0]) == len(before[0]) + 2, "inputs given inline: the polyline is made", t[:1000])
    call("undo")
    t, e = call("batch", commands=["Undo"])
    check(e and "does not take" in t, "Undo inside a batch is refused", t)

    # ---- dry_run: reported, the model as it was
    rev = model()[2]
    t, e = call("batch", commands=good[:3], dry_run=True)
    check(not e and "dry run: all 3 commands" in t and shapes(model()[0]) == shapes(before[0]) and model()[2] == rev, "dry_run: reported, the model and revision as they were", t[:800])

    # ---- revision: read, the user changes the model, the old one is refused
    t, e = call("get_scene")
    r_read = revision_of(t)
    check(r_read is not None and r_read == model()[2], "get_scene says the revision it read (%s)" % r_read, t[-200:])
    t, e = call("get_object", id=1)
    check(revision_of(t) == r_read, "get_object says it too")
    t, e = call("get_state")
    check(json.loads(t).get("revision") == r_read, "get_state says it too", t[:400])
    # The user, in the window: selects everything and moves it (one step), then deletes nothing else.
    user({"cmd": "run", "text": "SelAll"})
    user({"cmd": "run", "text": "Move 0,0,0 0,0,10"})
    t, e = call("run_command", command="Point 700,0,0", expected_revision=r_read)
    check(e and "Nothing was done" in t and "the user made 1 change" in t and "Move" in t, "an old expected_revision after the user's change is refused, saying what changed", t)
    check(len(model()[0]) == len(before[0]), "nothing was made by the refused call")
    now = model()[2]
    t, e = call("run_command", command="Point 700,0,0", expected_revision=now)
    check(not e and revision_of(t) == now + 1, "the current expected_revision is accepted; the answer says the new revision", t[-300:])
    t, e = call("batch", commands=["Point 800,0,0"], expected_revision=now)
    check(e and "AI clients made 1 change" in t, "batch with an old expected_revision: refused, the AI's own change said", t)

    # ---- strict arguments: unknown names and wrong types are errors; 59G's guesses still read
    t, e = call("get_object", idz=3)
    check(e and "does not know the argument idz" in t and "ids" in t, "an unknown argument is an error listing the arguments", t)
    t, e = call("list_faces", id="three")
    check(e and "id is integer (given a string)" in t and "Its arguments:" in t, "a wrong type is an error listing the arguments with types", t)
    t, e = call("batch", commands="Box 0,0,0 1,1,0 1")
    check(e and "commands is array" in t, "batch commands= a string: wrong type", t)
    t, e = call("run_command", command="Point 0,0,0", expected_revision="41")
    check(e and "expected_revision is integer" in t, "expected_revision as a string: wrong type", t)
    t, e = call("get_object", ids=1)
    check(not e, "get_object ids=1 (a single id for the list) still reads (28A)", t[:300])
    t, e = call("set_camera", view="Perspective", direction=[1, 1, -1])
    check(not e and "read as" in t, "set_camera direction= still read as meant (59G)", t[:400])
    t, e = call("screenshot", view="Perspective", zoom=True)
    check(not e and "zoom= read as fit=true" in t, "screenshot zoom= still read as meant (59G)", t[:300])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
