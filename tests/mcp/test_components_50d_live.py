# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 50D (docs/commands/batch50_components.md "50D", docs/commands/components.md section 9): components for an AI
client, live through MCP. describe_component with the document (a duplicated type, where it sits, placeable); intent
op=openings said in English and Chinese (third floor, south facade, 1.2 m from the left corner, full-height window A; one
every 3.6 m round a round tower; two skylights on the roof), asking back when the host is not clear, refusing with the
nearest that fits; get_object's type name and facing; read_building's components with each type's window-to-wall ratio;
find_commands and get_guide topic=components (its MCP example run here); describe_tool intent op=openings's example. A
picture of the block and the tower. A test instance of its own (socket /tmp/sf50d.sock, scratch settings and Claude
Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB, when one call takes more
than 90 s, or after 90 s with no call.

    python3 tests/mcp/test_components_50d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn50d-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf50d.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1800].replace("\n", "\n     ")))
    sys.stdout.flush()
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    when no call came for IDLE_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag, self.last = inst, 0.0, None, False, time.time()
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
                print("watchdog: stopping the instance (%.0f MB, %s)" % (mb, "call too long" if over else "idle" if idle else "memory"))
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
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]
    return text, bool(res.get("isError"))


def run(line):
    return call("run_command", command=line)[0]


def shot(name):
    dog.call_started = time.time()
    try:
        r = evallib.ask(sock, {"cmd": "screenshot"}, timeout=60)
    finally:
        dog.call_started = None
        dog.last = time.time()
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def objects():
    dog.last = time.time()
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def obj(oid):
    t, e = call("get_object", id=oid)
    i = t.find("{")
    try:
        return json.loads(t[i:]) if i >= 0 else {}
    except ValueError:
        return {}


def new_ids(t):
    """The ids '#12: ...' an intent op=openings answer lists."""
    out = []
    for line in t.splitlines():
        line = line.strip()
        if line.startswith("#") and ":" in line:
            try:
                out.append(int(line[1:line.index(":")]))
            except ValueError:
                pass
    return out


def view(eye, target, lens=35):
    run("SelNone")
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    time.sleep(1.2)


def clear():
    run("SelAll")
    run("Delete")


