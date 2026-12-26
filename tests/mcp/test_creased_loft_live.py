# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card HARD, 11_free_loft_rim (docs/commands/hard_cases.md): the top edge of a loft whose side folds along lines,
rounded as an MCP client does it, live in a headless test instance of its own (socket /tmp/fcrease.sock, scratch
settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A loft through a circle, a square
and a circle folds along eight lines that run up to the top edge and fade out there (the square's four corners and
the circles' four quarter points); the Loft command gives it as eight faces, divided along the folds. The top edge,
all eight pieces of it, rounded r 0.5: OCCT makes the round across the folds' ends, and what it gave was thrown away
as "not valid" (on a small piece of the round two boundary curves ended 0.0016 apart in the face's own parameters,
inside the vertex's tolerance). Now it is taken.
    python3 tests/mcp/test_creased_loft_live.py [app] [scratch folder]
"""
import base64
import json
import os
import re
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dncrease-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fcrease.sock"
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=100)
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def number(text, key):
    f = re.search(r'"?%s"?\s*[:=]\s*(-?[0-9.]+(?:e-?[0-9]+)?)' % key, text)
    return float(f.group(1)) if f else None


def ids_in_scene():
    t, _ = call("get_scene")
    return [int(x) for x in re.findall(r'"id":\s*(\d+)', t)]


try:
    for c in ["Circle 0,0,0 4", "Polyline 4,4,5 -4,4,5 -4,-4,5 4,-4,5 4,4,5", "Circle 0,0,10 3"]:
        call("run_command", command=c)
    curves = ids_in_scene()
    check(len(curves) == 3, "three sections drawn", curves)
    call("select", ids=curves)
    call("run_command", command="Loft")
    t, err = call("send_input", key="Enter")
    made = [i for i in ids_in_scene() if i not in curves]
    check(not err and len(made) == 1, "Loft: one surface", t)
    loft = made[0]
    call("select", ids=[loft])
    t, err = call("run_command", command="Cap")
    solids = [i for i in ids_in_scene() if i not in curves]
    solid = solids[-1]
    t, err = call("get_object", id=solid)
    before = number(t, "volume")
    check(not err and re.search(r'"?closed"?\s*[:=]\s*true', t) is not None and before is not None, "Cap: a closed solid", t[:600])
    t, err = call("list_faces", id=solid)
    faces = len(re.findall(r'"index":\s*\d+', t))
    check(faces == 10, "ten faces: the side in eight, divided along its folds", t[:800])

    call("run_command", command="FilletEdge Radius=0.5")
    edges, _ = call("list_edges", id=solid)
    rim = [int(x) for x in re.findall(r'"index":\s*(\d+),\s*"name":\s*"[^"]*\|top"', edges)]
    check(len(rim) == 8, "the top edge is in eight pieces", edges[:800])
    for e in rim:
        call("send_input", part={"id": solid, "edge": e})
    t, err = call("send_input", key="Enter")
    if "FilletEdge" in t and "Enter" in t and not err and "running: FilletEdge" in t:
        t2, err2 = call("send_input", key="Enter")
        t, err = (t2, err2) if t2 else (t, err)
    said = " ".join(l for l in t.splitlines() if "fillet" in l.lower() or "Kernel" in l)
    print("     FilletEdge: " + said[:700], flush=True)
    check(not err and "could not be" not in t, "FilletEdge r 0.5 of the whole top edge: made", t)
    now = [i for i in ids_in_scene() if i not in curves]
    t, err = call("get_object", id=now[-1])
    after = number(t, "volume")
    check(not err and re.search(r'"?closed"?\s*[:=]\s*true', t) is not None, "the rounded solid is closed", t[:600])
    # what a round of r 0.5 takes off an edge 18.8 long between faces at about a right angle: between 0.1 and 1.5
    check(before is not None and after is not None and 0.1 < before - after < 1.5, "its volume is %.3f less (before %.3f)" % ((before or 0) - (after or 0), before or 0), t[:600])
    t, err = call("list_faces", id=now[-1])
    faces = len(re.findall(r'"index":\s*\d+', t))
    check(faces >= 18, "the round is there, in pieces between the folds: %d faces" % faces, t[:800])
    call("set_camera", view="Perspective", target=[0, 0, 9], position=[7, -9, 16])
    r = m.rpc("tools/call", {"name": "screenshot", "arguments": {"view": "Perspective", "width": 1100, "height": 800}}, timeout=100)
    for c in r.get("result", {}).get("content", []):
        if c.get("type") == "image":
            with open(os.path.join(scratch, "creased_loft_rim.png"), "wb") as f:
                f.write(base64.b64decode(c["data"]))
            print("     picture: " + os.path.join(scratch, "creased_loft_rim.png"), flush=True)
finally:
    inst.stop()

print("%d failed" % failed)
sys.exit(1 if failed else 0)
