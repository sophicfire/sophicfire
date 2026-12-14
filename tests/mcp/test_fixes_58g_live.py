# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58G (docs/commands/batch58_scores.md, "最差 30 条") live, in a test instance of its own (socket
/tmp/f58g.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched), Modeling tier:

- jewelry in a metre model: Pack refused with a units hint, quickly (items 1-2); louvres with millimetre spacing (16);
- SketchRoof given a closed curve by id keeps Gables=Auto: a gable roof, not one slope (item 8);
- run_code script= params= again replaces the saved run's objects (item 9);
- RunGenerator Name= at Modeling says how Full is turned on and gives run_code save_as (item 10);
- check reflection on creased seams is not a pass (item 13);
- BuildingFromMass Style=modernism reads the nearest style or names the nearest (item 18);
- intent shell open_faces=["top"] and fillet edges="all" (items 19, 20);
- DrawCut Shape=Slot stops, nothing made (item 21);
- nodes op=bake id= bakes that node only (item 22);
- select ids="none" (item 25);
- find_commands / get_guide sketch / find_styles form languages (item 29).

    python3 tests/mcp/test_fixes_58g_live.py [app] [scratch folder]
"""
import json
import os
import re
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="f58g-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f58g.sock"
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start(60)
print("instance pid", inst.proc.pid, flush=True)
mcp = evallib.Mcp(app, sock, scratch)


def call(tool, args=None):
    return mcp.call(tool, args or {})


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def clear():
    evallib.ask(sock, {"cmd": "key", "key": "Escape"})
    ids = [o["id"] for o in objects()]
    if ids:
        call("select", {"ids": ids, "mode": "set"})
        call("run_command", {"command": "Delete"})


def new_ids(text):
    m = re.search(r"new object ids: \[([^\]]*)\]", text)
    return [int(x) for x in m.group(1).split()] if m and m.group(1).strip() else []


try:
    # ---- Item 25: select ids="none".
    call("run_command", {"command": "Box 0,0,0 20,10,0 8"})
    text, err = call("select", {"ids": "none"})
    check(not err and not evallib.ask(sock, {"cmd": "state"}).get("selected"), 'select ids="none" clears the selection', text)

    # ---- Items 19, 20: intent shell by face name, fillet edges="all".
    clear()
    box = new_ids(call("run_command", {"command": "Box 0,0,0 20,10,0 8"})[0])[0]
    text, err = call("intent", {"op": "shell", "id": box, "open_faces": ["top"], "thickness": 1})
    check(not err and "no face named" not in text, 'intent shell open_faces=["top"]', text)
    clear()
    box = new_ids(call("run_command", {"command": "Box 0,0,0 20,10,0 8"})[0])[0]
    text, err = call("intent", {"op": "fillet", "id": box, "edges": "all", "radius": 1})
    check(not err and "Nothing was done" not in text, 'intent fillet edges="all"', text)

    # ---- Item 21: DrawCut with an unknown Shape stops.
    clear()
    box = new_ids(call("run_command", {"command": "Box 0,0,0 40,20,0 10"})[0])[0]
    call("select", {"ids": [box], "mode": "set"})
    before = len(objects())
    text, err = call("run_command", {"command": "DrawCut Mode=Cut Shape=Slot Face=top Center=0,0 Size=20,10 Depth=5"})
    check("Nothing was done" in text and len(objects()) == before and [o["id"] for o in objects()] == [box],
          "DrawCut Shape=Slot: stopped, nothing cut", text)

    # ---- Item 13: reflection on a box's creased seams is no pass.
    text, err = call("check", {"ids": [box], "checks": ["reflection"]})
    check("FAIL:" in text and "crease" in text, "check reflection: creased seams are not a PASS", text)

    # ---- Item 22: bake id= bakes only that node.
    clear()
    text, err = call("nodes", {"op": "build", "nodes": [{"name": "n", "kind": "slider", "set": {"Min": 1, "Max": 20, "Value": 6}},
                                                        {"name": "c", "kind": "crv.circle"}], "links": ["n.Value -> c.Radius"]})
    text, err = call("nodes", {"op": "bake", "id": "c"})
    made = len(objects())
    check(not err and made == 1, "nodes bake id=c: one circle only (%d objects)" % made, text)

    # ---- Item 29: finding.
    for words, want in (("pitched roof", "SketchRoof"), ("walls with a door", "SketchWall"),
                        ("gothic tracery trefoil", "Tracery"), ("star polygon", "Polygon")):
        text, err = call("find_commands", {"query": words})
        names = re.findall(r'"name": "([A-Za-z0-9]+)"', text)
        check(want in names[:5], "find_commands '%s' has %s in its first five" % (words, want), text[:600])
    text, err = call("get_guide", {"topic": "sketch"})
    check(not err and "creative" not in text[:200].lower() and ("Sketch" in text), "get_guide topic=sketch reads the Sketch side", text[:300])
    text, err = call("find_styles", {"query": "brutalist hard surface"})
    check("form language" in text, "find_styles 'brutalist hard surface' names the form language first", text[:400])

    # ---- Item 10: RunGenerator at Modeling.
    text, err = call("run_command", {"command": "RunGenerator Name=HalfBody length=4500"})
    check("MCP Permissions" in text and "save_as" in text, "RunGenerator refusal says how and offers save_as", text[:800])

    # ---- Item 9: run_code script= again replaces.
    clear()
    code = "for (let i = 0; i < params.count; i++) dn.command('Cylinder ' + (i * 10) + ',0,0 1 20');"
    text, err = call("run_code", {"code": code, "save_as": "cols", "params": {"count": 6}})
    n6 = len(objects())
    first = text
    text, err = call("run_code", {"script": "cols", "params": {"count": 9}})
    n9 = len(objects())
    check(n6 == 6 and n9 == 9, "run_code script= params: 6 then 9 columns (%d, %d)" % (n6, n9), first[:600] + "\n" + text[:600])

    # ---- Item 18: a style name not quite right.
    clear()
    call("run_command", {"command": "Box 0,0,0 30000,18000,0 31500"})
    ids = [o["id"] for o in objects()]
    call("select", {"ids": ids, "mode": "set"})
    text, err = call("run_command", {"command": "BuildingFromMass Style=modernism Structure=None"})
    if evallib.ask(sock, {"cmd": "state"}).get("running"):
        text, err = call("send_input", {"key": "Enter"})
    check(("read as" in text or "nearest are" in text) and "300" not in text[:200], "BuildingFromMass Style=modernism: read or nearest", text[:800])

    # ---- Item 8: SketchRoof on a closed curve given by id.
    clear()
    text, err = call("run_command", {"command": "Polyline 0,0,3000 8000,0,3000 8000,6000,3000 0,6000,3000 Close"})
    if evallib.ask(sock, {"cmd": "state"}).get("running"):
        text, err = call("send_input", {"key": "Enter"})
    crv = [o["id"] for o in objects()][-1]
    call("select", {"ids": "none"})
    text, err = call("run_command", {"command": "SketchRoof Type=Gable Pitch=35 Overhang=500"})
    text, err = call("send_input", {"object": {"id": crv}})
    check("Picked" not in evallib.ask(sock, {"cmd": "state"}).get("prompt", ""), "SketchRoof: the curve by id keeps Gables=Auto", text[:600])
    text, err = call("send_input", {"key": "Enter"})
    roof = [o for o in objects() if o["id"] != crv]
    bb = roof[-1].get("bbox") if roof else None
    print("     roof:", json.dumps(roof[-1] if roof else None)[:400])
    check(roof and (not bb or abs((bb[1][2] - bb[0][2]) - (3000 * 0.7002)) < 900), "SketchRoof: a gable roof (two slopes up to a ridge)", text[:400])

    # ---- Items 1, 2: jewelry in metres.
    clear()
    call("run_command", {"command": "Units Meters"})
    pl = new_ids(call("run_command", {"command": "Plane 0,0,0 20,20"})[0])
    t0 = time.time()
    call("select", {"ids": pl, "mode": "set"})
    text, err = call("run_command", {"command": "Pack Scale=Jewelry"})
    if evallib.ask(sock, {"cmd": "state"}).get("running"):
        text, err = call("send_input", {"key": "Enter"})
    check(time.time() - t0 < 30 and "units" in text and len(objects()) == 1, "Pack in metres: refused with a units hint (%.1f s)" % (time.time() - t0), text[:600])
    evallib.ask(sock, {"cmd": "key", "key": "Escape"})

    # ---- Item 16: louvres with their spacing on a 4 km face (millimetre numbers in metres): refused, said.
    clear()
    sk = new_ids(call("run_command", {"command": "SketchRectangle Pull=Yes 0,0,0 4000,3000 2500"})[0])
    t0 = time.time()
    call("run_command", {"command": "SketchLouvres"})
    call("send_input", {"part": {"id": sk[0], "face": 1}})
    text, err = call("send_input", {"key": "Enter"})
    check(time.time() - t0 < 30 and "slats" in text and "units" in text, "SketchLouvres in metres: refused, the reason in the answer (%.1f s)" % (time.time() - t0), text[:800])
    evallib.ask(sock, {"cmd": "key", "key": "Escape"})
finally:
    mcp.close()
    inst.stop()

print("failed:", failed)
sys.exit(1 if failed else 0)
