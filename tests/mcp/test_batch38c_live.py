# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 38C (docs/commands/batch38_nodes_from_gh.md): building node graphs through MCP, live in a test instance of DNURBS of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops
the instance above 1.5 GB or when one call takes more than 90 s. Files are written only in the scratch folder.

- every `nodes` op takes the name op=build gave a node (set, connect, preview, remove ids=[...], script), also after a
  rebuild; an unknown name is refused with the names there are;
- op=script sets a script node's inputs and outputs (no code: no question), an unknown port type refused; with code the
  user is asked once;
- save_as path= saves the model in one call (one question; No leaves no file; a relative path or .stl refused unasked);
- nodes op=save asks once; op=load opens a graph with no script nodes without asking, one with a Python node after one
  question naming it, and a missing file is refused unasked.

    python3 tests/mcp/test_batch38c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn38c-")
os.makedirs(scratch, exist_ok=True)
for leftover in ("nc38_plain.dnnodes", "nc38_wall.dnnodes", "nc38_model.3dm"):  # an earlier run's files
    if os.path.exists(os.path.join(scratch, leftover)):
        os.remove(os.path.join(scratch, leftover))
sockdir = tempfile.mkdtemp(prefix="dn38c-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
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


class Session:
    def __init__(self):
        self.inst = evallib.Instance(app, sock, scratch, tier="Full").start()
        self.dog = Watchdog(self.inst)
        self.m = evallib.Mcp(app, sock, scratch)

    def close(self):
        self.dog.stop_flag = True
        self.m.close()
        self.inst.stop()

    def call(self, tool, **args):
        self.dog.call_started = time.time()
        try:
            r = self.m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        return text

    def ctl(self, req):
        return evallib.ask(sock, req, timeout=20)

    def answered(self, tool, button, **args):
        """Calls a tool that asks the user, and answers the question with `button` as the user would (at most 20 s
        looking for it). Returns (the tool's answer, the question's text or None when no question came)."""
        seen = {}

        def answer():
            end = time.time() + 20
            while time.time() < end:
                try:
                    wins = self.ctl({"cmd": "windows"}).get("windows", [])
                except OSError:
                    wins = []
                ask = [w for w in wins if w.get("modal") and w.get("name") == "mcpAsk"]
                if ask:
                    seen["text"] = json.dumps(ask[0].get("controls", ""), ensure_ascii=False)
                    seen["press"] = self.ctl({"cmd": "press", "window": "mcpAsk", "target": button})
                    return
                time.sleep(0.2)

        t = threading.Thread(target=answer)
        t.start()
        text = self.call(tool, **args)
        t.join()
        return text, seen.get("text")


def no_question_for(s, tool, **args):
    """Calls a tool and says whether a question came while it ran (it must not), answering No to any that did."""
    text, q = s.answered(tool, "No", **args)
    return text, q is None


s = Session()
try:
    # ---- 1. nodes by name
    t = s.call("nodes", op="build", clear=True, nodes=[
        {"name": "cols", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 5}},
        {"name": "sx", "kind": "list.series", "set": {"Start": 0, "Step": 100}},
        {"name": "pt", "kind": "point"},
        {"name": "old", "kind": "number"}, {"name": "older", "kind": "number"}],
        links=["cols.Value -> sx.Count"])
    check("error" not in t.lower()[:40], "build: five named nodes", t)
    t = s.call("nodes", op="connect", **{"from": "sx", "out": "Series", "to": "pt", "in": "X"})
    check(not t.startswith("error") and "<- " in t, "connect from=\"sx\" to=\"pt\" by names", t)
    t = s.call("nodes", op="set", id="cols", port="Value", value="7")
    check(not t.startswith("error") and "x7" in t, "set id=\"cols\": the series has 7 items", t)
    t = s.call("nodes", op="preview", id="PT", on=False)
    check(not t.startswith("error"), "preview id=\"PT\" (any case)", t)
    t = s.call("nodes", op="remove", ids=["old", "older"])
    check(not t.startswith("error") and "old" not in [l for l in t.splitlines()], "remove ids=[\"old\", \"older\"]", t)
    st = s.call("nodes", op="state")
    check('"old"' not in st and '"older"' not in st, "old and older are gone", st[:600])
    t = s.call("nodes", op="set", id="nope", port="Value", value="3")
    check(t.startswith("error") and "no node named \"nope\"" in t and "cols = " in t and "sx = " in t,
          "an unknown name is refused with the names there are", t)
    t = s.call("nodes", op="connect", **{"from": "sx", "out": "Series", "to": "ghost", "in": "X"})
    check(t.startswith("error") and "ghost" in t, "connect to an unknown name is refused", t)
    # Rebuilt: new ids, the names still work.
    t = s.call("nodes", op="build", clear=True, nodes=[
        {"name": "cols", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 4}},
        {"name": "sx", "kind": "list.series", "set": {"Start": 0, "Step": 100}}],
        links=["cols.Value -> sx.Count"])
    t = s.call("nodes", op="set", id="cols", port="Value", value="9")
    check(not t.startswith("error") and "x9" in t, "after a rebuild (clear=true) id=\"cols\" still finds the slider", t)
    plain = os.path.join(scratch, "nc38_plain.dnnodes")

    # ---- 2. files: nodes op=save asks once; load of a plain graph asks nothing
    t, q = s.answered("nodes", "Yes", op="save", path=plain)
    check(q is not None and os.path.exists(plain) and not t.startswith("error"), "nodes op=save: one question, then saved", (t[:300], q))
    t, none = no_question_for(s, "nodes", op="load", path=plain)
    check(none and not t.startswith("error") and "sx" in t, "nodes op=load of a graph with no script nodes: opened without a question", t[:400])
    t, none = no_question_for(s, "nodes", op="load", path=os.path.join(scratch, "nc38_missing.dnnodes"))
    check(none and t.startswith("error") and "cannot read" in t, "nodes op=load of a missing file: refused without a question", t)
    t, none = no_question_for(s, "nodes", op="load", path="relative.dnnodes")
    check(none and t.startswith("error"), "nodes op=load of a relative path: refused without a question", t)

    # ---- 3. a script node's ports and code
    t = s.call("nodes", op="build", nodes=[{"name": "Bricks", "kind": "script"}], links=["cols.Value -> Bricks.x"])
    check(not t.startswith("error"), "build: a script node named Bricks", t[:300])
    t, none = no_question_for(s, "nodes", op="script", id="Bricks", inputs="x:Number;Pts:Point:list", outputs="Count:Integer;Ends:Point")
    check(none and not t.startswith("error") and "Pts:Point" in t and "Count" in t and "<- " in t,
          "op=script inputs/outputs by name: no question, the ports set, the link into x kept", t[:800])
    t, none = no_question_for(s, "nodes", op="script", id="Bricks", inputs=["x:Number", {"name": "Rail", "type": "Geometry", "list": True}])
    check(none and not t.startswith("error") and "Rail:Geometry" in t, "op=script inputs as a JSON list", t[:800])
    t = s.call("nodes", op="script", id="Bricks", inputs="x:Pointt")
    check(t.startswith("error") and "no port type \"Pointt\"" in t, "an unknown port type is refused", t)
    t, q = s.answered("nodes", "Yes", op="script", id="Bricks", code="Count = int(x or 0) * 2\nEnds = (0, 0, 0)\n", wait_s=30)
    check(q is not None and not t.startswith("error") and "Count:Integer: 18" in t.replace("Count [", "Count:"),
          "op=script with code: the user asked once; it computes (Count = 2 x 9)", (t[:1200], q))
    wall = os.path.join(scratch, "nc38_wall.dnnodes")
    t, q = s.answered("nodes", "Yes", op="save", path=wall)
    check(os.path.exists(wall), "the graph with the script node saved", t[:300])
    t, q = s.answered("nodes", "No", op="load", path=wall)
    check(q is not None and "Bricks (node" in q and "Python" in q and "Count = int" in q and t.startswith("error"),
          "nodes op=load of a graph with a Python node: one question naming it (its first line); No refuses", (t[:300], q))
    t, q = s.answered("nodes", "Yes", op="load", path=wall)
    check(q is not None and not t.startswith("error") and "Count:Integer" in t, "the same, Yes: opened, the script node in it", t[:300])
    t = s.call("nodes", op="set", id="cols", port="Value", value="3")
    check(not t.startswith("error"), "after opening the file, id=\"cols\" still finds the slider", t[:300])

    # ---- 4. save_as: the model to a path in one call
    s.call("run_command", command="Box 0,0,0 10,10,0 10")
    model = os.path.join(scratch, "nc38_model.3dm")
    t, q = s.answered("save_as", "No", path=model)
    check(q is not None and t.startswith("error") and not os.path.exists(model), "save_as, No: refused, no file", (t, q))
    t, q = s.answered("save_as", "Yes", path=os.path.join(scratch, "nc38_model"))
    check(q is not None and not t.startswith("error") and os.path.exists(model) and "saved" in t, "save_as, Yes: saved (.3dm added) in one call", (t, q))
    st = s.ctl({"cmd": "state"})
    check("nc38_model" in json.dumps(st), "the window now works on that file", {k: st.get(k) for k in ("file", "path", "file_command")})
    t, q = s.answered("save_as", "Yes", path=model)
    check(q is not None and "replacing" in q and not t.startswith("error"), "save_as over a file: the question says it replaces it", (t, q))
    t, none = no_question_for(s, "save_as", path="model.3dm")
    check(none and t.startswith("error") and "full path" in t, "save_as with a relative path: refused without a question", t)
    t, none = no_question_for(s, "save_as", path=os.path.join(scratch, "x.stl"))
    check(none and t.startswith("error") and "Export" in t, "save_as with .stl: refused, Export named", t)
    t, none = no_question_for(s, "save_as", path=os.path.join(scratch, "no_such_folder", "m.3dm"))
    check(none and t.startswith("error") and "no folder" in t, "save_as into a missing folder: refused without a question", t)
finally:
    print("   peak memory %.0f MB%s" % (s.dog.peak, (", killed: " + s.dog.killed) if s.dog.killed else ""))
    s.close()

print("%d failed" % failed)
sys.exit(1 if failed else 0)
