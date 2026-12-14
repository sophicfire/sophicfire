# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39M2b (docs/commands/batch39_plan.md): describe_command walks to the end, and the guides' examples run through
MCP, not only in the core (tests/test_command_guides.cpp gives clicks straight to the command, without the view).

The commands below are called the way tools/eval/command_sweep.py calls them (select, one run_command line, send_input
part= / click= / select), in a test instance of its own (own socket, scratch settings, a scratch Claude Desktop
config; the user's Sophicfire is never touched; the sweep's watchdog stops it above 1.5 GB or at 90 s for a call).
Each must: walk to the end in its structure, finish in the calls (nothing left waiting), and do what its structure /
guide says (point 5), with every input taken.

  - the five examples that clicked on edges or hole walls the view could not hit, now given by index (part=);
  - one or two of each family that got its first example (Sketch, Balloon, mesh parts, hatch, point cloud, clipping, voxel, terrain);
  - view and setting commands that now walk with the structure's stand-in viewport (OrthoAngle, LensLength, SetView);
  - inputs a prompt does not use are no longer recorded as its inputs (Purge, Polygroups).

    python3 tests/mcp/test_batch39m2b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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
    # 4.7: examples given by index now
    "FilletChain", "FilletSrf", "JoinEdge", "MirrorHole", "SketchFollowMe",
    # 3.2 by family
    "SketchPaint", "SketchGrille", "SketchHole", "SketchPolygon", "SketchArc",
    "BalloonArray", "BalloonJoin",
    "WeldEdge", "ExtractMeshFaces",
    "HatchScale", "PointCloudContour", "DisableClippingPlane",
    "VoxelHollow", "TerrainToMesh",
    "OrthoAngle", "LensLength", "SetView",
    # 4.5
    "Purge", "Polygroups",
]

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
out = tempfile.mkdtemp(prefix="m2b-sweep-")
sock = "/tmp/m2b-t-%d.sock" % os.getpid()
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
    bad = [c for c in ("1", "4", "5") if p.get(c) is False]
    ok = x.get("schema_walked_to_end") and not bad and not x.get("left_waiting")
    print(("ok   " if ok else "FAIL ") + n + ("" if ok else ": points %s, why %s, classes %s" % (bad, x.get("why"), x.get("classes"))))
    failed += 0 if ok else 1
print("%d of %d failed" % (failed, len(COMMANDS)))
sys.exit(1 if failed else 0)
