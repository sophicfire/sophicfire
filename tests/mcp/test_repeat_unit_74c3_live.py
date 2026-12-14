# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 74C3 (docs/commands/batch74_design_moves_library.md "74C3 完成"): repeat_unit through MCP, live in a test instance
of its own (socket /tmp/sf74c3.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

Each arrangement on one unit: ArchStyle on the mass untagged (before: one unit) and tagged repeat:<arrange>,... (after),
two of them on a sloping terrain (follow=terrain); read_building's repeated_units; describe_style name=repeat; intent
op=design on three briefs ("山坡上散落的度假小木屋", "a primary school of classroom pavilions around a yard", "顺坡一间间降下去的
客房"). With a pictures folder, each before / after is saved (form74c3_*.png) and put side by side.

    python3 tests/mcp/test_repeat_unit_74c3_live.py [app] [scratch folder] [pictures folder]
"""
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn74c3-")
pictures = sys.argv[3] if len(sys.argv) > 3 else ""
os.makedirs(scratch, exist_ok=True)
if pictures:
    os.makedirs(pictures, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf74c3.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90

import base64  # noqa: E402
import subprocess  # noqa: E402
import threading  # noqa: E402
import time  # noqa: E402


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


class Watchdog:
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
                print("WATCHDOG: killing the instance (%.0f MB, call running %s)" % (mb, over), flush=True)
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call_raw(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    return r.get("result", {})


def call(tool, **args):
    res = call_raw(tool, **args)
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(res)[:2000]
    return text, bool(res.get("isError"))


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def clear():
    call("send_input", key="Escape")
    call("run_command", command="Show")
    if objects():
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
    call("send_input", key="Escape")


def new_id(t):
    for line in t.splitlines():
        if line.startswith("new: id "):
            return int(line.split()[2].rstrip(","))
    return 0


def box(line):
    t, e = call("run_command", command="Box " + line)
    i = new_id(t)
    check(i > 0, "Box " + line, t)
    return i


def terrain(half=35):
    """Ground falling 0.15 toward the south (rising north), about 2 half x 2 half m round the origin, 10 m up at y = 0."""
    ids = []
    for x in (-half, 0, half):
        for y in (-half - 5, 0, half - 5):
            t, e = call("run_command", command="Point %g,%g,%g" % (x, y, 10 + 0.15 * y))
            if new_id(t):
                ids.append(new_id(t))
    call("select", ids=ids)
    t, e = call("run_command", command="TerrainFromPoints")
    t2, e = call("send_input", key="Enter")  # over the input's extent
    made = new_id(t2)
    call("select", ids=ids)
    call("run_command", command="Delete")
    check(made > 0, "a sloping terrain made from nine points", t2)


def shot(name):
    if not pictures:
        return ""
    call("select", ids=[], mode="none")
    res = call_raw("screenshot", view="Perspective", display="rendered", **{"from": "SW", "max_width": 1000})
    for c in res.get("content", []):
        if c.get("type") == "image":
            path = os.path.join(pictures, name + ".png")
            with open(path, "wb") as f:
                f.write(base64.b64decode(c["data"]))
            return path
    return ""


# the 74C1 live test's PNG helpers are wanted from it: read them as text and run those functions alone (no instance of its own)
_src = open(os.path.join(HERE, "test_mass_roles_74c1_live.py")).read()
_start, _end = _src.index("def _png_read"), _src.index("# relation: (style")
exec(_src[_start:_end])  # defines _png_read, _png_write, join, side_by_side, stack (they read `pictures`)

# arrangement: (style, unit box, tag, on a terrain)
CASES = [
    ("step_down", "african-earth", "0,0,10 5.5,4.5,10 3.6", "repeat:step_down,count=5,jog=0.5..1,turn_last=25,follow=terrain,seed=2", True),
    ("scatter", "alpine-chalet", "0,0,10 6,4.5,10 4.2", "repeat:scatter,count=5,spacing=18..28,rotate=20,vary_height=0.08,follow=terrain,seed=3", True),
    ("groups", "farmhouse", "0,0,0 16,7,0 6.5", "repeat:groups,shape=U,count=9,turn=5..15,seed=1", False),
    ("line", "alvaro-siza", "0,0,0 7,2.4,0 3", "repeat:line,count=4,spacing=9..16,stretch=0.8..1.3,seed=5", False),
    ("radial", "francis-kere", "0,0,0 9,7.2,0 4.5", "repeat:radial,count=6,link=walkway,vary_height=0.06,seed=1", False),
    ("stagger_line", "glenn-murcutt", "0,0,0 7,4.5,0 4", "repeat:stagger_line,count=5,stagger=3,seed=1", False),
]

rows = []
try:
    call("run_command", command="Units Scale=No Meters")
    t, e = call("describe_style", name="repeat")
    check(not e and "step_down" in t and "stagger_line" in t and "unit_count" in t, "describe_style name=repeat lists the arrangements", t[:600])

    for arrange, style, line, tag, slope in CASES:
        pair = []
        for tagged in (False, True):
            clear()
            if slope:
                terrain()
            i = box(line)
            if tagged and i:
                t, e = call("name_object", id=i, add_tags=[tag])
                check(not e, "%s: name_object add_tags %s" % (arrange, tag), t)
            call("select", ids=[i])
            t0 = time.time()
            t, e = call("run_command", command="ArchStyle Style=%s" % style)
            dt = time.time() - t0
            check(not e and "ArchStyle:" in t, "%s %s: ArchStyle Style=%s (%.1f s)" % (arrange, "after" if tagged else "before", style, dt), t)
            if tagged:
                check("repeat_unit" in t and arrange in t, "%s: ArchStyle says what it repeated" % arrange, t[:1500])
                b, e = call("read_building")
                line = [l for l in b.splitlines() if l.strip().startswith('{"arrange":"%s"' % arrange)]
                if line:
                    us = json.loads(line[0])
                    print("     units: %s" % json.dumps({k: v for k, v in us.items() if k != "units"}))
                check(not e and "repeated_units" in b and bool(line), "%s: read_building has repeated_units" % arrange, b[:800])
            pair.append(shot("form74c3_%s_%s" % (arrange, "after" if tagged else "before")))
        rows.append(side_by_side(pair, os.path.join(pictures, "form74c3_%s_pair.png" % arrange)) if pictures else "")
    if pictures:
        stack(rows[:3], os.path.join(pictures, "form74c3_arrangements_1.png"))
        stack(rows[3:], os.path.join(pictures, "form74c3_arrangements_2.png"))

    # intent op=design on three briefs (the slope ones on the terrain)
    briefs = []
    for n, say, slope, arrange in (("cabins", "山坡上散落的度假小木屋", True, "scatter"), ("school", "a primary school of classroom pavilions around a yard", False, "radial"),
                                   ("rooms", "顺坡一间间降下去的客房", True, "step_down")):
        clear()
        if slope:
            terrain(70)
        t0 = time.time()
        t, e = call("intent", op="design", say=say)
        dt = time.time() - t0
        check(not e and "done as one undo step" in t, "intent op=design %s: one undo step (%.1f s)" % (say, dt), t)
        check("repeat_unit" in t and arrange in t, "intent op=design %s: the unit repeated (%s)" % (say, arrange), t[:3000])
        print("     " + "\n     ".join(l for l in t.splitlines() if "repeat" in l or "heard" in l.lower() or "style" in l.lower())[:1500])
        b, e = call("read_building")
        check(not e and "repeated_units" in b, "intent op=design %s: read_building has repeated_units" % say, b[:600])
        briefs.append(shot("form74c3_brief_%s" % n))
    if pictures:
        side_by_side(briefs, os.path.join(pictures, "form74c3_briefs.png"))
finally:
    dog.stop_flag = True
    try:
        m.close()
    except Exception:  # noqa: BLE001
        pass
    inst.stop()

print("peak memory %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
