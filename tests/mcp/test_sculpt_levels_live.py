# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card SCULPT-AI-F (docs/commands/sculpt_ai.md, section 8), live, in headless test instances of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):

- sculpt op=levels reads a mesh's subdivision levels and layers (none yet; after SculptLevels Add; what was sculpted
  since and where it will be kept), op=layers gives the same answer;
- a stroke on the fine level, a big Move on level 0, back up: the fine stroke is still there on the moved mass;
- a layer: strokes kept in it, its strength at 0.5 and 0 moves the form by half and half again, undo takes a step back;
- saved, and opened in a second instance: the levels and layers are there and still work;
- what is refused says why (a level that is not there, not a mesh);
- the guides: describe_command SculptLevels / SculptLayer, get_guide topic=sculpt, describe_tool sculpt.

    python3 tests/mcp/test_sculpt_levels_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import os
import re
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnsculptlevels-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dnsl-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
sock2 = os.path.join(sockdir, "t.sock")
model = os.path.join(scratch, "levels.3dm")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2000].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def most(text):
    """The largest move a levels or layers command reports ("most 0.123 at ...")."""
    m = re.search(r"points: most ([-0-9.e+]+) at", text)
    return float(m.group(1)) if m else None


def report_of(text):
    for line in text.splitlines():
        if line.startswith("report: "):
            return json.loads(line[len("report: "):])
    return None


