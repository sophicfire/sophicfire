# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-28 (the user: dimensions on an elevation do not work well in Perspective, and a dimension's own lines cannot be
snapped to; docs/commands/dim_linear.md, section 7). A test instance on screen with the mouse moved and clicked in its
Perspective view (own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):
a wall with shelves dimensioned as on an elevation.

    python3 tests/mcp/test_dim_perspective_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [folder for pictures]
"""
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "tutorial_book"))
import shoot  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..", "build/Sophicfire.app/Contents/MacOS/Sophicfire")
pictures = sys.argv[2] if len(sys.argv) > 2 else None
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:600]))
    failed += 0 if ok else 1


with shoot.Shooter(app, "en", tempfile.mkdtemp(prefix="dndim-")) as s:
    K = 0.25  # the lengths below, made smaller: the numbers (2.5 high) can be read in the pictures

    def mouse(at, action="click"):
        return s.ask({"cmd": "view", "name": "Perspective", "action": action, "at": [K * c for c in at]})

    def camera(eye, target, lens):
        s.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": [K * c for c in eye], "target": [K * c for c in target], "lens": lens})

    def start(name):
        s.run("SelNone")
        s.ask({"cmd": "type", "text": name})
        s.ask({"cmd": "key", "key": "Enter"})

    def dims():
        return [o for o in s.objects() if "Dim" in o["kind"]]

    def readout():
        return " ".join(w.get("text", "") for w in s.ask({"cmd": "ui"})["statusBar"] if w["name"] == "readout")

    def picture(name):
        if pictures:
            r = s.ask({"cmd": "screenshot"}, must=False)
            if r.get("png"):
                s.save_png(r, os.path.join(pictures, name + ".png"))

    def last_box():
        o = dims()[-1]
        return [c / K for c in o["min"]], [c / K for c in o["max"]]

    def near(a, b, tol=1.0):
        return abs(a - b) <= tol

    # A wall 220 wide, 160 high at y = 100 (its front face), with a cabinet in front.
    s.run("Box 0,25,0 55,26,0 40")
    s.run("Box 15,5,0 25,12.5,0 17.5")
    s.run("SelNone")
    camera([-120, -320, 150], [105, 95, 85], 35)

    # Its width: the two top corners snapped to, the line where the mouse is, 18 above the wall.
    start("Dim")
    mouse([0, 100, 160])
    mouse([220, 100, 160])
    mouse([100, 100, 178], "move")
    picture("1_width_preview")
    mouse([100, 100, 178])
    lo, hi = last_box()
    check(len(dims()) == 1 and near(lo[1], 100, 0.1) and near(hi[1], 100, 0.1), "the width stands in the wall's plane", (lo, hi))
    check(near(lo[0], 0) and near(hi[0], 220) and hi[2] >= 178, "it is where the mouse was", (lo, hi))

    # Its height, beside it on the left.
    start("Dim")
    mouse([0, 100, 0])
    mouse([0, 100, 160])
    mouse([-20, 100, 60], "move")
    picture("2_height_preview")
    mouse([-20, 100, 60])
    lo, hi = last_box()
    check(len(dims()) == 2 and near(lo[1], 100, 0.1) and near(hi[1], 100, 0.1) and lo[0] < -19, "the height stands beside the wall", (lo, hi))

    # A part of the width, its line brought level with the first one's by snapping to it.
    start("Dim")
    mouse([0, 100, 160])
    mouse([110, 100, 160])
    mouse([220, 100, 178])
    lo, hi = last_box()
    check(len(dims()) == 3 and near(lo[1], 100, 0.1), "the third stands there too", (lo, hi))
    # A line drawn along the first dimension's line: its ends are the dimension line's.
    start("Line")
    mouse([0.4, 100, 178.3])
    mouse([219.6, 100, 177.8])
    line = {k: [c / K for c in v] if k in ("min", "max") else v for k, v in s.objects()[-1].items()}
    check("Curve" in line["kind"] and near(line["min"][2], 178, 0.01) and near(line["max"][2], 178, 0.01) and near(line["min"][0], 0, 1e-3)
          and near(line["max"][0], 220, 1e-3), "a line snaps to the dimension line's ends", line)

    # Above the horizon (the sky): the dimension is still shown and placed.
    camera([-60, -260, 20], [105, 95, 95], 28)
    start("Dim")
    mouse([0, 100, 160])
    mouse([220, 100, 160])
    mouse([100, 100, 200], "move")
    check("55.00" in readout(), "it is shown there before the click", readout())
    picture("3_against_the_sky")
    mouse([100, 100, 200])
    lo, hi = last_box()
    check(len(dims()) == 4 and hi[2] >= 200 and near(lo[1], 100, 0.1), "against the sky too", (lo, hi))

    # On the ground: flat; Tab: upright.
    camera([-120, -320, 150], [105, 95, 85], 35)
    start("Dim")
    mouse([60, 20, 0])
    mouse([100, 20, 0])
    mouse([80, 5, 0])
    lo, hi = last_box()
    check(len(dims()) == 5 and near(hi[2], 0, 0.01) and near(lo[2], 0, 0.01), "a length on the ground lies flat", (lo, hi))
    start("Dim")
    mouse([60, 20, 70])
    mouse([100, 20, 70])
    s.ask({"cmd": "key", "key": "Tab"}, must=False)
    st = s.ask({"cmd": "state"})
    check("Plane=Flat" in str(st), "Tab lays it flat", st.get("prompt"))
    mouse([80, 10, 70])
    lo, hi = last_box()
    check(len(dims()) == 6 and near(lo[2], 70, 0.01) and near(hi[2], 70, 0.01), "flat at the points' height", (lo, hi))
    picture("4_all")

    # The user's picture: the short top edge of a block. Its line is pulled out level, over the ground, with nothing to
    # snap to there; pulled up, it stands.
    s.run("SelAll")
    s.run("Delete")
    s.run("Box 0,0,0 77.5,150,0 326.6")
    s.run("SelNone")
    camera([-380, -700, 1900], [150, 300, 1250], 32)
    start("Dim")
    mouse([0, 0, 1306.4])
    mouse([310, 0, 1306.4])
    mouse([150, -150, 1306.4], "move")
    picture("5_level_preview")
    mouse([150, -150, 1306.4])
    lo, hi = last_box()
    check(near(lo[2], 1306.4, 0.1) and near(hi[2], 1306.4, 0.1) and lo[1] < -140, "the top edge's length goes out level in front", (lo, hi))
    start("Dim")
    mouse([310, 0, 1306.4])
    mouse([310, 600, 1306.4])
    mouse([460, 300, 1306.4])
    lo, hi = last_box()
    check(near(lo[2], 1306.4, 0.1) and near(hi[2], 1306.4, 0.1) and hi[0] > 455, "and beside it", (lo, hi))
    start("Dim")
    mouse([0, 0, 1306.4])
    mouse([310, 0, 1306.4])
    mouse([150, 0, 1450])
    lo, hi = last_box()
    check(near(lo[1], 0, 0.1) and near(hi[1], 0, 0.1) and hi[2] >= 1445, "pulled up it stands", (lo, hi))

    # Its control points: the line's end dragged farther out, then a measured point.
    level = dims()[0]["id"]

    def drag(a, b):
        s.ask({"cmd": "view", "name": "Perspective", "action": "drag", "at": [K * c for c in a], "to": [K * c for c in b]})

    s.run("SelNone")
    s.select([level])
    s.run("PointsOn")
    picture("6_points")
    drag([310, -150, 1306.4], [310, -260, 1306.4])
    o = [o for o in dims() if o["id"] == level][0]
    check(near(o["min"][1] / K, -260, 15) and near(o["min"][2] / K, 1306.4, 0.1), "the line's end dragged: the line follows, level", o)
    drag([310, 0, 1306.4], [200, 0, 1306.4])
    o = [o for o in dims() if o["id"] == level][0]
    check(near(o["max"][0] / K, 200, 12), "a measured point dragged: the dimension is shorter", o)
    picture("7_dragged")
    # The one standing: its line pulled up in this view too (over the ground plane it could not be).
    up = dims()[2]["id"]
    s.run("PointsOff")
    s.select([up])
    s.run("PointsOn")
    drag([310, 0, 1450], [330, 0, 1600])
    o = [o for o in dims() if o["id"] == up][0]
    check(near(o["max"][2] / K, 1600, 15) and near(o["min"][1], 0, 0.01) and near(o["max"][1], 0, 0.01), "a standing one's line dragged up", o)
    s.run("PointsOff")
    s.run("SelNone")
    picture("8_standing_dragged")

print("%d failed" % failed)
sys.exit(1 if failed else 0)
