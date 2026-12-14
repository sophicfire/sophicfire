# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""修正 2026-11-23 (card 39M1 found it): run_command's answer kept the command's own lines only while the history pane
held fewer than 500 lines. The pane keeps 500, so its count stopped growing and every later answer came without what
the command said (a Layer listing, a measurement, a reason). Now the count is the whole history's.

Live in a test instance of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is
never touched). Before the fix: the last check failed (no "Default" in the answer after 600 lines).

    python3 tests/mcp/test_history_overflow_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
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
scratch = tempfile.mkdtemp(prefix="dnhist-")
sock = os.path.join(tempfile.gettempdir(), "dnhist-%d.sock" % os.getpid())  # short: a socket path has a length limit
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


def raw(tool, args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    pngs = [base64.b64decode(c["data"]) for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")) or "error" in r, pngs


def call(tool, **args):
    t, err, _ = raw(tool, args)
    return t, err


def run(line):
    return call("run_command", command=line)


def ctl(req):
    return evallib.ask(sock, req, timeout=10)


def objects():
    t, _ = call("get_scene")
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def clear():
    call("send_input", key="Escape")
    if objects():
        run("SelAll")
        run("Delete")


def info(oid):
    t, _ = call("get_object", id=oid)
    try:
        return json.loads(t[t.index("{"):])
    except ValueError:
        return {}


def numbers(text):
    i = text.find("numbers: ")
    return json.loads(text[i + 9:].splitlines()[0]) if i >= 0 else {}


def rows(text):
    return [json.loads(line) for line in text.splitlines() if line.startswith("{")]


try:
    t, _ = run("Layer")
    check("Default" in t, "Layer lists the layers in a fresh session", t[:200])
    # Past the pane's 500 lines: each Layer listing is several lines.
    total = 0
    for _ in range(60):  # at most 60 rounds
        for _ in range(20):
            ctl({"cmd": "run", "text": "Layer"})
        time.sleep(0.2)
        total = ctl({"cmd": "history", "lines": 0}).get("total", 0)
        if total > 700:
            break
    check(total > 600, "the history's count keeps growing past the pane's 500 lines (%d)" % total)
    t, _ = run("Layer")
    check("Default" in t, "after %d lines, run_command still answers with the command's own lines" % total, t[:300])
    t, _ = run("Box 0,0,0 10,10,0 10")
    check("made" in t.lower() or "box" in t.lower(), "a command that makes something still says so", t[:300])
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
