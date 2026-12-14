# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 49A (docs/commands/arch_styles.md): architectural styles through MCP, live in a test instance of its own (socket
/tmp/sf49a.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog
stops it above 1.5 GB or when one call takes more than 90 s.

describe_style (the list, one style with its layers and place, the format, a style written by the client with a mistake
and then right, a mix), find_styles (words, period, architect, nothing found), run_code (dn.style, dn.styles), describe_node
arch.style, the ArchStyle command (List, Describe=, a box made into a building in a style, the box hidden), and the
example arch_styles_49a opened clean.

    python3 tests/mcp/test_arch_styles_49a_live.py [build/Sophicfire.app/Contents/MacOS/Sophicfire] [scratch folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn49a-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf49a.sock"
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


try:
    t, e = call("describe_style")
    check(not e and all(s in t for s in ("classical", "modernist", "chinese-courtyard", "beaux-arts", "neutral")), "describe_style: the list", t[:600])
    t, e = call("describe_style", name="beaux-arts")
    check(not e and "inherits: classical < neutral" in t and "composition (立面构图):" in t and "mansard" in t, "describe_style beaux-arts: layers and place", t[:900])
    t, e = call("describe_style", name="schema")
    check(not e and '"composition"' in t and '"window_shape"' in t, "describe_style name=schema: the format", t[:300])
    t, e = call("describe_style", style=json.dumps({"id": "mine", "parent": "modernist", "composition": {"corners": "round"}}))
    check(e and "composition.corners: \"round\" is not one of auto, window, solid" in t, "describe_style style=: a mistake named with its values", t[:400])
    t, e = call("describe_style", style=json.dumps({"id": "mine", "parent": "modernist", "roof": {"type": "gable", "pitch": 40}}), format="json")
    ok = False
    try:
        js = json.loads(t)
        ok = js["roof"]["type"] == "gable" and js["composition"]["window"] == "ribbon" and js["_chain"][:2] == ["mine", "modernist"]
    except Exception:
        pass
    check(ok, "describe_style style= format=json: its own roof, modernist's windows", t[:400])
    t, e = call("describe_style", name="classical", mix="modernist 0.5", format="json")
    ok = False
    try:
        js = json.loads(t)
        ok = abs(js["proportion"]["bay"] - (3.9 + 6.0) / 2) < 1e-9
    except Exception:
        pass
    check(ok, "describe_style mix=: the bay averaged", t[:300])
    t, e = call("find_styles", query="pilotis ribbon windows")
    check(not e and t.splitlines()[0].startswith("- modernist"), "find_styles words: modernist first", t[:400])
    t, e = call("find_styles", architect="Palladio")
    check(not e and "classical" in t, "find_styles architect=Palladio", t[:400])
    t, e = call("find_styles", query="中式 歇山")
    check(not e and t.splitlines()[0].startswith("- chinese-courtyard"), "find_styles in Chinese", t[:400])
    t, e = call("find_styles", query="zzzz")
    check(not e and "write the style yourself" in t, "find_styles: nothing found says how to write one", t[:300])
    t, e = call("run_code", code="const s = dn.style('chinese-courtyard'); return [s.roof.type, s.elements.colonnade, dn.styles('mansard').split('\\n')[0]];")
    check(not e and "hip-and-gable" in t and "all" in t and "beaux-arts" in t, "run_code: dn.style and dn.styles", t[:600])
    t, e = call("describe_node", kind="arch.style")
    check(not e and "Mix" in t and "Work" in t, "describe_node arch.style", t[:300])
    call("run_command", command="Units Scale=No Meters")
    t, e = call("run_command", command="ArchStyle List")
    check("chinese-courtyard" in t and "classical" in t, "ArchStyle List", t[:600])
    t, e = call("run_command", command="ArchStyle Describe=modernist")
    check("pilotis" in t and "ribbon" in t, "ArchStyle Describe=modernist", t[:600])
    t, e = call("run_command", command="Box 0,0,0 24,14,0 12")
    t, e = call("run_command", command="SelAll")
    t, e = call("run_command", command="ArchStyle Style=chinese-courtyard")
    check("1 building in the style Chinese courtyard" in t and "masses are hidden" in t, "ArchStyle Style=chinese-courtyard on a selected box", t[:800])
    st = evallib.ask(sock, {"cmd": "scene"})
    names = [o.get("name", "") for o in st.get("objects", [])]
    check(any(n.startswith("Building 1 / RF / roof") for n in names) and any("column" in n or "wall" in n for n in names),
          "ArchStyle: named pieces on the Building layers (%d objects)" % len(names), names[:20])
    t, e = call("undo")
    st = evallib.ask(sock, {"cmd": "scene"})
    check(len(st.get("objects", [])) == 1, "ArchStyle is one undo step", t[:300])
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
