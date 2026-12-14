# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39M2d (docs/commands/batch39_plan.md): the leftovers of 39M2, called through MCP the way an AI calls them.

  1. guide examples 39M2c listed: TextObject (options), Make2D (a fixed view), InsertEditPoint, RingShank,
     MoveUntrimmedEdge, UnrollSrfUV;
  2. block commands after `select` picked the instance: BlockResetScale, CreateUniqueBlock, BlockEdit, AddObjectsToBlock;
  3. layer on / off counted as a change in the structure: OneLayerOff, OneLayerOn;
  4. command bugs: EndBulge takes a typed point at the curve's end, SketchExtrudeAlong a straight path;
  5. view and construction-plane commands that stopped at a prompt: NamedView, NamedCPlane, MPlane, NudgeCPlane,
     RemoveGuide, ZoomNaked, PlaceCameraAndTarget, PlaceTarget, SetView, BackgroundBitmap.

They are run by tools/eval/command_sweep.py (select, one run_command line, send_input part= / select), in a test
instance of its own (own socket, scratch settings, a scratch Claude Desktop config; the user's Sophicfire is never
touched; the sweep's watchdog stops it above 1.5 GB or at 90 s for a call). Each must walk to the end in its structure,
finish in the calls (nothing left waiting) and pass all five points.

    python3 tests/mcp/test_batch39m2d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "eval"))
import evallib  # noqa: E402

COMMANDS = [
    # 1
    "TextObject", "Make2D", "InsertEditPoint", "RingShank", "MoveUntrimmedEdge", "UnrollSrfUV",
    # 2
    "BlockResetScale", "CreateUniqueBlock", "BlockEdit", "AddObjectsToBlock",
    # 3
    "OneLayerOff", "OneLayerOn",
    # 4
    "EndBulge", "SketchExtrudeAlong",
    # 5
    "NamedView", "NamedCPlane", "MPlane", "NudgeCPlane", "RemoveGuide", "ZoomNaked",
    "PlaceCameraAndTarget", "PlaceTarget", "SetView", "BackgroundBitmap",
]

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
out = tempfile.mkdtemp(prefix="m2d-sweep-")
sock = "/tmp/m2d-t-%d.sock" % os.getpid()
sweep = os.path.join(ROOT, "tools", "eval", "command_sweep.py")
r = subprocess.run([sys.executable, sweep, "--app", app, "--out", out, "--socket", sock, "--redo", "--only", ",".join(COMMANDS)],
                   capture_output=True, text=True, timeout=1800)
print(r.stdout[-4000:])
if r.returncode != 0:
    print(r.stderr[-3000:])
results = {x["name"]: x for x in json.load(open(os.path.join(out, "results.json")))["results"]}
failed = 0
for n in COMMANDS:
    x = results.get(n)
    if not x:
        print("FAIL %s: no record" % n)
        failed += 1
        continue
    p = x.get("pass", {})
    # BlockEdit opens the block for editing: undo stops at its start by design (BlockEditClose Discard leaves it), so
    # its point 3 is not asked for here.
    bad = [c for c in ("1", "2", "3", "4", "5") if p.get(c) is False and not (n == "BlockEdit" and c == "3")]
    ok = x.get("schema_walked_to_end") and not bad and not x.get("left_waiting")
    print(("ok   " if ok else "FAIL ") + n + ("" if ok else ": points %s, why %s, classes %s" % (bad, x.get("why"), x.get("classes"))))
    failed += 0 if ok else 1
print("%d of %d failed" % (failed, len(COMMANDS)))
sys.exit(1 if failed else 0)
