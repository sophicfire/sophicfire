#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""BalloonLab in a real window, with real key presses (docs/commands/balloon.md, 修正 2026-12-29): Cmd+Z with the panel's
number field holding the keys, after leaving the lab and after Convert; Mirror from the menu and the panel; Symmetry.

    python3 tests/mcp/test_balloon_lab_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [folder for pictures]
"""
import os
import re
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "tutorial_book"))
import shoot  # noqa: E402

failed = 0


def check(ok, what, got=""):
    global failed
    failed += not ok
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "   got: %s" % (got,)))


def main():
    app = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else None
    if out:
        os.makedirs(out, exist_ok=True)
    with shoot.Shooter(app, "en", tempfile.mkdtemp(prefix="sfbal-")) as s:
        def typed(text):
            s.ask({"cmd": "type", "text": text})
            return s.ask({"cmd": "key", "key": "Enter"})

        def press(name):
            return s.ask({"cmd": "press", "target": name, "window": "main"})

        def key(k):
            return s.ask({"cmd": "key", "key": k, "real": True}, must=False)

        def state():
            return s.ask({"cmd": "state"})

        def running():
            return str(state().get("running") or "")

        def prompt():
            return str(state().get("prompt") or "")

        def said():
            h = s.ask({"cmd": "history"})
            lines = h.get("lines") or h.get("text", "").splitlines()
            return [x for x in lines if not x.startswith("[AI]")]

        def pic(name):
            if out:
                s.save_png(s.ask({"cmd": "screenshot"}), os.path.join(out, name + ".png"))

        def lab_count():
            """Left and entered again, which says how many there are and keeps the lab's undo and redo."""
            press("balloonLeave")
            press("balloonStartLab")
            return int(re.findall(r"goes on with its (\d+) balloon", "\n".join(said()))[-1])

        s.run("BalloonPanel")
        press("balloonStartLab")
        press("balloonLabDraw")
        for p in ("3,1,0", "6,5,0", "9,2,0"):
            typed(p)
        s.ask({"cmd": "key", "key": "Enter"})
        check(running() == "BalloonLab", "a tube drawn in the lab", running())

        # The radius changed in its field, the keys still there: Cmd+Z is the balloons'.
        s.ask({"cmd": "set", "target": "balloonRadius", "window": "main", "value": 1.0})
        s.ask({"cmd": "click", "target": "balloonRadius", "window": "main", "real": True})
        s.ask({"cmd": "set", "target": "balloonRadius", "window": "main", "value": 1.5})
        before = prompt()
        r = key("cmd+z")
        check("Undone (in the lab)." in said()[-1], "Cmd+Z in the panel's number field undoes in the lab", (r, said()[-2:]))
        check(prompt() != before, "the radius goes back with it", prompt())

        # Mirror from the menu: a line in the view, the lab goes on.
        s.ask({"cmd": "menu", "path": ["Transform", "Mirror"]})
        check(running() == "BalloonLab" and "mirror line" in prompt(), "Transform > Mirror asks for a line in the lab", (running(), prompt()))
        typed("0,0,0")
        pic("1_mirror_end")
        typed("0,5,0")
        check("1 balloon mirrored." in said()[-1], "the selected balloon mirrored", said()[-2:])
        pic("2_mirrored")
        check(lab_count() == 2, "two balloons in the lab")
        key("cmd+z")
        check(lab_count() == 1, "Cmd+Z takes the mirrored one away")
        key("cmd+shift+z")
        press("balloonMirrorLine")
        check("mirror" in prompt().lower(), "the panel's Across a line button asks too", prompt())
        s.ask({"cmd": "key", "key": "Escape"})
        check(running() == "BalloonLab", "Esc ends Mirror, not the lab", running())
        n = lab_count()

        # Left, then Cmd+Z: the lab's last step, in the lab again.
        press("balloonLeave")
        check(running() == "", "the lab left", running())
        key("cmd+z")
        check(running() == "BalloonLab" and "Undone (in the lab)." in said()[-1], "Cmd+Z right after leaving goes on in the lab",
              (running(), said()[-2:]))
        key("cmd+shift+z")
        check(lab_count() == n, "and Redo", n)

        # Convert undone: the balloons are the lab's again; redone: objects again.
        press("balloonConvert")
        made = len(s.objects())
        check(made == 2 * n and running() == "", "Convert makes them objects", made)
        key("cmd+z")
        check(len(s.objects()) == 0 and running() == "BalloonLab", "Cmd+Z after Convert opens the lab again", (len(s.objects()), running()))
        pic("3_convert_undone")
        key("cmd+shift+z")
        check(len(s.objects()) == made and running() == "", "Redo converts again", (len(s.objects()), running()))
        key("cmd+z")
        check(lab_count() == n, "undone again, all of them are there")

        # Symmetry: both sides drawn, dragged and undone together, with the mouse in the Front view.
        def mouse(action, at, **k):
            return s.ask(dict({"cmd": "view", "name": "Front", "action": action, "at": at}, **k))

        def symmetry():
            return re.search(r"Symmetry=(\w+)", prompt()).group(1)

        press("balloonSymmetryX")
        check(symmetry() == "X", "the panel's X button turns symmetry on", prompt())
        press("balloonLabDraw")
        typed("Plane=XZ")
        n = lab_count()
        press("balloonLabDraw")
        for p in ([20, 0, 20], [26, 0, 26], [32, 0, 20]):
            mouse("click", p)
        pic("4_symmetry_drawing")
        s.ask({"cmd": "key", "key": "Enter"})
        check("with its mirror image" in said()[-1], "a tube drawn on one side is made on both", said()[-2:])
        mouse("drag", [32, 0, 20], to=[36, 0, 10])
        pic("5_symmetry_dragged")
        press("balloonConvert")
        check(len(s.objects()) == made + 4, "both converted", len(s.objects()))
        key("cmd+z")
        key("cmd+z")  # the drag, both sides at once
        key("cmd+z")  # the two tubes
        check(lab_count() == n, "Cmd+Z takes both away", n)
        press("balloonSymmetryX")
        check(symmetry() == "None", "and off again", prompt())
    print("%d failed" % failed)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
