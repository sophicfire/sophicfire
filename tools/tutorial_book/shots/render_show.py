#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The pictures of the render window chapter's sections on presentations and the Presentation Board
(docs/tutorials/book/<lang>/sophicfire-render.md): a building of brick, five stops in two sections, the list of stops,
the board and the window that exports the storyboard as a PDF.

    python3 tools/tutorial_book/shots/render_show.py [--app PATH] [--lang zh|en]

Pictures: <lang>/render/show_window.png, <lang>/render/board.png, <lang>/render/board_pdf.png
"""
import argparse
import os
import struct
import sys
import tempfile
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
import png8  # noqa: E402
import shoot  # noqa: E402

APP = os.path.join(shoot.REPO, "build/Sophicfire.app/Contents/MacOS/Sophicfire")
VIEWS = {  # the camera and its target, mm; the names per language
    "square": ("广场上看", "From the square", [46000, -34000, 7000], [12000, 5000, 8500]),
    "air": ("从空中看", "From the air", [47000, -40000, 36000], [12000, 6000, 7000]),
    "corner": ("街角", "Street corner", [35000, -15000, 1700], [15000, 5000, 7600]),
    "front": ("正立面", "The front", [12000, -36000, 6000], [12000, 0, 8800]),
    "night": ("傍晚", "Evening", [35000, -20000, 1700], [13000, 5000, 8000]),
}
STOPS = [  # view, title, caption, section, the rest
    ("square", ("街角的楼", "A building on the corner"), ("五层住宅，下面是商店", "Homes on five floors, shops below"), 0, {}),
    ("air", ("体量", "The volume"), ("一整块，四面都临街", "One block, a street on every side"), 0, {"sun": 10}),
    ("corner", ("入口", "The entrance"), ("人站在街角看到的样子", "As it looks from the corner"), 0, {"sun": 14}),
    ("front", ("阳台", "Balconies"), ("每户一个，朝南", "One for each home, facing south"), 0, {"transition": "cut"}),
    ("night", ("夜里", "At night"), ("商店和家里都亮着灯", "Lights on in the shops and the homes"), 1, {"scene": "Night", "transition": "fade", "animate": "dolly"}),
]
SECTIONS = [("白天", "By day"), ("晚上", "In the evening")]


def edge_of_page(rows, bpp):
    """Where the scene ends and the panel begins: 8 points left of the long upright line of the panel's list of stops."""
    for x in range(len(rows[0]) // bpp // 2, len(rows[0]) // bpp):
        if all(r[x * bpp] < 225 for r in rows[150:450]):
            return x - 16
    raise SystemExit("the list of stops was not found in the window's picture")


def put_scene(window, scene, top):
    """A window's own picture leaves the web page white: the scene's picture is laid into it, from the row top on."""
    _, _, wb, wide = png8.read(window)
    sw, sh, sb, rows = png8.read(scene)
    for y in range(sh):
        line = bytearray(sw * wb)
        for c in range(3):
            line[c::wb] = rows[y][c::sb]
        if wb == 4:
            line[3::4] = b"\xff" * sw
        wide[top + y][:sw * wb] = line
    head = struct.pack(">IIBBBBB", len(wide[0]) // wb, len(wide), 8, 6 if wb == 4 else 2, 0, 0, 0)
    raw = b"".join(b"\0" + bytes(r) for r in wide)
    with open(window, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + png8.chunk(b"IHDR", head) + png8.chunk(b"IDAT", zlib.compress(raw, 9)) + png8.chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--app", default=APP)
    ap.add_argument("--lang", choices=("zh", "en"), default="zh")
    a = ap.parse_args()
    k = 0 if a.lang == "zh" else 1
    folder = os.path.join(shoot.IMG, a.lang, "render")
    with shoot.Shooter(a.app, a.lang, tempfile.mkdtemp(prefix="sfshow-")) as s:
        def rw(**q):
            r = s.ask(dict({"cmd": "render_window"}, **q), must=False)
            if not r.get("ok"):
                raise SystemExit("%s: %s" % (q, r))
            return r

        def press(target, window):
            return s.ask({"cmd": "press", "window": window, "target": target}, must=False)

        def picture(window, name):
            path = os.path.join(folder, name)
            s.save_png(s.ask({"cmd": "screenshot", "window": window}), path)
            print(path)

        s.run("Rectangle 0,0 24000,15000")
        s.run("SelLast\nExtrudeCrv Solid=Yes 18000\nSelNone")
        s.ask({"cmd": "select", "ids": [s.ids()[-1]]})
        s.run("BuildingFromMass Enter")
        s.run("SelNone")
        walls = [o["id"] for o in s.objects() if "wall" in str(o.get("name", "")).lower() + str(o.get("layer", "")).lower()
                 and "curtain" not in str(o).lower()]
        for v in VIEWS.values():
            s.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": v[2], "target": v[3], "lens": 35})
            s.run('NamedView Save "%s"' % v[k])
        rw(op="open")
        rw(op="material", ids=walls, material="red brick")
        rw(op="set_scene", scene="Daylight")
        for view, title, caption, section, rest in STOPS:
            rw(op="show", action="add", view=VIEWS[view][k], title=title[k], caption=caption[k], section=SECTIONS[section][k], **rest)
        time.sleep(1)
        s.run("PresentationBoard")
        time.sleep(1.5)
        press("boardUpdate", "presentationBoard")
        time.sleep(1.5)
        picture("presentationBoard", "board.png")
        t = threading.Thread(target=lambda: press("boardExport", "presentationBoard"))   # answered when the window closes
        t.start()
        time.sleep(2)
        s.ask({"cmd": "set", "window": "boardExportDialog", "target": "sheetProject", "value": ("街角的楼", "Corner building")[k]}, must=False)
        time.sleep(1)
        picture("boardExportDialog", "board_pdf.png")
        s.ask({"cmd": "press", "window": "boardExportDialog", "target": ("取消", "Cancel")[k]}, must=False)
        t.join(20)
        name = ("渲染窗口", "Render Window")[k]
        press("renderShow", name)   # the list of stops beside the scene
        rw(op="show", action="goto", index=1, seconds=4)
        time.sleep(1.5)
        picture(name, "show_window.png")
        path = os.path.join(folder, "show_window.png")
        w, h, bpp, rows = png8.read(path)
        top, right = 70, edge_of_page(rows, bpp)
        scene = os.path.join(s.inst.scratch, "scene.png")
        s.save_png(rw(op="screenshot", width=right // 2 * 2, height=(h - top) // 2 * 2), scene)
        put_scene(path, scene, top)
        shoot.scale(path, 1300)
        for other in ("board.png", "board_pdf.png"):
            shoot.scale(os.path.join(folder, other), 1400)


if __name__ == "__main__":
    main()
