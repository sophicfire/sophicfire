# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card SHOW-BOARD (docs/commands/presentation_board.md, section 9): the Presentation Board in a test instance on screen
(own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched).

    python3 tests/mcp/test_presentation_board_live.py <Sophicfire binary> <folder for pictures and PDFs> [board|time]

board: from the empty board to a PDF as a first-time user would, a building's stops against the render window, the render
window as it was afterwards. time: the total against a recorded video, and ten pictures of a large model with Cancel.
"""
import os
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "tutorial_book"))
import shoot  # noqa: E402

app, out = sys.argv[1], os.path.abspath(sys.argv[2])
part = sys.argv[3] if len(sys.argv) > 3 else "board"
lang = os.environ.get("BOARD_LANG", "en")
os.makedirs(out, exist_ok=True)
failed = 0
BOARD = "presentationBoard"


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:700]), flush=True)
    failed += 0 if ok else 1


with shoot.Shooter(app, lang, tempfile.mkdtemp(prefix="dnboard-")) as s:
    def rw(**k):
        return s.ask(dict({"cmd": "render_window"}, **k), must=False)

    def press(target, window=BOARD):
        return s.ask({"cmd": "press", "window": window, "target": target}, must=False)

    def put(target, value, window=BOARD):
        return s.ask({"cmd": "set", "window": window, "target": target, "value": value}, must=False)

    def windows():
        return s.ask({"cmd": "windows"}).get("windows", [])

    def shot(name, window=BOARD):
        r = s.ask({"cmd": "screenshot", "window": window}, must=False)
        if r.get("png"):
            s.save_png(r, os.path.join(out, name + ".png"))
        return r.get("ok")

    def page(name):
        r = rw(op="screenshot", width=640, height=360)
        if r.get("png"):
            s.save_png(r, os.path.join(out, name + ".png"))
        return r.get("png")

    def stops():
        r = rw(op="show", action="list")
        return r.get("stops", []), r

    def a_status(r):
        return r.get("status") or {}

    def building():
        s.run("Rectangle 0,0 24000,15000")
        s.run("SelLast\nExtrudeCrv Solid=Yes 18000\nSelNone")
        s.ask({"cmd": "select", "ids": [s.ids()[-1]]})
        s.run("BuildingFromMass Enter")
        s.run("SelNone")

    VIEWS = {"Aerial": ([60000, -50000, 45000], [12000, 7000, 7000]), "Corner": ([38000, -16000, 1700], [12000, 6000, 8000]),
             "Front": ([12000, -38000, 6000], [12000, 0, 8500]), "Up": ([26000, -6000, 1600], [18000, 0, 14000])}

    def named_views():
        for n, (eye, target) in VIEWS.items():
            s.ask({"cmd": "view", "name": "Perspective", "action": "camera", "eye": eye, "target": target, "lens": 35})
            s.run("NamedView Save %s" % n)

    if part == "board":
        building()
        check(len(s.ids()) > 5, "a building of %d parts" % len(s.ids()))
        named_views()
        s.run("PresentationBoard")
        check(any(w.get("name") == BOARD or "Presentation Board" in str(w.get("title")) or "演示分镜" in str(w.get("title")) for w in windows()), "the board is open", windows())
        time.sleep(0.5)
        shot("1_empty")
        r = rw(op="open")
        time.sleep(2)
        r = press("boardEmptyAdd")
        check(r.get("ok") and len(stops()[0]) == 1, "Add View on the empty board makes the first stop", (r, stops()))
        shot("2_first")
        rw(op="show", action="remove", index=1)
        fields = [dict(view="Aerial", title="从空中看", caption="体量在街区中间，四面都临街。", section="到达"),
                  dict(view="Corner", title="Street corner", caption="Eye level: the entrance is on this side.", sun=18, section="到达"),
                  dict(view="Front", title="正立面", caption="开窗按层变化。", section="立面"),
                  dict(view="Up", title="夜里", caption="灯亮以后，从下往上看。", scene="Night", transition="fade", section="立面")]
        for f in fields:
            r = rw(op="show", action="add", **f)
            check(r.get("ok"), "add " + f["view"], r)
        rw(op="show", action="goto", index=1)
        before_state = (rw(op="get_scene"), rw(op="status"))
        before = page("3_page_before")
        time.sleep(1)
        t0 = time.time()
        r = press("boardUpdate")
        print("     4 pictures in %.1f s" % (time.time() - t0))
        check(r.get("ok"), "Update Pictures", r)
        shot("4_four")
        after = page("3_page_after")
        a, b = rw(op="get_scene"), rw(op="status")
        check(a == before_state[0], "the scene is as it was", (before_state[0], a))
        same = [k for k in ("follow", "scene", "backend", "lastError") if a_status(before_state[1]).get(k) != a_status(b).get(k)]
        check(not same and not a_status(b).get("lastError"), "the window's state is as it was", same)
        check(bool(before) and bool(after), "the page before and after is in 3_page_*.png")
        for i in range(1, 5):  # the same stops in the render window, to look at beside the board
            rw(op="show", action="goto", index=i, seconds=4)
            page("5_window_stop%d" % i)

        # written on in place
        check(put("boardTitle1", "鸟瞰").get("ok") and stops()[0][0].get("title") == "鸟瞰", "a title written on the card", stops()[0][:1])
        put("boardCaption1", "从东南方向看整栋楼。")
        time.sleep(1.2)
        check(stops()[0][0].get("caption") == "从东南方向看整栋楼。", "a caption written on the card", stops()[0][:1])
        put("boardHold1", "6")
        check(stops()[0][0].get("hold") == 6, "a time written on the card", stops()[0][:1])
        put("boardSection2", "Facade")
        check([x.get("section") for x in stops()[0]] == ["到达", "到达", "Facade", "Facade"], "a section named", stops()[0])
        s.run("Undo")
        check([x.get("section") for x in stops()[0]] == ["到达", "到达", "立面", "立面"], "Undo takes the name back", stops()[0])

        # ten stops in three sections, and the PDFs
        more = [("Aerial", "Morning", "", "一天"), ("Aerial", "Noon", "The shadows are short.", "一天"), ("Aerial", "傍晚", "影子拉长。" * 40, "一天"),
                ("Front", "From the park", "", "一天"), ("Corner", "", "", "一天"), ("Up", "檐口", "最上面一层退进去。", "一天")]
        for i, (v, t, c, sec) in enumerate(more):
            rw(op="show", action="add", view=v, title=t, caption=c, section=sec, scene="Daylight", sun=8 + 2 * i)
        time.sleep(1)  # the board looks at the document twice a second
        press("boardUpdate")
        shot("6_ten")
        for per in (3, 6, 9):
            path = os.path.join(out, "board_%d.pdf" % per)
            r = rw(op="show", action="export", path=path, per_page=per, project="河岸住宅 Riverside", section_pages=(per == 6))
            check(r.get("ok") and os.path.getsize(path) > 20000, "PDF, %d on a page: %s" % (per, r.get("text")), r)
        r = rw(op="show", action="export", path=os.path.join(out, "x.pdf"), per_page=5)
        check(not r.get("ok") and "3, 6 or 9" in str(r.get("error")), "5 on a page is refused in words", r)

        # the export window as a person uses it
        done = {}
        th = threading.Thread(target=lambda: done.update(r=press("boardExport")))
        th.start()
        time.sleep(1.5)
        shot("7_export", "boardExportDialog")
        put("sheetPerPage", "6", "boardExportDialog")
        press("sheetNext", "boardExportDialog")
        shot("8_export_page2", "boardExportDialog")
        r = press("Cancel", "boardExportDialog")
        th.join(20)
        check(not th.is_alive() and r.get("ok"), "the export window opens, turns pages and closes", (r, done))
        press("boardFold1")
        shot("9_folded")
    else:
        s.run("Box 0,0,0 4000,4000,3000")
        named_views()
        for v, h, t, g in (("Aerial", 1.5, "glide", 1), ("Corner", 1, "glide", 1.5), ("Front", 1.2, "cut", 1), ("Up", 1, "fade", 0.8)):
            rw(op="show", action="add", view=v, hold=h, transition=t, glide=g, title=v)
        total = rw(op="show", action="list").get("seconds")
        path = os.path.join(out, "show.mp4")
        r = rw(op="show", action="export", path=os.path.join(out, "closed.pdf"))
        check(r.get("ok") and r.get("sheets", {}).get("stops") == 4, "a PDF with the render window not open yet: answered when written", r)
        t0 = time.time()
        r = rw(op="show", action="export", path=path, width=640, height=360, fps=15)
        print("     video in %.1f s: %s" % (time.time() - t0, r.get("text") or r))
        check(r.get("ok"), "the video is recorded", r)
        import subprocess
        d = subprocess.run(["mdls", "-raw", "-name", "kMDItemDurationSeconds", path], capture_output=True, text=True).stdout
        probe = subprocess.run(["swift", "-e", 'import AVFoundation; let a = AVURLAsset(url: URL(fileURLWithPath: "%s")); print(CMTimeGetSeconds(a.duration))' % path],
                               capture_output=True, text=True).stdout.strip() if d in ("", "(null)") else d
        check(probe and abs(float(probe) - total) <= 0.1, "the board's total %.2f s, the video %s s" % (total, probe), r)

        # a large model: 3600 boxes with rounded edges, ten stops
        s.run("SelAll\nDelete")
        s.run("Box 0,0,0 300,300,500\nSelLast\nFilletEdge All 30 Enter", finish="Enter")
        s.run("SelAll\nArray 60 60 1 400 400\nSelNone")
        print("     %d objects" % len(s.ids()))
        for i in range(6):
            rw(op="show", action="add", view=list(VIEWS)[i % 4], sun=8 + i, title="t%d" % i)
        s.run("PresentationBoard")  # it draws the ones it has none of by itself
        time.sleep(1)
        shot("t0_drawing")
        time.sleep(8)
        s.run("Box -900,0,0 -600,300,500")
        time.sleep(3)
        t0 = time.time()
        r = press("boardUpdate")
        check(r.get("ok"), "Update Pictures on the large model", r)
        print("     ten pictures of the large model: %.1f s %s" % (time.time() - t0, r.get("error", "")))
        shot("t1_large")
        s.run("Box -1900,0,0 -1600,300,500")
        time.sleep(3)
        res = {}
        th = threading.Thread(target=lambda: res.update(r=press("boardUpdate")))
        th.start()
        time.sleep(0.3)
        t0 = time.time()
        r = press("boardCancel")
        took = time.time() - t0
        th.join(60)
        check(r.get("ok") and not th.is_alive() and took < 5, "Cancel answered while drawing (%.1f s)" % took, (r, res))
        shot("t2_cancelled")
print("%d failed" % failed)
sys.exit(1 if failed else 0)
