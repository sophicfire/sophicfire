#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card N-D (docs/commands/node_editor_gh.md, "几何上的问题"), the parts that are MCP behaviour, each in a watched test
instance of its own (one at a time; killed above 1.5 GB, 90 s a call):

  parts  Delete and ExtractSrf use the faces picked with select_parts.
  open   At the Full permission -Open (a file command that only reads) runs without a question; -SaveAs (writes) is still
         asked; below Full both are refused.

    python3 tests/mcp/test_node_geometry.py build/Sophicfire.app/Contents/MacOS/Sophicfire [case ...]

Not part of ctest: it opens DNURBS windows (about half a minute).
"""
import json
import os
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib as ev  # noqa: E402
from test_node_limits import Watched  # noqa: E402

ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
failures = []


def check(cond, what):
    print(("PASS " if cond else "FAIL ") + what)
    if not cond:
        failures.append(what)


def tool(m, name, args, timeout=90):
    r = m.rpc("tools/call", {"name": name, "arguments": args}, timeout=timeout)
    c = r.get("result", {}).get("content", [{}])
    return c[0].get("text", "") if c else json.dumps(r)


def scene(w):
    return ev.ask(w.sock, {"cmd": "scene"}, timeout=90).get("objects", [])


def faces_of(w, oid):
    for d in ev.ask(w.sock, {"cmd": "object", "ids": [oid]}, timeout=90).get("objects", []):
        return d.get("faces")
    return None


def case_parts(app):
    w = Watched(app, "parts", tier="Modeling")
    m = ev.Mcp(app, w.sock, w.dir)
    try:
        tool(m, "run_command", {"command": "Box 0,0,0 10,10,0 5"})
        objs = scene(w)
        box = objs[0]["id"] if objs else 0
        text = tool(m, "select_parts", {"id": box, "faces": [0, 1]})
        check('"ok"' in text or "picked" in text.lower() or "faces" in text, "parts: select_parts picks faces 0 and 1 (%s)" % text[:80])
        text = tool(m, "run_command", {"command": "Delete"})
        check("2 faces deleted" in text, "parts: Delete deletes the 2 picked faces (%s)" % text[:120].replace("\n", " "))
        check(len(scene(w)) == 1 and faces_of(w, box) == 4, "parts: the box is left with 4 faces (%s)" % faces_of(w, box))
        tool(m, "select_parts", {"id": box, "faces": [0]})
        text = tool(m, "run_command", {"command": "ExtractSrf"})
        check("1 surface extracted" in text and len(scene(w)) == 2,
              "parts: ExtractSrf takes the picked face at once (%s)" % text[:120].replace("\n", " "))
    finally:
        m.close()
        w.close()
    check(not w.killed, "parts: memory stayed under the limit (peak %.0f MB)" % w.peak)


def case_open(app):
    src = os.path.join(ROOT, "examples", "fillet_chamfer_curves_before.3dm")
    w = Watched(app, "open", tier="Full")
    m = ev.Mcp(app, w.sock, w.dir)
    try:
        path = os.path.join(w.dir, "in.3dm")
        shutil.copy(src, path)
        t0 = time.time()
        text = tool(m, "run_command", {"command": "-Open %s" % path})
        took = time.time() - t0
        check("asking the user" not in text and took < 15 and len(scene(w)) > 0,
              "open: -Open at Full runs without a question in %.1f s (%d objects; %s)" % (took, len(scene(w)), text[:100].replace("\n", " ")))
        st = ev.ask(w.sock, {"cmd": "state"})
        check("without asking" in st.get("file_command", ""), "open: state says it ran without asking (%s)" % st.get("file_command"))
        text = tool(m, "run_command", {"command": "-SaveAs %s" % os.path.join(w.dir, "out.3dm")})
        check("asking the user" in text, "open: -SaveAs at Full is still asked (%s)" % text[:100].replace("\n", " "))
        end = time.time() + 20
        while time.time() < end and ev.ask(w.sock, {"cmd": "state"}).get("file_command", "").startswith("waiting"):
            time.sleep(0.2)
        check(not os.path.exists(os.path.join(w.dir, "out.3dm")), "open: unanswered, nothing was written")
    finally:
        m.close()
        w.close()
    w = Watched(app, "open-modeling", tier="Modeling")
    m = ev.Mcp(app, w.sock, w.dir)
    try:
        path = os.path.join(w.dir, "in.3dm")
        shutil.copy(src, path)
        text = tool(m, "run_command", {"command": "-Open %s" % path})
        check("needs Full" in text and len(scene(w)) == 0, "open: below Full -Open is refused (%s)" % text[:100].replace("\n", " "))
    finally:
        m.close()
        w.close()


CASES = {"parts": case_parts, "open": case_open}

if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    app = os.path.abspath(sys.argv[1])
    for name in sys.argv[2:] or list(CASES):
        CASES[name](app)  # one instance at a time
    print("%d failed" % len(failures))
    sys.exit(1 if failures else 0)
