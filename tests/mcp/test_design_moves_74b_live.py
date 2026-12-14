# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 74B (docs/commands/batch74_design_moves_library.md "74B"): design moves through MCP, live in a test instance of
its own (socket /tmp/sf74b.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

find_moves (a vague brief in Chinese and in English, facts read from the words, with= a chosen move, a bad typology),
describe_move (an entry with its steps drawn, the format, an id that is none), apply_move (on a box: one undo step,
every home's awnings answered, the checks measured; a second move on the building it made, stacked; a needs_op entry
refused), a style naming a design move kept with write_style and built with ArchStyle, and 74A's leftover: a style
asStyle writes (parent neutral, no kind=) kept as architecture and found by ArchStyle.

    python3 tests/mcp/test_design_moves_74b_live.py [build/Sophicfire.app/Contents/MacOS/Sophicfire] [scratch folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn74b-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf74b.sock"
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


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def new_id(before):
    ids = [o["id"] for o in objects() if o["id"] not in before]
    return ids[-1] if ids else None


try:
    t, e = call("find_moves", query="河边的小民宿", limit=5)
    check(not e and "Read from the words:" in t and "site riverside" in t and "typology house" in t and "low-stilts" in t.split("\n\n4.")[0],
          "find_moves: a vague brief in Chinese, facts read, low stilts among the first three", t[:1500])
    t, e = call("find_moves", query="a bus stop in a small town", limit=3)
    check(not e and "1. " in t and "matched:" in t and "pavilion" in t, "find_moves: a vague brief in English", t[:1200])
    t, e = call("find_moves", query="临街要私密遮阳，木百叶", **{"with": ["resident-awnings"]}, limit=40)
    check(not e and "CONFLICTS with the chosen resident-awnings" in t, "find_moves with=: a conflict said", t[:800])
    t, e = call("find_moves", query="x", typology="skyscraper")
    check(e and "is none of" in t, "find_moves: a typology that is none refused with the words", t[:300])
    t, e = call("describe_move", name="resident-awnings", seed=3)
    check(not e and "Its steps for seed 3" in t and "apply_move {\"id\": \"resident-awnings\"" in t, "describe_move: drawn steps and a call", t[:600])
    t, e = call("describe_move", name="schema")
    check(not e and "found_by" in t and "awning_variety" in t, "describe_move name=schema", t[:300])
    t, e = call("describe_move", name="resident-awning")
    check(e and "did you mean resident-awnings" in t, "describe_move: a near id", t[:300])

    call("run_command", command="Units Scale=No Meters")
    before = {o["id"] for o in objects()}
    call("run_command", command="Box 0,0,0 24,12,0 16.8")
    box = new_id(before)
    n0 = len(objects())
    t, e = call("apply_move", id="resident-awnings", target=box, seed=3)
    check(not e and "done as one undo step" in t and "Per unit, awnings" in t and "awning_variety = " in t and ": pass" in t,
          "apply_move on a box: values, units and checks", t[:2500])
    made = [o for o in objects() if o["id"] not in before and o["id"] != box]
    check(len(made) > 10, "apply_move: the building's pieces (%d)" % len(made))
    t2, e2 = call("apply_move", id="continuous-balcony-bands", target=made[0]["id"] if made else 0, seed=1)
    check(not e2 and "Design moves on this building, in order: resident-awnings (seed 3), continuous-balcony-bands (seed 1)" in t2,
          "apply_move on the building it made: the moves stacked", t2[:1500])
    t, e = call("undo")
    t, e = call("undo")
    check(len(objects()) == n0, "two undos: the box alone again", t[:200])
    t, e = call("apply_move", id="long-building-segments", target=box)
    check(e and "cannot be made yet" in t and "Workaround" in t, "apply_move: a needs_op move refused", t[:500])
    t, e = call("apply_move", id="resident-awnings", target=box, params={"0.depth": 9})
    check(e, "apply_move: a value outside what the executor takes is refused", t[:400])

    # a style naming a design move, kept in the document and built
    style = {"id": "my-awnings", "parent": "neutral", "about": {"name": "Mine", "name_zh": "我的"},
             "moves": {"ops": [{"move": "resident-awnings", "seed": 2}]}}
    t, e = call("write_style", style=style)
    check(not e and "my-awnings" in t, "write_style with a move reference", t[:400])
    t, e = call("write_style", style={"id": "bad-ref", "parent": "neutral", "moves": {"ops": [{"move": "resident-awning"}]}})
    check(e and "did you mean resident-awnings" in t, "write_style: a bad reference with did-you-mean", t[:400])
    call("select", ids=[box], mode="set")
    t, e = call("run_command", command="ArchStyle Style=my-awnings")
    check("1 building" in t, "ArchStyle Style=my-awnings builds", t[:500])
    call("undo")

    # 74A's leftover: a style over neutral without kind= is architecture, and ArchStyle finds it
    t, e = call("write_style", style={"id": "move-test-ledges", "parent": "neutral", "moves": {"ops": [{"op": "floor_ledges", "on": "long", "depth": 1.4}]}})
    check(not e and "move-test-ledges" in t and "Use it: select masses, ArchStyle" in t, "write_style over neutral, no kind=: kept as an architectural style", t[:400])
    t, e = call("run_command", command="ArchStyle List")
    check("move-test-ledges" in t, "ArchStyle List shows the document's style", t[-800:])
    call("select", ids=[box], mode="set")
    t, e = call("run_command", command="ArchStyle Style=move-test-ledges")
    check("1 building" in t, "ArchStyle Style= the written style builds", t[:500])
    call("undo")
    t, e = call("write_style", kind="arch", style={"id": "move-umbrella-roof", "parent": "neutral",
                                                  "about": {"name": "The roof as a wide umbrella (design move, seed 1)", "name_zh": "屋顶是一把独立的大伞（手法，种子 1）"},
                                                  "moves": {"ops": [{"move": "umbrella-roof"}]}})
    check(not e and "move-umbrella-roof" in t, "write_style kind=arch (74A's case)", t[:400])
    call("run_command", command="Box 40,0,0 52,9,0 6.9")
    call("run_command", command="SelLast")
    t, e = call("run_command", command="ArchStyle Style=move-umbrella-roof")
    check("1 building" in t, "ArchStyle Style= a style written with kind=arch builds (74A's leftover)", t[:500])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
