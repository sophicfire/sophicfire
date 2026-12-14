#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58I: the pictures of chapter 34 of the Sophicfire book, scripting and macros
(docs/tutorials/book/<lang>/sophicfire-scripting.md): a macro (a pavilion), a command file (a stair), a JavaScript script
(posts rising toward a point), a Python script (a spiral stair), and the example plugin.

    python3 tools/tutorial_book/shots/scripting.py [--app PATH] [--lang zh|en] [--no-views]

Every example is run for real in a test instance (own_lib: its own socket, a scratch settings folder, a scratch Claude
Desktop config). The macro is put into the scratch settings before the start (the Macros panel reads them there), the
example plugin is copied into the scratch settings' plugins folder, the command files are written in the scratch folder,
and the Python script runs with TMPDIR inside the scratch folder: nothing outside it is written.
"""
import os
import shutil
import subprocess
import time

import own_lib
from own_lib import IMG, REPO, scale

APP_DIR = "scripting"
DIRECTION = (0.56, -0.68, 0.47)  # one direction for every view picture of the chapter (from the south-east, above)

MACRO_TEXT = """# Pavilion: a slab, four columns, a roof
Box 0,0,0 40,30,0 1.5
Cylinder 5,5,1.5 1.2 18
Cylinder 35,5,1.5 1.2 18
Cylinder 5,25,1.5 1.2 18
Cylinder 35,25,1.5 1.2 18
Box -3,-3,19.5 43,33,19.5 2"""

STAIR_TEXT = """# stair.txt: one step, then seven copies, each 8 further and 3 higher
Box 0,0,0 24,8,0 3
SelLast
Copy 0,0,0 0,8,3 0,16,6 0,24,9 0,32,12 0,40,15 0,48,18 0,56,21
SelNone
# the landing at the top
Box -4,64,0 28,84,0 24
"""

BROKEN_TEXT = """# broken.txt
Box 0,0,0 24,8,0 3
SelLast
Cpy 0,0,0 0,8,3
"""

JS_TEXT = """// posts that rise toward one point
const peak = [30, 20, 0];
let n = 0;
for (const i of dn.range(13)) {
  for (const j of dn.range(9)) {
    const p = [i * 5, j * 5, 0];
    const h = 4 + 22 * Math.exp(-dn.distance(p, peak) / 14);
    dn.box([p[0] - 1, p[1] - 1, 0], [p[0] + 1, p[1] + 1, h]);
    n++;
  }
}
print(n + " posts, the tallest at " + peak);
"""

JS_BROKEN = JS_TEXT.replace("dn.box(", "dn.boks(")

PY_TEXT = """import math
import dnurbs

# the newel: a column in the middle
dnurbs.command("Cylinder 0,0,0 2.5 64")
for i in range(20):
    z = i * 3
    dnurbs.command("Box 2,-2.5,%g 16,2.5,%g 1" % (z, z))
    dnurbs.command("SelLast")
    dnurbs.command("Rotate 0,0,0 %g" % (i * 20))
    dnurbs.command("SelNone")

# a handrail through the outer ends of the steps
pts = []
for i in range(20):
    a = math.radians(i * 20)
    pts.append("%.2f,%.2f,%.2f" % (15 * math.cos(a), 15 * math.sin(a), i * 3 + 10))
