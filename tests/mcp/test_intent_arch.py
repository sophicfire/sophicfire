# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 35B (docs/commands/arch_objects_semantics.md): the architecture intents driven over MCP in test instances of
DNURBS of their own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched),
one at a time. A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

Part 1: every architecture op's describe_tool example, in order (levels, walls, room, door, window, windows, slab, stair,
roof, set, name_many, layout as a dry run): each answers what it measured and the building's numbers before -> after;
a failing op leaves the model as it was; a dry run changes nothing; undo takes an op back in one step; read_building
reads the objects (source "objects").
Part 2 (acceptance row 3): a_circ_02_double_corridor's 11-room plan built with intent layout in a fresh instance in at
most 10 calls, then judged by that task's own judge (tools/eval: the snapshot and expect as reference.py does).

    python3 tests/mcp/test_intent_arch.py build/Sophicfire.app/Contents/MacOS/Sophicfire [--show]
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
        self.scratch = tempfile.mkdtemp(prefix="dn35b-")
        self.sock = os.path.join(tempfile.gettempdir(), "dn35b-%s-%d.sock" % (tag, os.getpid()))  # short: a socket path limit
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
        return {o["id"]: o for o in (json.loads(l) for l in t.splitlines() if l.startswith("{"))}

    def close(self):
        global peak_all
        print("peak memory %.0f MB%s" % (self.dog.peak, (", killed: " + self.dog.killed) if self.dog.killed else ""))
        check(not self.dog.killed, "the watchdog did not have to stop the instance")
        peak_all = max(peak_all, self.dog.peak)
        self.dog.stop_flag = True
        self.m.close()
        self.inst.stop()
        shutil.rmtree(self.scratch, ignore_errors=True)


# ---------------------------------------------------------------------------------------------- part 1: the ops
s = Session("ops")
try:
    t, err = s.call("describe_tool", name="intent", full=True)
    ops = {o["op"]: o for o in json.loads(t[t.index("{"):]).get("ops", [])} if not err else {}
    names = ["levels", "walls", "room", "door", "window", "windows", "slab", "stair", "roof", "set", "name_many", "layout"]
    check(all(n in ops for n in names), "describe_tool intent lists the architecture ops", sorted(ops))
    answers = {}
    for n in names:
        if n not in ops:
            continue
        before = len(s.scene())
        args = dict(ops[n]["example"]["arguments"])
        if n == "layout":
            args["dry_run"] = True  # the house is only tried here
        t, err = s.call("intent", **args)
        answers[n] = t
        check(not err, "example %s runs" % n, t)
        if args.get("dry_run"):
            check(len(s.scene()) == before and t.startswith("dry run"), "%s dry_run leaves the model as it was" % n, t)
    a = answers
    check("Level 2: id" in a.get("levels", "") and "storey height 3300" in a.get("levels", ""), "levels lists the levels", a.get("levels"))
    check("4 wall(s) made" in a.get("walls", ""), "walls: four joined walls", a.get("walls"))
    check("area 53.76 m2" in a.get("room", ""), "room: Living area (9.6 x 5.6 inside 200 walls)", a.get("room"))
    check("between Living | outside" in a.get("door", "") and "rooms reached: 0 of 1 -> 1 of 1" in a.get("door", ""),
          "door: between Living and the outside; Living is reached now (before -> after)", a.get("door"))
    check("looks north" in a.get("window", "") and "Room Living daylight: no -> yes" in a.get("window", ""), "window: north, Living gets daylight", a.get("window"))
    check("S facade wwr: " in a.get("windows", "") and "-> 0.300" in a.get("windows", ""), "windows: the south facade at wwr 0.300", a.get("windows"))
    check("slab" in a.get("slab", "") and "area 60 m2" in a.get("slab", ""), "slab: 60 m2 on Level 2", a.get("slab"))
    check("19 risers" in a.get("stair", "") and "2R+G" in a.get("stair", ""), "stair: 19 risers, 2R+G", a.get("stair"))
    check("roof" in a.get("roof", "") and "hip" in a.get("roof", ""), "roof: hip on the top walls", a.get("roof"))
    check("storey_height: 3300 -> 3600" in a.get("set", "") and "risers: 19 -> 21" in a.get("set", "") and "Level 2 elevation: 3300 -> 3600" in a.get("set", ""),
          "set: storey 3300 -> 3600, the stair's risers and Level 2 follow", a.get("set"))
    check("Living -> Room 1" in a.get("name_many", ""), "name_many: Living -> Room 1", a.get("name_many"))
    check("met:" in a.get("layout", "") and "NOT met" not in a.get("layout", ""), "layout dry run: every requirement met", a.get("layout"))
    # A failing op: nothing changes.
    before = s.scene()
    t, err = s.call("intent", op="door", between=["Room 1", "Nowhere"])
    check(err and "Nothing was done" in t and len(s.scene()) == len(before), "a door to a room that is not there: refused, nothing changed", t)
    # One undo takes an op back.
    t, err = s.call("intent", op="set", kind="wall", params={"thickness": 300})
    check(not err and "thickness: 200 -> 300" in t and "Room 1 area m2: " in t, "set kind=wall: every wall 300; the room's area moves", t)
    s.call("undo")
    t, err = s.call("read_building", include=["summary", "rooms"])
    check('source: "objects"' in t, "read_building reads the objects", t[:400])
    check("53.76" in t, "after undo the room is 53.76 m2 again", t[:600])
    # A door by room and side on the wall it names; check building on the objects.
    t, err = s.call("check", checks=["building"], building={"reach": True, "exits": [1, None], "area": {"Room 1": [50, None]}})
    check(not err and "FAIL" not in t.split("\n")[0], "check building passes on the objects", t)
finally:
    s.close()

# ---------------------------------------------------------------------------------------------- part 2: acceptance row 3
task = evallib.load_task("a_circ_02_double_corridor")
s = Session("circ")
try:
    rooms = [{"name": "Corridor", "corridor": True, "width": 2000}]
    rooms += [{"name": "Office %d" % i, "area": 12, "connect": ["Corridor"]} for i in range(1, 11)]
    programme = dict(op="layout", size=[30000, 14000], rooms=rooms, exits=2, exit_width=1300, volumes=True)
    t, err = s.call("intent", dry_run=True, **programme)
    check(not err and "NOT met" not in t and len(s.scene()) == 0, "layout dry run: the arrangement, all met, nothing kept", t)
    t, err = s.call("intent", **programme)
    check(not err and "NOT met" not in t, "layout run: built, every requirement met", t)
    t, err = s.call("read_building", include=["summary", "circulation"])
    check(not err and "unreached: 0" in t and "rooms: 11" in t, "read_building: 11 rooms, every one reached", t[:500])
    check(s.calls <= 10, "built in %d calls (10 at most)" % s.calls)
    calls = s.calls
    snap = evallib.snapshot(s.sock, task=task)
    passed, items = evallib.judge(task, snap)
    print(evallib.format_result(task, passed, items))
    check(passed, "a_circ_02_double_corridor judged as passing (built in %d calls)" % calls)
finally:
    s.close()
print("peak memory over both instances %.0f MB" % peak_all)
sys.exit(1 if failed else 0)
