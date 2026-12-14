# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 49B (docs/commands/style_components.md): style components through MCP, live in a test instance of its own (socket
/tmp/sf49b.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog
stops it above 1.5 GB or when one call takes more than 90 s.

describe_component (the style components listed, one with its module, family and names), describe_style (the elements'
components), ComponentType Describe=, ArchStyle on a box in the classical and the Chinese style (the pieces of the
components on the Building layers, one undo step each), and the example arch_styles_49a opened clean.

    python3 tests/mcp/test_style_components_49b_live.py [build/Sophicfire.app/Contents/MacOS/Sophicfire] [scratch folder]
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn49b-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf49b.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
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


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def names():
    return [o.get("name", "") for o in evallib.ask(sock, {"cmd": "scene"}).get("objects", [])]


try:
    t, e = call("describe_component")
    check(not e and all(s in t for s in ("order-ionic", "dougong-column", "rose-window", "mashrabiya", "secession-grid")), "describe_component: the style components listed", t[:800])
    t, e = call("describe_component", name="order-corinthian")
    check(not e and "family: classical" in t and "corinthian" in t and "recipe: style.order(" in t and "module" in t, "describe_component order-corinthian", t[:900])
    t, e = call("describe_component", name="dougong-corner")
    check(not e and "grade" in t and "style.bracket_set" in t, "describe_component dougong-corner: by the cai-fen grade", t[:900])
    t, e = call("describe_style", name="classical")
    check(not e and "components (49B" in t and "ionic = order-ionic" in t and "not components" in t and "string-course" in t, "describe_style classical: its components", t[:2500])
    t, e = call("describe_style", name="chinese-courtyard")
    check(not e and "dougong-simplified = dougong-column" in t and "tile-rolls = tile-roof-chinese" in t, "describe_style chinese-courtyard: its components", t[:2500])
    t, e = call("run_command", command="ComponentType Describe=gable-wall-stepped")
    check("马头墙" in t and "family: chinese" in t, "ComponentType Describe=gable-wall-stepped", t[:800])
    call("run_command", command="Units Scale=No Meters")
    for style, want in (("classical", ("column", "trim")), ("chinese-courtyard", ("bracket", "tiles"))):
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
        call("run_command", command="Box 0,0,0 30,16,0 8")
        call("run_command", command="SelAll")
        t, e = call("run_command", command="ArchStyle Style=%s" % style)
        check("1 building in the style" in t, "ArchStyle Style=%s on a box" % style, t[:600])
        ns = names()
        check(all(any((" / " + w) in n or w in n for n in ns) for w in ("wall",)) and len(ns) > 20, "%s: %d pieces" % (style, len(ns)), ns[:30])
        sc = evallib.ask(sock, {"cmd": "scene"}).get("objects", [])
        before = len(sc)
        t, e = call("undo")
        check(len(evallib.ask(sock, {"cmd": "scene"}).get("objects", [])) == 1, "%s: one undo step (%d objects undone)" % (style, before - 1), t[:200])
    t, e = call("nodes", op="example", name="arch_styles_49a")
    check(not e, "open arch_styles_49a", t[:300])
    t, e = call("nodes", op="problems")
    check("errors: 0" in t and "warnings: 0" in t, "arch_styles_49a: no problems", t[:600])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
