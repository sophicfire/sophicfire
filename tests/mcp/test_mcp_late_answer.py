# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-23: a command that takes longer than the bridge waits must not shift the answers after it.

Before, requests and answers were paired by their order alone: the bridge gave up after its wait, the answer came later
and was read as the answer to the next request, and every answer after it was the one before's (seen after a
QuadRemesh of 664 s). Here a stand-in for the window answers one request late (it gives no numbers back, like a window
older than the fix), the bridge's wait is set short with DNURBS_MCP_WAIT_MS, and each tool call's answer is checked to
come from its own requests.

  python3 tests/mcp/test_mcp_late_answer.py <Sophicfire executable>
"""
import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time

exe = sys.argv[1]
folder = tempfile.mkdtemp(prefix="sf_late_")
path = os.path.join(folder, "c.sock")
failed = 0


def check(ok, what):
    global failed
    print(("ok   " if ok else "FAIL ") + what)
    failed += 0 if ok else 1


count = [0]


def serve(conn):
    buf = b""
    while True:
        try:
            data = conn.recv(65536)
        except OSError:
            return
        if not data:
            return
        buf += data
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            req = json.loads(line)
            count[0] += 1
            k = count[0]
            cmd = req.get("cmd")
            if "SLOW" in str(req.get("text", "")):
                time.sleep(4)  # longer than the bridge waits
            # The prompt says which request this answers: a run_command's answer shows the prompt of its "state".
            answer = {"ok": True, "prompt": "%s#%d" % (cmd, k), "waiting": False, "total": k, "lines": [], "objects": []}
            try:
                conn.sendall((json.dumps(answer) + "\n").encode())
            except OSError:
                return


server = socket.socket(socket.AF_UNIX)
server.bind(path)
server.listen(8)


def accept():
    while True:
        try:
            conn, _ = server.accept()
        except OSError:
            return
        threading.Thread(target=serve, args=(conn,), daemon=True).start()


threading.Thread(target=accept, daemon=True).start()

env = dict(os.environ, DNURBS_CONTROL_SOCKET=path, DNURBS_MCP_WAIT_MS="1500",
           DNURBS_CLAUDE_DESKTOP_CONFIG=os.path.join(folder, "claude.json"), DNURBS_SETTINGS_DIR=os.path.join(folder, "settings"))
bridge = subprocess.Popen([exe, "--mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env, text=True)
ident = [0]


def call(method, params=None):
    ident[0] += 1
    bridge.stdin.write(json.dumps({"jsonrpc": "2.0", "id": ident[0], "method": method, "params": params or {}}) + "\n")
    bridge.stdin.flush()
    return json.loads(bridge.stdout.readline())


def run(command):
    r = call("tools/call", {"name": "run_command", "arguments": {"command": command}})["result"]
    return "\n".join(c.get("text", "") for c in r["content"] if c.get("type") == "text"), bool(r.get("isError"))


call("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "late", "version": "0"}})
text, err = run("First")
check(not err and "prompt: state#" in text, "before: a call's answer comes from its own state request")
t = time.time()
text, err = run("SLOW")
check(err and "still working" in text and "Do not run it again" in text, "the long command: said still working, as an error")
check(time.time() - t < 3.5, "the long command: given up on once (%.1f s), not once per request of the call" % (time.time() - t))
text, err = run("Second")
check(not err and "prompt: state#" in text, "after: the next call's answer is its own (was the one before's: prompt run#)")
time.sleep(4.5)  # the late answer has come by now, were it still listened to
text, err = run("Third")
check(not err and "prompt: state#" in text, "after the late answer came: still each call its own")
bridge.stdin.close()
try:
    bridge.wait(timeout=20)
except subprocess.TimeoutExpired:
    bridge.kill()
server.close()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