dnurbs.command("InterpCrv " + " ".join(pts) + " Enter")
print(len(dnurbs.scene()), "objects")
"""


def cam_for(target, dist, lens=50):
    eye = [target[i] + DIRECTION[i] * dist for i in range(3)]
    return dict(eye=eye, target=list(target), lens=lens)


class Sc(own_lib.Own):
    def editor(self):
        return next(w for w in self.ask({"cmd": "windows"})["windows"] if w.get("name") == "scriptEditorWindow")

    def control(self, name):
        return next(c for c in self.editor()["controls"] if c.get("name") == name)

    def set_editor(self, language, text):
        self.ask({"cmd": "press", "window": "scriptEditorWindow", "target": "New"})
        time.sleep(0.2)
        self.ask({"cmd": "set", "window": "scriptEditorWindow", "target": "scriptLanguage", "value": language})
        self.ask({"cmd": "set", "window": "scriptEditorWindow", "target": "scriptText", "value": text})

    def run_editor(self, seconds=90):
        self.ask({"cmd": "press", "window": "scriptEditorWindow", "target": "scriptRun"})
        end = time.time() + seconds
        while time.time() < end:
            time.sleep(0.5)
            stop = self.control("scriptStop")
            if not stop.get("enabled") and not self.ask({"cmd": "state"}).get("playing"):
                break
        time.sleep(0.5)
        return self.control("scriptOutput").get("value", "")

    def editor_shot(self, name, marks, width=1100):
        """The Script Editor window; prints `mark` lines for the named controls (centre in the saved picture)."""
        self.window_shot(name, window="scriptEditorWindow")
        path = os.path.join(IMG, self.lang, name)
        w0 = own_lib.shoot.picture_width(path)
        k = 1.0
        if w0 > width:
            scale(path, width)
            k = width / w0
        ctl = {c.get("name") or c.get("text"): c for c in self.editor()["controls"]}
        for n, key in enumerate(marks, 1):
            x, y, w, h = ctl[key]["rect"]
            print("   mark %d,%d,26 %d   (%s)" % (round((x + w / 2) * 2 * k), round((y + h / 2) * 2 * k), n, key))

    def view(self, name, cam):
        self.run("SelNone")
        self.cam = cam
        self.shot(name)


def shoot_scripting(s, views):
    scratch = s.scratch
    # ---------------------------------------------------------------- the menus (for the text)
    ui = s.ask({"cmd": "ui", "menus": True})

    def walk(items, path):
        for it in items:
            t = it.get("text") or it.get("title") or ""
            sub = it.get("items") or []
            if sub:
                walk(sub, path + [t])
            elif any(k in (it.get("command", "") + " " + t).lower() for k in
                     ["macro", "script", "plug", "command file", "package", "宏", "脚本", "插件", "命令文件", "软件包"]):
                print("   menu:", " > ".join(path + [t]))
    walk(ui.get("menus", []), [])
    import json
    with open(os.path.join(scratch, "menus.json"), "w", encoding="utf-8") as f:
        json.dump(ui.get("menus", []), f, ensure_ascii=False, indent=1)

    # ---------------------------------------------------------------- the macro
    s.clear()
    s.run(MACRO_TEXT)
    if views:
        s.view("%s/pavilion.png" % APP_DIR, cam_for([20, 15, 9], 165))
    s.run("Macros")
    time.sleep(0.4)
    s.ask({"cmd": "press", "window": "main", "target": "Pavilion"})
    time.sleep(0.4)
    st = s.ask({"cmd": "state"})
    ww, wh = st.get("window", [1516, 980])
    # the panel column at the right (left of the panel strip): the macro's name, its lines and the buttons (the list
    # above, with its one macro, is left out: it is mostly empty)
    x0, x1, y0, y1 = ww - 316, ww - 34, 406, wh - 160
    s.window_shot("%s/macros_panel.png" % APP_DIR, crop=[2 * x0, 2 * y0, 2 * (x1 - x0), 2 * (y1 - y0)])
    print("   panel crop (points):", x0, y0, x1, y1, "window", ww, wh)

    # ---------------------------------------------------------------- the command file
    s.clear()
    stair = os.path.join(scratch, "stair.txt")
    with open(stair, "w", encoding="utf-8") as f:
        f.write(STAIR_TEXT)
    if views:
        s.run("Box 0,0,0 24,8,0 3")
        s.view("%s/stair_first.png" % APP_DIR, cam_for([12, 40, 11], 235))
        s.clear()
    s.run('ReadCommandFile "%s"' % stair)
    print("   stair:", len(s.ids()), "objects")
    if views:
        s.view("%s/stair.png" % APP_DIR, cam_for([12, 40, 11], 235))
    s.clear()
    broken = os.path.join(scratch, "broken.txt")
    with open(broken, "w", encoding="utf-8") as f:
        f.write(BROKEN_TEXT)
    s.run('ReadCommandFile "%s"' % broken)
    print("   broken:", s.ask({"cmd": "history", "lines": 3})["lines"])
    ww, wh = s.ask({"cmd": "state"}).get("window", [ww, wh])
    # the command history above the command line
    s.window_shot("%s/cmdfile_error.png" % APP_DIR, crop=[2 * 4, 2 * (wh - 140), 2 * 760, 2 * 80])
    s.clear()

    # ---------------------------------------------------------------- Python
    s.run("ScriptEditor")  # Python first: its output is the first in the editor's output pane
    time.sleep(0.6)
    s.set_editor("Python", PY_TEXT)
    out = s.run_editor(240)
    print("   py:", len(s.ids()), "objects;", out.replace("\n", " | "))
    s.editor_shot("%s/script_py.png" % APP_DIR, ["scriptLanguage", "scriptRun", "scriptStop", "scriptOutput"])
    if views:
        s.view("%s/spiral.png" % APP_DIR, cam_for([0, 0, 34], 215))
    s.clear()

    # ---------------------------------------------------------------- JavaScript
    s.set_editor("JavaScript", JS_TEXT)
    out = s.run_editor()
    print("   js:", len(s.ids()), "objects;", out.replace("\n", " | "))
    print("   js controls:", [(c.get("name"), c.get("text")) for c in s.editor()["controls"] if c.get("kind") == "button"])
    s.editor_shot("%s/script_js.png" % APP_DIR, ["scriptLanguage", "scriptRun", "scriptOutput", "scriptSaveGenerator"])
    if views:
        s.view("%s/posts.png" % APP_DIR, cam_for([30, 20, 3], 185))
    s.clear()
    s.set_editor("JavaScript", JS_BROKEN)
    out = s.run_editor()
    print("   js broken:", out.replace("\n", " | "))
    s.editor_shot("%s/script_js_error.png" % APP_DIR, [])

    s.ask({"cmd": "press", "window": "scriptEditorWindow", "target": "scriptClose"})
    s.clear()

    # ---------------------------------------------------------------- the plugin (copied in before the start)
    s.run("-PlugInManager List")
    print("   plugins:", s.ask({"cmd": "history", "lines": 2})["lines"])
    s.tab_shot("Plugins", "%s/plugins_tab.png" % APP_DIR)
    s.run("RandomPointsInBox 0,0,0 30,30,30 80")
    print("   points:", len(s.ids()))
    if views:
        s.run("SelNone")
        c = [(0, 0), (30, 0), (30, 30), (0, 30)]
        for z in (0, 30):  # the box the points were scattered in, as its twelve edges
            s.run("Polyline " + " ".join("%d,%d,%d" % (x, y, z) for x, y in c + c[:1]))
        for x, y in c:
            s.run("Line %d,%d,0 %d,%d,30" % (x, y, x, y))
        s.view("%s/points.png" % APP_DIR, cam_for([15, 15, 15], 150))
    s.clear()

    # ---------------------------------------------------------------- the chapter's opening picture: all four together
    if views:
        s.run(MACRO_TEXT)
        s.run("SelAll\nMove 0,0,0 60,-10,0\nSelNone")
        s.run('ReadCommandFile "%s"' % stair)
        s.run("SelAll\nMove 0,0,0 0,-5,0\nSelNone")
        s.run("ScriptEditor")
        s.set_editor("JavaScript", JS_TEXT.replace("i * 5, j * 5, 0", "i * 5 - 20, j * 5 + 95, 0").replace("[30, 20, 0]", "[10, 115, 0]"))
        s.run_editor()
        s.set_editor("Python", PY_TEXT.replace("Cylinder 0,0,0", "Cylinder -45,40,0")
                     .replace("Rotate 0,0,0", "Rotate -45,40,0").replace('Box 2,-2.5,%g 16,2.5,%g 1" % (z, z)',
                                                                         'Box -43,37.5,%g -29,42.5,%g 1" % (z, z)')
                     .replace("15 * math.cos(a), 15 * math.sin(a)", "-45 + 15 * math.cos(a), 40 + 15 * math.sin(a)"))
        s.run_editor(240)
        s.ask({"cmd": "press", "window": "scriptEditorWindow", "target": "scriptClose"})
        print("   hero:", len(s.ids()), "objects")
        s.view("%s/hero.png" % APP_DIR, cam_for([20, 52, 10], 400))


def main():
    import argparse
    import tempfile
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    main_build = os.path.join(REPO.split("/.claude/worktrees/")[0], "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire")
    ap.add_argument("--app", default=main_build)
    ap.add_argument("--lang", choices=["zh", "en"])
    ap.add_argument("--no-views", action="store_true")
    ap.add_argument("--scratch", default=None, help="where the scratch folders go (default: the system's temporary folder)")
    a = ap.parse_args()
    langs = [a.lang] if a.lang else ["en", "zh"]
    for lang in langs:
        views = lang == langs[0] and not a.no_views
        scratch = tempfile.mkdtemp(prefix="sf58i_%s_" % lang, dir=a.scratch)
        print("[%s] instance in %s" % (lang, scratch))
        s = Sc(a.app, lang, scratch, "Full")
        os.makedirs(os.path.join(scratch, "tmp"), exist_ok=True)
        s.inst.extra_env = {"TMPDIR": os.path.join(scratch, "tmp") + "/"}  # the Python runner's helper folder, in here
        shutil.copytree(os.path.join(REPO, "examples", "plugins", "random-points"),
                        os.path.join(scratch, "settings", "plugins", "random-points"))
        ini = os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini")
        body = MACRO_TEXT.replace("\\", "\\\\").replace("\n", "\\n")
        with open(ini, "a", encoding="utf-8") as f:
            f.write('\n[macros]\n1\\name=Pavilion\n1\\text="%s"\nsize=1\n' % body)
        with s:
            print("   pid", s.inst.proc.pid)
            s.clean_view()
            shoot_scripting(s, views)
    subprocess.run(["du", "-sh", os.path.join(IMG, APP_DIR), os.path.join(IMG, "en", APP_DIR), os.path.join(IMG, "zh", APP_DIR)])


if __name__ == "__main__":
    main()
