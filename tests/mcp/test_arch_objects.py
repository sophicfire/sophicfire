# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 35A (docs/commands/arch_objects_semantics.md): architecture objects driven over MCP in a test instance of DNURBS
of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s.

Levels, walls round a plan with a partition, rooms, a door and a window, a stair and a slab with its hole, a roof, all
with run_command; get_object's arch entry (kind, parameters, worked-out facts, the rooms a door joins); acceptance row 1
(a level's storey height 3300 -> 3600: walls, the window, the stair and the level above follow, one undo step) and row 2
(the partition moved: both rooms' areas change, the door stays in it); a wall deleted between two rooms: they become one
and the answer says so; undo puts everything back.

    python3 tests/mcp/test_arch_objects.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn35a-")
sock = os.path.join(tempfile.gettempdir(), "dn35a-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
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


def rows(text):
    return [json.loads(line) for line in text.splitlines() if line.startswith("{")]


def scene():
    t, _ = call("get_scene")
    return {o["id"]: o for o in rows(t)}


def arch(i):
    t, _ = call("get_object", id=i)
    r = rows(t)
    return r[0].get("arch", {}) if r else {}


def run(cmd):
    t, err = call("run_command", command=cmd)
    return t, err


def of_kind(kind):
    return sorted(i for i, o in scene().items() if o.get("arch") == kind)


def near(a, b, rel=2e-3):
    return a is not None and abs(a - b) <= rel * max(1.0, abs(b))


try:
    # ---- making: levels, walls, a partition, rooms, a door, a window, a stair, a slab, a roof
    t, err = run("ArchLevel Count=2 Height=3300")
    check(not err and len(of_kind("level")) == 2, "ArchLevel Count=2 Height=3300 makes two levels", t)
    t, err = run("ArchWall Thickness=200 0,0 10000,0 10000,6000 0,6000 Close")
    walls = of_kind("wall")
    check(not err and len(walls) == 4, "ArchWall makes four walls joined at their corners", t)
    t, err = run("ArchWall Thickness=100 4000,0 4000,6000")
    t, err = call("send_input", key="Enter")  # an open wall line ends with Enter
    part = [i for i in of_kind("wall") if i not in walls]
    check(len(part) == 1, "a partition wall", t)
    part = part[0]
    t, _ = run("ArchRoom Name=Living Use=living 2000,3000")
    t2, _ = run("ArchRoom Name=Bedroom Use=bedroom 7000,3000")
    rooms = {scene()[i].get("name"): i for i in of_kind("room")}
    check(set(rooms) == {"Living", "Bedroom"}, "two rooms by a point inside the walls", t + "\n" + t2)
    a_living, a_bed = arch(rooms["Living"]).get("facts", {}).get("area"), arch(rooms["Bedroom"]).get("facts", {}).get("area")
    check(near(a_living, 3850 * 5800) and near(a_bed, 5850 * 5800), "their areas to the walls' inner faces (%s, %s)" % (a_living, a_bed))
    call("select", ids=[part])
    t, err = run("ArchDoor Width=900 Along=3000")
    doors = of_kind("door")
    check(not err and len(doors) == 1, "ArchDoor in the selected partition", t)
    door = doors[0]
    a = arch(door)
    check(sorted(a.get("connects", [])) == ["Bedroom", "Living"], "the door joins Living and Bedroom", a)
    south = min(walls, key=lambda i: scene()[i]["min"][1] + scene()[i]["max"][1])
    call("select", ids=[south])
    t, err = run("ArchWindow Width=1500 Height=1400 Sill=900 Along=2000")
    wins = of_kind("window")
    check(not err and len(wins) == 1 and arch(wins[0]).get("facing") == "south", "a window in the south wall looks south", t)
    win = wins[0]
    t, err = run("ArchStair Width=1000 1500,2500 6000,2500")
    stairs = of_kind("stair")
    check(not err and len(stairs) == 1, "a stair from Level 1 to Level 2", t)
    stair = stairs[0]
    f = arch(stair).get("facts", {})
    check(f.get("risers") == 19 and near(f.get("riser"), 3300 / 19), "3300 / 175: 19 risers (%s)" % f)
    run("ArchWall Thickness=200 Level=Level_2 0,0 10000,0 10000,6000 0,6000 Close")
    upper = [i for i in of_kind("wall") if i not in walls and i != part]
    check(len(upper) == 4 and near(scene()[upper[0]]["min"][2], 3300), "walls on Level 2 stand at 3300")
    pl = run("Polyline 0,0,3300 10000,0,3300 10000,6000,3300 0,6000,3300 Close")[0]
    curve = [i for i, o in scene().items() if o.get("kind") == "PolylineCurve" and not o.get("arch")]
    call("select", ids=curve)
    t, err = run("ArchSlab Thickness=200 Level=Level_2")
    slabs = of_kind("slab")
    check(not err and len(slabs) == 1 and arch(slabs[0]).get("facts", {}).get("holes") == 1, "a slab on Level 2 with the stair's hole", t)
    call("select", ids=upper)
    t, err = run("ArchRoof Type=Gable Pitch=30 Overhang=500")
    check(not err and len(of_kind("roof")) == 1, "a gable roof on the upper walls", t)
    roof = of_kind("roof")[0]
    # ---- get_object
    a = arch(part)
    check(a.get("kind") == "wall" and a.get("params", {}).get("thickness") == 100 and a.get("joins", {}).get("start", "").startswith("tee"),
          "get_object: the partition's parameters and its tee joins", a)
    check(len(a.get("openings", [])) == 1 and a["openings"][0]["id"] == door, "get_object: the wall lists its door")
    # ---- acceptance row 1: Level 1's storey height 3300 -> 3600, one undo step
    lv1 = min(of_kind("level"), key=lambda i: scene()[i]["min"][2])
    lv2 = max(of_kind("level"), key=lambda i: scene()[i]["min"][2])
    call("select", ids=[lv1])
    t, err = run("ArchSet StoreyHeight=3600")
    check(not err and "risers: 19 -> 21" in t, "ArchSet StoreyHeight=3600 says what changed (risers 19 -> 21)", t)
    s = scene()
    check(near(s[walls[0]]["max"][2], 3600) and near(s[upper[0]]["min"][2], 3600) and near(s[roof]["min"][2], 6900, 1e-2),
          "the walls go up to 3600, Level 2's walls and the roof move up 300")
    check(near(arch(lv2).get("params", {}).get("elevation"), 3600), "Level 2 is at 3600")
    check(near(s[win]["min"][2], 900, 1e-2), "the window keeps its sill")
    call("undo")
    s = scene()
    check(near(s[walls[0]]["max"][2], 3300) and arch(stair).get("facts", {}).get("risers") == 19, "one undo takes all of it back")
    # ---- acceptance row 2: the partition moved 1 m east
    call("select", ids=[part])
    t, err = run("Move 0,0,0 1000,0,0")
    a_living2, a_bed2 = arch(rooms["Living"]).get("facts", {}).get("area"), arch(rooms["Bedroom"]).get("facts", {}).get("area")
    check(near(a_living2, 4850 * 5800) and near(a_bed2, 4850 * 5800), "moving the partition changes both rooms' areas (%s, %s)" % (a_living2, a_bed2), t)
    a = arch(door)
    s = scene()
    check(a.get("wall") == part and near((s[door]["min"][0] + s[door]["max"][0]) / 2, 5000, 1e-3), "the door is still in the partition", a)
    # ---- a wall deleted between two rooms: they become one, and the answer says so
    call("select", ids=[part])
    t, err = run("Delete")
    left = of_kind("room")
    check(len(left) == 1 and not of_kind("door"), "deleting the partition: one room, its door gone with it", t)
    check("one space" in t, "the answer says the rooms became one", t)
    check(near(arch(left[0]).get("facts", {}).get("area"), 9800 * 5800), "the room is the whole plan now")
    call("undo")
    check(len(of_kind("room")) == 2 and len(of_kind("door")) == 1, "undo brings the partition, its door and both rooms back")
    # ---- other software sees plain geometry
    s = scene()
    check(s[part]["kind"] == "Brep" and s[rooms["Living"]]["kind"] == "PolylineCurve", "walls are polysurfaces, rooms curves")
finally:
    print("peak memory %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
