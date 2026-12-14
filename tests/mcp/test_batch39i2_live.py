# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39I2 (docs/commands/callout.md §9): the Callouts panel, in a test instance of DNURBS of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog kills this instance
(its pid only) above 1.5 GB or when one call takes more than 90 s.

The panel's controls are clicked where they are in the window (the control channel's click at a point), as a person
would; the control channel's `callouts op=panel` tells what the panel shows and where its controls are.

- Callout started: the panel opens on its page with New; kind and scope clicked in the panel reach the command's
  options, and options typed on the command line show in the panel; the cage's and prism's options come and go;
- a face clicked, the text written in the panel, Done: the callout is put (one undo step), its number the same on the
  command line, in the list and in `callouts list`;
- a row clicked: selected in the view and the panel, the view turned to it; kind, done, text and delete in the panel,
  each one undo step;
- an AI client's reply shows in the panel's conversation; the user's reply from the panel too;
- numbers: the highest deleted is used again, a new document starts at 1; Cancel gives the command up; Hide / Show.

    python3 tests/mcp/test_batch39i2_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39i2-")
sock = os.path.join(tempfile.gettempdir(), "dn39i2-%d.sock" % os.getpid())
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    def __init__(self, inst):
        self.inst, self.call_started, self.stop_flag, self.peak = inst, None, False, 0.0
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    return text, bool(res.get("isError")) or "error" in r


def ctl(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S)
    finally:
        dog.call_started = None


def panel(**kw):
    return ctl(dict({"cmd": "callouts", "op": "panel"}, **kw))


