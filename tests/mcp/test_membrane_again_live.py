# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Membrane run again on a membrane edited as a SubD in between, and a membrane scaled one way (docs/commands/
membrane.md, section 7), live in a headless test instance of its own (socket /tmp/fmemagain.sock, scratch settings,
scratch Claude Desktop config; the user's Sophicfire is never touched). The steps are the user's own, from their command
history of 2026-12-26: a SubD plane of 10 x 10 faces, Membrane, four faces deleted in face mode, Membrane again, mirrored,
the two halves stitched, Membrane again, then Scale1D. Before: 400, 1584 and 12672 faces, and the scaling changed nothing
and said nothing. Now the faces stay as they are and the membrane is scaled.
    python3 tests/mcp/test_membrane_again_live.py [app] [scratch folder]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnmemagain-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fmemagain.sock"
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
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]


def shown():
    out = []
    for line in call("get_scene").splitlines():
        if line.strip().startswith("{"):
            o = json.loads(line)
            if not o.get("hidden"):
                out.append(o)
    return out


def faces(i):
    f = re.search(r'"faces":\s*(\d+)', call("get_object", id=i))
    return int(f.group(1)) if f else -1


def area(i):
    f = re.search(r'"area":\s*([0-9.eE+-]+)', call("get_object", id=i))
    return float(f.group(1)) if f else -1.0


def membrane(i, typed=()):
    call("select", ids=[i])
    first = call("run_command", command="Membrane")
    for w in typed:
        call("send_input", text=w)
    said = call("send_input", key="Enter")
    return shown()[-1]["id"], first, said


def picture(name):
    r = m.rpc("tools/call", {"name": "screenshot", "arguments": {"view": "Perspective", "width": 800, "height": 560}}, timeout=100)
    for c in r.get("result", {}).get("content", []):
        if c.get("type") == "image":
            with open(os.path.join(scratch, name + ".png"), "wb") as f:
                f.write(base64.b64decode(c["data"]))