try:
    run("SetDisplayMode Shaded")
    run("MaxViewport")
    # ---- describe_component with the document
    run("Box 0,0,0 12000,8000,0 9000")
    box = objects()[-1]["id"]
    t = run("ComponentType Duplicate=facade-french As=window-a Name=Window_A")
    t, e = call("describe_component", name="window-a")
    check(not e and "duplicated from facade-french" in t and "can be placed: yes" in t and "in the library: kind window" in t,
          "describe_component: a document's duplicate, where it sits, placeable", t)
    t, e = call("describe_component", kind="window")
    check(not e and "* window-a" in t, "describe_component kind=window lists the document's own (*)", t[:1500])
    t, e = call("describe_component", name="gothic-window")
    check(not e and "family" in t and "also called" in t, "describe_component: a 49B type by its alias, with its family", t[:1500])

    # ---- intent op=openings, English
    t, e = call("intent", op="openings", say="third floor, south facade, 1.2 m from the left corner, full-height window A")
    ids = new_ids(t)
    check(not e and len(ids) == 1 and "read: " in t, "intent op=openings: third floor, south facade, 1.2 m from the left corner, window A", t)
    if ids:
        p = obj(ids[0]).get("placement", {})
        check(p.get("type") == "window-a" and p.get("type_name") == "Window A" and abs(p.get("s", 0) - 1800) < 1e-3
              and abs(p.get("z", 0) - 6000) < 1e-3 and p.get("facing") == "S" and (p.get("host") or {}).get("id") == 1,
              "get_object: type, type name, S, Z, facing, host", json.dumps(p)[:1200])
    # Dry run leaves the model as it was.
    n0 = len(objects())
    t, e = call("intent", op="openings", say="ground floor, east facade, 1 m from the left corner", dry_run=True)
    check(not e and t.startswith("dry run") and len(objects()) == n0, "dry_run: said, nothing kept", t)

    # ---- Chinese, and asked back when the host is not clear
    run("Box 20000,0,0 32000,8000,0 9000")
    box2 = objects()[-1]["id"]
    run("SelNone")  # Box leaves the new box selected: with nothing selected the host is not clear
    t, e = call("intent", op="openings", say="三层南立面，离左角 1.2 米，落地窗 A")
    check(e and "ask: which host?" in t and ("host=%d" % box) in t and ("host=%d" % box2) in t, "two hosts: asked back with both", t)
    t, e = call("intent", op="openings", host=box2, say="三层南立面，离左角 1.2 米，落地窗 A")
    ids2 = new_ids(t)
    check(not e and len(ids2) == 1, "Chinese: 三层南立面，离左角 1.2 米，落地窗 A", t)
    if ids2:
        p = obj(ids2[0]).get("placement", {})
        check(p.get("type") == "window-a" and abs(p.get("s", 0) - 1800) < 1e-3 and abs(p.get("z", 0) - 6000) < 1e-3,
              "the same placement as the English", json.dumps(p)[:800])

    # ---- refused with the nearest that fits
    t, e = call("intent", op="openings", host=box, say="south facade, 0.1 m from the left corner", width=1200, height=1500)
    check(e and "nothing was placed" in t and "nearest that fits: S=" in t, "too near the corner: refused with the nearest that fits", t)

    # ---- skylights
    t, e = call("intent", op="openings", host=box, say="two skylights on the roof", width=1000, height=1000)
    check(not e and len(new_ids(t)) == 2 and "plan X=" in t, "two skylights on the roof", t)

    # ---- read_building's components
    t, e = call("read_building", include=["components"])
    check(not e and "components:" in t and "by_type" in t and "window-a" in t and "\"wwr\"" in t and "Window A" in t,
          "read_building include=components: rows and each type's wwr", t[:2500])
    t, e = call("read_building")
    check(not e and "components:" in t, "read_building by default reads components when there are placed ones", t[:600])
    view([-9000, -26000, 16000], [16000, 4000, 4500], 35)
    check(shot("50d_blocks_window_a"), "picture: two blocks with window A on the third floor and skylights")

    # ---- a round tower: one every 3.6 m round it
    clear()
    t = run("Cylinder 0,0,0 8000 9000")
    tower = objects()[-1]["id"] if objects() else 0
    t, e = call("intent", op="openings", say="one every 3.6 m along this curved wall", width=1200, height=1500)
    ids3 = new_ids(t)
    check(not e and len(ids3) >= 12, "round tower: one every 3.6 m (%d)" % len(ids3), t[:1500])
    t, e = call("intent", op="openings", host=tower, say="south side, 1.2 m from the left corner")
    check(e and "round, with no corner" in t, "a round section has no corner: asked back", t)
    view([0, -30000, 14000], [0, 0, 3000], 35)
    check(shot("50d_tower_every_3600"), "picture: windows every 3.6 m round a tower")

    # ---- find_commands, get_guide
    t, e = call("find_commands", query="put windows on a facade")
    check(not e and "intent op=openings" in t and "describe_component" in t, "find_commands: how to say where windows go", t[:1200])
    t, e = call("find_commands", query="立面开窗")
    check(not e and "intent op=openings" in t, "find_commands in Chinese", t[:800])
    t, e = call("get_guide", topic="components")
    check(not e and "saying where doors and windows go" in t and "ask:" in t, "get_guide topic=components", t[:800])

    # The guide's MCP example and describe_tool's, each on an empty model.
    clear()
    run("Box 0,0,0 12000,8000,0 9000")
    t, e = call("intent", op="openings", host=objects()[-1]["id"],
                say="second floor, south facade, 1.2 m from the left corner, three windows 3 m apart", width=1200, height=1500)
    check(not e and len(new_ids(t)) == 3, "the guide's example: three windows 3 m apart", t)
    n = len([o for o in objects()])
    check(n == 4, "4 closed polysurfaces as the guide says (%d)" % n)
    t, e = call("read_building", include=["components"])
    check(not e and "\"count\":3" in t.replace(" ", ""), "and read back: 3 of arch-window", t[:1500])
    t, e = call("describe_tool", name="intent", op="openings")
    check(not e and "third floor" in t, "describe_tool intent op=openings", t[:800])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
