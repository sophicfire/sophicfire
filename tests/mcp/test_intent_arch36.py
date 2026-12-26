# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 36A (docs/commands/batch36_gaps.md): the new architecture intents driven over MCP in test instances of DNURBS of
their own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched), one at a
time. A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

Part 1: the move and delete examples of describe_tool intent, after the 35B examples they build on (levels, walls, room,
door, window, windows, slab, stair, roof): each answers what changed before -> after; undo takes each back in one step.
Part 2 (acceptance row 1): a_chg_01, 02, 12 and 14 set up as the tasks do, changed by their reference_intent (one or two
intent calls); `tools/eval/reference.py TASK --intent` judges them with the tasks' own judge.
Part 3 (acceptance row 2): a two-storey layout (storeys=[...]) read with read_building: the upper rooms reached by the
stair, the walk including the stair.

    python3 tests/mcp/test_intent_arch36.py build/Sophicfire.app/Contents/MacOS/Sophicfire [--show]
"""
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

show = "--show" in sys.argv  # print every answer
args_in = [a for a in sys.argv[1:] if a != "--show"]
app = args_in[0] if args_in else evallib.default_app()
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
peak_all = 0.0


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


class Session:
    def __init__(self, tag):
        self.scratch = tempfile.mkdtemp(prefix="dn36a-")
        self.sock = os.path.join(tempfile.gettempdir(), "dn36a-%s-%d.sock" % (tag, os.getpid()))  # short: a socket path limit
        self.inst = evallib.Instance(app, self.sock, self.scratch).start()
        self.dog = Watchdog(self.inst)
        self.m = evallib.Mcp(app, self.sock, self.scratch)
        self.calls = 0

    def call(self, tool, **args):
        self.calls += 1
        self.dog.call_started = time.time()
        try:
            r = self.m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        if show and tool != "get_scene":
            print(">>> %s %s\n%s" % (tool, json.dumps(args), text))
        return text, bool(res.get("isError")) or "error" in r

    def scene(self):
        t, _ = self.call("get_scene")
        return {o["id"]: o for o in (json.loads(line) for line in t.splitlines() if line.startswith("{"))}

    def close(self):
        global peak_all
        print("peak memory %.0f MB%s" % (self.dog.peak, (", killed: " + self.dog.killed) if self.dog.killed else ""))
        check(not self.dog.killed, "the watchdog did not have to stop the instance")
        peak_all = max(peak_all, self.dog.peak)
        self.dog.stop_flag = True
        self.m.close()
        self.inst.stop()
        shutil.rmtree(self.scratch, ignore_errors=True)


def steps(s, lst):
    """Plays task steps (tool calls only, as the a_chg setups and reference_intent are)."""
    out = []
    for st in lst:
        t, err = s.call(st["tool"], **st.get("args", {}))
        out.append((t, err))
    return out


# ---------------------------------------------------------------------------------------------- part 1: the examples
s = Session("ops")
try:
    t, err = s.call("describe_tool", name="intent", full=True)
    ops = {o["op"]: o for o in json.loads(t[t.index("{"):]).get("ops", [])} if not err else {}
    check("move" in ops and "delete" in ops, "describe_tool intent lists move and delete", sorted(ops))
    for n in ["levels", "walls", "room", "door", "window", "windows", "slab", "stair", "roof"]:
        t, err = s.call("intent", **ops[n]["example"]["arguments"])
        check(not err, "35B example %s runs" % n, t)
    t, err = s.call("intent", **ops["move"]["example"]["arguments"])
    check(not err and "moved by (1000, 0)" in t and "Living area m2: 53.76 -> " in t, "move: Living's east wall 1000 east, Living grows (before -> after)", t)
    check("Room Living area m2: 53.76 -> 59.36" in t, "move: Living 53.76 -> 59.36 m2 (5.6 deep, 1000 more)", t)
    s.call("undo")
    t, err = s.call("read_building", include=["rooms"])
    check("53.76" in t, "undo takes the move back in one step", t[:400])
    t, err = s.call("intent", **ops["delete"]["example"]["arguments"])
    check(not err and "1 deleted" in t and "N facade wwr: " in t, "delete: the north window, the north facade's wwr before -> after", t)
    t, err = s.call("intent", op="delete", id="Level 1")
    check(err and "Nothing was done" in t, "delete a level that holds walls: refused, nothing changed", t)
    t, err = s.call("intent", op="windows", side="S", wwr=0.2)
    check(not err and "narrowed" in t and "S facade wwr: 0.300 -> 0.200" in t, "windows wwr 0.2 below 0.3: narrowed, the south facade at 0.200", t)
    t, err = s.call("intent", op="move", room="Living", side="N", target={"room": "Living", "area": 50})
    check(not err and "Living now 50 m2" in t, "move target: Living's north wall until Living is 50 m2", t)
finally:
    s.close()

# ---------------------------------------------------------------------------------------------- part 2: acceptance row 1
for tid in ["a_chg_01_living_30_from_study", "a_chg_02_merge_bedrooms", "a_chg_12_north_wwr_025", "a_chg_14_blank_east"]:
    task = evallib.load_task(tid)
    s = Session(tid[:8])
    try:
        bad = [t for t, err in steps(s, task["setup"]) if err]
        check(not bad, "%s: the setup runs" % tid, bad[:1])
        s.calls = 0
        answers = steps(s, task["reference_intent"])
        check(all(not err for _, err in answers), "%s: reference_intent runs in %d call(s)" % (tid, s.calls), [t for t, _ in answers])
        check(s.calls <= 2, "%s: the change in one or two calls" % tid)
    finally:
        s.close()

# ---------------------------------------------------------------------------------------------- part 3: acceptance row 2
s = Session("storeys")
try:
    t, err = s.call("intent", op="layout", size=[12000, 8000], windows=True, storeys=[
        {"rooms": [{"name": "Hall", "area": 12, "stair": True, "connect": ["outside"]}, {"name": "Living", "area": 30}, {"name": "Kitchen", "area": 14}]},
        {"rooms": [{"name": "Landing", "area": 10, "stair": True}, {"name": "Bed 1", "area": 16}, {"name": "Bed 2", "area": 14}, {"name": "Bath", "area": 6}]}])
    check(not err and "stair " in t and "NOT met: every room" not in t, "layout storeys: two programmes, the stair, every room reached", t)
    t, err = s.call("read_building", include=["summary", "rooms", "circulation"])
    check(not err and "unreached: 0" in t and "rooms: 7" in t, "read_building: 7 rooms on two levels, none unreached", t[:600])
    check('"from":"Room Hall"' in t and '"to":"Room Landing"' in t, "read_building: the stair joins Hall and Landing", t)
    t, err = s.call("check", checks=["building"], building={"reach": True})
    check(not err and "FAIL" not in t.split("\n")[0], "check building reach passes on two storeys", t)
finally:
    s.close()

print("peak memory over the instances %.0f MB" % peak_all)
sys.exit(1 if failed else 0)
