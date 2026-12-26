# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card HARD, 12_sliver_walls (docs/commands/hard_cases.md): a difference that leaves walls two tolerances thick, as an
MCP client runs it, live in a headless test instance of its own (socket /tmp/fthin.sock, scratch settings, scratch
Claude Desktop config; the user's Sophicfire is never touched). Flat walls and a round wall: each is made (one closed
solid of the right volume, the answer saying how) or refused with "thinner than ten tolerances" and both solids kept.
Never "Nothing is left".
    python3 tests/mcp/test_thin_walls_live.py [app] [scratch folder]
"""
import json
import math
import os
import re
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnthin-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fthin.sock"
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


def ids_in_scene():
    t, _ = call("get_scene")
    return [int(x) for x in re.findall(r'"id":\s*(\d+)', t)]


def thin(first, second, volume, name):
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    call("run_command", command=first)
    call("run_command", command=second)
    ids = ids_in_scene()
    call("select", ids=[ids[0]])
    call("run_command", command="BooleanDifference")
    call("send_input", object={"id": ids[1]})
    t, err = call("send_input", key="Enter")
    said = " ".join(l for l in t.splitlines() if "solid" in l or "thinner" in l or "left" in l)
    print("     %s: %s" % (name, said[:600]), flush=True)
    check("Nothing is left" not in t, name + ": not 'Nothing is left'", t)
    now = ids_in_scene()
    if len(now) == 2:
        check("thinner than ten tolerances" in t, name + ": refused as too thin, both solids kept", t)
        return
    check(len(now) == 1, name + ": one solid made", t)
    o, _ = call("get_object", id=now[0])
    f = re.search(r'"volume":\s*(-?[0-9.]+(?:e-?[0-9]+)?)', o)
    v = float(f.group(1)) if f else None
    check(v is not None and abs(v - volume) <= 0.002 * volume, name + ": volume %.6f" % volume, o[:600])
    check(re.search(r'"closed":\s*true', o) is not None, name + ": closed", o[:600])


try:
    thin("Box 0,0,0 10,10,0 10", "Box 0.002,0.002,0.002 9.998,9.998,0.002 10.998", 1000 - 9.996 * 9.996 * 9.998, "flat walls 0.002")
    thin("Cylinder 0,0,0 5 10", "Cylinder 0,0,-1 4.998 12", math.pi * (25 - 4.998 * 4.998) * 10, "round wall 0.002")
finally:
    inst.stop()

print("%d failed" % failed)
sys.exit(1 if failed else 0)
