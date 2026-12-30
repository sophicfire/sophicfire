# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-29 (found with card SHOW-BOARD): a presentation stop's sun hour, animate=sun and the Sun settings in the render
window's Daylight and Waterfront scenes. A test instance on screen (own socket, scratch settings, scratch Claude Desktop
config; the user's Sophicfire is never touched). A low box is looked at from above: where its shadow falls in the picture
is measured and held against the sun's direction the page says it shows.

    python3 tests/mcp/test_render_show_sun_live.py <Sophicfire binary> [folder for pictures and the video]

The video is looked into with ffmpeg; without it that part is left out, and said.
"""
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "tutorial_book"))
import shoot  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..", "build/Sophicfire.app/Contents/MacOS/Sophicfire")
out = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnsun-pictures-")
os.makedirs(out, exist_ok=True)
failed = 0
SIZE = 480


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:900]), flush=True)
    failed += 0 if ok else 1


def pixels(path):
    """A picture as rows of brightness (0 to 255), top row first, through a BMP by sips."""
    bmp = path + ".bmp"
    subprocess.run(["sips", "-s", "format", "bmp", path, "--out", bmp], check=True, capture_output=True)
    with open(bmp, "rb") as f:
        d = f.read()
    os.remove(bmp)
    start, w, h, bits = struct.unpack_from("<I", d, 10)[0], *struct.unpack_from("<ii", d, 18), struct.unpack_from("<H", d, 28)[0]
    n, stride = bits // 8, (w * bits // 8 + 3) // 4 * 4
    rows = [[sum(d[start + y * stride + x * n:start + y * stride + x * n + 3]) / 3 for x in range(w)] for y in range(abs(h))]
    return rows if h < 0 else rows[::-1]


def shadow(path, ring=False):
    """Where the box's shadow lies from the picture's middle: degrees from north towards east, and its middle's distance.
    ring: only on the quay's edge round the box (Waterfront; the rest is water, which shows no shadow)."""
    rows = pixels(path)
    h, w = len(rows), len(rows[0])
    ground = {}
    for y in range(h):
        for x in range(w):
            dx, dy = x - w / 2, h / 2 - y
            # not the box itself (45 pixels from the middle), nor the stop's number in the corner
            if max(abs(dx), abs(dy)) > w * 0.1 and (max(abs(dx), abs(dy)) < w * 0.112 if ring else math.hypot(dx, dy) < w * 0.45):
                ground[dx, dy] = rows[y][x]
    lit = sorted(ground.values())[int(len(ground) * 0.85)]
    dark = [k for k, v in ground.items() if v < lit * (0.94 if ring else 0.9)]
    if len(dark) < 60:
        return None, 0
    sx, sy, n = sum(k[0] for k in dark), sum(k[1] for k in dark), len(dark)
    return math.degrees(math.atan2(sx, sy)) % 360, math.hypot(sx / n, sy / n) / w


def away(sun):
    """Degrees from north towards east of the shadow of a sun in this direction (page: x east, -z north)."""
    return math.degrees(math.atan2(-sun[0], sun[2])) % 360


def apart(a, b):
    return 360.0 if a is None or b is None else abs((a - b + 180) % 360 - 180)


