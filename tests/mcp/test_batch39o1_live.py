# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39O1 (docs/commands/batch39_plan.md §39O1, rows 1-3 and 5): real input through the control channel, live in a
test instance of DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is
never touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

Keys, clicks, double clicks, drags, wheel and hover go in through the window system (`"real": true`): the shortcut map
first, then the focus widget, as on the Mac. Checked:

1. the Layers-list Delete bug (修正 4ec2530c) reproduced with real input: a row clicked, its menu's Select Objects
   chosen, Delete pressed deletes the objects (before the fix the list's own Delete shortcut and the window's matched at
   once, Qt ran neither: the answer then says "ambiguous" and nothing is deleted); a click in a view after the list
   had the keys, then Delete, deletes what the view picked;
2. every real answer says where the focus is, which popups and windows are open, the prompt, the selection count and
   the history's new lines; `focus` asks it with nothing pressed; `hover` rests the pointer on a button;
3. focus cases: Delete with text in the command line edits the text (no object deleted); Delete while a layer is
   being renamed stays in the name box (no layer, no object deleted); Escape with a context menu open closes the menu
   and nothing else;
4. a toolbar button by its registry id clicked for real starts its command, Escape (real) cancels it; a window
   selection dragged in Top picks both boxes;
5. without `real` the old paths answer as before (no report fields); `input real` switches the session's default.

    python3 tests/mcp/test_batch39o1_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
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
scratch = tempfile.mkdtemp(prefix="dn39o1-")
sock = os.path.join(tempfile.gettempdir(), "dn39o1-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
REPORT = ("focus", "popups", "windows", "prompt", "command_line", "selected", "objects", "history")


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail).replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started = inst, 0.0, "", None
        self.stop_flag = False
        threading.Thread(target=self.loop, daemon=True).start()

    def rss(self):
        try:
            return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
        except (subprocess.CalledProcessError, ValueError):
            return 0.0

    def loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch).start()
dog = Watchdog(inst)


def ctl(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S + 5)
    finally:
        dog.call_started = None


def real(req):
    return ctl(dict(req, real=True))


def run(text):
    ctl({"cmd": "run", "text": text})
    return evallib.wait_idle(sock, 60)


def state():
    return ctl({"cmd": "state"})


def scene():
    return ctl({"cmd": "scene"}).get("objects", [])


def menus(r):
    return [p for p in r.get("popups", []) if p.get("kind") == "menu"]


def brief(r):
    keep = {k: r.get(k) for k in ("ok", "error", "focus", "popups", "selected", "objects", "command_line", "prompt", "ambiguous", "shortcuts", "went_to", "history")}
    return {k: v for k, v in keep.items() if v not in (None, [], "")}


def has_report(r):
    return r.get("ok") and all(k in r for k in REPORT)


