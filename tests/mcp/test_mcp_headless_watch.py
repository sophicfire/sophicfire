# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-23: a headless Sophicfire must not outlive its use, and must not take the machine down.

What happened: a test harness was killed while its `--mcp --headless` Sophicfire was in the middle of a command. The
command went on with nobody to stop it (the quit signal, the quit request and the look at whether the bridge is still
there all wait for the event loop, which a running command keeps busy), and it grew to 129 GB on a 24 GB machine.
Another time the bridge itself sat waiting ten minutes for an answer nobody would read.

Checked here, with the request `test_busy` (DNURBS_TEST_HOOKS) standing in for a command that does not end:
1. over its memory limit, the headless Sophicfire stops; the tool call under way says why, a new empty one is started
   and the next call works;
5. (2026-12-25) the model is not lost with it: a headless Sophicfire keeps a copy of the model as it goes; stopped for
   its memory, or killed as a crash would, the new one opens that copy (or the saved file when nothing was unsaved),
   and the call says so; an orderly end leaves no copy behind;
6. (2026-12-25) near the limit a command that shows its progress (`test_compute` holding memory) is stopped, the
   program goes on, the model stays, and the call's answer says why;
2. its bridge killed while it is busy: it is gone within about 20 s;
3. the AI client gone while the bridge waits for it: the bridge stops waiting and both are gone soon after;
4. a script that writes its request and closes its end still gets the answer (standard input at its end is not
   "the client has gone").

  python3 tests/mcp/test_mcp_headless_watch.py <Sophicfire executable>
"""
import json
import os
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

exe = sys.argv[1]
failed = 0


def check(ok, what):
    global failed
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    failed += 0 if ok else 1


def alive(pid):
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    # A child of this test that has ended but was not waited for still answers the signal: ask ps for its state.
    out = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
    return bool(out) and not out.startswith("Z")


def gone_within(pids, seconds):
    t = time.time()
    while time.time() - t < seconds:
        if not any(alive(p) for p in pids):
            return time.time() - t
        time.sleep(0.25)
    return None


class Session:
    def __init__(self, memory_mb=None, full=False):
        self.folder = tempfile.mkdtemp(prefix="sf_watch_")
        self.sock = os.path.join(self.folder, "h.sock")
        env = dict(os.environ, DNURBS_TEST_HOOKS="1", DNURBS_CLAUDE_DESKTOP_CONFIG=os.path.join(self.folder, "claude.json"),
                   DNURBS_SETTINGS_DIR=os.path.join(self.folder, "settings"))
        env.pop("DNURBS_CONTROL_SOCKET", None)
        if full:  # Full permission (save_as), in this session's own settings
            ini = os.path.join(self.folder, "settings", "Sophicfire", "Sophicfire.ini")
            os.makedirs(os.path.dirname(ini), exist_ok=True)
            with open(ini, "w", encoding="utf-8") as f:
                f.write("[ai]\nmcpPermission=Full\naskSeconds=30\n")
        if memory_mb is not None:
            env["DNURBS_HEADLESS_MEMORY_MB"] = str(memory_mb)
        self.bridge = subprocess.Popen([exe, "--mcp", "--headless", "--control-socket", self.sock, "--recovery-dir", os.path.join(self.folder, "rec")],
                                       stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env, text=True)
        self.ident = 0
        self.call("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "watch", "version": "0"}})

    def send(self, method, params=None):
        self.ident += 1
        self.bridge.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.ident, "method": method, "params": params or {}}) + "\n")
        self.bridge.stdin.flush()

    def call(self, method, params=None):
        self.send(method, params)
        return json.loads(self.bridge.stdout.readline())

    def tool(self, name, args=None):
        r = self.call("tools/call", {"name": name, "arguments": args or {}})["result"]
        return "\n".join(c.get("text", "") for c in r["content"] if c.get("type") == "text"), bool(r.get("isError"))

    def worker(self):
        """The pid of the headless Sophicfire this bridge started (the one listening on its socket)."""
        out = subprocess.run(["ps", "-axo", "pid=,command="], capture_output=True, text=True).stdout
        for line in out.splitlines():
            if self.sock in line and "--parent-pid" in line:
                return int(line.split()[0])
        return None

    def compute(self, ms, mb):
        """Work that shows its progress and holds mb MB, asked on a connection of its own; its answer (a dict) or None."""
        try:
            s = socket.socket(socket.AF_UNIX)
            s.connect(self.sock)
            s.sendall((json.dumps({"cmd": "test_compute", "ms": ms, "mb": mb}) + "\n").encode())
            s.settimeout(ms / 1000 + 30)
            got = b""
            while not got.endswith(b"\n"):
                part = s.recv(65536)
                if not part:
                    break
                got += part
            return json.loads(got.decode().splitlines()[-1])
        except (OSError, ValueError, IndexError):
            return None

    def busy(self, ms, mb=0):
        """Keeps the headless Sophicfire's event loop busy, asked on a connection of its own (not through the bridge)."""
        def run():
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect(self.sock)
                s.sendall((json.dumps({"cmd": "test_busy", "ms": ms, "mb": mb}) + "\n").encode())
                s.settimeout(ms / 1000 + 30)
                s.recv(4096)
            except OSError:
                pass
        threading.Thread(target=run, daemon=True).start()
        time.sleep(0.5)

    def end(self):
        for p in (self.worker(), self.bridge.pid):
            if p and alive(p):
                try:
                    os.kill(p, signal.SIGKILL)
                except OSError:
                    pass
        try:
            self.bridge.wait(timeout=10)
        except subprocess.TimeoutExpired:
            pass