with shoot.Shooter(app, os.environ.get("SUN_LANG", "en"), tempfile.mkdtemp(prefix="dnsun-")) as s:
    def rw(**k):
        return s.ask(dict({"cmd": "render_window"}, **k), must=False)

    def show(action, **k):
        return rw(op="show", action=action, **k)

    def look(name, again=2):
        path = os.path.join(out, name + ".png")
        r = rw(op="screenshot", width=SIZE, height=SIZE)
        if not r.get("png"):
            check(False, "a picture of the page: " + name, r)
            return None, 0
        s.save_png(r, path)
        at = shadow(path, ring=name.startswith("Waterfront"))
        if at[0] is None and again:   # a busy computer: the page may not have drawn the change yet (the picture is kept)
            os.replace(path, path[:-4] + "_early.png")
            print("     no shadow yet in %s: looking again" % name, flush=True)
            time.sleep(2)
            return look(name, again - 1)
        return at

    s.run("Box -1000,-1000,0 1000,1000,0 600\nSelNone")
    s.run("ShadowSettings Date=2026-11-15 Time=13:00 Latitude=30 Longitude=120 TimeZone=8 Enter")
    s.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": [0, -150, 24000], "target": [0, 0, 0], "lens": 50})
    s.run("NamedView Save A")
    check(rw(op="open", scene="Daylight").get("ok"), "the render window is open")
    time.sleep(2)
    hours = [8, 10, 12, 16]

    for scene in ("Daylight", "Waterfront"):
        print("  " + scene)
        rw(op="set_scene", scene=scene)
        time.sleep(1.5)
        while show("list").get("stops"):
            show("remove", index=1)
        before = look(scene + "_0_before")
        for h in hours:
            r = show("add", view="A", scene=scene, sun=h, transition="cut", hold=1)
            check(r.get("ok") and not r["stops"][-1].get("sun_note"), "a stop at %d h" % h, r)
        show("add", view="A", scene=scene, transition="cut", hold=1)
        found = []
        for i, h in enumerate(hours):
            r = show("goto", index=i + 1, seconds=1)
            sun, (at, far) = r.get("sun") or [0, 1, 0], look("%s_%d_%02dh" % (scene, i + 1, h))
            found.append((at, far, sun))
            check(apart(at, away(sun)) < (12 if scene == "Daylight" else 25), "%2d h: the shadow lies at %s°, the sun says %.0f°" % (h, at and round(at), away(sun)), (at, far, sun))
        check(all(f[0] is not None for f in found) and all(apart(found[i][0], found[i + 1][0]) > (12 if scene == "Daylight" else 5) for i in range(3)), "four hours, four shadows", found)
        check(found[0][2][0] > 0.5 > -0.5 > found[3][2][0], "the sun from the east in the morning to the west", found)
        r = show("goto", index=5, seconds=1)
        at = look(scene + "_5_no_hour")
        check(apart(at[0], before[0]) < 3, "a stop without an hour after one with: the document's sun", (at, before))
        show("goto", index=1, seconds=1)
        show("stop")
        time.sleep(1)
        at = look(scene + "_6_after")
        check(apart(at[0], before[0]) < 3 and abs(at[1] - before[1]) < 0.01, "after the presentation the sun is back", (at, before))

        # the Sun settings, with no presentation on; and while a stop has its own hour
        s.run("ShadowSettings Time=09:00 Enter")
        time.sleep(1.5)
        nine = look(scene + "_7_settings_9h")
        check(nine[0] is not None and apart(nine[0], before[0]) > 20, "the Sun settings moved: so does the shadow", (nine, before))
        show("goto", index=4, seconds=1)
        s.run("ShadowSettings Time=13:00 Enter")
        time.sleep(1.5)
        at = look(scene + "_8_stop_keeps")
        check(apart(at[0], found[3][0]) < 3, "a stop with an hour keeps it when the Sun settings move", (at, found[3]))
        show("stop")
        time.sleep(1)
        at = look(scene + "_9_settings_13h")
        check(apart(at[0], before[0]) < 3, "and after it the settings' new hour shows", (at, before))

    # the sun going round, live and in a video
    rw(op="set_scene", scene="Daylight")
    time.sleep(1.5)
    while show("list").get("stops"):
        show("remove", index=1)
    r = show("add", view="A", scene="Daylight", sun=8, sun_to=16, animate="sun", transition="cut", hold=6)
    check(r.get("ok"), "a stop with the sun going from 8 to 16 h", r)
    suns = [show("goto", index=1, seconds=0.5).get("sun")]
    for _ in range(7):
        time.sleep(1)
        suns.append(show("state").get("sun"))
    for _ in range(13):   # on a busy computer the page's clock runs slower than ours: wait until the sun stands still
        if suns[-1] == suns[-2]:
            break
        time.sleep(1)
        suns.append(show("state").get("sun"))
    print("     " + " ".join("(%.2f, %.2f, %.2f)" % tuple(x) for x in suns))
    check(all(a[0] > b[0] for a, b in zip(suns[:5], suns[1:6])), "it goes from east to west while the stop stays", suns)
    check(suns[-1] == suns[-2] and apart(away(suns[-1]), away(found[3][2])) < 1, "and stays where it got to", suns[-2:])
    check(max(x[1] for x in suns) > 0.5, "over its noon height, not straight across", suns)
    rw(op="status")
    path = os.path.join(out, "sun.mp4")
    t0 = time.time()
    r = show("export", path=path, width=SIZE, height=SIZE, fps=15)
    check(r.get("ok"), "the video: %s (%.1f s)" % (r.get("text"), time.time() - t0), r)
    if shutil.which("ffmpeg"):
        angles = []
        for t in (0.1, 1.5, 3, 4.5, 5.9):
            f = os.path.join(out, "video_%.1f.png" % t)
            subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", str(t), "-i", path, "-frames:v", "1", f], check=True)
            angles.append(shadow(f)[0])
        check(all(x is not None for x in angles) and all(5 < (b - a) % 360 < 90 for a, b in zip(angles, angles[1:])),
              "in the video the shadow turns from west over north to east: %s" % [x and round(x) for x in angles], angles)
    else:
        print("     no ffmpeg: the video's frames were not looked at")
    at = look("after_video")
    check(apart(at[0], away([-0.24, 0.6, 0.76])) < 40, "after the video the document's sun is back", at)

    # the sun down, and the scenes with lights of their own: said
    r = show("add", view="A", scene="Daylight", sun=22, transition="cut")
    note = r["stops"][-1].get("sun_note", "")
    check(note and note in r.get("text", ""), "at 22 h: " + note, r)
    r = show("goto", index=2, seconds=0.5)
    check(note and note in r.get("text", ""), "goto says it too", r)
    down = look("sun_down")
    check(apart(down[0], at[0]) < 3, "the stop shows the document's sun, not the last stop's", (down, at))
    r = show("add", view="A", scene="Waterfront", sun=15, sun_to=21, animate="sun", transition="cut")
    check(r["stops"][-1].get("sun_note"), "15 to 21 h: " + r["stops"][-1].get("sun_note", ""), r)
    r = show("add", view="A", scene="Studio", sun=9, transition="cut")
    check(r["stops"][-1].get("sun_note"), "Studio: " + r["stops"][-1].get("sun_note", ""), r)
    rw(op="open")
    r = s.ask({"cmd": "press", "window": "renderWindow", "target": "renderShow"}, must=False)
    show("goto", index=2)
    time.sleep(1)
    r = s.ask({"cmd": "screenshot", "window": "renderWindow"}, must=False)
    if r.get("png"):
        s.save_png(r, os.path.join(out, "panel.png"))
    st = rw(op="status")
    check(not (st.get("status") or {}).get("lastError"), "no error on the page", st)
print("%d failed; pictures in %s" % (failed, out))
sys.exit(1 if failed else 0)
