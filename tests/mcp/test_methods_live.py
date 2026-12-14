# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Cards 35L-B and 35L-C (docs/commands/ai_modeling_logic.md) through MCP, in a test instance of DNURBS of its own (own
socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops the
instance above 1.5 GB or when one call takes more than 90 s.

35L-C: every methods topic's example (get_guide) run call by call as an AI client makes them, then its ★ value changed
once: the change must go through and leave every object valid. 35L-B: an inside-out solid reported by check valid; a
fillet the faces cannot take refused with a value that fits; a SubD cage's genus and openings in get_object; intent
bridge of unequal openings refused; list_edges' find_again finding the same edge again with where=.

    python3 tests/mcp/test_methods_live.py [build/Sophicfire.app/Contents/MacOS/Sophicfire]
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn35l-")
sock = os.path.join(tempfile.gettempdir(), "dn35l-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
METHODS = ["decomposing", "forming", "editability", "surfacing", "cages", "hard_surface", "repetition"]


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


def call(tool, args=None):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args or {}}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def scene():
    return {o["id"]: o for o in evallib.ask(sock, {"cmd": "scene", "stamps": True}).get("objects", [])}


def details(i):
    return evallib.ask(sock, {"cmd": "object", "ids": [i]}).get("objects", [{}])[0]


def clear():
    ids = list(scene())
    if ids:
        call("select", {"ids": ids, "mode": "set"})
        call("run_command", {"command": "Delete"})


def play(calls, made, nodes_made, where):
    """Plays an example's calls as the MCP tools; `made` the objects in the order they appeared, `nodes_made` the nodes."""
    for k, c in enumerate(calls):
        (tool, a), = c.items()
        before = set(scene())
        at = "%s call %d (%s)" % (where, k + 1, tool)
        if tool == "run_command":
            text, err = call("run_command", {"command": a})
        elif tool == "select":
            if a == "all":
                text, err = call("select", {"ids": list(scene()), "mode": "set"})
            elif a == "none":
                text, err = call("select", {"mode": "none"})
            else:
                text, err = call("select", {"ids": [made[n - 1] for n in a], "mode": "set"})
        elif tool == "send_input":
            b = dict(a)
            if "object" in b:
                b["object"] = dict(b["object"], id=made[b["object"]["id"] - 1])
            if "part" in b:
                b["part"] = dict(b["part"], id=made[b["part"]["id"] - 1])
            text, err = call("send_input", b)
        elif tool == "select_parts":
            b = dict(a, id=made[a["id"] - 1])
            text, err = call("select_parts", b)
        elif tool == "set_history_value":
            text, err = call("set_history_value", dict(a, id=made[a["id"] - 1]))
        elif tool == "nodes":
            b = dict(a)
            for key in ("id", "from", "to"):
                if key in b:
                    b[key] = nodes_made[b[key] - 1]
            if "ids" in b:
                b["ids"] = [nodes_made[n - 1] for n in b["ids"]]
            if b.get("replace") == "true":
                b["replace"] = True
            text, err = call("nodes", b)
            if b.get("op") == "add":
                mm = re.search(r"\bid[\":= ]+(\d+)", text)
                if mm:
                    nodes_made.append(int(mm.group(1)))
        else:
            return "%s: not played here" % at
        if err:
            return "%s: %s" % (at, text[:600])
        for i in sorted(set(scene()) - before):
            made.append(i)
    return ""


