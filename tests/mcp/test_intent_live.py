# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 33A (docs/commands/ai_native_intents.md): the intent tool against a DNURBS test instance of its own (its own
socket, scratch settings and a scratch Claude Desktop config: the user's DNURBS and config are never touched).

Runs every op's example from describe_tool intent on a fresh 40 x 30 x 10 box, the card's acceptance rows 1-5 (a hole
through the top, a counterbored one that list_features reads back, a hole's rim filleted through feature=, a box cut in
half keeping the top, a dry run that leaves the model as it was), one undo taking an intent back, a failing step taking
everything back, unknown arguments, an intent inside a plan, and find_commands naming the intent.

    python3 tests/mcp/test_intent_live.py [path/to/DNURBS]
"""
import json
import os
import re
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dnurbs-intent-")
sock = os.path.join(scratch, "control.sock")
inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
mcp = evallib.Mcp(app, sock, scratch)
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
    failed += 0 if ok else 1


def call(tool, args=None):
    return mcp.call(tool, args or {})


def scene():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def obj(i):
    return evallib.ask(sock, {"cmd": "object", "ids": [i]}).get("objects", [{}])[0]


def fresh_box():
    """Clears the model and makes the examples' box: Box 0,0,0 40,30,0 10. Its id."""
    ids = [o["id"] for o in scene()]
    if ids:
        call("select", {"ids": ids, "mode": "set"})
        call("run_command", {"command": "Delete"})
    text, err = call("run_command", {"command": "Box 0,0,0 40,30,0 10"})
    m = re.search(r"new: id (\d+)", text) or re.search(r"id (\d+)", text)
    return int(m.group(1))


def top_face(i):
    data = evallib.ask(sock, {"cmd": "faces", "id": i})
    for f in data.get("faces", []):
        n = f.get("normal")
        if n and n[2] > 0.99 and abs(f.get("point", [0, 0, 0])[2] - obj(i)["box"]["max"][2]) < 1e-6:
            return f["index"]
    return None


def features(text):
    """list_features' rows (one JSON object a line)."""
    return [json.loads(l) for l in text.splitlines() if l.startswith("{")]


def swap_ids(value, box_id):
    """An example's ids (1, the box made first) as the box made here."""
    if isinstance(value, dict):
        return {k: (box_id if k == "id" and v == 1 else swap_ids(v, box_id)) for k, v in value.items()}
    if isinstance(value, list):
        return [swap_ids(v, box_id) for v in value]
    return value


