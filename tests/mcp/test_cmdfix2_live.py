# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card CMDFIX2, live through MCP, in a headless test instance of its own (socket
/tmp/sfcmdfix2.sock, scratch settings and Claude Desktop config):
- 9: batch takes more than 100 lines (up to 500); stop_on_error=false runs on past a failing line, keeps the others' work
  as one undo step and lists each line's result; with the default a failing line is named (its number, its line, why)
  and everything is taken back;
- 15: run_command "ReadCommandFile <path>" runs the file's lines and answers with what they made (it hung);
- 7: run_command "Copy 0,0,0 10,0,0" makes one copy and leaves nothing waiting.
Every call has a time limit (60 s); the instance is stopped by its own pid.

    python3 tests/mcp/test_cmdfix2_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch]
"""
import json
import os
import re
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dncmdfix2-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/sfcmdfix2.sock"
failed = 0
LIMIT_S = 60


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    sys.stdout.flush()
    failed += 0 if ok else 1


inst = evallib.Instance(app, sock, scratch, tier="Full", headless=True).start()
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    t0 = time.time()
    r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S)
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError")), time.time() - t0


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


try:
    # ---- 15: ReadCommandFile through run_command, headless.
    path = os.path.join(scratch, "panel.cmds")
    with open(path, "w") as f:
        f.write("# two boxes and a sphere\nBox 0,0,0 10,10,0 5\nBox 20,0,0 30,10,0 5\nSphere 50,0,0 4\n")
    n0 = len(objects())
    t, e, took = call("run_command", command="ReadCommandFile " + path)
    check(not e and took < 30, "15: ReadCommandFile through run_command answers (%.1f s)" % took, t)
    check(len(objects()) == n0 + 3, "15: the file's 3 lines ran (3 objects made)", t)
    check("ReadCommandFile" in t or "new object" in t, "15: the answer says what ran", t[:600])
    st = evallib.ask(sock, {"cmd": "state"})
    check(not st.get("running") and not st.get("playing"), "15: nothing left running or playing", st)
    # A file that is not there: an error, at once.
    t, e, took = call("run_command", command="ReadCommandFile " + os.path.join(scratch, "nothing.cmds"))
    check(e and took < 30 and "cannot read" in t, "15: a missing file is an error at once", t)

    # ---- 7: Copy with its points on the line.
    call("run_command", command="SelNone")
    call("run_command", command="SelLast")
    n1 = len(objects())
    t, e, _ = call("run_command", command="Copy 0,0,0 0,40,0")
    st = evallib.ask(sock, {"cmd": "state"})
    check(not e and len(objects()) == n1 + 1 and not st.get("running"), "7: Copy 0,0,0 0,40,0 made one copy and ended", t)

    # ---- 9: batch.
    lines = ["Point %d,0,100" % i for i in range(150)]
    t, e, took = call("batch", commands=lines)
    check(not e and "batch done: 150 commands" in t, "9: a batch of 150 lines runs (%.1f s)" % took, t[:400])
    t, e, _ = call("batch", commands=["Point 0,0,0"] * 501)
    check(e and "at most 500 commands" in t, "9: over 500 lines refused, saying the cap", t[:300])
    n2 = len(objects())
    bad = ["Point 0,0,200", "Point 1,0,200", "NoSuchCommand 1", "Point 2,0,200", {"command": "Polyline", "inputs": ["0,0,0", "1,1,1", "Enter"]}]
    t, e, _ = call("batch", commands=bad)
    check(e and "command 3 of 5 failed" in t and "NoSuchCommand 1" in t and len(objects()) == n2,
          "9: stop_on_error default: command 3 named with its line and why, all taken back", t[:600])
    t, e, _ = call("batch", commands=bad, stop_on_error=False)
    check(not e and "1 of 5 commands failed" in t and len(objects()) == n2 + 4,
          "9: stop_on_error=false: the others ran and are kept (4 made)", t[:900])
    check(re.search(r"command 3: FAILED: NoSuchCommand 1\n\s+why: .+", t) is not None and "command 5: ok" in t,
          "9: each line's result listed (ok / FAILED and why)", t[:900])
    # One undo takes the whole batch back.
    call("undo")
    check(len(objects()) == n2, "9: one undo takes the kept lines back", len(objects()))
    # A command left waiting in the middle, with stop_on_error=false: stopped, noted, the rest run.
    t, e, _ = call("batch", commands=["Point 0,0,300", "Polyline 0,0,0 5,0,0", "Point 1,0,300"], stop_on_error=False)
    check(not e and "command 2: FAILED" in t and "command 3: ok" in t and len(objects()) == n2 + 2,
          "9: a line left waiting is stopped and noted; the next ones run", t[:900])
finally:
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