# 1. Over its memory limit.
s = Session(memory_mb=1500)
text, err = s.tool("get_state")
check(not err, "1. a headless Sophicfire with a 1500 MB limit answers")
first = s.worker()
check(first is not None, "1. its process is found (pid %s)" % first)
s.busy(60000, mb=4000)  # holds more and more memory, up to 4 GB, for a minute
t = time.time()
text, err = s.tool("get_state")
took = time.time() - t
check(err and "has ended" in text and "more memory" in text, "1. over the limit: the call under way says it was stopped for its memory (%.1f s): %s" % (took, text[:110]))
check("new, empty Sophicfire has been started" in text, "1. and that a new, empty one was started")
check(took < 30, "1. said within 30 s (%.1f s), not after the minute the command would have taken" % took)
check(first is not None and not alive(first), "1. the one over its limit is gone")
text, err = s.tool("get_state")
second = s.worker()
check(not err and second is not None and second != first, "1. the next call works, in the new one (pid %s)" % second)
s.end()

# 2. Its bridge killed while it is busy.
s = Session()
s.tool("get_state")
w = s.worker()
s.busy(120000)
os.kill(s.bridge.pid, signal.SIGKILL)
s.bridge.wait(timeout=10)
took = gone_within([w], 45)
check(took is not None, "2. bridge killed while it was busy: the headless Sophicfire is gone %s" % ("after %.1f s" % took if took is not None else "NOT within 45 s"))
s.end()

# 3. The AI client gone while the bridge waits for the answer.
s = Session()
s.tool("get_state")
w = s.worker()
s.busy(120000)
s.send("tools/call", {"name": "get_state", "arguments": {}})  # the bridge now waits for the busy Sophicfire
time.sleep(1.5)
s.bridge.stdout.close()
s.bridge.stdin.close()
took = gone_within([w, s.bridge.pid], 45)
check(took is not None, "3. client gone while the bridge waited: bridge and headless Sophicfire are gone %s (the command had 2 minutes to go)"
      % ("after %.1f s" % took if took is not None else "NOT within 45 s"))
s.end()

# 4. A script: the request written, its end closed, the answer still read.
s = Session()
s.tool("get_state")
s.busy(6000)
s.send("tools/call", {"name": "get_state", "arguments": {}})
s.bridge.stdin.close()
t = time.time()
line = s.bridge.stdout.readline()
took = time.time() - t
try:
    r = json.loads(line)["result"]
    ok = not r.get("isError")
except (ValueError, KeyError):
    ok = False
check(ok and took > 3, "4. a script that closed its end after its request still gets the answer, when the command is done (%.1f s)" % took)
try:
    s.bridge.wait(timeout=60)
    check(True, "4. the bridge then ends by itself")
except subprocess.TimeoutExpired:
    check(False, "4. the bridge then ends by itself")
s.end()

# 5. The model is not lost with the program.
def kept_files(session):
    folder = os.path.join(session.folder, "rec")
    return sorted(f for f in os.listdir(folder)) if os.path.isdir(folder) else []


def wait_for(what, seconds):
    t0 = time.time()
    while time.time() - t0 < seconds:
        if what():
            return time.time() - t0
        time.sleep(0.25)
    return None


s = Session(memory_mb=1500, full=True)
s.tool("run_command", {"command": "Box 0,0,0 10,10,0 10"})
s.tool("run_command", {"command": "Sphere 30,0,0 5"})
text, err = s.tool("get_scene")
check(not err and '"objects": 2' in text.replace("\n", " ") or text.count('"id"') >= 2, "5. two objects made")
first = s.worker()
info = os.path.join(s.folder, "rec", "checkpoint-%s.json" % first)
took = wait_for(lambda: os.path.exists(info), 15)
check(took is not None, "5. a copy of the model is kept as it goes (%s)" % ("after %.1f s" % took if took is not None else "NOT within 15 s"))
kept = json.load(open(info)) if os.path.exists(info) else {}
check(kept.get("objects") == 2 and kept.get("saved_file") is False and os.path.exists(kept.get("file", "")) and kept.get("original") == "",
      "5. it says what it is: 2 objects, unsaved, the copy there (%s)" % os.path.basename(kept.get("file", "?")))
