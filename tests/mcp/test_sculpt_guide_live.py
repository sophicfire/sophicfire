# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card SCULPT-AI-E (docs/commands/sculpt_ai.md, section 6), live, in a headless test instance of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):

- get_guide topic=sculpt gives the sculpt guide (the order, each brush and its unit, the measures), and
  topic=sculpt_from_reference still gives the route toward a reference, now saying that Remesh keeps the id;
- the sculpt guide's example runs as written: a mark, two strokes, what changed since the mark, a section, a Remesh
  inside Sculpt and a stroke on the same id after it;
- Sculpt's Remesh keeps the object: a named SubD remeshed is a mesh under the same id and name, the model has as many
  objects as before, the answer speaks of a changed object (no new id); undo makes it the SubD again;
- what the guide says of Crease: depth=-d goes in, depth=+d out;
- describe_command Sculpt says Remesh keeps the object.

    python3 tests/mcp/test_sculpt_guide_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import os
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnsculptguide-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dnsq-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2000].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def report_of(text):
    for line in text.splitlines():
        if line.startswith("report: "):
            return json.loads(line[len("report: "):])
    return None


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
mcp = None
try:
    mcp = evallib.Mcp(app, sock, scratch)
    call = mcp.call

    def objects():
        return [json.loads(line) for line in call("get_scene", {})[0].splitlines() if line.startswith('{"id"')]

    def obj(i):
        rows = [json.loads(line) for line in call("get_object", {"id": i})[0].splitlines() if line.startswith('{"id"')]
        return rows[0] if rows else {}

    t, err = call("get_guide", {"topic": "sculpt"})
    check(not err and t.startswith("# Sculpting by numbers") and "The order, always" in t and "Clay depth=d" in t and "strength= (1 to 500" in t
          and "too_much" in t and "volume_diff" in t and "likeness" in t and "Remesh keeps the object what it was" in t,
          "get_guide topic=sculpt: the order, the brushes and their units, the measures, Remesh keeps the object", t[:700])
    t2, err = call("get_guide", {"topic": "sculpt_from_reference"})
    check(not err and t2.startswith("# Sculpting a head or a figure after a reference mesh") and "Remesh keeps the object (the same id and name" in t2
          and "new id every time" not in t2, "get_guide topic=sculpt_from_reference: still there, Remesh keeps the id", t2[:500])
    t3, err = call("get_guide", {})
    check(not err and "- sculpt: " in t3 and "- sculpt_from_reference: " in t3, "both topics are listed", t3[-1200:])

    # The guide's example, as written.
    guide = json.load(open(os.path.join(REPO, "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    ex = [x for x in guide["topics"] if x["name"] == "sculpt"][0]["examples"][0]
    after_remesh = False
    for c in ex["calls"]:
        if "run_command" in c:
            t, err = call("run_command", {"command": c["run_command"]})
            check(not err, "runs: " + c["run_command"][:70], t)
        elif "select" in c:
            t, err = call("select", {"ids": c["select"]})
            check(not err, "select %s" % c["select"], t)
        elif "send_input" in c:
            t, err = call("send_input", c["send_input"])
            print("  send_input %s -> %s" % (c["send_input"], t[:400].replace("\n", " | ")))
            check(not err, "send_input %s" % c["send_input"], t)
            if "Remesh" in str(c["send_input"]):
                check("Remeshed:" in t and "new: id" not in t, "the Remesh answers with the same object (no new id)", t[:600])
                after_remesh = True
        elif "tool" in c:
            a = json.loads(json.dumps(c["arguments"]).replace('"#1"', "1"))
            t, err = call(c["tool"], a)
            print("  %s %s -> %s" % (c["tool"], json.dumps(a), t[:300].replace("\n", " | ")))
            check(not err, "tool %s %s" % (c["tool"], a.get("op", a.get("brush", ""))), t)
            if after_remesh and a.get("brush"):
                r = report_of(t)
                check(r is not None and abs(r.get("normal", {}).get("middle", 0) - 0.3) < 0.03, "a stroke on the same id after the Remesh reaches its depth", t[:500])
    scene = objects()
    check(len(scene) == 1 and scene[0]["id"] == 1 and scene[0].get("kind") == "Mesh", "the example leaves one mesh, id 1", scene)

    # A named SubD remeshed inside Sculpt: the same object.
    t, err = call("run_command", {"command": "SubDSphere 40,0,0 5"})
    ball = max(o["id"] for o in objects())
    call("name_object", {"id": ball, "name": "ball"})
    before = obj(ball)
    n = len(objects())
    call("select", {"ids": [ball]})
    call("run_command", {"command": "Sculpt Symmetry=Off DynamicTopology=Off"})
    t, err = call("send_input", {"text": "RemeshResolution=32 Remesh"})
    check(not err and "Remeshed:" in t and "new: id" not in t and ("changed: id %d" % ball) in t, "Remesh of a SubD: the answer says object %d changed" % ball, t[:600])
    call("send_input", {"key": "Enter"})
    after = obj(ball)
    check(before.get("kind") == "SubD" and after.get("kind") == "Mesh" and after.get("name") == "ball" and len(objects()) == n,
          "the SubD named ball is a mesh now, same id %d, same name, as many objects as before" % ball, (before, after))
    t, err = call("sculpt", {"id": ball, "brush": "Clay", "radius": 1.5, "depth": 0.2, "points": [[40, 0, 5]]})
    check(not err and report_of(t) is not None, "a stroke by the old id works", t[:400])
    call("undo", {})
    t, err = call("undo", {})
    back = obj(ball)
    check(back.get("kind") == "SubD" and back.get("name") == "ball", "undo: the SubD again, same id and name", (t[:300], back))
    call("redo", {})
    check(obj(ball).get("kind") == "Mesh", "redo: the mesh again")

    # What the guide says of Crease.
    t, err = call("sculpt", {"id": 1, "brush": "Crease", "radius": 2, "depth": -0.3, "points": [[9, 0, 0], [8.7, 3, 0]], "dry": True})
    r = report_of(t)
    check(not err and r is not None and r["normal"]["middle"] < -0.2, "Crease depth=-0.3 goes in (%s)" % (r or {}).get("normal", {}).get("middle"), t[:400])
    t, err = call("sculpt", {"id": 1, "brush": "Crease", "radius": 2, "depth": 0.3, "points": [[9, 0, 0], [8.7, 3, 0]], "dry": True})
    r = report_of(t)
    check(not err and r is not None and r["normal"]["middle"] > 0.2, "Crease depth=+0.3 goes out (%s)" % (r or {}).get("normal", {}).get("middle"), t[:400])

    t, err = call("describe_command", {"name": "Sculpt"})
    if err or "keeps the object what it was" not in t:
        t, err = call("describe_command", {"command": "Sculpt"})
    check(not err and "keeps the object what it was" in t and "get_guide topic=sculpt" in t, "describe_command Sculpt: Remesh keeps the object", t[-900:])
finally:
    if mcp:
        mcp.close()
    inst.quit()
    inst.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
