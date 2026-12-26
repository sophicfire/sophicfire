# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card HARD, 12_void_inside (docs/commands/hard_cases.md): a solid with a hollow, as an MCP client makes and reads it,
live in a headless test instance of its own (socket /tmp/fhollow.sock, scratch settings, scratch Claude Desktop config;
the user's Sophicfire is never touched). A box wholly inside a cube is taken out: the answer says there is a hollow,
get_object gives one closed object of volume 992, list_faces its twelve faces; an outer edge is filleted; it goes out
as STEP and comes back closed with the same volume.
    python3 tests/mcp/test_hollow_solid_live.py [app] [scratch folder]
"""
import json
import os
import re
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnhollow-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fhollow.sock"
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


inst = evallib.Instance(app, sock, scratch, tier="Full", headless=True).start()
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
    return [int(x) for x in re.findall(r'"id":\s*(\d+)', t)], t


try:
    call("run_command", command="Box 0,0,0 10,10,0 10")
    call("run_command", command="Box 4,4,4 6,6,4 2")
    ids, _ = ids_in_scene()
    check(len(ids) == 2, "two boxes made", ids)
    call("select", ids=[ids[0]])
    call("run_command", command="BooleanDifference")
    call("send_input", object={"id": ids[1]})
    t, err = call("send_input", key="Enter")
    check(not err and "1 hollow inside" in t, "BooleanDifference of the box inside: the answer says 1 hollow inside", t)
    ids, scene = ids_in_scene()
    check(len(ids) == 1, "one object is left", scene)
    solid = ids[0]
    t, err = call("get_object", id=solid)
    vol = number(t, "volume")
    check(not err and vol is not None and abs(vol - 992) < 0.01, "get_object: volume 992", t)
    check(re.search(r'"?closed"?\s*[:=]\s*true', t) is not None, "get_object: closed", t)
    t, err = call("list_faces", id=solid)
    faces = len(re.findall(r'"index":\s*\d+', t)) or len([l for l in t.splitlines() if l.strip().startswith("{")])
    check(not err and faces == 12, "list_faces: twelve faces (six outside, six of the hollow)", t[:1500])

    # An outer edge filleted: the hollow stays.
    call("run_command", command="FilletEdge Radius=1")
    call("send_input", click=[5, 0, 10])
    t, err = call("send_input", key="Enter")
    if "FilletEdge" in t and "Enter" in t and not err:
        t2, err2 = call("send_input", key="Enter")
        t, err = (t2, err2) if t2 else (t, err)
    ids, scene = ids_in_scene()
    t, err = call("get_object", id=ids[-1])
    vol = number(t, "volume")
    want = 992 - (1 - 3.141592653589793 / 4) * 10
    check(not err and vol is not None and abs(vol - want) < 0.02, "an outer edge filleted r 1: volume %.3f" % want, t)
    check(re.search(r'"?closed"?\s*[:=]\s*true', t) is not None, "the filleted solid is closed", t)

    # Out as STEP and back.
    path = os.path.join(scratch, "hollow.step")
    t, err = call("export", op="step", path=path)
    check(not err and os.path.exists(path) and os.path.getsize(path) > 1000, "exported as STEP", t)
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    t, err = call("run_command", command='Import "%s"' % path)
    ids, scene = ids_in_scene()
    check(not err and len(ids) == 1, "the STEP file read again: one object", t + "\n" + scene[:800])
    if ids:
        t, err = call("get_object", id=ids[0])
        vol = number(t, "volume")
        check(not err and vol is not None and abs(vol - want) < 0.05, "read again: the same volume", t)
        check(re.search(r'"?closed"?\s*[:=]\s*true', t) is not None, "read again: closed", t)
finally:
    m.close() if hasattr(m, "close") else None
    inst.stop()

print("%d failed" % failed)
sys.exit(1 if failed else 0)