def press(name):
    r = panel()["rects"].get(name)
    if not r:
        return {"ok": False, "error": "no control " + name}
    return ctl({"cmd": "click", "at": [r[0] + r[2] // 2, r[1] + r[3] // 2]})


def click_row(number):
    for row in panel()["list"]:
        if row["number"] == number:
            x, y, w, h = row["rect"]
            return ctl({"cmd": "click", "at": [x + w // 2, y + h // 2]})
    return {"ok": False}


def listing():
    return ctl({"cmd": "callouts", "op": "list"})["callouts"]


def by_number(n):
    return next((c for c in listing() if c["number"] == n), None)


def prompt():
    return ctl({"cmd": "state"}).get("prompt", "")


def history_tail(n=6):
    return ctl({"cmd": "history"}).get("lines", [])[-n:]


def start_callout():
    ctl({"cmd": "type", "text": "Callout"})
    ctl({"cmd": "key", "key": "Enter"})


def camera():
    return ctl({"cmd": "view", "name": "Perspective", "action": "camera"})


try:
    t, err = call("run_command", command="Box 0,0,0 20,20,0 10")
    check(not err, "a box", t)
    check(not panel()["current"], "the Layers panel shows at first")

    # ---- the Callout command opens the panel on New; kind and scope both ways
    start_callout()
    p = panel()
    check(p["current"] and p["new_shown"] and p["kind"] == "change" and p["scope"] == "Face", "Callout: the panel opens on New (Change, Face)",
          {k: p.get(k) for k in ("current", "new_shown", "kind", "scope")})
    check(p["hint"] == "Click the face the callout is about" and not p["done_enabled"], "its step is the prompt's words; Done waits", p["hint"])
    press("calloutsKind_keep")
    check("Kind=Keep" in prompt(), "Keep clicked in the panel: the command's Kind is Keep", prompt())
    press("calloutsScope_Box")
    p = panel()
    check("Scope=Box" in prompt() and p["cage_options"] and p["align_options"], "Box clicked: Scope=Box, the cage's points, degree and align show",
          (prompt(), p["cage_options"], p["align_options"]))
    press("calloutsDegree3")
    check("Degree=3" in prompt(), "degree 3 clicked: Degree=3", prompt())
    ctl({"cmd": "type", "text": "Scope=Prism"})
    ctl({"cmd": "key", "key": "Enter"})
    p = panel()
    check(p["scope"] == "Prism" and not p["cage_options"] and p["align_options"], "Scope=Prism typed: the panel shows Prism, align only",
          {k: p.get(k) for k in ("scope", "cage_options", "align_options")})
    ctl({"cmd": "type", "text": "Kind=Ask"})
    ctl({"cmd": "key", "key": "Enter"})
    check(panel()["kind"] == "ask", "Kind=Ask typed: the panel's Ask is on")
    press("calloutsKind_change")
    press("calloutsScope_Face")
    check("Kind=Change" in prompt() and "Scope=Face" in prompt(), "back to Change, Face", prompt())

    # ---- a face clicked, the text written in the panel, Done
    ctl({"cmd": "view", "name": "Perspective", "at": [10, 10, 10]})
    p = panel(draft="raise this top by 5")
    check(p["done_enabled"] and p["hint"].startswith("More parts"), "the face clicked: Done can put it", p["hint"])
    steps = len(ctl({"cmd": "history"}).get("lines", []))
    press("calloutsDone")
    c1 = by_number(1)
    check(c1 and c1["text"] == "raise this top by 5" and c1["kind"] == "change" and c1["scope"]["type"] == "faces",
          "Done: callout 1 put with the panel's text on the top face", c1)
    check(any("Callout 1 (Change) put." in l for l in history_tail()), "the command line says callout 1", history_tail())
    p = panel()
    check(not p["new_shown"] and [r["number"] for r in p["list"]] == [c["number"] for c in listing()],
          "the panel's list is the callouts list, same numbers", p["list"])
    t, err = call("undo")
    check(by_number(1) is None, "one undo takes it away", t)
    t, err = call("redo")
    check(by_number(1) is not None, "redo puts it back", t)

    # ---- more callouts: an AI's question, a sphere
    t, err = call("callouts", op="add", kind="ask", sphere={"centre": [40, 0, 0], "radius": 3}, text="Is this the corner to round?")
    check(not err and json.loads(t)["number"] == 2, "an AI client adds callout 2 (ask)", t)
    t, err = call("run_command", command="Callout Kind=Keep Scope=Sphere 0,0,0 4 keep_the_base")
    check(by_number(3) and by_number(3)["kind"] == "keep", "callout 3 (keep) from the command line", t)

    # ---- a row clicked: selected, the view turned to it
    before = camera()
    click_row(2)
    time.sleep(0.8)  # the view turns over 0.3 s
    p = panel()
    after = camera()
    check(p["selected"] == 2 and p["ui_selected"] == 2 and p["selected_shown"], "row 2 clicked: callout 2 selected in the panel and the view",
          {k: p.get(k) for k in ("selected", "ui_selected", "selected_shown")})
    tgt = after.get("target") or after.get("camera", {}).get("target")
    check(before != after and tgt and abs(tgt[0] - 40) < 1e-3 and abs(tgt[1]) < 1e-3, "the view turned to it (its middle on the sphere)", (before, after))
    check(p["sel_kind"] == "ask" and "Sphere, radius 3" in p["sel_scope"] and "nothing inside" in p["sel_scope"],
          "the selected part: kind Ask, 'Sphere, radius 3 · nothing inside'", p.get("sel_scope"))
    check(p["conversation"] == [{"author": "ai", "text": "Is this the corner to round?"}], "its conversation starts with the AI's question", p["conversation"])

    # ---- the user replies in the panel; the AI replies done
    panel(reply_text="Yes, round it by 2")
    press("calloutsReplySend")
    c2 = by_number(2)
    check(c2 and c2.get("replies") == [{"author": "user", "text": "Yes, round it by 2"}], "the panel's reply is the user's", c2)
    t, err = call("callouts", op="reply", number=2, done=True, text="Rounded by 2.")
    p = panel()
    check(p["conversation"][-1] == {"author": "ai", "text": "Rounded by 2."} and p["sel_done"], "the AI's reply shows in the panel; done is on",
          p.get("conversation"))
    check(any(r["number"] == 2 and r["status"] == "done" for r in p["list"]), "the list says done", p["list"])

    # ---- kind, done, text, delete in the panel: one undo step each
    click_row(1)
    press("calloutsSelKind_keep")
    check(by_number(1)["kind"] == "keep", "kind clicked in the panel", by_number(1))
    call("undo")
    check(by_number(1)["kind"] == "change", "one undo: kind back", by_number(1))
    press("calloutsSelDone")
    check(by_number(1)["status"] == "done", "Done clicked in the panel", by_number(1))
    call("undo")
    check(by_number(1)["status"] == "open", "one undo: open again")
    panel(sel_text="raise this top by 8")
    check(by_number(1)["text"] == "raise this top by 8" and panel()["sel_text"] == "raise this top by 8", "text changed in the panel")
    call("undo")
    check(by_number(1)["text"] == "raise this top by 5" and panel()["sel_text"] == "raise this top by 5", "one undo: the text back, in the panel too")
    click_row(3)
    press("calloutsDelete")
    check(by_number(3) is None and not panel()["selected_shown"], "Delete in the panel", panel().get("selected"))
    # The highest deleted: the next callout takes its number, as the list shows 1 and 2 only.
    t, err = call("run_command", command="Callout Scope=Sphere 0,0,0 4 again")
    check(by_number(3) and by_number(3)["text"] == "again", "the next one is 3 again (one past the highest there)", [c["number"] for c in listing()])
    check(any("Callout 3 (Change) put." in l for l in history_tail()), "the command line says 3 as well", history_tail())

    # ---- filters, Delete Done, Hide / Show
    p = panel(filter=[2, 7])
    check([r["number"] for r in p["list"]] == [2], "filter Done: only callout 2", p["list"])
    p = panel(filter=[0, 1])
    check(all(r["kind"] == "change" for r in p["list"]) and p["list"], "filter Change only", p["list"])
    panel(filter=[0, 7])
    press("calloutsDeleteDone")
    check(by_number(2) is None and by_number(1) is not None, "Delete Done deletes the done one only", [c["number"] for c in listing()])
    press("calloutsShowToggle")
    check(ctl({"cmd": "callouts", "op": "list"})["shown"] is False and not panel()["shown"], "Hide Callouts: hidden in the viewports")
    press("calloutsShowToggle")
    check(ctl({"cmd": "callouts", "op": "list"})["shown"] is True, "Show Callouts again")

    # ---- Cancel gives the command up
    start_callout()
    press("calloutsCancel")
    st = ctl({"cmd": "state"})
    check(st.get("running") == "" and not panel()["new_shown"], "Cancel: the command given up, New hides", st)

    # ---- a screenshot of the window with the panel works
    shot = ctl({"cmd": "screenshot"})
    check(shot.get("ok") and shot.get("png"), "a picture of the window with the panel")
finally:
    dog.stop_flag = True
    try:
        m.p.terminate()
        m.p.wait(timeout=10)
    except Exception:  # noqa: BLE001
        pass
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass

print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