s.busy(60000, mb=4000)
text, err = s.tool("get_state")
check(err and "more memory" in text and "is open again in a new Sophicfire" in text and "2 objects" in text and "lost (" not in text,
      "5. stopped for its memory: the call says the model is open again: %s" % text[text.find("The model as"):][:150])
second = s.worker()
text, err = s.tool("get_scene")
check(not err and second not in (None, first) and text.count('"id"') >= 2 and "Box" not in text[:0], "5. the new one has the two objects (pid %s)" % second)
text, err = s.tool("get_state")
check(not err and '"unsaved_changes": true' in text and '"model_file": ""' in text, "5. with unsaved changes, untitled as before")
text, err = s.tool("run_command", {"command": "Box 50,0,0 60,10,0 10"})
check(not err, "5. and work goes on in it: %s" % text[:80].replace("\n", " "))
took = wait_for(lambda: os.path.exists(os.path.join(s.folder, "rec", "checkpoint-%s.json" % second)) and not os.path.exists(info), 20)
check(took is not None, "5. the new one keeps its own copy, the old one's is removed: %s" % kept_files(s))
# killed as a crash would end it (no memory message): the copy with three objects comes back
os.kill(second, signal.SIGKILL)
text, err = s.tool("get_state")
check(err and "has ended" in text and "is open again in a new Sophicfire" in text and "3 objects" in text, "5. killed (as a crash): the model with 3 objects is open again: %s" % text[:90])
text, err = s.tool("get_scene")
check(not err and text.count('"id"') >= 3, "5. the three objects are there")
# saved: the saved file itself is what comes back
saved = os.path.join(s.folder, "rec", "kept.3dm")
text, err = s.tool("save_as", {"path": saved})
check(not err and os.path.exists(saved), "5. saved as %s" % os.path.basename(saved))
third = s.worker()
info3 = os.path.join(s.folder, "rec", "checkpoint-%s.json" % third)
took = wait_for(lambda: os.path.exists(info3) and json.load(open(info3)).get("saved_file") is True, 20)
check(took is not None, "5. saved: the kept copy is the saved file itself")
os.kill(third, signal.SIGKILL)
text, err = s.tool("get_state")
check(err and "no unsaved changes" in text and saved in text, "5. killed after saving: the saved file is open again: %s" % text[text.find("The model had"):][:120])
text, err = s.tool("get_state")
check(not err and ('"model_file": "%s"' % saved) in text and '"unsaved_changes": false' in text, "5. the new one has the saved file open, nothing unsaved")
# an orderly end leaves no copy
text, err = s.tool("run_command", {"command": "Box 0,50,0 10,60,0 10"})
fourth = s.worker()
wait_for(lambda: os.path.exists(os.path.join(s.folder, "rec", "checkpoint-%s.3dm" % fourth)), 20)
s.bridge.stdin.close()
try:
    s.bridge.wait(timeout=60)
except subprocess.TimeoutExpired:
    pass
left = [f for f in kept_files(s) if f.startswith("checkpoint-")]
check(not left and any("recovered" in f for f in kept_files(s)), "5. an orderly end: no copy left, the unsaved changes in the recovery file: %s" % kept_files(s))
s.end()

# 6. Near the limit a command that shows its progress is stopped; the program and the model stay.
s = Session(memory_mb=3000)
s.tool("run_command", {"command": "Box 0,0,0 10,10,0 10"})
w = s.worker()
t = time.time()
r = s.compute(60000, 2450)  # holds up to 2450 MB beside the program's own few hundred: over 85% of 3000 (2550), under the limit
took = time.time() - t
check(r is not None and r.get("note") == "stopped" and took < 30, "6. work that shows its progress is stopped near the limit (%.1f s of 60): %s" % (took, r and r.get("note")))
check(r is not None and "memory_note" in r and "asked to stop" in r["memory_note"] and "The model is kept" in r["memory_note"],
      "6. its answer says why: %s" % (r or {}).get("memory_note", "")[:120])
check(alive(w) and s.worker() == w, "6. the program was not ended")
text, err = s.tool("get_scene")
check(not err and text.count('"id"') >= 1 and "Memory:" not in text, "6. the model is there, and the next call is not stopped")
r = s.compute(1500, 100)
check(r is not None and r.get("note") == "done" and "memory_note" not in r, "6. small work after it runs to its end")
s.end()

print("%d failed" % failed)
sys.exit(1 if failed else 0)