try:
    call("run_command", command="SubDPlane XFaces 10 YFaces 10 0,0,0 100,200,0")
    a, _, said = membrane(shown()[-1]["id"], ["Output=SubD", "Density=8", "ResultDensity=2", "Thickness=0", "KeepObject=No"])
    check(faces(a) == 400 and "A membrane on" in said, "a SubD plane of 10 x 10: a membrane of 400 faces", said)

    call("run_command", command="SubDModeFace")
    call("run_command", command="SelID #%d/f216+#%d/f217+#%d/f218+#%d/f219" % (a, a, a, a))
    t = call("run_command", command="Delete")
    call("run_command", command="SubDModeObject")
    check(faces(a) == 396 and "4 SubD faces deleted" in t, "four faces deleted in face mode: 396", t)
    check("no longer" in t or "plain" in t or "settings" in t, "the answer says the membrane's settings went with the edit", t)

    edited = area(a)
    b, first, said = membrane(a)
    check("its grid is found again (99 cells)" in first and "kept as they are (ResultDensity=2, Density=8)" in first,
          "Membrane on the edited net says its grid is found again and its faces are kept", first)
    check(faces(b) == 396, "Membrane again: 396 faces (was 1584)", faces(b))
    # The user, 2026-12-26 ("从 0 开始"): taken again it is not drawn together once more.
    check("Elasticity and EdgeTightness start at 0" in first, "and that Elasticity and EdgeTightness start at 0", first)
    check(edited > 0 and abs(area(b) - edited) < 1e-4 * edited, "its shape is as it was edited: the same area (was: drawn together again, a third of it)", (edited, area(b)))
    call("select", ids=[b])
    first2 = call("run_command", command="Membrane")
    call("send_input", text="Elasticity=40")
    call("send_input", key="Enter")
    b2 = shown()[-1]["id"]
    check(faces(b2) == 396 and area(b2) < 0.8 * edited, "Elasticity=40 typed on it: drawn together (a smaller area), the same faces", (edited, area(b2), first2))
    call("run_command", command="Undo")
    b = shown()[-1]["id"]
    check(faces(b) == 396 and abs(area(b) - edited) < 1e-4 * edited, "undone: as it was edited again", (b, area(b)))

    call("select", ids=[b])
    call("run_command", command="Mirror 100,0,0 100,200,0")
    two = [o["id"] for o in shown()]
    check(len(two) == 2 and all(faces(i) == 396 for i in two), "mirrored: two membranes of 396", two)
    call("run_command", command="Move 0,0,0 -3,0,0")  # the copy is selected: a gap, bridged by the stitch
    call("run_command", command="SubDModeVertex")
    t = call("run_command", command="SelID #%d/v10+#%d/v10" % (two[0], two[1]))
    t2 = call("run_command", command="Stitch")
    if "Convert" in t2:
        t2 = call("send_input", text="Convert")
        t2 += call("run_command", command="Stitch") if "plain geometry" in t2 else ""
    call("run_command", command="SubDModeObject")
    one = shown()
    check(len(one) == 1 and faces(one[0]["id"]) == 792, "the two halves stitched: one SubD of 792 faces", (t2, one))

    c, first, said = membrane(one[0]["id"])
    check(faces(c) == 792 and "kept as they are" in first, "Membrane on the stitched one: 792 faces (was four times as many)", (first, said))
    call("run_command", command="Zoom Extents")
    picture("membrane_again")

    size = shown()[-1]["size"]
    call("select", ids=[c])
    t = call("run_command", command="Scale1D 0,0,0 1,0,0 2,0,0")
    now = shown()[-1]["size"]
    check(abs(now[0] - 2 * size[0]) < 1e-3 and abs(now[1] - size[1]) < 1e-3 and "changed: id %d" % c in t, "Scale1D: twice as long along x (was: nothing changed, nothing said)", (size, now, t))
    d, first, said = membrane(c)
    check(faces(d) == 792 and "kept as they are" not in first, "the scaled membrane opens again as itself: 792 faces", (first, said))
    check(abs(shown()[-1]["size"][0] - now[0]) < 1e-2 * now[0], "and at its scaled size", shown()[-1]["size"])

    # The user's second report, 2026-12-26: after any SubD command the grid in Membrane was twice as fine ("细分一次"),
    # and Membrane's own Bridge had no way to set the segments or to see which way round the two edges are joined.
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    call("run_command", command="SubDPlane XFaces 9 YFaces 9 0,0,0 90,90,0")
    e, _, said = membrane(shown()[-1]["id"], ["Output=SubD", "Density=8", "ResultDensity=2", "Thickness=0", "KeepObject=No"])
    check(faces(e) == 324, "a SubD plane of 9 x 9: a membrane of 324 faces", said)
    call("run_command", command="SubDModeVertex")
    call("run_command", command="SelID #%d/v150" % e)
    t = call("run_command", command="Move 0,0,0 0,0,6")
    if "Convert" in t:
        t = call("send_input", text="Convert")
        t += call("run_command", command="Move 0,0,0 0,0,6") if "plain geometry" in t else ""
    call("run_command", command="SubDModeObject")
    call("select", ids=[e])
    first = call("run_command", command="Membrane")
    state = call("get_state")
    check("its grid is found again (81 cells)" in first, "a point moved as a SubD, then Membrane: the grid of 81 cells again", (t, first))
    check("ResultDensity=2" in state and "Density=8" in state, "and its settings as they were: ResultDensity=2, Density=8", state[:600])
    call("send_input", key="Enter")
    f = shown()[-1]["id"]
    check(faces(f) == 324, "324 faces still", faces(f))

    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    call("run_command", command="MeshPlane XFaces=4 YFaces=4 0,0,0 100,100,0")
    call("run_command", command="MeshPlane XFaces=4 YFaces=4 150,0,0 250,100,0")
    call("run_command", command="SelAll")
    call("run_command", command="Membrane")
    for w in ["Density=8", "ResultDensity=2", "Tool=Bridge", "WholeEdge=No", "BridgeSegments=0", "100,40,0", "100,60,0", "150,40,0", "150,60,0"]:
        t = call("send_input", text=w)
    check("FlipBridge" in t and "BridgeSegments=0" in t, "sections picked on both edges: FlipBridge and BridgeSegments are offered", t)
    t = call("send_input", text="MakeBridge")
    check("Bridged with 2 rows of faces" in t and "BridgeSegments=2" in t, "bridged: the answer says 2 rows, and how to change them", t)
    t = call("send_input", text="BridgeSegments=4")
    check("Bridged with 4 rows of faces" in t and "BridgeSegments=4" in t, "BridgeSegments=4 right after: the same bridge with 4 rows", t)
    picture("membrane_bridge_4_rows")
    t = call("send_input", text="FlipBridge")
    check("Bridged with 4 rows of faces" in t, "FlipBridge: joined the other way round", t)
    picture("membrane_bridge_other_way")
    t = call("send_input", text="FlipBridge")
    said = call("send_input", key="Enter")
    g = shown()[-1]["id"]
    check(faces(g) == (32 + 2 * 4) * 4 and "A membrane on" in said, "made: (32 + 8) cells, 160 faces", (faces(g), said))
    call("run_command", command="Zoom Extents")
    picture("membrane_bridge_made")
finally:
    inst.stop()

print("%d failed" % failed)
sys.exit(1 if failed else 0)