try:
    run("Box 0,0,0 10,10,0 10")
    run("Box 20,0,0 30,10,0 10")
    objs = scene()
    check(len(objs) == 2, "two boxes made", objs)
    layer = objs[0]["layer"] if objs else "Default"
    run("SelNone")

    # ---- 1. the Layers-list Delete bug, with real input -------------------------------------------------------------
    r = real({"cmd": "click", "widget": "layers", "item": layer})
    check(has_report(r), "row 2: a real click answers with focus, popups, windows, prompt, selection and history", brief(r))
    check("Tree" in r.get("focus", {}).get("class", ""), "the Layers list has the keys after a click on its row", brief(r))
    r = real({"cmd": "click", "widget": "layers", "item": layer, "right": True})
    m = menus(r)
    check(bool(m) and "Select Objects" in m[0].get("items", []), "a right click on the row opens its menu, answered while it is open", brief(r))
    r = real({"cmd": "click", "menu_item": "Select Objects"})
    check(r.get("selected") == 2 and not menus(r), "Select Objects picks the layer's two objects and the menu closes", brief(r))
    print("     focus after Select Objects: %s" % r.get("focus"))
    r = real({"cmd": "key", "key": "Delete"})
    check(r.get("objects") == 0 and not r.get("ambiguous"),
          "row 1: Delete (real) after Select Objects deletes the objects (the bug: ambiguous shortcut, nothing deleted)", brief(r))
    run("Undo")
    check(len(scene()) == 2, "Undo puts them back")

    # A click in a view while the list has the keys, then Delete: the object the view picked.
    run("SelNone")
    real({"cmd": "click", "widget": "layers", "item": layer})
    r = real({"cmd": "view", "name": "Top", "action": "click", "at": [10, 5, 10]})
    check(r.get("selected") == 1, "a real click on the box's edge in Top picks it", brief(r))
    check("Tree" not in r.get("focus", {}).get("class", ""), "the click in the view takes the keys from the Layers list", brief(r))
    r = real({"cmd": "key", "key": "Delete"})
    check(r.get("objects") == 1 and not r.get("ambiguous"), "Delete then deletes the box picked in the view", brief(r))
    run("Undo")

    # ---- 3. focus cases ---------------------------------------------------------------------------------------------
    run("SelAll")
    r = real({"cmd": "click", "widget": "command_line"})
    check(r.get("focus", {}).get("class") in ("QLineEdit", "CommandLine") or "LineEdit" in r.get("focus", {}).get("class", ""),
          "a real click on the command line gives it the keys", brief(r))
    r = real({"cmd": "type", "text": "Cir"})
    # The command line completes the name as it is typed ("Cir" -> "Circle", the added letters selected).
    check(r.get("command_line", "").startswith("Cir") and any(p.get("kind") == "matches" for p in r.get("popups", [])),
          "typing (real) goes into the command line, completed and with its match list open (%s)" % r.get("command_line"), brief(r))
    r = real({"cmd": "key", "key": "Delete"})
    check(r.get("objects") == 2 and r.get("command_line") == "Cir",
          "Delete with text in the command line deletes the completed letters, no object", brief(r))
    r = real({"cmd": "key", "key": "Backspace"})
    check(r.get("objects") == 2 and r.get("command_line") == "Ci", "Backspace with text in the command line takes a letter, no object", brief(r))
    real({"cmd": "key", "key": "Backspace"})
    r = real({"cmd": "key", "key": "Backspace"})
    check(r.get("command_line") == "" and r.get("objects") == 2, "the command line emptied by Backspace (the last one has nothing to take)", brief(r))
    run("SelNone")

    # Delete while a layer is being renamed: the name box has the keys.
    r = real({"cmd": "click", "widget": "layers", "item": layer, "double": True})
    cls = r.get("focus", {}).get("class", "")
    check("LineEdit" in cls, "a double click on the layer's name opens its name box (focus %s)" % cls, brief(r))
    run_sel = run("SelAll")
    r = real({"cmd": "key", "key": "Delete"})
    check(r.get("objects") == 2 and "LineEdit" in r.get("focus", {}).get("class", ""),
          "Delete while renaming a layer stays in the name box: no object or layer deleted", brief(r))
    r = real({"cmd": "key", "key": "Escape"})
    print("     after Escape in the name box: focus %s, selected %s" % (r.get("focus"), r.get("selected")))
    r = real({"cmd": "click", "widget": "layers", "item": layer})
    check(r.get("ok"), "the layer is still there under its name", brief(r))

    # Escape with a context menu open: the menu closes, nothing else.
    run("SelAll")
    r = real({"cmd": "click", "widget": "layers", "item": layer, "right": True})
    check(bool(menus(r)), "the row's menu is open", brief(r))
    r = real({"cmd": "key", "key": "Escape"})
    check(not menus(r) and r.get("selected") == 2 and r.get("objects") == 2 and not r.get("running"),
          "Escape with the menu open closes the menu and leaves the selection and the model", brief(r))
    r = ctl({"cmd": "focus"})
    check(has_report(r) and r.get("focus", {}).get("class"), "focus: where the keys are, nothing pressed (%s)" % r.get("focus", {}).get("class"), brief(r))
    run("SelNone")

    # ---- 4. a toolbar button by registry id, Escape, a window selection ------------------------------------------
    ui = ctl({"cmd": "ui"})
    button = next((b for b in ui.get("buttons", []) if b.get("visible") and b.get("enabled") and b.get("left") and
                   b.get("label", "").lower().startswith("circle")), None) or \
        next((b for b in ui.get("buttons", []) if b.get("visible") and b.get("enabled") and "circle" in b.get("left", "")), None)
    check(button is not None, "a Circle button is shown on the toolbar")
    if button:
        r = ctl({"cmd": "hover", "id": button["left"]})
        check(r.get("ok"), "hover over %s (tooltip: %s)" % (button["left"], r.get("tooltip")), brief(r))
        r = real({"cmd": "click", "id": button["left"]})
        check(bool(r.get("running")), "a real click on %s starts its command (%s)" % (button["left"], r.get("running")), brief(r))
        r = real({"cmd": "key", "key": "Escape"})
        check(not r.get("running"), "Escape (real) cancels it", brief(r))
    r = real({"cmd": "view", "name": "Top", "action": "drag", "at": [-5, -5, 0], "to": [35, 15, 0]})
    check(r.get("selected") == 2, "a window dragged (real) in Top picks both boxes", brief(r))
    r = real({"cmd": "view", "name": "Perspective", "action": "wheel", "at": [15, 5, 5], "steps": 1})
    check(r.get("ok"), "a wheel notch (real) in Perspective", brief(r))
    run("SelNone")

    # ---- 5. the old paths unchanged; the session's switch --------------------------------------------------------
    r = ctl({"cmd": "key", "key": "Escape"})
    check(r.get("ok") and "focus" not in r and "real" not in r, "without real, key answers as before", r)
    r = ctl({"cmd": "input", "real": True})
    check(r.get("real") is True, "input real=true switches the session to real input", r)
    r = ctl({"cmd": "key", "key": "Escape"})
    check(r.get("real") is True and has_report(r), "then a plain key request is real", brief(r))
    r = ctl({"cmd": "input", "real": False})
    r = ctl({"cmd": "key", "key": "Escape"})
    check("real" not in r, "input real=false puts the old path back", r)

    # ---- row 5: one instance, inside the watchdog ------------------------------------------------------------------
    check(not dog.killed, "the watchdog did not stop the instance (peak %.0f MB)" % dog.peak, dog.killed)
finally:
    dog.stop_flag = True
    inst.stop()

print("\n%d failed" % failed)
sys.exit(1 if failed else 0)
