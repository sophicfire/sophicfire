#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Panning the viewports with a mouse, as the window system gives the events: the middle button and Shift + right-drag,
in every view, with no command, in a command, in Sculpt and in the balloon lab; Shift + right click without a drag is a
menu (the one-shot snaps while a command runs, else the object's), and never moves the view or counts as Enter.

    python3 tests/mcp/test_view_mouse_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "tutorial_book"))
import shoot  # noqa: E402

failed = 0
VIEWS = ["Top", "Perspective", "Front", "Right"]


def check(ok, what, got=""):
    global failed
    failed += not ok
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "   got: %s" % (got,)))


def main():
    with shoot.Shooter(sys.argv[1], "en", tempfile.mkdtemp(prefix="sfmouse-")) as s:
        def view(name, action, at, **more):
            return s.ask(dict({"cmd": "view", "name": name, "action": action, "at": at, "real": True}, **more), must=False)

        def place(name):
            return view(name, "move", [0, 0, 0]).get("screen") or [0, 0]

        def typed(text):
            s.ask({"cmd": "type", "text": text})
            s.ask({"cmd": "key", "key": "Enter"})

        def running():
            return str(s.ask({"cmd": "state"}).get("running") or "")

        def escape():
            for _ in range(3):
                s.ask({"cmd": "key", "key": "Escape"}, must=False)

        def menus(r):
            return [p for p in r.get("popups", []) if p.get("kind") == "menu"]

        def close():
            s.ask({"cmd": "key", "key": "Escape", "real": True}, must=False)

        def pans(name, how, mods, where):
            a = place(name)
            start = {"screen": [a[0] + 30, a[1] + 40]}
            r = view(name, how, start, to={"screen": [a[0] + 90, a[1] + 65]}, mods=mods)
            b = place(name)
            d = [b[0] - a[0], b[1] - a[1]]
            check(r.get("ok") and abs(d[0] - 60) < 4 and abs(d[1] - 25) < 4,
                  "%s: %s pans %s" % (where, "middle-drag" if how == "mdrag" else "Shift + right-drag", name), (d, r))
            view(name, how, {"screen": [a[0] + 90, a[1] + 65]}, to=start, mods=mods)

        def both(where, views=VIEWS):
            for name in views:
                pans(name, "mdrag", "", where)
                pans(name, "rdrag", "shift", where)

        s.run("Box -4,-4,0 8,8,0 6")
        both("no command")

        typed("Line")
        both("Line running", ["Top", "Perspective"])
        check(running() == "Line", "Line still waits after panning", running())
        a = place("Top")
        r = view("Top", "rclick", {"screen": [a[0] + 50, a[1] + 50]}, mods="shift")
        check("Between" in str(menus(r)), "Shift + right click in a command: the snap menu", r)
        close()
        check(place("Top") == a and running() == "Line", "and the view stays, Line still waits", (place("Top"), running()))
        # The menu took the button's release once, and the view then turned with every move and the middle button did not pan.
        both("after the menu", ["Top", "Perspective"])
        c = place("Perspective")
        view("Perspective", "move", {"screen": [c[0] + 60, c[1] + 40]})
        d = place("Perspective")
        check(abs(c[0] - d[0]) + abs(c[1] - d[1]) < 1, "moving the mouse alone turns nothing", (c, d))
        escape()
        check(running() == "", "the command ended", running())

        r = view("Top", "rclick", [8, 0, 6], mods="shift")
        check("Save as Asset" in str(menus(r)), "Shift + right click on an object, no command: its menu", r)
        close()
        check(running() == "", "and no command is repeated", running())

        # Every modifier with the right button (the user, 2026-12-30: with Control the view went on following the mouse,
        # and Esc did not stop it): after each, moving the mouse alone changes nothing, and a plain right-drag ends too.
        def two(name):
            q = [view(name, "move", p).get("screen") or [0, 0] for p in ([0, 0, 0], [4, 0, 3])]
            return [round(x, 1) for p in q for x in p]

        def moved(a, b):
            d = [y - x for x, y in zip(a, b)]
            return "nothing" if max(map(abs, d)) < 1 else "pans" if abs(d[0] - d[2]) < 1 and abs(d[1] - d[3]) < 1 else "turns"

        for name in ("Top", "Perspective"):
            plain = "pans" if name == "Top" else "turns"
            for mods, does in (("shift", "pans"), ("ctrl", "nothing"), ("cmd", plain), ("alt", plain), ("ctrl+shift", "nothing"),
                               ("cmd+shift", "pans"), ("alt+shift", "pans"), ("", plain)):
                a = two(name)
                near, far = {"screen": [a[0] + 50, a[1] + 40]}, {"screen": [a[0] + 80, a[1] + 60]}
                view(name, "rdrag", near, to=far, mods=mods)
                b = two(name)
                view(name, "move", near)
                view(name, "move", far)
                c = two(name)
                view(name, "rdrag", far, to=near, mods=mods)  # back again: the view stays where the test can see it
                check(moved(a, b) == does and moved(b, c) == "nothing",
                      "%s: %s + right-drag: %s, then the view stays" % (name, mods or "nothing", does), (moved(a, b), moved(b, c), a, b, c))
        escape()

        typed("BalloonLab")
        both("balloon lab", ["Front", "Perspective"])
        escape()

    print("%d failed" % failed)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
