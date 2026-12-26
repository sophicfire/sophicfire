# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 67E (docs/commands/batch67_vehicles.md "67E"): vehicles through MCP, live in a test instance of its own (socket
/tmp/sf67e.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched).

describe_style kind=vehicle (the list, one category, one language, schema); intent op=vehicle in English and Chinese
(one undo step, the checks in the answer; dry_run leaves the model as it was; nothing said refused); get_guide
topic=vehicles; reference_image op=vehicle on a side view (path=), read and built (build=true); VehicleDesign opens the
Vehicle window.

    python3 tests/mcp/test_vehicle_67e_live.py [build/Sophicfire.app/Contents/MacOS/Sophicfire] [scratch folder] [side.png]
"""
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

# Card PAUSEAI: clothing and vehicles are paused for AI clients. This test of their own MCP
# paths runs with nothing paused: DNURBS_PAUSED_DOMAINS_FILE, a file with no domains, read by the test instance and its
# bridge (their environment; an AI client cannot set it). tests/mcp/test_paused_ai_live.py tests the pause itself.
_unpaused = os.path.join(tempfile.mkdtemp(prefix="dnunpaused-"), "paused_domains.json")
with open(_unpaused, "w") as _f:
    _f.write('{"domains": []}\n')
os.environ["DNURBS_PAUSED_DOMAINS_FILE"] = _unpaused

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn67e-")
side = sys.argv[3] if len(sys.argv) > 3 else ""
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/sf67e.sock"
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2000].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=200)
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


try:
    call("run_command", command="Units Scale=No Millimeters")
    t, e = call("describe_style", kind="vehicle")
    check(not e and "sports-car" in t and "american-muscle" in t, "describe_style kind=vehicle lists categories and languages", t[:400])
    t, e = call("describe_style", kind="vehicle", name="wedge")
    check(not e and "Wedge" in t, "describe_style kind=vehicle name=wedge", t[:400])
    t, e = call("describe_style", kind="vehicle", name="schema")
    check(not e and "wheelbase" in t and "fender_peak" in t, "describe_style kind=vehicle name=schema", t[:400])
    t, e = call("get_guide", topic="vehicles")
    check(not e and "intent op=vehicle" in t and "reference_image op=vehicle" in t, "get_guide topic=vehicles", t[:400])
    t, e = call("describe_tool", name="intent", full=True)
    check(not e and '"op": "vehicle"' in t, "describe_tool intent lists op=vehicle", t[:300])

    n0 = len(objects())
    t, e = call("intent", op="vehicle", say="a wedge two-door sports car, wheelbase 2.5 m", dry_run=True)
    check(not e and "dry run" in t and len(objects()) == n0, "intent op=vehicle dry_run leaves the model", t[:600])
    t, e = call("intent", op="vehicle", say="a wedge two-door sports car, wheelbase 2.5 m")
    check(not e and "done as one undo step" in t and "Vehicle Type=sports-car Language=wedge Wheelbase=2500" in t, "intent op=vehicle builds the line", t[:1500])
    check("vehicle_package" in t and "style_fit wedge" in t and "style_fit sports-car" in t, "intent op=vehicle answers the checks", t[:2000])
    made = len(objects()) - n0
    check(made > 10, "intent op=vehicle made the package (%d objects)" % made)
    call("undo")
    check(len(objects()) == n0, "one undo takes it back")
    t, e = call("intent", op="vehicle", say="一辆日本风格的两厢车，轴距 2.6 米")
    check(not e and "Type=hatchback Language=japanese Wheelbase=2600" in t, "intent op=vehicle in Chinese", t[:1500])
    t, e = call("intent", op="vehicle", say="something nice")
    check(e and "names no vehicle" in t, "nothing said: refused", t[:300])

    if side:
        t, e = call("reference_image", op="vehicle", path=side, wheel_d=0.66)
        check(not e and "wheelbase" in t and "Vehicle Type=" in t, "reference_image op=vehicle reads a side view", t[:2000])
        print(t[:1500])
        n1 = len(objects())
        t, e = call("reference_image", op="vehicle", path=side, wheel_d=0.66, build=True)
        check(not e and "Built: run_command" in t and len(objects()) > n1, "reference_image op=vehicle build=true builds it", t[:2000])
    t, e = call("run_command", command="VehicleDesign")
    check(not e, "VehicleDesign opens the window", t[:300])
finally:
    inst.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
