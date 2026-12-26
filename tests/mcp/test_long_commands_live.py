# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Roadmap 15, item 2 (docs/commands/long_commands.md): what an AI client can do while a command computes, live in a
test instance of its own (socket /tmp/flongcmd.sock, scratch settings, scratch Claude Desktop config; the user's
Sophicfire is never touched). A watchdog stops the instance after 150 s.

Work that says its progress, as QuadRemesh does, is started through the test request test_compute (DNURBS_TEST_HOOKS):
the same progress window and the same turn of the event loop a long command uses. While it works: get_state has
'computing' (what, percent, seconds) and a prompt that says so; run_command, send_input text / Enter and select are
refused with the reason and change nothing; send_input key=Escape asks it to stop and it stops within three seconds.
After it: nothing says computing and commands run as ever. Work left alone runs to its end. With DNURBS_LONG_REAL=1
and the file testfiles/sculpt_david/quadremesh_input_174574.glb the same is done with a real QuadRemesh.
    python3 tests/mcp/test_long_commands_live.py [app] [scratch folder]
"""
import json
import os
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnlongcmd-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/flongcmd.sock"
failed = 0
REAL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "testfiles", "sculpt_david", "quadremesh_input_174574.glb")


def check(ok, what, more=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ((" | " + " ".join(str(more).split())[:300]) if (more and not ok) else ""))
    failed += 0 if ok else 1


os.environ["DNURBS_TEST_HOOKS"] = "1"
if os.environ.get("DNURBS_LONG_REAL") == "1":
    os.environ["DNURBS_MCP_WAIT_MS"] = "4000"  # the bridge gives the long call up after 4 s, as a client's patience would
inst = evallib.Instance(app, sock, scratch, tier="Full", headless=True).start()
m = evallib.Mcp(app, sock, scratch)


def watchdog():
    time.sleep(150)
    if inst.proc.poll() is None:
        print("FAIL watchdog: the instance was stopped after 150 s")
        inst.proc.kill()


threading.Thread(target=watchdog, daemon=True).start()


def state():
    text, err = m.call("get_state")
    try:
        return json.loads(text[text.index("{"):text.rindex("}") + 1])
    except ValueError:
        return {"unreadable": text}


def objects():
    return len(evallib.ask(sock, {"cmd": "scene"}).get("objects", []))


def compute(ms, out):
    t0 = time.time()
    out["answer"] = evallib.ask(sock, {"cmd": "test_compute", "ms": ms}, timeout=120)
    out["seconds"] = time.time() - t0


try:
    # 1. Work that is stopped.
    check("computing" not in state(), "before: get_state has no 'computing'")
    work = {}
    th = threading.Thread(target=compute, args=(30000, work))
    th.start()
    time.sleep(1.2)
    st = state()
    c = st.get("computing", {})
    check(c.get("what") == "Test work" and 1 <= c.get("percent", 0) <= 20 and c.get("seconds", -1) >= 1, "while it works: get_state has 'computing' with what, percent and seconds", st.get("computing", st))
    check("is computing (Test work" in st.get("prompt", "") and "not waiting for input" in st.get("prompt", ""), "the prompt says it is computing, not waiting", st.get("prompt"))
    n0 = objects()
    for tool, args, what in (("run_command", {"command": "Box 0,0,0 10,10,0 10"}, "run_command"),
                             ("send_input", {"text": "Radius=3"}, "send_input text"),
                             ("send_input", {"key": "Enter"}, "send_input key=Enter"),
                             ("select", {"ids": [1]}, "select")):
        t0 = time.time()
        text, err = m.call(tool, args)
        check(err and "is computing (Test work" in text and "send_input key=Escape stops it" in text and time.time() - t0 < 3,
              "%s is refused at once, with what the work is at and how to stop it" % what, text)
    check(objects() == n0, "nothing was made meanwhile")
    text, err = m.call("get_scene")
    check(not err, "get_scene is answered meanwhile", text)
    t0 = time.time()
    text, err = m.call("send_input", {"key": "Escape"})
    check(not err and "asked to stop" in text and "is computing (Test work" in text, "send_input key=Escape: asked to stop, not an error", text)
    th.join(10)
    check(not th.is_alive() and work.get("answer", {}).get("note") == "stopped" and time.time() - t0 < 3 and work.get("seconds", 99) < 15,
          "the work stopped within 3 s of Escape (%.1f s) and long before its end" % (time.time() - t0), work)
    st = state()
    check("computing" not in st and "computing" not in st.get("prompt", ""), "after: no 'computing', the usual prompt", st.get("prompt"))
    text, err = m.call("run_command", {"command": "Box 0,0,0 10,10,0 10"})
    check(not err and objects() == n0 + 1, "commands run again", text)

    # 2. Work left alone runs to its end; Escape with nothing computing is the usual Escape.
    work = {}
    th = threading.Thread(target=compute, args=(2500, work))
    th.start()
    time.sleep(1.0)
    check("computing" in state(), "a second piece of work: 'computing' again")
    th.join(20)
    check(work.get("answer", {}).get("note") == "done" and work.get("answer", {}).get("ms", 0) >= 2500, "left alone it runs to its end", work)
    check("computing" not in state(), "and then nothing is computing")
    text, err = m.call("send_input", {"key": "Escape"})
    check(not err and "asked to stop" not in text and "running: (none)" in text, "Escape with nothing computing: as ever", text)
    text, err = m.call("run_command", {"command": "Line 0,0,0 10,0,0"})
    check(not err and objects() == n0 + 2, "and commands run", text)

    # 3. The same with a real QuadRemesh (asked for: it takes a quarter of a minute and a test file outside git).
    if os.environ.get("DNURBS_LONG_REAL") == "1" and os.path.exists(REAL):
        text, err = m.call("run_command", {"command": "Import " + os.path.abspath(REAL)})
        check(not err and "174574 faces" in text, "the mesh of 174,574 faces came in", text)
        before = objects()
        m.call("run_command", {"command": "SelNone"})
        m.call("run_command", {"command": "SelLast"})
        text, err = m.call("run_command", {"command": "QuadRemesh TargetQuadCount=20000 AdaptiveSize=50 DetectHardEdges=No Symmetry=None Output=Mesh DeleteInput=No Enter"})
        check(err and "still working" in text and "send_input key=Escape" in text, "QuadRemesh: after 4 s the call says it is still working and how to stop it", text)
        c = state().get("computing", {})
        check(c.get("command") == "QuadRemesh" and c.get("what", "").startswith("Remeshing"), "get_state: QuadRemesh is computing", c)
        text, err = m.call("run_command", {"command": "Box 0,0,0 10,10,0 10"})
        check(err and "QuadRemesh is computing" in text, "a Box meanwhile is refused", text)
        t0 = time.time()
        text, err = m.call("send_input", {"key": "Escape"})
        check(not err and "asked to stop" in text, "Escape: asked to stop", text)
        while time.time() - t0 < 20 and "computing" in state():
            time.sleep(0.3)
        took = time.time() - t0
        check(took < 5 and "computing" not in state(), "QuadRemesh stopped %.1f s after Escape" % took)
        check(objects() == before, "nothing was made by the stopped QuadRemesh")
        st = state()
        check(st.get("running", "x") == "", "no command is left running", st.get("running"))
    else:
        print("     (the real QuadRemesh is not run: DNURBS_LONG_REAL=1 and testfiles/sculpt_david/quadremesh_input_174574.glb)")
except Exception as e:  # noqa: BLE001
    check(False, "the test ran through", repr(e))
finally:
    try:
        m.close()
        inst.quit()
        inst.stop()
    except Exception as e:  # noqa: BLE001
        print("stop:", repr(e))

print("%d failed" % failed)
sys.exit(1 if failed else 0)
