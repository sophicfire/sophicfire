# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 74C9 (docs/commands/batch74_design_moves_library.md "74C9 完成"): footbridges through MCP, live in a test instance
of its own (socket /tmp/sf74c9.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

Each shape and support on a mass (ArchMove Move=bridge), then briefs through intent op=design ("跨河的步行桥" with seeds 1-4,
"跨马路的S形天桥，彩虹渐变肋片"): a bridge, not a box. With a pictures folder each is saved (form74c9_*.png) and the sheets
put together.

    python3 tests/mcp/test_bridge_74c9_live.py [app] [scratch folder] [pictures folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn74c9-")
pictures = sys.argv[3] if len(sys.argv) > 3 else ""
os.makedirs(scratch, exist_ok=True)
if pictures:
    os.makedirs(pictures, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf74c9.sock"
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

# name, box (x0,y0,z0 x1,y1,z1 h), params
CASES = [
    ("straight_abutments", "0,0,0 30,4,0 3", {"material": "concrete"}),
    ("arch_truss_piers", "0,0,0 70,6,0 3", {"shape": "arch", "web": "truss", "material": "white", "support": "piers"}),
    ("arch_timber_slats", "0,0,0 38,3.5,0 3", {"shape": "arch", "web": "slats", "material": "timber", "rise": 1}),
    ("s_curve_fins_road", "0,0,0 80,5,0 3", {"shape": "s_curve", "over": "road", "fins": {"over": True, "spacing": 0.45, "colours": "rainbow"}}),
    ("raked_valley", "0,0,0 50,3,0 3", {"over": "valley", "support": "raked_piers", "count": 2, "material": "weathering", "depth": 12}),
    ("cable_arch", "0,0,0 70,4,0 3", {"shape": "arch", "support": "cable", "material": "white", "light": True}),
    ("ring_chain", "0,0,0 90,5,0 3", {"shape": "ring_chain", "material": "white", "depth": 6}),
    ("short_none", "0,0,0 12,3,0 3", {"material": "green", "support": "none", "depth": 2}),
    ("overpass_ramps", "0,0,0 30,3,0 3", {"over": "road", "height": 1.4, "landing": "ramp", "support": "piers", "material": "concrete"}),
]

BRIEFS = [
    ("river_1", "跨河的步行桥", 1),
    ("river_2", "跨河的步行桥", 2),
    ("river_3", "跨河的步行桥", 3),
    ("river_4", "跨河的步行桥", 4),
    ("road_rainbow", "跨马路的S形天桥，彩虹渐变肋片", 1),
    ("en_timber", "a timber footbridge over a canal in a park", 1),
]

shots = []
try:
    call("run_command", command="Units Scale=No Meters")
    t, e = call("describe_style", name="moves")
    check(not e and "bridge" in t, "describe_style name=moves lists bridge", t[:400])
    for name, line, params in CASES:
        clear()
        t, e = call("run_command", command="Box " + line)
        i = new_id(t)
        check(i > 0, "Box " + line, t)
        call("select", ids=[i])
        t0 = time.time()
        t, e = call("run_command", command="ArchMove Move=bridge Params=%s" % json.dumps(params, separators=(",", ":")))
        dt = time.time() - t0
        check(not e and "bridge added" in t and "not made" not in t, "%s: ArchMove bridge (%.1f s)" % (name, dt), t[:1500])
        print("     " + " | ".join(l.strip() for l in t.splitlines() if "bridge" in l)[:500])
        t, e = call("check", checks=["style_fit"])
        shots.append(shot("form74c9_%s" % name))
    if pictures:
        stack([side_by_side(shots[0:3], os.path.join(pictures, "form74c9_row1.png")),
               side_by_side(shots[3:6], os.path.join(pictures, "form74c9_row2.png")),
               side_by_side(shots[6:9], os.path.join(pictures, "form74c9_row3.png"))], os.path.join(pictures, "form74c9_shapes.png"))

    bshots = []
    for name, say, seed in BRIEFS:
        clear()
        t0 = time.time()
        t, e = call("intent", op="design", say=say, seed=seed)
        dt = time.time() - t0
        check(not e and "done as one undo step" in t and "ArchMove Move=bridge" in t, "intent op=design %s seed %d (%.1f s)" % (say, seed, dt), t[:2000])
        print("     " + " | ".join(l.strip() for l in t.splitlines() if "bridge" in l or "->" in l)[:700])
        kinds = [o.get("name", "") for o in objects()]
        check(not any("/ glass" in k or "/ roof" in k for k in kinds), "%s: no glass or roof (a bridge, not a box)" % name, kinds[:20])
        bshots.append(shot("form74c9_brief_%s" % name))
    if pictures:
        stack([side_by_side(bshots[0:2], os.path.join(pictures, "form74c9_briefs_a.png")),
               side_by_side(bshots[2:4], os.path.join(pictures, "form74c9_briefs_b.png")),
               side_by_side(bshots[4:6], os.path.join(pictures, "form74c9_briefs_c.png"))], os.path.join(pictures, "form74c9_briefs.png"))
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
