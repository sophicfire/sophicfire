# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39E (docs/commands/batch39_plan.md, "39E 做完"): p5-style creative coding live, in a test instance of DNURBS of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched), at the
Modeling permission. A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

Every example through run_code (one undo step each, a picture of each saved when a folder is given), the same example
in a script.js node baked into the model (the same number of objects), 5000 flow-field lines with their time and one
undo, describe_script_api name=creative, get_guide topic=creative.

    python3 tests/mcp/test_creative_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [folder for the pictures]
"""
import base64
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "ev" + "al"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
pictures = sys.argv[2] if len(sys.argv) > 2 else ""
scratch = tempfile.mkdtemp(prefix="dn39e-")
sock = os.path.join(tempfile.gettempdir(), "dn39e-%d.sock" % os.getpid())
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "src", "code", "CodeCreativeDocs.cpp")


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started, self.stop_flag = inst, 0.0, "", None, False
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


def examples():
    """The examples' names and code, read from the source (the raw strings after each name)."""
    text = open(SRC, encoding="utf-8").read()
    return [(m.group(1), m.group(2)) for m in re.finditer(r'\{"(\w+)", "[^"]*",\s*R"JS\((.*?)\)JS"\}', text, re.S)]


inst = evallib.Instance(app, sock, scratch).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def rpc(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    return r.get("result", {}), r


def call(tool, **args):
    res, r = rpc(tool, **args)
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def scene():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def clear():
    ids = [o["id"] for o in scene()]
    if ids:
        call("select", ids=ids)
        call("run_command", command="Delete")


def picture(name):
    if not pictures:
        return
    call("run_command", command="ZoomExtents All=Yes")
    res, _ = rpc("screenshot", view="Perspective", max_width=1400)
    for c in res.get("content", []):
        if c.get("type") == "image":
            with open(os.path.join(pictures, name + ".png"), "wb") as f:
                f.write(base64.b64decode(c["data"]))


try:
    if pictures:
        os.makedirs(pictures, exist_ok=True)
    t, err = call("describe_script_api", name="creative")
    check(not err and "noise(x, y, z)" in t and "extrude(h" in t, "describe_script_api name=creative gives the library", t[:200])
    t, err = call("describe_script_api", query="p5 flow field")
    check(not err and "beginShape" in t, "describe_script_api query=p5 finds it", t[:200])
    t, err = call("get_guide", topic="creative")
    check(not err and "p5" in t and "extrude" in t, "get_guide topic=creative", t[:200])

    exs = examples()
    check(len(exs) == 5, "five examples read from the source", [n for n, _ in exs])
    for name, code in exs:
        clear()
        t0 = time.time()
        t, err = call("run_code", code=code, max_objects=50000, seconds=90)
        secs = time.time() - t0
        made = len(scene())
        check(not err and made > 0 and "[AI] code" in t, "example %s: %d objects, %.1f s" % (name, made, secs), t[-600:])
        picture(name)
        call("undo")
        check(len(scene()) == 0, "example %s: one undo takes it all back" % name)
        # The same code in a script.js node, baked: as many objects.
        t, err = call("nodes", op="add", kind="script.js")
        nid = re.search(r"\bid[\" =:]+(\d+)", t)
        if not nid:
            check(False, "example %s: a script.js node added" % name, t)
            continue
        nid = int(nid.group(1))
        t, err = call("nodes", op="script", id=nid, code=code)
        check(not err, "example %s: the node takes the code" % name, t[:400])
        t, err = call("nodes", op="bake", ids=[nid])
        baked = len(scene())
        check(not err and baked == made, "example %s in a script.js node: %d objects baked (run_code made %d)" % (name, baked, made), t[:600])
        call("nodes", op="remove", ids=[nid])
        clear()

    # 5000 lines: time, one undo step.
    clear()
    lines = ("randomSeed(1); noiseSeed(1); createCanvas(1000, 1000); stroke(40);\n"
             "for (let i = 0; i < 5000; i++) {\n  let x = random(width), y = random(height);\n  beginShape();\n"
             "  for (let k = 0; k < 12; k++) { vertex(x, y); const a = noise(x * 0.004, y * 0.004) * TWO_PI * 2; x += cos(a) * 4; y += sin(a) * 4; }\n"
             "  endShape();\n}\n")
    t0 = time.time()
    t, err = call("run_code", code=lines, max_objects=50000, seconds=90)
    secs = time.time() - t0
    check(not err and len(scene()) == 5000, "5000 flow-field lines in %.2f s (whole call, the answer included)" % secs, t[-300:])
    picture("flow_field_5000_lines")
    call("undo")
    check(len(scene()) == 0, "5000 lines: one undo takes them back")
    print("peak memory of the test instance: %.0f MB%s" % (dog.peak, "; killed: " + dog.killed if dog.killed else ""))
finally:
    dog.stop_flag = True
    try:
        m.close()
    except Exception:
        pass
    inst.stop()
print("%s: %d failed" % ("PASS" if not failed else "FAIL", failed))
sys.exit(1 if failed else 0)
