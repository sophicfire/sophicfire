# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 74C6 (docs/commands/batch74_design_moves_library.md "74C6 完成"): roof_plane and wavy_roof through MCP, live in a
test instance of its own (socket /tmp/sf74c6.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

Each profile on a mass: ArchStyle (before) and ArchMove Move=roof_plane / wavy_roof Replace=Yes (after); three briefs
through intent op=design ("一百米长的航站楼", "a pavilion in a city park", "a covered market on a town square"), then the
roof the flow would add once the library's entries are flipped (ArchMove on the same building). With a pictures folder,
each before / after is saved (form74c6_*.png) and put side by side.

    python3 tests/mcp/test_roof_shape_74c6_live.py [app] [scratch folder] [pictures folder]
"""
import base64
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn74c6-")
pictures = sys.argv[3] if len(sys.argv) > 3 else ""
os.makedirs(scratch, exist_ok=True)
if pictures:
    os.makedirs(pictures, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf74c6.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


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


def shot(name, frm="SW"):
    if not pictures:
        return ""
    call("select", ids=[], mode="none")
    res = call_raw("screenshot", view="Perspective", display="rendered", **{"from": frm, "max_width": 1000})
    for c in res.get("content", []):
        if c.get("type") == "image":
            path = os.path.join(pictures, name + ".png")
            with open(path, "wb") as f:
                f.write(base64.b64decode(c["data"]))
            return path
    return ""


_src = open(os.path.join(HERE, "test_mass_roles_74c1_live.py")).read()
_start, _end = _src.index("def _png_read"), _src.index("# relation: (style")
exec(_src[_start:_end])  # _png_read, _png_write, join, side_by_side, stack

# name, style, box, move, params
CASES = [
    ("shed", "neutral", "0,0,0 24,12,0 4.5", "roof_plane", {"profile": "flat", "turn": 12, "rise": 3, "cantilever": 7, "taper": 0.85, "toward": "s", "axis": "short", "lift": 0.6}),
    ("sag", "neutral", "0,0,0 20,12,0 4", "roof_plane", {"profile": "sag", "sag": 1.0, "overhang": 2.5, "support": "posts", "lift": 1.2, "spacing": 4, "column": 0.15}),
    ("dish", "neutral", "0,0,0 11,11,0 4.5", "roof_plane", {"profile": "dish", "sag": 0.8, "overhang": 1.5, "taper": 0.6, "lift": 0.3}),
    ("flare", "neutral", "0,0,0 60,6,0 4", "roof_plane", {"profile": "flare", "upturn": 2.5, "overhang": 5, "thickness": 0.35, "taper": 0.7}),
    ("brim", "neutral", "0,0,0 18,18,0 9", "roof_plane", {"profile": "flare", "from": "edge", "overhang": 1.8, "upturn": 1.0}),
    ("butterfly", "neutral", "0,0,0 24,12,0 9", "roof_plane", {"profile": "butterfly", "support": "posts", "lift": 2.5, "overhang": 1.5, "pitch": 9, "column": 0.15}),
    ("wave", "neutral", "0,0,0 40,10,0 4.5", "wavy_roof", {"profile": "wave", "wavelength": 4, "amplitude": 0.9, "overhang": 1.2}),
    ("vaults", "neutral", "0,0,0 30,12,0 4.5", "wavy_roof", {"profile": "arch", "wavelength": 2.7, "amplitude": 1.2, "edge": "exposed", "overhang": 0.8}),
    ("shell", "neutral", "0,0,0 80,24,0 8", "wavy_roof", {"kind": "shell", "count": 3, "amplitude": 5, "lift": 2}),
]

BRIEFS = [
    ("terminal", "一百米长的航站楼", "roof_plane", {"profile": "flat", "rise": 4, "cantilever": 10, "taper": 0.85, "toward": "front", "axis": "short", "lift": 1.2, "overhang": 2}),
    ("pavilion", "a pavilion in a city park", "wavy_roof", {"profile": "arch", "wavelength": 2.7, "amplitude": 1.2, "edge": "exposed", "overhang": 1}),
    ("market", "a covered market on a town square", "roof_plane", {"profile": "sag", "sag": 1.4, "overhang": 3, "support": "posts", "lift": 1.5, "spacing": 8, "column": 0.3}),
]

rows = []
try:
    call("run_command", command="Units Scale=No Meters")
    t, e = call("describe_style", name="moves")
    check(not e and "roof_plane" in t and "wavy_roof" in t, "describe_style name=moves lists roof_plane and wavy_roof", t[:400])
    for name, style, line, move, params in CASES:
        pair = []
        clear()
        t, e = call("run_command", command="Box " + line)
        i = new_id(t)
        check(i > 0, "Box " + line, t)
        call("select", ids=[i])
        t, e = call("run_command", command="ArchStyle Style=%s" % style)
        check(not e and "ArchStyle:" in t, "%s: ArchStyle Style=%s" % (name, style), t)
        pair.append(shot("form74c6_%s_before" % name))
        t0 = time.time()
        call("select", ids=[i])
        t, e = call("run_command", command="ArchMove Move=%s Style=%s Params=%s Replace=Yes" % (move, style, json.dumps(params, separators=(",", ":"))))
        dt = time.time() - t0
        check(not e and move in t and "gap" not in t.lower(), "%s: ArchMove %s (%.1f s)" % (name, move, dt), t[:1500])
        print("     " + " | ".join(l.strip() for l in t.splitlines() if move in l)[:400])
        pair.append(shot("form74c6_%s_after" % name))
        rows.append(side_by_side(pair, os.path.join(pictures, "form74c6_%s_pair.png" % name)) if pictures else "")
    if pictures:
        stack(rows[:3], os.path.join(pictures, "form74c6_profiles_1.png"))
        stack(rows[3:6], os.path.join(pictures, "form74c6_profiles_2.png"))
        stack(rows[6:], os.path.join(pictures, "form74c6_wavy.png"))

    brows = []
    for name, say, move, params in BRIEFS:
        clear()
        t0 = time.time()
        t, e = call("intent", op="design", say=say)
        dt = time.time() - t0
        check(not e and "done as one undo step" in t, "intent op=design %s (%.1f s)" % (say, dt), t[:1500])
        style = "neutral"
        mt = re.search(r"[Ss]tyle[^:\n]*:\s*([a-z0-9-]+)", t)
        if mt:
            style = mt.group(1)
        print("     style %s; %s" % (style, " | ".join(l.strip() for l in t.splitlines() if "move" in l.lower())[:600]))
        pair = [shot("form74c6_brief_%s_before" % name)]
        tg = re.search(r"target=(\d+)", t)
        if tg:  # the flow's mass (hidden under its building): the flow's pieces taken away, ArchMove builds on the mass
            mass = int(tg.group(1))
            call("run_command", command="Show")
            others = [o["id"] for o in objects() if o["id"] != mass]
            if others:
                call("select", ids=others)
                call("run_command", command="Delete")
            call("select", ids=[mass])
        t, e = call("run_command", command="ArchMove Move=%s Style=%s Params=%s Replace=Yes" % (move, style, json.dumps(params, separators=(",", ":"))))
        check(not e and move in t, "%s: ArchMove %s on the flow's building (style %s)" % (name, move, style), t[:1500])
        pair.append(shot("form74c6_brief_%s_after" % name))
        brows.append(side_by_side(pair, os.path.join(pictures, "form74c6_brief_%s_pair.png" % name)) if pictures else "")
    if pictures:
        stack(brows, os.path.join(pictures, "form74c6_briefs.png"))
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
