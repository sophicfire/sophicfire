# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-28 (the user: a scene AI set shows as Document scene, but it is gone after switching to another one). The
render window of a test instance on screen (own socket, scratch settings, scratch Claude Desktop config; the user's
Sophicfire is never touched): a scene set as AI sets it, others chosen in the window's list, the first chosen again,
own_scene=, Remove This Scene and Undo.

    python3 tests/mcp/test_render_scenes_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [folder for pictures]
"""
import os
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "tutorial_book"))
import shoot  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..", "build/Sophicfire.app/Contents/MacOS/Sophicfire")
pictures = sys.argv[2] if len(sys.argv) > 2 else None
failed = 0

AI = """import * as THREE from 'three';
export default function setup(sf) {
    sf.scene.background = new THREE.Color(0xff8844);
    sf.scene.add(new THREE.HemisphereLight(0xffffff, 0x884422, 2));
}
"""


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:600]))
    failed += 0 if ok else 1


with shoot.Shooter(app, "en", tempfile.mkdtemp(prefix="dnscenes-")) as s:
    def rw(**k):
        return s.ask(dict({"cmd": "render_window"}, **k), must=False)

    def choose(text):
        r = s.ask({"cmd": "set", "window": "Render Window", "target": "renderScene", "value": text}, must=False)
        time.sleep(1.5)
        return r

    def shown():
        g = rw(op="get_scene")
        return g.get("name"), g.get("code"), [(o["number"], o["from"], o["shown"]) for o in g.get("own_scenes", [])]

    def picture(name):
        if pictures:
            r = s.ask({"cmd": "screenshot", "window": "Render Window"}, must=False)
            if r.get("png"):
                s.save_png(r, os.path.join(pictures, name + ".png"))
            r = rw(op="screenshot", width=800, height=500)  # the page itself, which a picture of the window leaves white
            if r.get("png"):
                s.save_png(r, os.path.join(pictures, name + "_page.png"))

    s.run("Box 0,0,0 4000,4000,3000")
    r = rw(op="set_scene", code=AI)
    check(r.get("ok"), "the AI's scene is set", r)
    check(shown() == ("", AI, [(1, "", True)]), "it is shown", shown())
    picture("1_ai")
    r = choose("Night")
    check(r.get("ok") and shown()[0] == "Night" and shown()[2] == [(1, "", False)], "Night chosen: the AI's scene is kept", (r, shown()))
    picture("2_night")
    r = choose("Document scene")
    check(r.get("ok") and shown() == ("", AI, [(1, "", True)]), "Document scene chosen again: the AI's code is back", (r, shown()))
    picture("3_back")
    choose("Daylight")
    r = rw(op="material", ids=[1], material="new THREE.MeshStandardMaterial({ color: 0x2255ff })")
    check(r.get("ok") and shown()[2] == [(1, "", False), (2, "Daylight", True)], "Daylight changed is a scene of its own", (r, shown()))
    r = choose("Document scene 2 (Daylight)")
    check(r.get("ok"), "the list names it Document scene 2 (Daylight)", r)
    picture("4_second")
    r = rw(op="set_scene", own_scene=1)
    check(r.get("ok") and shown()[1] == AI, "own_scene=1 shows the AI's scene", (r, shown()))
    r = rw(op="set_scene", own_scene=9)
    check(not r.get("ok") and "1, 2" in str(r.get("error")), "a number that is not there is answered with those that are", r)
    choose("Remove This Scene")
    check(shown()[0] == "Studio" and shown()[2] == [(2, "Daylight", False)], "Remove This Scene: Studio, the other one stays", shown())
    s.run("Undo")
    time.sleep(1.5)
    check(shown()[1] == AI and len(shown()[2]) == 2, "Undo brings it back", shown())
    r = choose("Document scene 2 (Daylight)")
    check(r.get("ok"), "the list follows the Undo", r)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
