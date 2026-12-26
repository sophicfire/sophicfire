# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 33B (docs/commands/ai_native_intents.md): MCP's intent tool, the placement ops, in a test instance of DNURBS of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched).

Acceptance rows 6-9 of the card, dry_run, one undo step, a failing step taken back, and every op's example from
describe_tool intent run (as dry runs) on a model made for them.

    python3 tests/mcp/test_intent_place.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import re
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn33b-")
sock = os.path.join(tempfile.gettempdir(), "dn33b-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
    failed += 0 if ok else 1


inst = evallib.Instance(app, sock, scratch).start()
m = evallib.Mcp(app, sock, scratch)


def mcall(tool, args, timeout=1500):
    # MoveHole and CopyHole take tens of seconds each (card 33C makes them faster): a long wait for intents.
    r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=timeout)
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def call(tool, **args):
    return mcall(tool, args)


def scene():
    t, _ = call("get_scene")
    rows = {}
    for line in t.splitlines():
        if line.startswith("{"):
            o = json.loads(line)
            rows[o["id"]] = o
    return rows


def features(i):
    t, _ = call("list_features", id=i)
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def faces(i):
    t, _ = call("list_faces", id=i)
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def top_face(i):
    best = None
    for f in faces(i):
        if f["type"] == "plane" and f["normal"][2] > 0.999 and (best is None or f["area"] > best["area"]):
            best = f
    return best["index"]


def near(a, b, tol=1e-3):
    return abs(a - b) <= tol


def new_ids(text):
    return [int(x) for x in re.findall(r"^\s*new: id (\d+)", text, re.M)]


def run(cmd):
    t, err = call("run_command", command=cmd)
    if err:
        print("setup failed:", cmd, t)
    return new_ids(t)


def box(x, y, z, dx, dy, dz):
    return run("Box %g,%g,%g %g,%g,%g %g" % (x, y, z, x + dx, y + dy, z, dz))[0]


def hole_at(solid, x, y, z, d=5):
    call("run_command", command="RoundHole Diameter=%g Depth=Through" % d)
    call("send_input", click=[x, y, z])
    call("send_input", key="Enter")


def clearance(a, b):
    t, _ = call("check", ids=[a], against=[b], checks=["clearance"])
    for line in t.splitlines():
        if line.startswith("{") and '"clearance"' in line:
            return json.loads(line)
    return {}


