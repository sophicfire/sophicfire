# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""修正 2026-11-24 (the user, checking the 39O2 walkthrough by hand): three command-line keys.

1. Space with an empty command line and no command running runs the last command again, as Enter does (it typed a
   space); text being typed keeps its spaces.
2. Escape clears what was typed in the command line, with or without a command running (the text stayed and went into
   the next command).
3. Cmd+A with an empty command line selects all objects (it did nothing); with text in the line it still selects the
   text, no objects.

Real keys through the window system (the shortcut map first, then the focus widget), live in a test instance of its
own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). Watchdog: 1.5 GB
or 90 s per call.

    python3 tests/mcp/test_prompt_keys_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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
scratch = tempfile.mkdtemp(prefix="dnkeys-")
sock = os.path.join(tempfile.gettempdir(), "dnkeys-%d.sock" % os.getpid())  # short: a socket path has a length limit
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
    run("SelNone")
    check(len(scene()) == 1, "a box made")
    real({"cmd": "click", "widget": "command_line"})

    # ---- 1. Space repeats the last command ---------------------------------------------------------------------------
    run("Point 30,0,0")
    n = len(scene())
    r = real({"cmd": "key", "key": "Space"})
    check(r.get("running") == "Point" or "Point" in str(r.get("prompt", "")), "Space with an empty line starts the last command (Point) again", brief(r))
    check(r.get("command_line", "") == "", "and types no space", brief(r))
    real({"cmd": "type", "text": "40,0,0"})
    r = real({"cmd": "key", "key": "Enter"})
    evallib.wait_idle(sock, 30)
    check(len(scene()) == n + 1, "the repeated Point places a point", brief(r))
    real({"cmd": "type", "text": "Box"})
    r = real({"cmd": "key", "key": "Space"})
    check(r.get("command_line", "").startswith("Box ") or r.get("running") is not None,
          "Space after typed text is the text's own (no repeat of Point)", brief(r))
    real({"cmd": "key", "key": "Escape"})
    real({"cmd": "key", "key": "Escape"})
    evallib.wait_idle(sock, 30)

    # ---- 2. Escape clears the typed text -----------------------------------------------------------------------------
    real({"cmd": "type", "text": "Cir"})
    r = real({"cmd": "key", "key": "Escape"})
    check(r.get("command_line", "x") == "", "Escape with no command running clears the typed letters", brief(r))
    run("Line")
    real({"cmd": "click", "widget": "command_line"})
    real({"cmd": "type", "text": "5,5"})
    r = real({"cmd": "key", "key": "Escape"})
    check(r.get("command_line", "x") == "", "Escape in a running command clears the typed text", brief(r))
    evallib.wait_idle(sock, 30)
    r = real({"cmd": "focus"})
    check(not r.get("running"), "and the command is cancelled", brief(r))

    # ---- 3. Cmd+A ----------------------------------------------------------------------------------------------------
    run("SelNone")
    real({"cmd": "click", "widget": "command_line"})
    r = real({"cmd": "key", "key": "cmd+a"})
    check(r.get("selected") == len(scene()) and not r.get("ambiguous"), "Cmd+A with an empty line selects all %d objects" % len(scene()), brief(r))
    run("SelNone")
    real({"cmd": "click", "widget": "command_line"})
    real({"cmd": "type", "text": "Box"})
    r = real({"cmd": "key", "key": "cmd+a"})
    check(r.get("selected") == 0, "Cmd+A with text in the line selects no objects (it selects the text)", brief(r))
    real({"cmd": "key", "key": "Escape"})
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    inst.stop()
sys.exit(1 if failed else 0)