try:
    # ---- describe_tool intent: every op with its arguments and an example; each example runs.
    text, err = call("describe_tool", {"name": "intent", "full": True})
    d = json.loads(text) if not err else {}
    ops = d.get("ops", [])
    check(len(ops) >= 7 and all(o.get("arguments") and o.get("example", {}).get("arguments", {}).get("op") == o["op"] for o in ops),
          "describe_tool intent lists %d ops, each with arguments and an example" % len(ops))
    # The part-feature ops (33A) run here on a box; the placement ops' examples (33B) need their own scene and are run
    # by tests/mcp/test_intent_place.py.
    for o in [o for o in ops if o["op"] in ("hole", "fillet", "chamfer", "boss", "pocket", "shell", "cut_plane")]:
        box = fresh_box()
        top = top_face(box)
        args = swap_ids(o["example"]["arguments"], box)
        text, err = call("intent", args)
        objs = scene()
        check(not err and "done as one undo step" in text and all(obj(x["id"]).get("closed") for x in objs),
              "example of op=%s runs (top face %s): %s" % (o["op"], top, o["example"]["what_it_does"][:60]), text)
    check(top == 1, "the examples' face 1 is the top of 'Box 0,0,0 40,30,0 10'", "top is %s" % top)

    # ---- row 1: a D6 hole through the middle of the top; the answer lists the calls; one undo takes it back.
    box = fresh_box()
    top = top_face(box)
    v0 = obj(box)["volume"]
    text, err = call("intent", {"op": "hole", "on": {"id": box, "face": top}, "diameter": 6, "through": True})
    v1 = obj(box).get("volume", 0)
    check(not err and "RoundHole Diameter=6 Depth=Through" in text and "changed: id %d" % box in text
          and abs(v1 - (v0 - 3.14159265 * 9 * 10)) < 0.5, "row 1: D6 through hole; the answer lists RoundHole and the changed solid", text)
    feats, _ = call("list_features", {"id": box})
    holes = [r for r in features(feats) if r.get("type") == "hole"]
    check(len(holes) == 1 and holes[0]["diameter"] == 6 and holes[0]["through"] and holes[0]["start"] == [20, 15, 10],
          "row 1: list_features: a D6 through hole at the middle of the top", feats)
    text, err = call("undo")
    check(abs(obj(box)["volume"] - v0) < 1e-6, "row 1: one undo takes the whole intent back", text)

    # ---- row 2: counterbored; list_features reads the counterbore back.
    text, err = call("intent", {"op": "hole", "on": {"id": box, "face": top}, "diameter": 6, "through": True,
                                "counterbore": {"diameter": 11, "depth": 5}})
    feats, _ = call("list_features", {"id": box})
    cb = next((r.get("counterbore", {}) for r in features(feats) if r.get("type") == "hole"), {})
    check(not err and abs(cb.get("diameter", 0) - 11) < 1e-3 and abs(cb.get("depth", 0) - 5) < 1e-3,
          "row 2: counterbored hole; list_features says counterbore D11 x 5", text + "\n" + feats)

    # ---- row 3: the hole's rim filleted through feature=.
    hole = next((r["index"] for r in features(feats) if r.get("type") == "hole"), None)
    v2 = obj(box)["volume"]
    text, err = call("intent", {"op": "fillet", "id": box, "feature": hole, "radius": 1})
    feats2, _ = call("list_features", {"id": box})
    check(not err and "FilletEdge Radius=1" in text and obj(box)["closed"] and obj(box)["volume"] < v2 - 0.5
          and any(r.get("type") == "fillet" and r.get("radius") == 1 for r in features(feats2)), "row 3: the hole's rim (feature %s) rounded R1" % hole, text + "\n" + feats2)

    # ---- row 4: cut in half at z 5, keep the top: one closed solid from z 5 to 10.
    box = fresh_box()
    text, err = call("intent", {"op": "cut_plane", "id": box, "plane": {"origin": [0, 0, 5], "normal": [0, 0, 1]}, "keep": "above"})
    objs = scene()
    o = obj(objs[0]["id"]) if len(objs) == 1 else {}
    check(not err and len(objs) == 1 and o.get("closed") and abs(o["box"]["min"][2] - 5) < 1e-6 and abs(o["box"]["max"][2] - 10) < 1e-6
          and abs(o.get("volume", 0) - 6000) < 0.5 and "BooleanSplit" in text, "row 4: cut_plane keep=above: the top half, closed", text)

    # ---- row 5: a dry run says what it would do and leaves the model (and the undo history) as it was.
    box = fresh_box()
    top = top_face(box)
    before = evallib.ask(sock, {"cmd": "scene", "stamps": True})["objects"]
    undo_before = evallib.ask(sock, {"cmd": "state"}).get("undo")
    text, err = call("intent", {"op": "boss", "on": {"id": box, "face": top}, "diameter": 12, "height": 6, "dry_run": True})
    after = evallib.ask(sock, {"cmd": "scene", "stamps": True})["objects"]
    check(not err and text.startswith("dry run:") and "new: id" in text and "Cylinder 3Point" in text and before == after
          and evallib.ask(sock, {"cmd": "state"}).get("undo") == undo_before, "row 5: dry_run answers what it would make; the model is as it was", text)

    # ---- a failing call takes everything back. Card 37E: a fillet far too big is refused before any call now (below), so
    # the case that fails mid-way is a sphere shelled open at its only face: Shell takes the face, then cannot open it.
    v0 = obj(box)["volume"]
    text, err = call("intent", {"op": "fillet", "id": box, "face": top, "radius": 40})
    check(err and "does not fit" in text and "Nothing was done" in text and abs(obj(box)["volume"] - v0) < 1e-6 and len(scene()) == 1,
          "a fillet far too big is refused before any call", text)
    stext, _ = call("run_command", {"command": "Sphere 100,0,0 10"})
    sphere = int(re.search(r"new: id (\d+)", stext).group(1))
    vs = obj(sphere)["volume"]
    text, err = call("intent", {"op": "shell", "id": sphere, "open_faces": [0], "thickness": 1})
    check(err and "failed at call" in text and "taken back" in text and abs(obj(sphere)["volume"] - vs) < 1e-6 and len(scene()) == 2,
          "a failing call: the intent is taken back whole", text)
    call("select", {"ids": [sphere], "mode": "set"})
    call("run_command", {"command": "Delete"})

    # ---- unknown arguments and ops.
    text, err = call("intent", {"op": "fillet", "id": box, "radius": 1, "diameter": 3})
    check(err and "does not take diameter" in text and "edges" in text, "an argument of another op is refused, naming the op's own", text)
    text, err = call("intent", {"op": "drill"})
    check(err and "no op 'drill'" in text, "an unknown op is refused", text)
    text, err = call("intent", {"op": "hole", "on": {"id": box, "face": top}, "diameter": 6, "colour": "red"})
    check(err and "colour" in text, "an argument no op takes is refused", text)

    # ---- in a plan: the box and its hole as one plan.
    ids = [o["id"] for o in scene()]
    call("select", {"ids": ids, "mode": "set"})
    call("run_command", {"command": "Delete"})
    text, err = call("plan", {"mode": "run", "calls": [
        {"tool": "run_command", "command": "Box 0,0,0 40,30,0 10"},
        {"tool": "intent", "op": "hole", "on": {"id": "$1", "face": top}, "diameter": 5, "through": True,
         "expect": {"changed": 1, "closed": True}}]})
    objs = scene()
    check(not err and "plan done" in text and len(objs) == 1 and abs(obj(objs[0]["id"])["volume"] - (12000 - 3.14159265 * 6.25 * 10)) < 0.5,
          "an intent inside a plan, one undo step with it", text)

    # ---- find_commands names the intent.
    text, err = call("find_commands", {"query": "drill a hole"})
    check(not err and "intent op=hole" in text and "RoundHole" in text, "find_commands 'drill a hole' names intent op=hole", text[:400])
    text, err = call("find_commands", {"query": "cut in half"})
    check(not err and "intent op=cut_plane" in text, "find_commands 'cut in half' names intent op=cut_plane", text[:400])
finally:
    mcp.close()
    inst.stop()

print("%s: %d failed" % ("FAIL" if failed else "ok", failed))
sys.exit(1 if failed else 0)
