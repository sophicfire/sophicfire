# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-30: with Follow viewport off, a scene that draws with WebGPU came up from the page's own first camera (the
model a dot in the dark), since the page loads again for it. The render window of a test instance on screen (own socket,
scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched): the user's camera stays when
the page loads again, both ways; with none kept, the viewport's is the first.

    python3 tests/mcp/test_render_camera_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [folder for pictures]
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
SAY = """setInterval(() => { const c = sf.camera, d = c.getWorldDirection(c.position.clone());
        console.warn('eye ' + [...c.position.toArray(), ...d.toArray()].map((v) => v.toFixed(3)).join(' ')); }, 400);"""
WEBGL = """import * as THREE from 'three';
export default function setup(sf) {
    sf.scene.background = new THREE.Color(0.6, 0.7, 0.8);
    %s
    %s
}
"""
WEBGPU = """import * as THREE from 'three/webgpu';
export const renderer = 'webgpu';
export default function setup(sf) {
    sf.scene.background = new THREE.Color(0.8, 0.7, 0.6);
    %s
}
""" % SAY


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:600]), flush=True)
    failed += 0 if ok else 1


with shoot.Shooter(app, "en", tempfile.mkdtemp(prefix="dnrcam-")) as s:
    def rw(**k):
        return s.ask(dict({"cmd": "render_window"}, **k), must=False)

    def eye(renderer):
        """The page's camera, once the page of `renderer` has said it."""
        end = time.time() + 25
        while time.time() < end:
            time.sleep(1.2)
            st = rw(op="status").get("status") or {}
            said = [x["text"] for x in st.get("log", []) if x["text"].startswith("eye ")]
            if st.get("renderer") == renderer and said:
                return [float(v) for v in said[-1].split()[1:]]
        return []

    def same(a, b, by=0.02):
        return len(a) == len(b) == 6 and max(abs(x - y) for x, y in zip(a, b)) < by

    def picture(name):
        if pictures:
            r = rw(op="screenshot", width=800, height=500)
            if r.get("png"):
                s.save_png(r, os.path.join(pictures, name + ".png"))

    s.run("Box 0,0,0 40000,30000,20000")
    s.run("Zoom All Extents")
    rw(op="set_scene", code=WEBGL % ("", SAY))
    first = eye("webgl")
    check(first, "the camera follows the viewport", first)
    rw(op="camera", follow=False)
    rw(op="set_scene", code=WEBGPU)
    now = eye("webgpu")
    check(same(first, now), "Follow viewport off: the WebGPU page comes up from the same camera", (first, now))
    picture("webgpu")
    # a camera of the user's own: moved by the scene as a drag would, Follow viewport still off
    rw(op="set_scene", code=WEBGL % ("sf.camera.position.x += 7;", SAY))
    mine = eye("webgl")
    check(mine and not same(first, mine, 1), "a camera of its own", (first, mine))
    rw(op="set_scene", code=WEBGPU)
    now = eye("webgpu")
    # (its place: the scene moved the camera without turning it to what it looks at, as a drag would have)
    check(same(mine[:3] * 2, now[:3] * 2), "it stays when the page loads again", (mine, now))
    rw(op="camera", follow=True)
    now = eye("webgpu")
    check(same(first, now), "Follow viewport on: the viewport's again", (first, now))
print("%d failed" % failed)
sys.exit(1 if failed else 0)
