# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Work the DNURBS window that started this script, through its control channel.

DNURBS's Script Editor (docs/commands/scripting_extensions.md) runs a Python script with this module on its path and
DNURBS_CONTROL_SOCKET set. Standard library only. What a script can do is what the control channel allows
(docs/commands/control_channel.md): no reading or writing of files through DNURBS, no quitting, saving asks as usual.

    import dnurbs
    dnurbs.command("Circle 0,0,0 5")        # as typed on the command line; waits until it has run
    dnurbs.command("SelAll")
    print(dnurbs.state()["objects"])
    for o in dnurbs.scene():
        print(o)
"""
import json
import os
import socket
import sys
import time

__all__ = ["DnurbsError", "request", "command", "state", "scene", "history", "escape"]


class DnurbsError(RuntimeError):
    """DNURBS refused a request or could not be reached."""


def _socket_path():
    path = os.environ.get("DNURBS_CONTROL_SOCKET")
    if not path:
        if os.name == "nt":
            path = "Sophicfire-control-" + os.environ.get("USERNAME", "")
        elif sys.platform == "darwin":
            path = os.path.expanduser("~/Library/Application Support/Sophicfire/control.sock")
        else:
            data = os.environ.get("XDG_DATA_HOME", "")
            path = os.path.join(data if data.startswith("/") else os.path.expanduser("~/.local/share"), "Sophicfire/control.sock")
    return path


def request(req, timeout=60):
    """Send one request (a dict, e.g. {"cmd": "state"}) and return DNURBS's answer (a dict)."""
    path = _socket_path()
    if os.name == "nt":
        return _answer(_ask_pipe(path, req))
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    try:
        s.connect(path)
    except OSError as e:
        raise DnurbsError("DNURBS is not taking control (Tools > Allow AI Control is off?): %s" % e)
    try:
        s.sendall((json.dumps(req) + "\n").encode("utf-8"))
        buf = b""
        while not buf.endswith(b"\n"):
            chunk = s.recv(1 << 20)
            if not chunk:
                break
            buf += chunk
    finally:
        s.close()
    return _answer(buf)


def _ask_pipe(path, req):
    """Windows: the channel is a named pipe, opened as a file."""
    if not path.startswith("\\\\.\\pipe\\"):
        path = "\\\\.\\pipe\\" + "".join("-" if c in "\\/:" else c for c in path)
    end = time.time() + 5
    while True:
        try:
            pipe = open(path, "r+b", buffering=0)
            break
        except OSError as e:
            if getattr(e, "winerror", None) != 231 and e.errno != 22 or time.time() > end:  # 231: every end is busy just now
                raise DnurbsError("DNURBS is not taking control (Tools > Allow AI Control is off?): %s" % e)
            time.sleep(0.02)
    with pipe:
        pipe.write((json.dumps(req) + "\n").encode("utf-8"))
        buf = b""
        while not buf.endswith(b"\n"):
            chunk = pipe.read(1 << 16)
            if not chunk:
                break
            buf += chunk
    return buf


def _answer(buf):
    if not buf:
        raise DnurbsError("DNURBS closed the connection without an answer.")
    answer = json.loads(buf.decode("utf-8"))
    if not answer.get("ok", False):
        raise DnurbsError(answer.get("error", "DNURBS refused the request."))
    return answer


def state():
    """What DNURBS is doing: running command, prompt, objects, selected, playing (a macro line still going)."""
    return request({"cmd": "state"})


def command(line, timeout=None):
    """Run one line (or several, separated by newlines) as a macro does: "Circle 0,0,0 5", "SelAll", "Move 0,0,0 10,0,0".

    Waits until the line has run. A command that still wants points from the user waits for them. `timeout` (seconds)
    stops waiting; None waits as long as it takes. Returns the state afterwards.
    """
    request({"cmd": "run", "text": line})
    start = time.time()
    while True:
        s = state()
        if not s.get("playing") and not s.get("running"):
            return s
        if timeout is not None and time.time() - start > timeout:
            raise DnurbsError("Still running after %s seconds: %s" % (timeout, s.get("prompt", "")))
        time.sleep(0.05)


def escape():
    """Press Esc: cancels the running command."""
    return request({"cmd": "key", "key": "Escape"})


def scene():
    """The objects: a list of dicts (id, type, layer, selected ...)."""
    return request({"cmd": "scene"}).get("objects", [])


def history(n=20):
    """The last `n` lines of the command history."""
    return request({"cmd": "history", "lines": int(n)}).get("lines", [])
