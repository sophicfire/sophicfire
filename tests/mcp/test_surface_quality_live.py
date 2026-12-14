# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 34A (docs/commands/ai_freeform.md, "AI 的眼睛"): surface quality as numbers through MCP, against a DNURBS test
instance of its own (its own socket, scratch settings and a scratch Claude Desktop config).

A sphere's curvature; a box with a filleted edge (list_edges' continuity G1 at the fillet, list_faces' fillet with its
radius, check continuity level=G2 failing there); a wavy extruded surface's fairness; get_object's surface structure and
colour; deviation between a surface and a copy moved 0.5.

    python3 tests/mcp/test_surface_quality_live.py [path/to/DNURBS]
"""
import json
import os
import re
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dnurbs-sq-")
sock = os.path.join(scratch, "control.sock")
inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
mcp = evallib.Mcp(app, sock, scratch)
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def call(tool, args=None):
    return mcp.call(tool, args or {})


def rows(text):
    return [json.loads(l) for l in text.splitlines() if l.startswith("{")]


def clear():
    ids = [o["id"] for o in evallib.ask(sock, {"cmd": "scene"}).get("objects", [])]
    if ids:
        call("select", {"ids": ids, "mode": "set"})
        call("run_command", {"command": "Delete"})


def new_id(text):
    m = re.search(r"new: id (\d+)", text) or re.search(r"id (\d+)", text)
    return int(m.group(1)) if m else None


try:
    # ---- A sphere: convex, radius 5 everywhere.
    clear()
    text, err = call("run_command", {"command": "Sphere 0,0,0 5"})
    s = new_id(text)
    text, err = call("check", {"ids": [s], "checks": ["curvature"]})
    r = [x for x in rows(text) if x.get("check") == "curvature"]
    check(not err and r and r[0].get("shape") == "convex" and abs(r[0].get("radius_min", 0) - 5) < 0.01
          and r[0].get("gaussian_sign") == "positive", "sphere: convex, smallest radius 5", text)
    text, err = call("check", {"ids": [s], "min_radius": 6})
    check("FAIL" in text and "tighter than the 6 allowed" in text, "min_radius 6 fails on a radius 5 sphere", text)

    # ---- A box with one edge filleted: G1 along the fillet's sides.
    clear()
    text, err = call("run_command", {"command": "Box 0,0,0 20,10,0 8"})
    b = new_id(text)
    edges = rows(call("list_edges", {"id": b})[0])
    top = [e["index"] for e in edges if abs(e["start"][2] - 8) < 1e-6 and abs(e["end"][2] - 8) < 1e-6
           and abs(e["start"][1]) < 1e-6 and abs(e["end"][1]) < 1e-6]
    check(len(top) == 1 and all(e.get("continuity") == "G0" for e in edges), "a box's edges are all G0", edges)
    call("select_parts", {"id": b, "edges": top})
    text, err = call("run_command", {"command": "FilletEdge Radius=2"})
    for _ in range(3):
        if not evallib.ask(sock, {"cmd": "state"}).get("running"):
            break
        call("send_input", {"key": "Enter"})
    objs = evallib.ask(sock, {"cmd": "scene"}).get("objects", [])
    b = objs[-1]["id"] if objs else b
    edges = rows(call("list_edges", {"id": b})[0])
    g1 = [e for e in edges if e.get("continuity") == "G1"]
    check(len(g1) == 2 and all(e.get("curvature_difference", 0) > 0.9 for e in g1), "fillet: its two sides are G1, curvature differs",
          [(e["index"], e.get("continuity")) for e in edges])
    faces = rows(call("list_faces", {"id": b})[0])
    fil = [f for f in faces if f.get("fillet")]
    check(len(fil) == 1 and fil[0]["type"] in ("fillet", "cylinder") and abs(fil[0].get("radius", 0) - 2) < 0.02,
          "list_faces: the fillet face with radius 2", fil)
    text, err = call("check", {"ids": [b], "checks": ["continuity"], "level": "G2"})
    check(text.startswith("FAIL") and "0 G2, 2 G1, 13 G0" in text and "15 below G2" in text and "flat against radius 2" in text,
          "check continuity level=G2: every seam below (13 sharp edges, the fillet's 2 G1)", text)
    text, err = call("check", {"ids": [b], "checks": ["reflection"]})
    check("continuous, kinked" in text, "reflection: the stripes kink at the fillet", text)

    # ---- A wavy surface: inflections; a flat one: none. get_object's structure and colour.
    clear()
    text, err = call("run_command", {"command": "InterpCrv 0,0,0 10,5,0 20,-5,0 30,5,0 40,-5,0 50,0,0"})
    if evallib.ask(sock, {"cmd": "state"}).get("running"):
        text, err = call("send_input", {"key": "Enter"})
    crv = new_id(text)
    call("select", {"ids": [crv], "mode": "set"})
    text, err = call("run_command", {"command": "ExtrudeCrv 10"})
    w = new_id(text)
    text, err = call("check", {"ids": [w], "checks": ["fairness"]})
    f = [x for x in rows(text) if x.get("check") == "fairness"]
    check(f and f[0].get("inflections", 0) >= 4 and f[0].get("variation", 0) > 0, "wavy surface: inflections and variation", text)
    text, err = call("check", {"ids": [crv], "checks": ["fairness"], "max_inflections": 0})
    check(text.startswith("FAIL") and "more than the 0 allowed" in text, "the wavy curve: max_inflections 0 fails", text)
    text, err = call("get_object", {"id": w})
    check("\"surface\"" in text and "\"degree\"" in text and "\"colour\"" in text and "\"kinks\":0" in text.replace(" ", ""),
          "get_object: surface structure and colour", text)

    # ---- Deviation: the surface against a copy moved 0.5 up.
    call("select", {"ids": [w], "mode": "set"})
    text, err = call("run_command", {"command": "Copy 0,0,0 0,0,0.5"})
    objs = evallib.ask(sock, {"cmd": "scene"}).get("objects", [])
    c = max(o["id"] for o in objs)
    if evallib.ask(sock, {"cmd": "state"}).get("running"):
        call("send_input", {"key": "Escape"})
    text, err = call("check", {"ids": [w], "against": [c], "checks": ["deviation"], "max_deviation": 0.6})
    d = [x for x in rows(text) if x.get("check") == "deviation"]
    check(d and abs(d[0].get("max", 0) - 0.5) < 0.01 and text.startswith("PASS"), "deviation: 0.5 between the surface and its copy", text)
finally:
    mcp.close()
    inst.stop()

print("%s: %d failed" % ("FAIL" if failed else "ok", failed))
sys.exit(1 if failed else 0)
