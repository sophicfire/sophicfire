# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39M2a (docs/commands/batch39_plan.md): run_command's answer says what the call did, for each of the command
sweep's four classes this card fixed (docs/commands/command_sweep_report.md 3.3, 4.1, 4.3, 4.9):

  reply_says_nothing        a view, display mode, selection or panel command says what changed on screen
  window_not_said           a command that opens a window names it and says how to work it through MCP
  cancelled_without_reason  a command that stops with nothing given says what was missing and how to give it
  reply_misses_objects      objects whose layer was turned off are listed as changed

Live in a test instance of its own (own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire
is never touched). Before the card every check here failed but the last of the window ones.

    python3 tests/mcp/test_batch39m2a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dnm2a-")
sock = os.path.join("/tmp", "m2a-%d.sock" % os.getpid())  # short: a socket path has a length limit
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
            over = self.call_started and time.time() - self.call_started > LIMIT_S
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


def close_windows():
    for w in ctl({"cmd": "windows", "controls": False}).get("windows", []):
        for button in ("Close", "OK", "Cancel"):
            if ctl({"cmd": "press", "window": w.get("title"), "target": button}).get("ok"):
                break


def has(text, pattern):
    return re.search(pattern, text, re.M) is not None


try:
    # ---- reply_says_nothing: views, display modes, selection, panels.
    t = run("Box 0,0,0 10,10,0 10")
    t = run("ZoomExtents")
    check(has(t, r"^view \w+: "), "ZoomExtents says how a view's camera moved", t[:500])
    t = run("SetallviewportstoShadeddisplaymode")
    run("SetallviewportstoWireframedisplaymode")
    t = run("Shaded")
    check(has(t, r"^display \w+: Wireframe -> Shaded"), "Shaded says which viewport's display mode changed and from what", t[:500])
    t = run("NortheastView")
    check(has(t, r"^view [^:]+: .*turned"), "NortheastView says the view turned", t[:500])
    call("select", ids="all")
    t = run("SelNone")
    check(has(t, r"^selection: 1 object selected -> nothing"), "SelNone says the selection went from 1 object to nothing", t[:500])
    t = run("Notes")
    check(has(t, r"^panel: Notes shown in the side panel"), "Notes says which panel it showed", t[:500])
    t = run("Notes")
    check(has(t, r"^panel: \S+ shown in the side panel \(was Notes\)"), "Notes again says the panel went back", t[:500])
    t = run("ZebraOff")
    check("No object had zebra stripes on" in t, "ZebraOff says no object had zebra stripes", t[:500])
    t = run("Cancel")
    check(has(t, r"^nothing changed: "), "Cancel with nothing running and nothing selected says nothing changed", t[:500])
    t = run("Line 0,0,0 20,0,0")
    check(not has(t, r"^(selection|view \w+|display \w+): "), "a command that made something gets no screen lines", t[:500])

    # ---- window_not_said: the window named, with how to work it.
    t = run("Options")
    check(has(t, r'^window opened: "Settings" \(.*press Close'), "Options names the Settings window and how to close it", t[:600])
    close_windows()
    t = run("CommandHistory")
    check(has(t, r'^window opened: "Command History"'), "CommandHistory names its window", t[:600])
    close_windows()
    t = run("NodeEditor")
    check(has(t, r'^window opened: "Node Editor"') and "0 nodes" in t, "NodeEditor names its window and keeps its own words", t[:600])
    close_windows()

    # ---- cancelled_without_reason: what was missing and how to give it.
    t = run("Lasso Enter")
    check("Lasso: cancelled" in t and "drag" in t.lower() and "MCP" in t, "Lasso says it takes a drag MCP cannot give", t[:600])
    t = run("BlockEdit Enter")
    check(has(t, r"^BlockEdit stopped: nothing was selected") and "select" in t, "BlockEdit says nothing was selected and how to select", t[:600])
    t = run("MoveUntrimmedEdge Enter")
    check("no edge was given" in t and "part=" in t, "MoveUntrimmedEdge says no edge was given and how to give one", t[:600])
    t = run("BalloonBreak Enter")
    check("nothing was given" in t and "click=" in t, "BalloonBreak says no point was given and how to give one", t[:600])
    call("send_input", key="Escape")
    line_id = int(re.findall(r"new: id (\d+)", run("Line 0,20,0 20,20,0"))[0])
    call("select", ids=[line_id])
    run("Hide")
    run("ShowSelected")
    hid = [o["id"] for o in ctl({"cmd": "scene"}).get("objects", []) if o.get("hidden")]
    check(hid == [line_id], "the line is the one hidden object", hid)
    t = call("select", ids=hid[:1])
    check("not_selected" not in t and "hidden" not in t, "select takes a hidden object while ShowSelected waits", t[:300])
    t = call("send_input", key="Enter")
    check(has(t, r"1 object shown"), "ShowSelected shows the hidden object picked through MCP", t[:500])

    # ---- reply_misses_objects: objects whose layer went off are listed.
    run("SelAll")
    run("Delete")
    run("Line 0,0,0 10,0,0")
    run("SelAll")
    run("ChangeLayer New Walls")
    lid = re.findall(r"new: id (\d+)", run("Line 0,0,5 10,0,5"))  # on the current layer, not Walls
    t = run("OneLayerOff Walls")
    check(has(t, r"^changed: id \d+ \S+ .*layer Walls \(layer off\)"), "OneLayerOff lists the object on Walls as changed, its layer off", t[:600])
    check(not any(has(t, r"^changed: id %s " % i) for i in lid), "the object on another layer is not listed", t[:600])
    t = run("OneLayerOn Walls")
    check(has(t, r"^changed: id \d+ .*layer Walls"), "OneLayerOn lists the objects whose layers changed", t[:600])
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
