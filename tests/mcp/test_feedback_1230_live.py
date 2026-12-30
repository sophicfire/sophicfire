# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-30, a user's report on 0.5.0 (docs/commands/feedback_0_5_0.md), in test instances of their own:

1. lines further away and drawn later do not cover those in front in the Top view's Wireframe; one sent to the back does go
   under, and undoing that brings it back;
2. a file opened again shows the whole model in every view, also far from the origin.

    python3 tests/mcp/test_feedback_1230_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [folder for pictures]
"""
import base64
import os
import struct
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "tutorial_book"))
import shoot  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..", "build/Sophicfire.app/Contents/MacOS/Sophicfire")
out = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnfb1230-")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)))
    failed += 0 if ok else 1


def pixels(png):
    """The picture's pixels as (r, g, b), 8 bits a channel, not interlaced."""
    at, idat = 8, b""
    while at < len(png):
        n, kind = struct.unpack(">I4s", png[at:at + 8])
        if kind == b"IHDR":
            w, h, _, colour = struct.unpack(">IIBB", png[at + 8:at + 18])
        if kind == b"IDAT":
            idat += png[at + 8:at + 8 + n]
        at += 12 + n
    b = {2: 3, 6: 4}[colour]
    raw, prev, seen = zlib.decompress(idat), bytearray(w * b), []
    for y in range(h):
        f, line = raw[y * (w * b + 1)], bytearray(raw[y * (w * b + 1) + 1:(y + 1) * (w * b + 1)])
        for i in range(w * b):
            l, u, c = line[i - b] if i >= b else 0, prev[i], prev[i - b] if i >= b else 0
            if f == 1: line[i] = (line[i] + l) & 255
            elif f == 2: line[i] = (line[i] + u) & 255
            elif f == 3: line[i] = (line[i] + (l + u) // 2) & 255
            elif f == 4:
                p = l + u - c
                pa, pb, pc = abs(p - l), abs(p - u), abs(p - c)
                line[i] = (line[i] + (l if pa <= pb and pa <= pc else u if pb <= pc else c)) & 255
        prev = line
        seen += [(line[i], line[i + 1], line[i + 2]) for i in range(0, w * b, b)]
    return seen


def count(s, view, display, want, name):
    r = s.ask({"cmd": "screenshot", "view": view, "display": display})
    s.save_png(r, os.path.join(out, name + ".png"))
    return sum(1 for p in pixels(base64.b64decode(r["png"])) if want(p))


blue = lambda p: p[2] > 180 and p[0] < 90 and p[1] < 160    # Layer 04
orange = lambda p: p[0] > 200 and 90 < p[1] < 170 and p[2] < 90  # Layer 02
path = os.path.join(out, "far.3dm")
with shoot.Shooter(app, "en", tempfile.mkdtemp(prefix="dnfb-")) as s:
    s.ask({"cmd": "code", "seconds": 200, "max_objects": 5000, "code":
           "for (let i = 0; i < 5; i++) dn.command(`Line ${5000+i*60},-60,30 ${5030+i*60},60,30`);"
           "for (let i = 0; i <= 400; i++) dn.command(`Line ${4980+i*0.8},-80,0 ${4980+i*0.8},80,0`); return 1;"})
    ids = s.ids()
    s.select(ids[:5]); s.run('ChangeLayer "Layer 04"\nSelNone')
    s.select(ids[5:]); s.run('ChangeLayer "Layer 02"\nSelNone')
    s.run("4ViewZoom")
    wire, shaded = count(s, "Top", "Wireframe", blue, "wireframe"), count(s, "Top", "Shaded", blue, "shaded")
    check(shaded > 500 and wire > 0.8 * shaded, "the ribs are there in Wireframe as in Shaded", (wire, shaded))
    s.select(ids[:5]); s.run("SendToBack\nSelNone")
    n = count(s, "Top", "Wireframe", blue, "sent_back")
    check(n < 0.1 * shaded, "sent to the back: under the lines", n)
    s.run("Undo")
    s.run("SelNone")
    s.ask({"cmd": "save_as", "path": path})


def framed(s, what):
    for v in ("Top", "Front", "Perspective"):
        n = count(s, v, "Wireframe", lambda p: blue(p) or orange(p), what + "_" + v)
        check(n > 300, what + ": the model shows in " + v, n)


with shoot.Shooter(app, "en", tempfile.mkdtemp(prefix="dnfb-")) as s:
    s.run('Open "%s"' % path)
    framed(s, "opened")
print("pictures in", out)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
