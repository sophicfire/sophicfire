# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 74D (docs/commands/batch74_design_moves_library.md "74D"): the AI design flow through MCP, live in a test
instance of its own (socket /tmp/sf74d.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

intent op=design on a vague brief (read, assumed, style, moves with why, values sized to the mass, every move's checks
on the final building, the options), one undo step; dry_run leaves the model as it was; moves= by id; a needs_op move
and an unknown argument refused with nothing done; describe_tool intent lists the op; get_guide topic=design_moves and
every example of it run call by call from an empty model, making what it says.

    python3 tests/mcp/test_design_flow_74d_live.py [build/Sophicfire.app/Contents/MacOS/Sophicfire] [scratch folder]
"""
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn74d-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf74d.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2000].replace("\n", "\n     ")), flush=True)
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


def clear():
    call("send_input", key="Escape")
    call("run_command", command="Show")
    if objects():
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
    call("send_input", key="Escape")


def mapped(v, made):
    if isinstance(v, str) and re.fullmatch(r"#\d+", v):
        n = int(v[1:])
        return made[n - 1] if 0 < n <= len(made) else v
    if isinstance(v, list):
        return [mapped(x, made) for x in v]
    if isinstance(v, dict):
        return {k: mapped(x, made) for k, x in v.items()}
    return v


def run_example(e):
    """One guide example, call by call as a client makes them; (error, objects made)."""
    clear()
    made, known = [], {o["id"] for o in objects()}
    for i, c in enumerate(e["calls"]):
        if "tool" in c:
            tool, args = c["tool"], mapped(c.get("arguments", {}), made)
        elif "run_command" in c:
            tool, args = "run_command", {"command": c["run_command"]}
        else:
            return "call %d: not run here" % (i + 1), 0
        dog.call_started = time.time()
        try:
            r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
        finally:
            dog.call_started = None
        res = r.get("result", {})
        text = "\n".join(x.get("text", "") for x in res.get("content", []) if x.get("type") == "text")
        if res.get("isError") or text.startswith("error:"):
            return "call %d %s: %s" % (i + 1, tool, text[:1500]), 0
        now = {o["id"] for o in objects()}
        made += sorted(now - known)
        known = now
    kinds = {}
    for o in objects():
        kinds[o.get("kind", "?")] = kinds.get(o.get("kind", "?"), 0) + 1
    print("     made: %s" % json.dumps(kinds), flush=True)
    return "", len(objects())


try:
    call("run_command", command="Units Scale=No Millimeters")
    t, e = call("describe_tool", name="intent", full=True)
    check(not e and '"op": "design"' in t and "A vague brief" in t, "describe_tool intent lists op=design", t[:300])

    clear()
    t, e = call("intent", op="design", say="a bus stop in a small town")
    check(not e and "done as one undo step" in t, "intent op=design: done as one undo step", t)
    check("Read: a bus shelter" in t and "heard: bus stop -> typology pavilion" in t and "assumed (say it to change it)" in t,
          "intent op=design: the brief read, what was heard and assumed said", t[:1500])
    check("1. coffered-landmark-canopy [partial, roof] - why: " in t and "not made yet: coffered_canopy" in t, "the canopy first, partial: what is missing said", t[:2000])
    picks = re.findall(r"^  \d\. \S+ \[\w+, (\w+)\]", t, re.M)  # card 74J: one move a slot (a second roof is passed over when one ranks)
    check(len(picks) == len(set(picks)) and ("deep-floating-eaves: a second roof move" in t or picks.count("roof") == 1), "never two roof moves", t[:3000])
    check("(fit: 0.45-0.65 x short 2.4 m)" in t, "the canopy's overhang sized to the shelter", t)
    check("Signature checks on the final building:" in t and "Checks of coffered-landmark-canopy, applied before" in t and "FAIL" not in t,
          "every move's checks on the final building, all pass", t)
    check("Options to offer" in t and re.search(r"^  B: moves=\[", t, re.M), "options offered as move sets", t[-1200:])
    n = len(objects())
    check(n > 3, "the shelter built (%d objects)" % n)
    call("undo")
    check(len(objects()) == 0, "one undo takes the whole design back", len(objects()))

    t, e = call("intent", op="design", say="河边的小民宿", dry_run=True)
    check(not e and "dry run" in t and len(objects()) == 0, "dry_run: worked on a copy, the model as it was", t[:400])

    t, e = call("intent", op="design", say="70 年代板楼改造", moves=["resident-awnings", "stepped-terraces"], seed=2)
    check(not e and "1. resident-awnings [ready, skin] - why: given" in t and "awning_variety" in t and "terraces = " in t,
          "moves= by id, seed=2: both run, both checked", t[:3000])
    clear()
    t, e = call("intent", op="design", say="a guesthouse", moves=["rooms-stepping-down-slope"])
    check(e and "needs_op" in t and "Nothing was done" in t and len(objects()) == 0, "a needs_op move refused with its workaround, nothing done", t[:600])
    t, e = call("intent", op="design", say="a guesthouse", colour="red")
    check(e and "colour" in t and "Nothing was done" in t, "an unknown argument refused", t[:300])
    before = len(objects())
    t, e = call("intent", op="design", say="a guesthouse", size=[20000, 10000], height=9000, at=[50000, 0], count=1)
    check(not e and "Read: a small house (a guesthouse), 3 storeys, 20 x 10 m, 9 m high" in t and 'run_command "Box 50000,0,0 70000,10000,0 9000"' in t,
          "size= height= at= in model units (millimetres), count=1", t[:1500])
    call("undo")

    t, e = call("get_guide", topic="design_moves")
    check(not e and "6) Offer 2-3 options" in t and "intent op=design" in t, "get_guide topic=design_moves", t[:300])
    guide = json.load(open(os.path.join(HERE, "..", "..", "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    topic = next(x for x in guide["topics"] if x["name"] == "design_moves")
    for ex in topic["examples"]:
        err, count = run_example(ex)
        want = sum(int(k) for k in re.findall(r"(\d+) ", ex["makes"]))
        check(not err and count == want, "guide example '%s': made %d objects, says %d" % (ex["what"][:60], count, want), err)
    # the last example's two schemes: each building in its own option (the one worked in), so switching shows one at a time
    t, e = call("design_options", op="list")
    counts = [int(x) for x in re.findall(r"^  [AB].*?: (\d+) objects", t, re.M)]
    check(not e and len(counts) == 2 and min(counts) > 5, "design options A and B each hold a building", t[:800])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
