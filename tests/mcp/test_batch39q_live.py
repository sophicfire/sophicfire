# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39Q (docs/commands/batch39_plan.md): the Script Editor, a window of its own, live in a test instance of DNURBS of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s.

- ScriptEditor through MCP: the reply names the window opened; the side panel does not change; again: still one window;
- the control channel's `windows` lists it (title "Script Editor ...", name scriptEditorWindow, its code box and output);
- `set scriptText` and `press Run` run a line in each language (macro, JavaScript, Python through python3);
- an error's line in the output (JavaScript and Python);
- `press Close` hides it; ScriptEditor again: the script is still there; EditPythonScript is the same window.

    python3 tests/mcp/test_batch39q_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39q-")
sock = os.path.join("/tmp", "q39-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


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
        except (subprocess.CalledProcessError, ValueError, AttributeError):
            return 0.0

    def loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started is not None and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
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
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text


def run(line):
    return call("run_command", command=line)


def ctl(req):
    return evallib.ask(sock, req, timeout=10)


def editors():
    return [w for w in ctl({"cmd": "windows"}).get("windows", []) if w.get("name") == "scriptEditorWindow"]


def control(win, name):
    for c in win.get("controls", []):
        if c.get("name") == name:
            return c
    return {}


def output():
    eds = editors()
    return control(eds[0], "scriptOutput").get("value", "") if eds else ""


def wait_output(pattern, seconds=30):
    """The output until it shows `pattern` (at most `seconds`)."""
    end = time.time() + seconds
    while time.time() < end:
        text = output()
        if re.search(pattern, text):
            return text
        time.sleep(0.3)
    return output()


def objects():
    return len(ctl({"cmd": "scene"}).get("objects", []))


try:
    panel_before = ctl({"cmd": "look"}).get("panel")
    t = run("ScriptEditor")
    check(re.search(r'^window opened: "Script Editor', t, re.M) is not None, "ScriptEditor's reply names the Script Editor window", t[:600])
    check(not re.search(r"^panel: ", t, re.M), "ScriptEditor no longer changes the side panel", t[:600])
    look = ctl({"cmd": "look"})
    check(look.get("panel") == panel_before, "look: the side panel is as it was", look.get("panel"))
    check(any(w.get("title", "").startswith("Script Editor") for w in look.get("windows", [])), "look lists the Script Editor window",
          look.get("windows"))
    eds = editors()
    check(len(eds) == 1, "windows lists one Script Editor window, by its name", eds)
    ed = eds[0] if eds else {}
    check(ed.get("title", "").startswith("Script Editor") and not ed.get("modal"), "titled Script Editor, not modal", ed.get("title"))
    check(ed.get("size", [0, 0])[0] >= 800, "large: as a script node's code window", ed.get("size"))
    check(control(ed, "scriptText").get("kind") == "text box" and control(ed, "scriptOutput").get("kind") == "text shown",
          "its code box and output are listed with their text", [c for c in ed.get("controls", []) if "text" in c.get("kind", "")])
    run("ScriptEditor")
    check(len(editors()) == 1, "ScriptEditor again: still one window (brought to the front)")

    # ---- A line in each language.
    n0 = objects()
    check(ctl({"cmd": "set", "window": "Script Editor", "target": "scriptLanguage", "value": "Macro"}).get("ok"), "set the language Macro")
    check(ctl({"cmd": "set", "window": "Script Editor", "target": "scriptText", "value": "Circle 0,0,0 5"}).get("ok"), "set the code box")
    r = ctl({"cmd": "press", "window": "Script Editor", "target": "Run"})
    check(r.get("ok"), "press Run (macro)", r)
    evallib.wait_idle(sock, 20)
    check(objects() == n0 + 1, "the macro drew a circle", objects() - n0)

    ctl({"cmd": "set", "window": "Script Editor", "target": "scriptLanguage", "value": "JavaScript"})
    ctl({"cmd": "set", "window": "Script Editor", "target": "scriptText", "value": "circle(30, 0, 4);"})
    r = ctl({"cmd": "press", "window": "Script Editor", "target": "Run"})
    check(r.get("ok") and objects() == n0 + 2, "JavaScript drew a circle", (r, objects() - n0))
    ctl({"cmd": "set", "window": "Script Editor", "target": "scriptText", "value": "circle(60, 0, 4);\nlet a = 1;\nthrow new Error('boom');"})
    ctl({"cmd": "press", "window": "Script Editor", "target": "Run"})
    out = output()
    check("boom" in out and "line 3" in out, "JavaScript's error and its line in the output", out[-400:])

    ctl({"cmd": "set", "window": "Script Editor", "target": "scriptLanguage", "value": "Python"})
    ctl({"cmd": "set", "window": "Script Editor", "target": "scriptText",
         "value": "import dnurbs\ndnurbs.command(\"Circle 0,40,0 3\")\nprint(\"made one\")\n"})
    n1 = objects()
    r = ctl({"cmd": "press", "window": "Script Editor", "target": "Run"})
    check(r.get("ok"), "press Run (Python)", r)
    out = wait_output(r"made one[\s\S]*Script ended", 40)
    check("made one" in out and objects() == n1 + 1, "Python (python3 through the control channel) drew a circle and printed", out[-500:])
    ctl({"cmd": "set", "window": "Script Editor", "target": "scriptText", "value": "import dnurbs\nx = 1\nprint(y)\n"})
    ctl({"cmd": "press", "window": "Script Editor", "target": "Run"})
    out = wait_output(r"NameError[\s\S]*Script ended", 40)
    check("NameError" in out and re.search(r'untitled\.py", line 3', out) is not None, "Python's traceback names the script's line 3",
          out[-500:])

    # ---- Closed, it only hides; again, the script is there. EditPythonScript is the same window.
    r = ctl({"cmd": "press", "window": "Script Editor", "target": "Close"})
    check(r.get("ok") and not editors(), "press Close hides the window", r)
    t = run("ScriptEditor")
    eds = editors()
    check(len(eds) == 1 and "print(y)" in control(eds[0], "scriptText").get("value", ""), "opened again, the script is still there",
          eds and control(eds[0], "scriptText"))
    ctl({"cmd": "press", "window": "Script Editor", "target": "Close"})
    t = run("EditPythonScript")
    eds = editors()
    check(len(eds) == 1 and "(Python)" in eds[0].get("title", ""), "EditPythonScript opens the same window, in Python", eds and eds[0].get("title"))
    ctl({"cmd": "press", "window": "Script Editor", "target": "Close"})
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
    try:
        os.unlink(sock)
    except OSError:
        pass
sys.exit(1 if failed else 0)
