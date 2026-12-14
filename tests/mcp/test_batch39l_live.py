# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39L (docs/commands/batch39_plan.md §39L, rows 1-6; row 7, the guide's example, runs in
test_modeling_logic_live.py): the part structure, live in a test instance of DNURBS of its own (own socket, scratch
settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops the instance above
1.5 GB or when one call takes more than 90 s. The model is this test's own small table (no outside images).

1. plan's structure level checked strictly (no name, an inferred part with no basis, a relation naming no part:
   refused, nothing run); inferred parts are assumptions; a plan without it as before;
2. a run keeps it: get_scene lists it and each object's part; saved and opened again it is still there; a preview
   keeps nothing;
3. a boolean's result and DeleteInput's extrusion carry the part; an object deleted with nothing made from it is said;
4. a leg moved 15 off and a slat of the array deleted: relations declared=true (and check structure) list both, with
   by how much;
5. a plan with only the structure level (four legs -> three) leaves the model as it was and lists what does not match;
6. up to 3 inferred parts become "AI asks" callouts on their objects (ask=true first); the user's reply is read back
   with callouts op=list; ask=false places none.

    python3 tests/mcp/test_batch39l_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39l-")
sock = os.path.join(tempfile.gettempdir(), "dn39l-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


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


# Full: row 2 saves and opens a file (SaveAs asks each time: allowed here as the user would).
inst = evallib.Instance(app, sock, scratch, tier="Full").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def run(line):
    return call("run_command", command=line)


def ctl(req):
    return evallib.ask(sock, req, timeout=10)


def objects():
    t, _ = call("get_scene")
    return {o["id"]: o for o in (json.loads(line) for line in t.splitlines() if line.startswith("{"))}


def part_ids(text, part):
    """The ids listed for a part in an answer's 'part 'x' (n of m): #a #b' line."""
    mm = re.search(r"part '%s' \((\d+) of (\d+)\): ([^\n]*)" % re.escape(part), text)
    return [int(x) for x in re.findall(r"#(\d+)", mm.group(3))] if mm else None


def box(x0, y0, z0, x1, y1, z1):
    return {"tool": "run_command", "command": "Box %g,%g,%g %g,%g,%g %g" % (x0, y0, z0, x1, y1, z0, z1 - z0)}


LEGS = [(-290, -190), (250, -190), (-290, 150), (250, 150)]  # each leg's min corner: 40 x 40, 400 high
STRUCTURE = {
    "level": "structure",
    "kind": "small table",  # card 39X
    "symmetry": {"plane": "none", "basis": "the bar is between the left legs only and the handle is on the right"},
    "strategy": {"approach": "NURBS parts joined", "why": "boards and posts", "steps": ["box the top", "box the legs and feet", "box the bar and the slats"]},
    "what": "a small table: a top on four legs, feet under the legs, a slatted shelf, a bar between the left legs, a handle",
    "parts": [
        {"name": "top", "role": "the surface", "count": 1, "seen": True},
        {"name": "leg", "role": "holds the top up", "count": 4, "seen": True},
        {"name": "foot", "role": "pads under the legs", "count": 4, "inferred": True, "basis": "in shadow in the picture; taken as small pads"},
        {"name": "stretcher", "role": "stiffens the left legs", "inferred": True, "basis": "hidden behind the near leg; taken as one bar"},
        {"name": "slat", "role": "the shelf", "count": 5, "inferred": "only the front edge shows; taken as five slats"},
        {"name": "handle", "role": "a pull on the right", "inferred": True, "basis": "a dark mark only", "ask": True},
    ],
    "relations": [
        {"type": "symmetric", "parts": ["leg"], "plane": "x", "at": 0},
        {"type": "symmetric", "parts": ["leg"], "plane": "y", "at": 0},
        {"type": "on", "part": "top", "on": "leg"},
        {"type": "same_size", "parts": ["leg"]},
        {"type": "aligned", "parts": ["leg"], "by": "bottom"},
        {"type": "array", "part": "slat", "count": 5, "along": "x", "spacing": 100},
        {"type": "attached", "part": "stretcher", "to": "leg"},
    ],
}


def steps():
    leg_calls = [box(x, y, 0, x + 40, y + 40, 400) for x, y in LEGS]
    foot_calls = [box(x, y, -5, x + 40, y + 40, 0) for x, y in LEGS]
    slat_calls = [box(c - 30, -150, 150, c + 30, 150, 160) for c in (-200, -100, 0, 100, 200)]
    return [
        STRUCTURE,
        {"level": "relations", "what": "a table about 1.5 times as wide as deep; the legs at the corners"},
        {"level": "masses", "name": "top", "what": "a slab", "calls": [box(-300, -200, 400, 300, 200, 420)]},
        {"level": "masses", "name": "leg", "what": "four posts", "calls": leg_calls},
        {"level": "masses", "name": "foot", "what": "four pads", "calls": foot_calls},
        {"level": "masses", "name": "stretcher", "what": "a bar between the left legs", "calls": [box(-290, -160, 100, -250, 160, 130)]},
        {"level": "masses", "name": "slat", "what": "five slats", "calls": slat_calls},
        {"level": "details", "name": "handle", "what": "a ring outline on the right, to extrude later",
         "calls": [{"tool": "run_command", "command": "Circle 0,0,0 10"}, {"tool": "select", "ids": ["$handle"]},
                   {"tool": "run_command", "command": "Move 0,0,0 320,0,410"}]},
    ]


try:
    # ---- row 1: checked strictly; assumptions; without it as before
    def bad(change):
        s = json.loads(json.dumps(STRUCTURE))
        change(s)
        return call("plan", mode="dry_run", steps=[s, {"level": "masses", "name": "top", "calls": [box(0, 0, 0, 10, 10, 10)]}])

    t, err = bad(lambda s: s["parts"][0].pop("name"))
    check(err and "part 1 has no name" in t and "Nothing was run" in t and not objects(), "1: a part with no name: refused, nothing run", t[:300])
    t, err = bad(lambda s: s["parts"][3].pop("basis"))
    check(err and "inferred without a basis" in t and not objects(), "1: an inferred part with no basis: refused", t[:300])
    t, err = bad(lambda s: s["relations"].append({"type": "on", "part": "lamp", "on": "top"}))
    check(err and "names part 'lamp'" in t and not objects(), "1: a relation naming a part not listed: refused", t[:300])
    t, err = bad(lambda s: s["relations"].append({"type": "touching", "parts": ["leg"]}))
    check(err and "type is one of symmetric, array, on, attached, inside, aligned, same_size" in t, "1: a relation outside the vocabulary: refused", t[:300])
    t, err = call("plan", mode="dry_run", steps=steps())
    check(not err and "assumptions" in t and "part 'stretcher': inferred" in t and "part 'slat': inferred x5" in t and "hidden behind the near leg" in t,
          "1: the inferred parts are the plan's assumptions", t[:1500])
    check("structure (preview" in t and "part 'leg' (4 of 4)" in t, "1/2: the preview checks the structure on the preview's model", t[:2500])
    t, err = call("plan", mode="dry_run", steps=[{"level": "masses", "name": "top", "calls": [box(0, 0, 0, 10, 10, 10)]}])
    check(not err and "No structure level: a run (mode=run) will be refused" in t and "structure (preview" not in t,
          "1: a preview with no structure level runs, with the 39X hint", t[:800])
    t, _ = call("get_scene")
    check("structure kept" not in t and not objects(), "2: a preview keeps nothing (no structure, no objects)", t[:400])

    # ---- row 2 and 6: the run keeps it; questions
    t, err = call("plan", mode="run", steps=steps())
    print("   run answer head:\n     " + "\n     ".join(t.split("\n\n")[0].splitlines()[:40]))
    check(not err and "structure kept with the model" in t, "2: the run keeps the structure", t[:600])
    objs = objects()
    t, _ = call("get_scene")
    legs, top, slats = part_ids(t, "leg"), part_ids(t, "top"), part_ids(t, "slat")
    handle, stretcher, feet = part_ids(t, "handle"), part_ids(t, "stretcher"), part_ids(t, "foot")
    check("structure kept with the model" in t and legs and len(legs) == 4 and top and len(top) == 1 and slats and len(slats) == 5 and handle and feet,
          "2: get_scene lists the structure and each part's objects", t[-1800:])
    mapped = set(sum([x or [] for x in (legs, top, slats, handle, stretcher, feet)], []))
    check(mapped == set(objs) and "in no part" not in t, "2: every object is a part (%d of %d)" % (len(mapped), len(objs)), t[-1200:])
    check("structure check: 7 relations, all hold" in t, "2: the relations all hold as built", t[-1200:])
    check("- part 'stretcher': inferred" in t, "1: the inferred parts are kept as assumptions", t[-1500:])

    cl = json.loads(call("callouts", op="list")[0])
    asks = [c for c in cl.get("callouts", []) if c.get("kind") == "ask"]
    texts = [c.get("text", "") for c in asks]
    check(len(asks) == 3, "6: 3 questions placed (4 inferred parts: at most 3)", json.dumps(cl)[:800])
    check(texts and texts[0].startswith("Part 'handle'"), "6: the part marked ask=true is asked first", texts)
    check(not any("'stretcher'" in x for x in texts), "6: the 4th inferred part (the smallest: the stretcher) is not asked", texts)
    on = {c.get("text", "").split("'")[1]: (c.get("scope") or {}).get("id") for c in asks}
    by_part = {"handle": handle, "slat": slats, "stretcher": stretcher, "foot": feet}
    where_ok = len(on) == 3 and all(on[p] in (by_part.get(p) or []) for p in on)
    check(where_ok, "6: each question sits on its part's object", json.dumps(asks)[:1200])
    n = asks[0].get("number") if asks else 0
    r = ctl({"cmd": "callouts", "op": "reply", "number": n, "text": "yes, a round pull"})
    cl = json.loads(call("callouts", op="list")[0])
    replied = [c for c in cl.get("callouts", []) if c.get("number") == n]
    check(r.get("ok") and replied and "yes, a round pull" in json.dumps(replied[0]), "6: the user's reply is read with callouts op=list", json.dumps(replied)[:600])

    path = os.path.join(scratch, "l39.3dm")
    t, err = run("SaveAs %s" % path)
    for _ in range(50):  # the question a file command asks (window mcpAsk): allowed as the user would
        if ctl({"cmd": "press", "window": "mcpAsk", "target": "Yes"}).get("ok"):
            break
        time.sleep(0.2)
    for _ in range(50):
        if os.path.exists(path):
            break
        time.sleep(0.2)
    check(os.path.exists(path), "2: saved", t[:300])
    t, err = run("-Open %s" % path)
    check(not err, "2: opened the saved file", t[:300])
    t2, _ = call("get_scene")
    check(len(objects()) == len(objs) and "structure kept with the model" in t2 and part_ids(t2, "leg") and len(part_ids(t2, "leg")) == 4,
          "2: opened again, the structure and the parts are there", t2[-1500:])
    legs, slats, stretcher, handle = part_ids(t2, "leg"), part_ids(t2, "slat"), part_ids(t2, "stretcher"), part_ids(t2, "handle")

    # ---- row 4: a leg 15 off, a slat missing
    call("select", ids=[legs[0]])
    t, err = run("Move 0,0,0 -15,0,0")
    check(not err and "structure check:" in t and "do not hold" in t, "4: the move's answer has the structure check's line", t[:900])
    gone = slats[2]
    call("select", ids=[gone])
    t, err = run("Delete")
    check("was removed by Delete" in t and "part 'slat'" in t, "3: a slat deleted with nothing made from it is said", t[:900])
    t, err = call("relations", declared=True)
    print("   relations declared=true:\n     " + t.replace("\n", "\n     ")[:2500])
    sym = re.search(r"does not hold: symmetric 'leg' across x at 0: off by ([0-9.]+)", t)
    arr = re.search(r"does not hold: array of 'slat', 5 along x every 100: 4 of 5 \(1 missing: 1 missing between #(\d+) and #(\d+)\)", t)
    check(not err and sym and abs(float(sym.group(1)) - 15) < 0.5 and "#%d" % legs[0] in t.split("across x at 0")[1].split("\n")[0],
          "4: symmetric legs: off by %s, the moved leg named" % (sym.group(1) if sym else "?"), t[:1500])
    check(arr and {int(arr.group(1)), int(arr.group(2))} == {slats[1], slats[3]}, "4: the array: 4 of 5, the gap between its neighbours", t[:1500])
    check("count: part 'slat': 4 objects" in t, "4: the slat count off", t[:1500])
    t, err = call("check", checks=["structure"])
    check(not err and t.startswith("structure: fail") and "off by" in t, "4: check checks=[structure] fails with the numbers", t[:800])

    # ---- row 5: only the structure: four legs -> three
    before = {i: o.get("stamp", "") + json.dumps(o.get("min")) + json.dumps(o.get("max")) for i, o in objects().items()}
    three = json.loads(json.dumps(STRUCTURE))
    three["parts"][1]["count"] = 3
    three["relations"] = [r for r in three["relations"] if not (r["type"] == "symmetric" and r["plane"] == "y")]
    t, err = call("plan", mode="run", ask=False, steps=[three])
    after = {i: o.get("stamp", "") + json.dumps(o.get("min")) + json.dumps(o.get("max")) for i, o in objects().items()}
    print("   structure only:\n     " + t.replace("\n", "\n     ")[:2500])
    check(not err and "the model was not touched" in t and before == after, "5: only the structure changed; the model as it was", t[:600])
    check("part 'leg': count 4 -> 3" in t and "relation dropped: symmetric 'leg' across y" in t, "5: the answer lists what changed", t[:1500])
    check("count: part 'leg': 4 objects" in t and "for a count of 3" in t, "5: and the objects that no longer match (4 legs for 3)", t[:2000])
    cl = json.loads(call("callouts", op="list")[0])
    check(len([c for c in cl.get("callouts", []) if c.get("kind") == "ask"]) == 3 and "none placed (ask=false)" in t,
          "6: ask=false places no question", t[-400:])
    t, _ = call("get_scene")
    check("part 'leg' x3" in t, "5: get_scene lists the new structure", t[-1500:])

    # ---- row 3: through a boolean and DeleteInput
    call("select", ids=[stretcher[0], legs[2]])
    t, err = run("BooleanUnion")
    t2, _ = call("get_scene")
    new_legs = part_ids(t2, "leg")
    new_str = part_ids(t2, "stretcher")
    check(not err and new_str and new_legs and new_str[0] in new_legs and new_str[0] not in (stretcher[0], legs[2]),
          "3: the boolean's result is both the stretcher and a leg (#%s)" % (new_str[0] if new_str else "?"), t2[-1500:])
    call("select", ids=handle)
    t, err = run("ExtrudeCrv DeleteInput=Yes Solid=Yes 30")
    t2, _ = call("get_scene")
    nh = part_ids(t2, "handle")
    check(not err and nh and len(nh) == 1 and nh[0] != handle[0] and objects().get(nh[0], {}).get("kind", "").lower().find("curve") < 0,
          "3: DeleteInput's extrusion carries the handle's part (#%s -> #%s)" % (handle[0], nh[0] if nh else "?"), t[:600] + "\n" + t2[-800:])
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