try:
    # ---- the tool is there, with every op described and an example for each
    t, err = call("describe_tool", name="intent", full=True)
    d = json.loads(t) if not err else {}
    ops = {o["op"]: o for o in d.get("ops", [])}
    check(set(ops) >= {"place", "drop", "gap", "align", "distribute", "pattern", "respace", "mirror"}, "describe_tool intent lists the eight ops",
          ", ".join(ops))
    check("intent op=drop" in m.instructions, "the instructions tell about intents")

    # ---- row 6: drop three parts to z 0, x and y unchanged; one undo takes it back
    base = box(0, 0, 0, 100, 60, 10)
    a = box(150, 0, 20, 10, 10, 5)
    b = box(170, 0, 35, 8, 8, 8)
    c = run("Cylinder 200,10,15 4 10")[0]
    before = scene()
    t, err = call("intent", op="drop", ids=[a, b, c])
    after = scene()
    ok = not err and all(near(after[i]["min"][2], 0) and near(after[i]["min"][0], before[i]["min"][0]) and near(after[i]["min"][1], before[i]["min"][1])
                         for i in (a, b, c))
    check(ok, "row 6: drop ids=[a, b, c]: the three bottoms at z 0, x and y as they were", t)
    check("run_command \"Move" in t and "commands (what the intent ran" in t and "one undo step" in t, "row 6: the answer lists the commands it ran", t)
    call("undo")
    back = scene()
    check(all(near(back[i]["min"][2], before[i]["min"][2]) for i in (a, b, c)), "row 6: one undo takes the whole drop back")
    call("redo")

    # ---- dry run: answered, the model as it was
    snap = scene()
    t, err = call("intent", op="drop", ids=[a], z=7, dry_run=True)
    check(not err and t.startswith("dry run") and scene() == snap, "dry_run=true: answered, the model unchanged", t)

    # ---- row 7: place onto a face, centred
    top = top_face(base)
    p = box(300, 0, 0, 20, 10, 6)
    t, err = call("intent", op="place", id=p, onto={"id": base, "face": top}, center=True)
    s = scene()[p]
    cx, cy = (s["min"][0] + s["max"][0]) / 2, (s["min"][1] + s["max"][1]) / 2
    cl = clearance(p, base)
    check(not err and near(s["min"][2], 10) and near(cx, 50) and near(cy, 30) and cl.get("state") in ("touch", "touching") or
          (not err and near(s["min"][2], 10) and near(cx, 50) and near(cy, 30) and near(cl.get("distance", 1), 0)),
          "row 7: place center=true: its bottom on the top face (z 10), its centre over the face's centre (50, 30)", t + "\n" + json.dumps(s) + json.dumps(cl))

    # place on a side face: turned so its bottom faces the face, touching it
    side = [f for f in faces(base) if f["type"] == "plane" and f["normal"][0] > 0.999][0]["index"]
    q = box(300, 50, 0, 20, 10, 6)
    t, err = call("intent", op="place", id=q, onto={"id": base, "face": side})
    s = scene()[q]
    check(not err and near(s["min"][0], 100) and near(s["max"][0] - s["min"][0], 6) and near(clearance(q, base).get("distance", 1), 0),
          "place on a side face (+X): turned, 6 thick out from x 100, touching", t + "\n" + json.dumps(s))

    # align_edge: edge along an edge of the base, flush
    r = box(300, 100, 0, 30, 10, 4)
    edges_r = [json.loads(line) for line in call("list_edges", id=r)[0].splitlines() if line.startswith("{")]
    edges_b = [json.loads(line) for line in call("list_edges", id=base)[0].splitlines() if line.startswith("{")]
    # The base's top front edge (y 0, z 10, along x) and r's bottom edge along x at y 100 (its front).
    eb = [e for e in edges_b if near(e["start"][1], 0) and near(e["end"][1], 0) and near(e["start"][2], 10) and near(e["end"][2], 10)][0]["index"]
    er = [e for e in edges_r if near(e["start"][1], 100) and near(e["end"][1], 100) and near(e["start"][2], 0) and near(e["end"][2], 0)][0]["index"]
    t, err = call("intent", op="place", id=r, onto={"id": base, "face": top}, align_edge={"edge": er, "to": eb})
    s = scene()[r]
    check(not err and near(s["min"][1], 0) and near(s["min"][2], 10) and near((s["min"][0] + s["max"][0]) / 2, 50) and near(s["max"][0] - s["min"][0], 30),
          "place align_edge: its front edge flush with the base's front edge, centred along it", t + "\n" + json.dumps(s))

    # ---- row 8: gap 0.5, measured by check
    g = box(130, 20, 0, 10, 10, 10)
    t, err = call("intent", op="gap", id=g, to=base, distance=0.5)
    cl = clearance(g, base)
    check(not err and near(cl.get("distance", -1), 0.5) and "gap between" in t, "row 8: gap distance=0.5: check measures 0.5", t + "\n" + json.dumps(cl))
    # from overlapping, along a given direction
    g2 = box(95, 40, 2, 10, 10, 4)
    t, err = call("intent", op="gap", id=g2, to=base, distance=2, direction="x")
    cl = clearance(g2, base)
    s = scene()[g2]
    check(not err and near(cl.get("distance", -1), 2) and near(s["min"][0], 102) and near(s["min"][1], 40),
          "gap from overlapping along direction x: 2 clear, moved only along x", t + "\n" + json.dumps(cl))

    # ---- align and distribute
    t, err = call("intent", op="align", ids=[a, b, c], side="left")
    s = scene()
    check(not err and near(s[a]["min"][0], s[b]["min"][0]) and near(s[b]["min"][0], s[c]["min"][0]), "align side=left: the left sides line up", t)
    t, err = call("intent", op="distribute", ids=[a, b, c], axis="y", spacing=10)
    s = scene()
    ys = sorted((s[i]["min"][1], s[i]["max"][1]) for i in (a, b, c))
    check(not err and near(ys[1][0] - ys[0][1], 10) and near(ys[2][0] - ys[1][1], 10), "distribute spacing=10 along y: gaps of 10", t)

    # ---- mirror an object about another's centre
    mm = box(10, 10, 10, 10, 10, 5)
    t, err = call("intent", op="mirror", ids=[mm], plane="x", about=base)
    made = new_ids(t)
    s = scene()
    check(not err and len(made) == 1 and near(s[made[0]]["min"][0], 80) and near(s[mm]["min"][0], 10), "mirror plane=x about=base: a copy at x 80..90", t)

    # ---- a failing intent is taken back
    snap = scene()
    t, err = call("intent", op="place", id=mm, onto={"id": base, "face": 999})
    check(err and t.startswith("error:") and scene() == snap, "a bad face: refused, nothing changed", t)
    t, err = call("intent", op="drop", ids=[a], spacing=3)
    check(err and "does not know the argument spacing" in t, "an argument the op does not take is refused", t)

    # ---- row 9: a row of 4 holes, spacing 20 -> 25
    plate = box(0, 100, 0, 120, 40, 8)
    for x in (20, 40, 60, 80):
        hole_at(plate, x, 120, 8)
    feats = features(plate)
    rows = [f for f in feats if f["type"] == "pattern"]
    check(len(rows) == 1 and near(rows[0].get("spacing", 0), 20), "row 9 setup: 4 holes in a row, spacing 20", json.dumps(feats))
    if rows:
        snap = scene()
        t, err = call("intent", op="respace", id=plate, feature=rows[0]["index"], spacing=25, dry_run=True)
        check(not err and scene() == snap and "spacing now 25, 25, 25" in t, "row 9 dry run: says spacing 25, the plate unchanged", t)
        t0 = time.time()
        t, err = call("intent", op="respace", id=plate, feature=rows[0]["index"], spacing=25)
        print("     (respace: %.0f s)" % (time.time() - t0))
        feats = features(plate)
        rows2 = [f for f in feats if f["type"] == "pattern"]
        xs = sorted(f["start"][0] for f in feats if f["type"] == "hole")
        check(not err and xs == [20, 45, 70, 95] and rows2 and near(rows2[0]["spacing"], 25),
              "row 9: respace spacing=25: holes at x 20, 45, 70, 95; list_features says spacing 25", t + "\n" + json.dumps(feats))
        t, _ = call("get_history", lines=40)
        check("[AI] intent respace" in t, "row 9: the history says [AI] intent respace", t)
        call("undo")
        xs = sorted(f["start"][0] for f in features(plate) if f["type"] == "hole")
        check(xs == [20, 40, 60, 80], "row 9: one undo puts the holes back", json.dumps(xs))

    # ---- a boss mirrored and patterned (its top's outline copied, Boss from each copy)
    blk = box(0, 200, 0, 60, 40, 8)
    cyl = run("Cylinder 15,220,7 4 7")[0]
    call("select", ids=[blk, cyl])
    blk = run("BooleanUnion")[0]
    bosses = [f for f in features(blk) if f["type"] == "boss"]
    check(len(bosses) == 1, "boss setup: one boss", json.dumps(features(blk)))
    if bosses:
        t, err = call("intent", op="mirror", feature={"id": blk, "feature": bosses[0]["index"]}, plane="x")
        blk = ([i for i in new_ids(t) if scene().get(i, {}).get("kind") == "Brep"] or [blk])[0]
        got = sorted(round(f["centre"][0], 3) for f in features(blk) if f["type"] == "boss")
        check(not err and got == [15, 45] and not [o for o in scene().values() if "Curve" in o["kind"]],
              "mirror a boss across the solid's middle (x 30): bosses at x 15 and 45, no curves left", t + "\n" + json.dumps(got))
        b0 = [f for f in features(blk) if f["type"] == "boss" and abs(f["centre"][0] - 15) < 1e-3][0]
        t, err = call("intent", op="pattern", feature={"id": blk, "feature": b0["index"]}, linear={"count": 2, "spacing": 12, "direction": "y"})
        blk = ([i for i in new_ids(t) if scene().get(i, {}).get("kind") == "Brep"] or [blk])[0]
        got = sorted((round(f["centre"][0], 3), round(f["centre"][1], 3)) for f in features(blk) if f["type"] == "boss")
        check(not err and got == [(15, 220), (15, 232), (45, 220)], "pattern a boss: a copy 12 along y", t + "\n" + json.dumps(got))

    # ---- every op's example from describe_tool intent, on a model made for them (as dry runs: the model unchanged)
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
    scratch = tempfile.mkdtemp(prefix="dn33b-")
    inst = evallib.Instance(app, sock, scratch).start()
    m = evallib.Mcp(app, sock, scratch)
    plate = box(0, 0, 0, 120, 40, 8)           # 1: a plate with a row of four holes and a boss
    for x in (20, 40, 60, 80):
        hole_at(plate, x, 10, 8)
    two = box(0, 60, 5, 10, 10, 5)            # 2, 3, 4: parts above the ground
    three = box(20, 70, 9, 6, 6, 6)
    four = box(40, 62, 3, 8, 12, 4)
    five = box(60, 60, 0, 10, 10, 10)          # 5: a part to place, near 4
    feats = features(plate)
    want = {"ids": (two, three, four, five), "hole0": [f for f in feats if f["type"] == "hole" and f["start"][0] == 20],
            "row": [f for f in feats if f["type"] == "pattern"], "top": top_face(plate)}
    check((plate, two, three, four, five) == (1, 2, 3, 4, 5) and want["hole0"] and want["hole0"][0]["index"] == 0 and want["row"]
          and want["row"][0]["index"] == 4 and want["top"] == 1,
          "examples' model: plate 1 (hole 0 at x 20, row 4, top face 1), parts 2-5", json.dumps(want))
    # The placement ops (33B); the part-feature ops' examples (33A) run on their own box in tests/mcp/test_intent_live.py.
    for name, o in [(n, o) for n, o in ops.items() if n in {"place", "drop", "gap", "align", "distribute", "pattern", "respace", "mirror"}]:
        args = dict(o["example"]["arguments"])
        args["dry_run"] = True
        snap = scene()
        t, err = mcall("intent", args)
        check(not err and t.startswith("dry run") and scene() == snap, "example of %s runs (dry run, the model unchanged)" % name, t)
finally:
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