try:
    t, err = call("get_guide", {})
    check(not err and all(("- %s: " % n) in t for n in ["methods"] + METHODS), "get_guide lists the methods topics", t[:400])
    t, err = call("get_guide", {"topic": "methods"})
    check(not err and "hard_surface" in t and "★" in t, "get_guide methods: the index", t[:300])

    guide = json.load(open(os.path.join(REPO, "data", "mcp", "modeling_guide.json")))
    topics = {x["name"]: x for x in guide["topics"]}
    for name in METHODS:
        t, err = call("get_guide", {"topic": name})
        check(not err and "★ Change it later" in t, "get_guide %s shows its ★ change" % name, t[:300])
        for ex in topics[name].get("examples", []):
            clear()
            made, nodes_made = [], []
            why = play(ex["calls"], made, nodes_made, name)
            check(not why, "%s: the example runs (%s)" % (name, ex["what"][:70]), why)
            if why:
                continue
            before = scene()
            why = play(ex["change"]["calls"], made, nodes_made, name + " ★")
            after = scene()
            moved = set(before) != set(after) or any(before[i].get("stamp") != after[i].get("stamp") for i in after if i in before)
            check(not why and moved, "%s: ★ changed once (%s)" % (name, ex["change"]["star"][:60]), why or "nothing changed")
            bad = [i for i in after if details(i).get("valid") is False]
            check(not bad, "%s: every object valid after the change" % name, str(bad))
            if "size" in ex["change"]:
                lo = [min(o["min"][k] for o in after.values()) for k in range(3)]
                hi = [max(o["max"][k] for o in after.values()) for k in range(3)]
                size = [hi[k] - lo[k] for k in range(3)]
                check(all(abs(size[k] - ex["change"]["size"][k]) < 0.05 for k in range(3)), "%s: the size after the change" % name, str(size))

    # ---- 35L-B through MCP
    clear()
    text, err = call("run_command", {"command": "Box 0,0,0 40,20,0 6"})
    box = max(scene())
    flip, _ = call("run_command", {"command": "Circle 0,0,0 5"})
    circle = max(scene())
    call("select", {"ids": [circle], "mode": "set"})
    t, err = call("run_command", {"command": "ExtrudeCrv Solid=Yes 10"})
    check(not err and "Volume +" in t and "(normals out)" in t, "row 2: a solid-making command says the volume's sign", t[:400])
    # An inside-out closed mesh (Flip turns a mesh's faces round): check valid reports it and leaves it.
    call("run_command", {"command": "MeshBox 0,0,0 10,10,0 10"})
    mesh = max(scene())
    call("select", {"ids": [mesh], "mode": "set"})
    call("run_command", {"command": "Flip"})
    t, err = call("check", {"ids": [mesh], "checks": ["valid"]})
    check("INWARD" in t and '"pass":false' in t.replace(" ", ""), "row 2: check valid reports the inside-out mesh", t[:500])
    t2, _ = call("check", {"ids": [mesh], "checks": ["valid"]})
    check("INWARD" in t2, "row 2: ... and leaves it as it is (only reports)", t2[:300])
    clear()
    call("run_command", {"command": "Box 0,0,0 40,20,0 6"})
    box = max(scene())
    t, err = call("intent", {"op": "fillet", "id": box, "face": 0, "radius": 30})
    check(err and "does not fit" in t and "less than" in t, "intent fillet: a radius the faces cannot take is refused with one that fits", t[:500])
    t, err = call("intent", {"op": "shell", "id": box, "thickness": 3.5})
    check(err and "less than 3" in t, "intent shell: a wall thicker than half the plate refused", t[:400])

    clear()
    call("run_command", {"command": "SubDTorus AroundFaces=8 VerticalFaces=4 0,0,0 10 2"})
    tor = max(scene())
    t, err = call("get_object", {"id": tor})
    check('"genus": 1' in t.replace('"genus":1', '"genus": 1') or "g 1 (one hole through)" in t, "row 3: get_object gives the torus's genus 1", t[:800])
    clear()
    call("run_command", {"command": "SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 20,20,0 20"})
    sd = max(scene())
    t, err = call("intent", {"op": "bridge", "id": sd, "from": {"normal": [1, 0, 0], "angle": 10, "box": {"min": [19, -1, 9], "max": [21, 21, 21]}},
                             "to": {"normal": [-1, 0, 0], "angle": 10, "box": {"min": [-1, 9, 9], "max": [1, 21, 21]}}})
    check(err and "6 and 4 points" in t and "Nothing was done" in t, "row 3: intent bridge refuses unequal openings and says what to take out", t[:600])

    clear()
    call("run_command", {"command": "Box 0,0,0 60,40,0 20"})
    call("run_command", {"command": "Cylinder 20,20,20 8 10"})
    call("select", {"ids": list(scene()), "mode": "set"})
    call("run_command", {"command": "BooleanUnion"})
    part = max(scene())
    t, err = call("list_edges", {"id": part})
    rims = [json.loads(l) for l in t.splitlines() if l.startswith("{") and '"circle"' in l and '"z":30' in l.replace(" ", "")]
    check(rims and rims[0].get("find_again", {}).get("says", "").startswith("circular edge, radius 8"), "row 5: list_edges gives find_again in words", t[:800])
    if rims:
        where = rims[0]["find_again"]["where"]
        call("run_command", {"command": "Cylinder 50,10,-1 3 30"})
        cutter = max(scene())
        call("select", {"ids": [part], "mode": "set"})
        call("run_command", {"command": "BooleanDifference"})
        call("select", {"ids": [cutter], "mode": "set"})
        call("send_input", {"key": "Enter"})
        part = max(scene())  # the Boolean's result
        t, err = call("list_edges", {"id": part, "where": where})
        rows = [json.loads(l) for l in t.splitlines() if l.startswith("{")]
        check(not err and len(rows) == 1 and abs(rows[0].get("radius", 0) - 8) < 1e-6, "row 5: where= finds the rim again after an edit", t[:600])
        t, err = call("select_parts", {"id": part, "kind": "edges", "where": where})
        check(not err and "1 edge" in t, "row 5: select_parts where= picks it on a polysurface", t[:300])
finally:
    dog.stop_flag = True
    try:
        m.close()
    finally:
        inst.stop()
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
print("FAILED %d" % failed if failed else "all passed")
sys.exit(1 if failed else 0)
