# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-24 (docs/commands/remesh_retopo.md, the last section; the user: the big form first, ProjectToTarget once the
mesh is near the reference, never a ball projected straight onto it), live, in a headless test instance of its own
(own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):

- get_guide topic=sculpt_from_reference gives that route (the big form first, then projected; never the ball);
- the guide's example runs as written: the clay is brought near, measured, projected (nothing said about far), measured;
- a ball far from the reference is still let down onto it, and the answer says what is better done;
- describe_command ProjectToTarget says to bring a mesh near first.

    python3 tests/mcp/test_sculpt_route_1224_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnroute1224-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dnrt-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1
inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
mcp = None
try:
    mcp = evallib.Mcp(app, sock, scratch)
    call = mcp.call
    t, err = call("get_guide", {"topic": "sculpt_from_reference"})
    check(not err and "first the big form" in t and "Never ProjectToTarget on the ball itself" in t and "then projected, once the clay is near" in t
          and "Do not project the ball" in t and "only when speed" not in t, "get_guide sculpt_from_reference: big form first, then projected; never the ball", t[:600])
    check("ScaleNU 0,0,0 1.9,1.1,0.9" in t and "0,0,0 30" not in t, "the guide's example brings the ball near before projecting", t[-1500:])
    guide = json.load(open(os.path.join(REPO, "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    topic = [x for x in guide["topics"] if x["name"] == "sculpt_from_reference"][0]
    ex = topic["examples"][0]
    devs = []
    for c in ex["calls"]:
        if "run_command" in c:
            t, err = call("run_command", {"command": c["run_command"]})
            print("  run_command %s\n      -> %s" % (c["run_command"], t[:700].replace("\n", " | ")))
            check(not err, "runs: " + c["run_command"][:60], t)
            if c["run_command"].startswith("ProjectToTarget"):
                proj = t
        elif "select" in c:
            t, err = call("select", {"ids": c["select"]})
            check(not err, "select %s" % c["select"], t)
        elif "send_input" in c:
            t, err = call("send_input", c["send_input"])
            print("  send_input %s\n      -> %s" % (c["send_input"], t[:900].replace("\n", " | ")))
            check(not err, "send_input %s" % c["send_input"], t)
            proj = t
        elif "tool" in c:
            a = json.loads(json.dumps(c["arguments"]).replace('"#2"', "2"))
            t, err = call(c["tool"], a)
            print("  %s %s\n      -> %s" % (c["tool"], a, t[:900].replace("\n", " | ")))
            check(not err, "tool %s" % c["tool"], t)
            devs.append(t)
    check("Projected 1 object" in proj and "started far" not in proj and "better brought near" not in proj, "the example's clay was near: projected, nothing said about far", proj)
    check(len(devs) == 2, "measured before and after projecting")
    # The route not to take: a ball far from the reference. Still projected, and the answer says what is better.
    t, err = call("run_command", {"command": "MeshSphere VerticalFaces=24 AroundFaces=48 0,0,0 30"})
    sc, _ = call("get_scene", {})
    ids = [int(x) for x in re.findall(r"(?m)^\s*#?(\d+)\b", sc)] or [3]
    ball = max(ids)
    print("  ball id", ball, "| scene:", sc[:300].replace("\n", " | "))
    call("select", {"ids": [ball]})
    call("run_command", {"command": "TriangulateMesh"})
    call("select", {"ids": [ball]})
    t, err = call("run_command", {"command": "ProjectToTarget Iterations=1 Smooth=0.3 Direction=ClosestPoint"})
    if "Projected" not in t:
        t, err = call("send_input", {"key": "Enter"})
    print("  far ball -> %s" % t[:1200].replace("\n", " | "))
    check(not err and "started far from the target" in t and "better brought near its target first" in t, "a ball far from the reference: let down, and told what is better", t)
    t, err = call("describe_command", {"name": "ProjectToTarget"})
    if err or "Bring a mesh near its target" not in t:
        t, err = call("describe_command", {"command": "ProjectToTarget"})
    check(not err and "Bring a mesh near its target before projecting it" in t, "describe_command ProjectToTarget: near first", t[-900:])
finally:
    if mcp:
        mcp.close()
    inst.quit()
    inst.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