def levels(call, i, op="levels"):
    t, err = call("sculpt", {"op": op, "id": i})
    try:
        return json.loads(t), err, t
    except ValueError:
        return {}, err, t


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
inst2 = None
mcp = None
mcp2 = None
try:
    mcp = evallib.Mcp(app, sock, scratch)
    call = mcp.call

    def run(line):
        return call("run_command", {"command": line})

    t, err = run("MeshSphere VerticalFaces=10 AroundFaces=16 0,0,0 10")
    check(not err, "a ball of 160 faces", t[:300])
    call("select", {"ids": [1]})

    st, err, t = levels(call, 1)
    check(not err and st.get("has") is False and "SculptLevels Add" in st.get("note", ""), "op=levels on a plain mesh: none yet, and how to begin", t[:400])

    t, err = run("SculptLevels Add")
    check(not err and "SculptLevels add: object 1:" in t and "faces (was " in t and "volume" in t and "levels (" in t, "SculptLevels Add answers points, faces, volume and the levels", t[:600])
    t, err = run("SculptLevels Add")
    st, err, t2 = levels(call, 1)
    check(not err and st.get("has") and st.get("current_level") == 2 and len(st.get("levels", [])) == 3 and st["levels"][2].get("shown") is True
          and st["levels"][0]["faces"] == 160 and st["levels"][2]["faces"] > 4 * st["levels"][0]["faces"] and st.get("layers") == [] and "sculpted_since" not in st,
          "op=levels: three levels, level 2 shown, no layers, nothing waiting", t2[:600])
    st2, err, t3 = levels(call, 1, "layers")
    check({k: v for k, v in st2.items() if k != "revision"} == {k: v for k, v in st.items() if k != "revision"}, "op=layers gives the same answer", t3[:300])

    # A twin made the same way, without the fine stroke: what differs at the end is the stroke alone.
    run("SelNone")
    run("MeshSphere VerticalFaces=10 AroundFaces=16 0,0,0 10")
    ids = [json.loads(line)["id"] for line in call("get_scene", {})[0].splitlines() if line.startswith('{"id"')]
    twin = [i for i in ids if i != 1][0]
    run("SculptLevels Add Id=%d" % twin)
    run("SculptLevels Add Id=%d" % twin)

    # A small stroke on the fine level.
    t, err = call("sculpt", {"id": 1, "brush": "Clay", "radius": 2, "depth": 0.4, "points": [[0, 0, 10]]})
    stroke = report_of(t) or {}
    peak = stroke.get("normal", {}).get("max_out")
    check(not err and peak and peak > 0.2, "a Clay stroke on level 2 (out by %s at most)" % peak, t[:400])
    st, err, t2 = levels(call, 1)
    since = st.get("sculpted_since", {})
    check(since.get("points", 0) > 0 and since.get("will_be_kept_in") == "level 2" and 0.1 < since.get("largest_move", 0) < 1,
          "op=levels: the stroke is waiting, to be kept in level 2 (%s points, largest %s)" % (since.get("points"), since.get("largest_move")), t2[:600])

    # Down to the coarse level, the top pulled up, back to the fine one: on both.
    t, err = run("SculptLevels Level=0 Id=1")
    check(not err and "kept in level 2" in t and "160 faces" in t, "Level=0: the stroke is kept in level 2, the coarse mesh is shown", t[:600])
    run("SculptLevels Level=0 Id=%d" % twin)
    for i in (1, twin):
        t, err = call("sculpt", {"id": i, "brush": "Move", "radius": 8, "by": [0, 0, 4], "points": [[0, 0, 9]]})
        check(not err and "points moved" in t, "a big Move on level 0 of object %d" % i, t[:400])
    t, err = run("SculptLevels Level=2 Id=1")
    check(not err and "kept in level 0" in t, "Level=2: the Move is kept in level 0", t[:600])
    run("SculptLevels Level=2 Id=%d" % twin)
    st, err, t2 = levels(call, 1)
    check(st.get("current_level") == 2 and "sculpted_since" not in st and "problem" not in st, "op=levels after it: level 2, nothing waiting, no problem", t2[:500])
    t, err = call("sculpt", {"op": "evaluate", "id": 1, "against": twin})
    ev = report_of(t) or {}
    places = ev.get("places", [])
    top = places[0] if places else {}
    check(not err and peak and abs(ev.get("normal", {}).get("max_out", 0) - peak) < 0.15 * peak and ev.get("places_in_all") == 1 and top.get("direction") == "out"
          and top.get("centre", [0, 0, 0])[2] > 11.5 and abs(top["centre"][0]) < 1 and abs(top["centre"][1]) < 1,
          "after the coarse Move the fine stroke stands on the raised top: against the twin one place, out by %s (the stroke: %s), at z %s"
          % (ev.get("normal", {}).get("max_out"), peak, top.get("centre", [0, 0, 0])[2]), t[:1200])
    call("select", {"ids": [twin]})
    run("Delete")
    call("select", {"ids": [1]})

    # A layer.
    t, err = run("SculptLayer New Name=brow")
    check(not err and "layer brow made on level 2" in t and "no point moved" in t, "SculptLayer New Name=brow", t[:500])
    t, err = call("sculpt", {"id": 1, "brush": "Clay", "radius": 2.5, "depth": 0.5, "points": [[8, 0, 0], [7.5, 3, 0]]})
    check(not err and "points moved" in t, "a stroke for the layer", t[:400])
    st, err, t2 = levels(call, 1)
    check(st.get("sculpted_since", {}).get("will_be_kept_in") == "layer brow", "op=levels: the stroke will be kept in layer brow", t2[:500])
    t, err = run("SculptLayer Strength=0.5 Name=brow")
    half = most(t)
    check(not err and "kept in layer brow" in t and half is not None and half > 0.05, "Strength=0.5: the form moves (most %s)" % half, t[:600])
    st, err, t2 = levels(call, 1)
    lay = (st.get("layers") or [{}])[0]
    check(lay.get("name") == "brow" and lay.get("strength") == 0.5 and lay.get("on") is True and lay.get("current") is True and lay.get("level") == 2
          and lay.get("points_moved", 0) > 0 and abs(lay.get("largest_move", 0) - 2 * half) < 1e-3 * max(1.0, half),
          "op=layers: brow at 0.5, on, current; its largest move is twice the half step (%s)" % lay.get("largest_move"), t2[:600])
    t, err = run("SculptLayer Strength=0 Name=brow")
    rest = most(t)
    check(not err and rest is not None and abs(rest - half) < 1e-3 * max(1.0, half), "Strength=0: the other half goes (most %s)" % rest, t[:500])
    t, err = run("SculptLayer Off Name=brow")
    check(not err and "no point moved" in t, "Off at strength 0: nothing moves", t[:400])
    t, err = run("SculptLayer Strength=1 Name=brow")
    check(not err and "no point moved" in t, "Strength=1 while off: nothing moves", t[:400])
    t, err = run("SculptLayer On Name=brow")
    whole = most(t)
    check(not err and whole is not None and abs(whole - 2 * half) < 1e-3 * max(1.0, half), "On: the whole layer comes back (most %s)" % whole, t[:500])
    t, err = call("undo", {})
    st, err, t2 = levels(call, 1)
    check((st.get("layers") or [{}])[0].get("on") is False, "undo: one step back, the layer is off again", t2[:400])
    call("redo", {})
    run("SculptLayer Strength=0.6 Name=brow")

    # Refusals.
    t, err = run("SculptLevels Level=9")
    check("there is no level 9: the levels are 0..2" in t and "Nothing was changed" in t, "a level that is not there is refused with the levels there are", t[:400])
    t, err = run("Sphere 30,0,0 5")
    ids = [json.loads(line)["id"] for line in call("get_scene", {})[0].splitlines() if line.startswith('{"id"')]
    other = [i for i in ids if i != 1][0]
    t, err = call("sculpt", {"op": "levels", "id": other})
    check(err and "is not a mesh" in t, "op=levels on a surface: not a mesh", t[:300])
    t, err = run("SculptLevels Add Id=%d" % other)
    check("is not a mesh" in t, "SculptLevels on a surface: not a mesh", t[:300])
    run("SelNone")
    call("select", {"ids": [other]})
    run("Delete")

    # Saved, and opened by a second instance.
    want, err, t2 = levels(call, 1)
    r = evallib.ask(sock, {"cmd": "save_as", "path": model}, timeout=120)
    check(os.path.exists(model) and os.path.getsize(model) > 1000, "saved (%s bytes)" % (os.path.getsize(model) if os.path.exists(model) else 0), r)
    scratch2 = os.path.join(scratch, "second")
    os.makedirs(scratch2, exist_ok=True)
    inst2 = evallib.Instance(app, sock2, scratch2, tier="Modeling", headless=True)
    inst2.extra_args = [model]
    inst2.start()
    mcp2 = evallib.Mcp(app, sock2, scratch2)
    ids2 = [json.loads(line)["id"] for line in mcp2.call("get_scene", {})[0].splitlines() if line.startswith('{"id"')]
    check(len(ids2) == 1, "the saved model opens with its one object", ids2)
    if ids2:
        got, err, t3 = levels(mcp2.call, ids2[0])
        got["id"] = want.get("id")
        got.pop("revision", None)  # the model's change counter, each instance's own
        want.pop("revision", None)
        check(got == want and got.get("has"), "reopened: the same levels and layers", (t2[:500], t3[:500]))
        mcp2.call("select", {"ids": ids2})
        a, _ = run("SculptLayer Strength=1 Name=brow Id=1")
        b, _ = mcp2.call("run_command", {"command": "SculptLayer Strength=1 Name=brow"})
        check(most(a) is not None and most(b) is not None and abs(most(a) - most(b)) < 1e-9, "reopened: the layer's strength moves the form as in the first (%s, %s)" % (most(a), most(b)), b[:400])
        a, _ = run("SculptLevels Level=0 Id=1")
        b, _ = mcp2.call("run_command", {"command": "SculptLevels Level=0"})
        line = [[x for x in s.splitlines() if x.startswith("SculptLevels level:")] for s in (a, b)]
        check("160 faces" in b and line[0] and line[0] == line[1], "reopened: level 0 is the same coarse mesh (the same points, faces and volumes)", (a[:400], b[:400]))

    # The guides.
    t, err = call("describe_command", {"name": "SculptLevels"})
    check(not err and "DeleteLower" in t and "carries the detail" in t and "Reset" in t, "describe_command SculptLevels", t[:900])
    t, err = call("describe_command", {"name": "SculptLayer"})
    check(not err and "Strength" in t and "exactly half" in t and "Merge" in t, "describe_command SculptLayer", t[:900])
    t, err = call("get_guide", {"topic": "sculpt"})
    check(not err and "Levels and layers" in t and "SculptLevels Add" in t and "SculptLayer Strength=0.6 Name=brow" in t, "get_guide topic=sculpt has the step on levels and layers", t[:300])
    t, err = call("describe_tool", {"name": "sculpt"})
    check(not err and "op=levels" in t and "SculptLayer New Name=" in t, "describe_tool sculpt names op=levels and the commands", t[-900:])
finally:
    for m in (mcp2, mcp):
        if m:
            m.close()
    for i in (inst2, inst):
        if i:
            i.quit()
            i.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
