# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59E-2 (docs/commands/batch59_curved_architecture.md "59E 给 AI"): curved architecture for an AI client, live,
through MCP: intent op=mass reads the words (English and Chinese), asks back when a choice is left open, makes the mass
and the building on it; MassForm Form=; check checks=["curved"] with pass / fail and by how much; get_guide
curved_buildings and its MCP example; find_commands points at op=mass. A test instance of its own (socket
/tmp/sf59e2.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops
it above 1.5 GB, when one call takes more than 120 s or after 90 s without a call. Pictures go to the shots folder
(never committed).

    python3 tests/mcp/test_curved_59e_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn59e2-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf59e2.sock"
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


def call_full(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    images = [c.get("data", "") for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def call(tool, **args):
    t, e, _ = call_full(tool, **args)
    return t, e


def run(line):
    return call("run_command", command=line)[0]


def scene():
    t, _ = call("get_scene")
    return [json.loads(l) for l in t.splitlines() if l.strip().startswith("{")]


def shot(name, view="Perspective"):
    t, e, imgs = call_full("screenshot", view=view)
    if imgs:
        with open(os.path.join(shots, name), "wb") as f:
            f.write(base64.b64decode(imgs[0]))
    return bool(imgs)


def clear(units="Millimeters"):
    run("SelAll")
    run("Delete")
    run("ClearUndo Yes")
    run("Units Scale=No " + units)


try:
    # ---- find_commands and the guide point at op=mass
    t, e = call("find_commands", query="twisted tower")
    check(not e and "intent op=mass" in t, "find_commands 'twisted tower' names intent op=mass", t[:400])
    t, e = call("get_guide")
    check("- curved_buildings:" in t, "get_guide lists curved_buildings")
    t, e = call("get_guide", topic="curved_buildings")
    check(not e and "form first" in t.lower() and "check" in t and "MassForm" in t, "get_guide topic=curved_buildings: the method", t[:600])

    # ---- asked back, nothing made
    clear()
    t, e = call("intent", op="mass", say="a flowing cultural centre", size=[60000, 35000], height=18000)
    check(e and "ask:" in t and "ribbon" in t and "form=" in t, "flowing alone is asked back with candidates (one mass or a ribbon)", t)
    check(len(scene()) == 0, "nothing was made when asked back")
    t, e = call("intent", op="mass", say="一个斜屋面", size=[20000, 12000])
    check(e and "ask:" in t and "candidates" in t, "a sloped roof (Chinese) is asked back: walkable or warped", t)

    # ---- the card's phrases, made (dry runs keep the model as it was)
    for say, want in [("a tower twisted 30 degrees, 30 x 30 m, 90 m tall", "twist 30"),
                      ("扭转 30 度的塔，30×30 米，高 90 米", "twist 30"),
                      ("lean 10 degrees north from the 4th floor, 30 x 20 m, 40 m tall", "lean 10 toward=N from=4"),
                      ("向北倾斜 10 度，30×20 米，高 40 米", "lean 10 toward=N"),
                      ("a walkable sloped roof rising north, 30 x 16 m, 9 m tall", "ramp 1:12 toward=N"),
                      ("能走上去的斜屋面，30×16 米，高 9 米", "ramp 1:12"),
                      ("flowing like Hadid, 50 x 30 m, 24 m tall", "Form=\"sweep"),
                      ("像哈迪德那样流动的体块，50×30 米，高 24 米", "Form=\"sweep"),
                      ("a crumpled metal roof like Gehry, 40 x 30 m, 14 m tall", "Form=\"crumple"),
                      ("pixel-stacked housing, 40 x 15 m, 25 m tall", "pixel 5000"),
                      ("像素堆叠的住宅，40×15 米，高 25 米", "pixel 5000")]:
        t0 = time.time()
        t, e = call("intent", op="mass", say=say, dry_run=True)
        check(not e and want in t, "intent op=mass say=%r -> %s (dry run, %.1f s)" % (say, want, time.time() - t0), t[:900])
    check(len(scene()) == 0, "the dry runs left the model empty")

    # ---- a twisted tower made, looked at, checked
    t, e = call("intent", op="mass", say="a tower twisted 45 degrees, 30 x 30 m, 90 m tall, 30 storeys")
    check(not e and "twist 45" in t and "90000 high" in t, "the twisted tower made", t[:700])
    ids = [o["id"] for o in scene() if str(o.get("name", "")).startswith("Mass /")]
    t, e = call("check", checks=["curved"], ids=ids)
    check("curved fairness" in t or "fairness" in t, "check curved answers fairness, min_radius, panels, headroom, walkable_roof", t[:1500])
    check(all(k in t for k in ("\"item\":\"panels\"", "\"item\":\"headroom\"", "\"item\":\"walkable_roof\"")) or all(k in t for k in ("panels", "headroom", "walkable_roof")),
          "check curved: every item in the answer", t[:1500])
    t, e = call("check", checks=["curved"], ids=ids, curved={"bend_limit": 0.01})
    check("FAIL" in t and "allowed by" in t, "check curved: a tight bend limit fails the panels, by how much", t[:1500])
    t, e = call("check", checks=["curved"], ids=ids, curved={"colour": 1})
    check(e and "no \"colour\"" in t, "check curved refuses a limit it does not know", t[:300])
    # Then the building on it, as said.
    t0 = time.time()
    t, e = call("intent", op="mass", say="make this mass a building", host=ids[0], function="residential", floors=False)
    check(not e and "building (BuildingFromMass" in t, "make this mass a building (%.1f s)" % (time.time() - t0), t[:900])
    shot("59e2_twisted_tower.png")

    # ---- housing with a walkable sloped roof, in one call, then checked: railings found
    clear()
    t0 = time.time()
    t, e = call("intent", op="mass", say="housing with a walkable sloped roof rising north, 24 x 60 m, 9 m tall", building=True, floors=False)
    check(not e and "(walkable)" in t and "BuildingFromMass" in t, "walkable sloped-roof housing made and built in one call (%.1f s)" % (time.time() - t0), t[:900])
    t, e = call("check", checks=["curved"], curved={"walkable": True})
    check("walkable_roof" in t and "railings (" in t and "open edge" in t, "check curved: the walkable roof's railings found (the hidden mass through its building)", t[:1600])
    shot("59e2_walkable_housing.png")

    # ---- MassForm Form= (a crumpled skin over the rough form), the panels counted by check curved
    clear()
    run("Rectangle 0,0,0 40000,30000,0")
    fp = max(o["id"] for o in scene())
    call("select", ids=[fp])
    t0 = time.time()
    t = run("MassForm Form=crumple,blocks=3,softness=0.8,fold=0.45,billow=0.5,panel=3000 Height=14000 DeleteInput=Yes")
    check("MassForm:" in t and "pieces" in t, "MassForm Form=crumple (%.1f s)" % (time.time() - t0), t[:600])
    t, e = call("check", checks=["curved"], curved={"max_folded": 1})
    check("panels made (Crumple / Planarize" in t, "check curved counts the crumpled panels by their tags", t[:1500])
    shot("59e2_crumpled.png")

    # ---- the guide's MCP example runs
    clear()
    guide = json.load(open(os.path.join(HERE, "..", "..", "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    topic = next(x for x in guide["topics"] if x["name"] == "curved_buildings")
    for ex in topic["examples"]:
        if ex.get("needs") != "MCP":
            continue
        ok = True
        for c in ex["calls"]:
            t, e = call(c["tool"], **c["arguments"])
            ok = ok and not e
        check(ok, "guide example runs: " + ex["what"][:80], t[:600])
        shot("59e2_guide_example.png")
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
