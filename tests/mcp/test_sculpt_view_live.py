# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card SCULPT-AI-P (docs/commands/sculpt_ai.md, section 11), live, in a windowed test instance of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):

- as the sculpting begins one view fills the area (the Perspective view here), and it stays so when Sculpt ends;
- a stroke paints only the view it is in, at every move;
- what the view shows during a stroke (only the moved points sent to the graphics card) is what it shows once Sculpt
  has ended and the whole mesh is sent again: the two pictures agree, and both differ from the picture before;
- with four views asked for again during Sculpt, a stroke in one view paints only that view until the button comes up;
  another view, left behind for the whole stroke, then shows the same as after Sculpt.

    python3 tests/mcp/test_sculpt_view_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import base64
import os
import struct
import sys
import tempfile
import zlib

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnsculptview-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dnsv-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def pixels(png):
    """A PNG's rows of bytes (8 bits a channel, not interlaced), its width, height and bytes a pixel."""
    assert png[:8] == b"\x89PNG\r\n\x1a\n"
    at, data, w, h, bpp = 8, b"", 0, 0, 4
    while at < len(png):
        n, kind = struct.unpack(">I4s", png[at:at + 8])
        body = png[at + 8:at + 8 + n]
        if kind == b"IHDR":
            w, h, depth, colour, _, _, lace = struct.unpack(">IIBBBBB", body)
            assert depth == 8 and lace == 0 and colour in (2, 6)
            bpp = 3 if colour == 2 else 4
        elif kind == b"IDAT":
            data += body
        at += 12 + n
    raw, rows, prev, line = zlib.decompress(data), [], bytearray(w * bpp), w * bpp
    for y in range(h):
        f = raw[y * (line + 1)]
        row = bytearray(raw[y * (line + 1) + 1:(y + 1) * (line + 1)])
        for i in range(line):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                row[i] = (row[i] + a) & 255
            elif f == 2:
                row[i] = (row[i] + b) & 255
            elif f == 3:
                row[i] = (row[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                row[i] = (row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(row)
        prev = row
    return rows, w, h, bpp


def differ(a, b):
    """The share of the picture's pixels that differ clearly (a channel by more than 24 of 255)."""
    ra, w, h, bpp = pixels(a)
    rb, w2, h2, bpp2 = pixels(b)
    if (w, h, bpp) != (w2, h2, bpp2):
        return 1.0
    n = 0
    for y in range(h):
        x, y2 = ra[y], rb[y]
        if x == y2:
            continue
        for i in range(0, w * bpp, bpp):
            if abs(x[i] - y2[i]) > 24 or abs(x[i + 1] - y2[i + 1]) > 24 or abs(x[i + 2] - y2[i + 2]) > 24:
                n += 1
    return n / float(w * h)


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=False).start()
mcp = None
try:
    mcp = evallib.Mcp(app, sock, scratch)
    call = mcp.call

    def ctl(req, timeout=120):
        return evallib.ask(sock, req, timeout=timeout)

    def shown():
        return sorted(v["title"] for v in ctl({"cmd": "look"}).get("viewports", []) if v.get("shown"))

    def shot(view):
        r = ctl({"cmd": "screenshot", "view": view, "display": "as_is"})
        return base64.b64decode(r["png"]) if r.get("png") else b""

    def stroke(view, at, to):
        return ctl({"cmd": "view", "name": view, "action": "drag", "at": at, "to": to, "timed": True})

    def painted(r):
        """The views painted at the stroke's moves (every view is painted as the button goes down and when it comes up)."""
        return sorted(k for k, v in r.get("stages_ms", {}).items() if v.get("paints", 0) > 2)

    SCULPT = "Sculpt Brush=Clay Radius=2 Strength=100 Symmetry=Off DynamicTopology=Off"

    text, err = call("run_command", {"command": "MeshSphere VerticalFaces=300 AroundFaces=300 0,0,0 10"})
    check(not err, "a mesh ball made", text)
    call("select", {"ids": [1]})
    call("run_command", {"command": "TriangulateMesh"})
    call("select", {"ids": [1]})
    check(shown() == ["Front", "Perspective", "Right", "Top"], "four views before Sculpt", shown())

    text, err = call("run_command", {"command": SCULPT})
    check(not err, "Sculpt entered", text)
    check(shown() == ["Perspective"], "as the sculpting begins one view fills the area: the Perspective view", shown())
    before = shot("Perspective")
    check(len(before) > 1000, "a picture of the view before the strokes")
    check(shown() == ["Perspective"], "the picture left the one view as it was", shown())

    # Strokes over the top of the ball, in the one view.
    moves = []
    for k in range(5):
        y = -5 + 2.5 * k
        r = stroke("Perspective", [-5, y, 8.5], [5, y + 1, 8.5])
        check(len(r.get("handled_ms", [])) >= 12, "stroke %d made in the Perspective view" % (k + 1), str(r)[:300])
        check(painted(r) == ["Perspective"], "stroke %d painted only the Perspective view" % (k + 1), painted(r))
        h, p = r.get("handled_ms", []), r.get("painted_ms", [])
        moves += [a + b for a, b in zip(h[1:-1], p[1:-1])]
    if moves:
        print("     a move (handled and painted) %.1f ms on average, %.1f ms at most, 180,000 faces" % (sum(moves) / len(moves), max(moves)))
    during = shot("Perspective")
    text, err = call("send_input", {"key": "Enter"})
    check(not err, "Sculpt ended", text)
    check(shown() == ["Perspective"], "the one view stays when Sculpt ends (four views are the user's to ask for)", shown())
    # The same view again as it was during the strokes (Sculpt's panel and the one view), now with the whole mesh sent.
    call("select", {"ids": [1]})
    text, err = call("run_command", {"command": SCULPT})
    check(not err and shown() == ["Perspective"], "Sculpt entered again, one view", shown())
    after = shot("Perspective")
    changed, same = differ(before, during), differ(during, after)
    print("     the picture changed by the strokes over %.2f%% of its pixels; during Sculpt and after it differ over %.3f%%" % (100 * changed, 100 * same))
    check(changed > 0.003, "the strokes show in the view while sculpting", changed)
    check(same < 0.002 and same * 3 < changed, "what the view showed during the strokes is what it shows after Sculpt (the whole mesh sent again)", same)

    # Four views asked for again during Sculpt: a stroke in the Top view paints only it; the Perspective view, left
    # behind for the whole stroke, shows the result when asked.
    r = stroke("Top", [-6, -6, 0], [6, -5, 0])  # naming a view the layout hides shows the four again
    check(shown() == ["Front", "Perspective", "Right", "Top"], "a view named that was hidden: four views again", shown())
    r = stroke("Top", [-6, 6, 0], [6, 7, 0])
    check(len(r.get("handled_ms", [])) >= 12, "a stroke in the Top view with four views shown", str(r)[:300])
    check(painted(r) == ["Top"], "with four views shown the stroke painted only the view it is in", painted(r))
    r = stroke("Top", [-7, 1, 0], [7, 2, 0])
    check(painted(r) == ["Top"], "and so did the next", painted(r))
    behind = shot("Perspective")
    text, err = call("send_input", {"key": "Enter"})
    check(not err, "Sculpt ended again", text)
    check(shown() == ["Front", "Perspective", "Right", "Top"], "the four views the user asked for stay", shown())
    call("select", {"ids": [1]})
    text, err = call("run_command", {"command": SCULPT})
    check(not err, "Sculpt entered once more", text)
    ctl({"cmd": "view", "name": "Top", "action": "move", "at": [0, 0, 0]})  # the four views again, as during the strokes
    check(shown() == ["Front", "Perspective", "Right", "Top"], "the same four views as during the strokes", shown())
    final = shot("Perspective")
    left = differ(behind, final)
    print("     the view left behind and the same view after Sculpt differ over %.3f%% of the pixels" % (100 * left))
    check(left < 0.002, "a view left behind during strokes shows the same as after Sculpt once it is painted", left)
finally:
    if mcp:
        mcp.close()
    try:
        inst.quit()
    except Exception:
        pass
    inst.stop()

print("%s: %d failed" % (os.path.basename(__file__), failed))
sys.exit(1 if failed else 0)
