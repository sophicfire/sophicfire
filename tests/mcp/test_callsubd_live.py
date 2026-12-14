# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card CALL-SUBD (docs/commands/callout.md §10): callouts on SubD and mesh objects, live in a test instance of its own
(own socket /tmp/sfcall.sock unless given, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

1. the user's case: Callout started, the SubD clicked in the Perspective view (a real viewport click): the face is
   taken (More parts), the text written in the panel, Done: callout 1 on the SubD's face, named face@<id>;
2. the same on a mesh: its face, object_kind mesh;
3. Scope=Object on the SubD; Scope=Edge with the SubD's edge given by MCP send_input part=;
4. callouts add part={"id", "face": "face@<id>"} by the SubD's lasting name; the SubD moved (Move of the
   whole object) and the list still names the same faces;
5. callouts select picks the SubD faces as parts; the highlight shows (a screenshot saved to the scratch folder).

    python3 tests/mcp/test_callsubd_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [socket]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
sock = sys.argv[2] if len(sys.argv) > 2 else "/tmp/sfcall.sock"
scratch = tempfile.mkdtemp(prefix="dncallsubd-")
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail).replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.killed, self.call_started, self.stop_flag = inst, "", None, False
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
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
    return text, bool(res.get("isError")) or "error" in r


def ctl(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S)
    finally:
        dog.call_started = None


def panel(**kw):
    return ctl(dict({"cmd": "callouts", "op": "panel"}, **kw))


def press(name):
    r = panel()["rects"].get(name)
    if not r:
        return {"ok": False, "error": "no control " + name}
    return ctl({"cmd": "click", "at": [r[0] + r[2] // 2, r[1] + r[3] // 2]})


def listing():
    return ctl({"cmd": "callouts", "op": "list"})["callouts"]


def by_number(n):
    return next((c for c in listing() if c["number"] == n), None)


def prompt():
    return ctl({"cmd": "state"}).get("prompt", "")


def typed(text):
    ctl({"cmd": "type", "text": text})
    ctl({"cmd": "key", "key": "Enter"})


def newest_id():
    t, _ = call("get_scene")
    rows = [json.loads(line) for line in t.splitlines() if line.startswith("{")]
    return max(r["id"] for r in rows) if rows else None


try:
    t, err = call("run_command", command="SubDBox 0,0,0 20,20,0 10")
    check(not err, "a SubD box", t)
    subd = newest_id()
    t, err = call("run_command", command="MeshBox 40,0,0 60,20,0 10")
    check(not err, "a mesh box", t)
    mesh = newest_id()
    ctl({"cmd": "view", "name": "Perspective", "action": "camera", "fit": "all"})

    # ---- 1. the user's case: Callout, a click on the SubD
    typed("Callout")
    typed("Scope=Face")
    r = ctl({"cmd": "view", "name": "Perspective", "at": [10, 10, 5]})
    check(prompt().startswith("More parts"), "the SubD clicked: its face taken (More parts), not cancelled", (r, prompt()))
    p = panel(draft="lower this seat")
    press("calloutsDone")
    c1 = by_number(1)
    names = (c1 or {}).get("scope", {}).get("names", [])
    check(c1 and c1["scope"]["type"] == "faces" and c1["scope"].get("id") == subd and c1["scope"].get("object_kind") == "subd",
          "callout 1 on the SubD's face", c1)
    check(len(names) == 1 and names[0].startswith("face@"), "its face named face@<id>", names)
    check(c1 and c1["text"] == "lower this seat", "the panel's text", c1)
    summary = [row for row in panel().get("list", []) if row.get("number") == 1]
    check(bool(summary), "the panel lists it", panel().get("list"))

    # ---- 2. a mesh's face
    typed("Callout")
    typed("Scope=Face")
    ctl({"cmd": "view", "name": "Perspective", "at": [50, 10, 5]})
    check(prompt().startswith("More parts"), "the mesh clicked: its face taken", prompt())
    ctl({"cmd": "key", "key": "Enter"})
    typed("mesh face")
    c2 = by_number(2)
    check(c2 and c2["scope"].get("id") == mesh and c2["scope"].get("object_kind") == "mesh" and len(c2["scope"].get("faces", [])) == 1,
          "callout 2 on the mesh's face", c2)
    check(c2 and any("mesh face" in s for s in c2["scope"].get("says", [])), "said as a mesh face", c2)

    # ---- 3. Object scope; an edge given by MCP
    typed("Callout")
    typed("Scope=Object")
    ctl({"cmd": "view", "name": "Perspective", "at": [10, 10, 5]})
    typed("whole chair")
    c3 = by_number(3)
    check(c3 and c3["scope"]["type"] == "object" and c3["scope"].get("id") == subd, "callout 3: the whole SubD", c3)
    typed("Callout")
    typed("Scope=Edge")
    t, err = call("send_input", part={"id": subd, "edge": 2})
    check(not err and prompt().startswith("More parts"), "send_input part= gives the SubD's edge to Callout", (t, prompt()))
    ctl({"cmd": "key", "key": "Enter"})
    ctl({"cmd": "key", "key": "Enter"})
    c4 = by_number(4)
    check(c4 and c4["scope"]["type"] == "edges" and c4["scope"].get("names", [""])[0].startswith("edge@"), "callout 4 on the SubD's edge, named", c4)

    # ---- 4. by name through callouts add; the model moved
    t, err = call("callouts", op="add", part={"id": subd, "face": names[0] if names else "face@1"}, text="by name")
    check(not err, "callouts add part= by the SubD face's name", t)
    c5 = by_number(5)
    check(c5 and c5["scope"].get("names") == names, "callout 5 names the same face", c5)
    t, err = call("select", ids=[subd])
    t, err = call("run_command", command="Move 0,0,0 0,0,3")
    c5b = by_number(5)
    check(c5b and c5b["scope"].get("names") == names and not c5b.get("notes"), "after a Move the same face, nothing missing", c5b)

    # ---- 5. select and highlight
    r = ctl({"cmd": "callouts", "op": "select", "number": 1})
    check(r.get("ok"), "callouts select 1 picks the SubD face as a part", r)
    ctl({"cmd": "callouts", "op": "highlight", "select": 1})
    shot = os.path.join(scratch, "callout_subd.png")
    r = ctl({"cmd": "screenshot", "view": "Perspective"})
    if r.get("png"):
        with open(shot, "wb") as f:
            f.write(base64.b64decode(r["png"]))
    check(os.path.exists(shot), "screenshot saved", {k: v for k, v in r.items() if k != "png"})
    print("screenshot:", shot)
finally:
    dog.stop_flag = True
    if dog.killed:
        print("FAIL the instance was stopped: " + dog.killed)
        failed += 1
    try:
        m.close()
    except Exception:  # noqa: BLE001
        pass
    inst.quit()
    inst.stop()

print("%d failed" % failed if failed else "all passed")
sys.exit(1 if failed else 0)
