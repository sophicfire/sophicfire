# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-27 (the user: about 70 balloons made by one script raised the memory by over 2 GB, the memory guard stopped
it and all of them were taken back). 75 balloons from one run_code in a test instance with its four views on screen
(own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):

1. the run is kept: 75 balloons and their 75 centerlines;
2. the lines on the card come to what the balloons have, not to a copy of every batch for each balloon added (before:
   346 MB at the 49th; now about 45 MB);
3. short balloons too, and their answer does not take 0.6 s a balloon.

    python3 tests/mcp/test_balloon_script_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import os
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "tutorial_book"))
import shoot  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..", "build/Sophicfire.app/Contents/MacOS/Sophicfire")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)))
    failed += 0 if ok else 1


def run(points, what):
    code = ("for (let i = 0; i < 75; i++) { const x = (i % 10) * 14, y = Math.floor(i / 10) * 14;"
            " dn.command(`BalloonTube Radius=2 " + points + " Enter`); } return 1;")
    with shoot.Shooter(app, "en", tempfile.mkdtemp(prefix="dnballoon-")) as s:
        start = s.ask({"cmd": "memory"})["rss_mb"]
        t0 = time.time()
        r = s.ask({"cmd": "code", "code": code, "seconds": 120, "max_objects": 20000}, must=False)
        took = time.time() - t0
        m = s.ask({"cmd": "memory"})
        card = m["caches"]["views on the card"]
        print("     %s: %.1f s, %.0f MB more; on the card: lines %.0f MB, faces %.0f MB" %
              (what, took, m["rss_mb"] - start, card["wires_bytes"] / 1048576.0, card["faces_bytes"] / 1048576.0))
        check(not r.get("error") and m["objects"] == 150, what + ": all 75 balloons made and kept", r.get("error"))
        check(card["wires_bytes"] < 150 * 1048576, what + ": the lines on the card are not kept many times over", card)
        check(took < 40, what + ": done in under 40 s", took)


run("${x},${y},0 ${x+3},${y+4},8 ${x-3},${y+8},16 ${x+2},${y},28", "long balloons")
run("${x},${y},0 ${x+5},${y+3},4 ${x+8},${y},8", "short balloons")
print("%d failed" % failed)
sys.exit(1 if failed else 0)
