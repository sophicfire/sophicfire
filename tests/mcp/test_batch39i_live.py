# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39I (docs/commands/callout.md): callouts through MCP, in a test instance of DNURBS of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog kills this instance
(its pid only) above 1.5 GB or when one call takes more than 90 s.

- the connect instructions and get_scene speak of callouts;
- callouts add (a part, a sphere, a box, a cage, a polyhedron), list (scope found again, what a region holds),
  update (move_points, to_points), reply done=true, delete (only the AI's own);
- the Callout command typed puts a user's callout an AI client cannot delete;
- select_parts callout=N picks the scope; one undo step per change; screenshots still work with callouts;
- dragging a region point in the view (the control channel's mouse) moves it, snapped exactly onto a box's corner, in
  one undo step.

    python3 tests/mcp/test_batch39i_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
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
scratch = tempfile.mkdtemp(prefix="dn39i-")
sock = os.path.join(tempfile.gettempdir(), "dn39i-%d.sock" % os.getpid())
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    def __init__(self, inst):
        self.inst, self.call_started, self.stop_flag, self.peak = inst, None, False, 0.0
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch).start()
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
    images = [c for c in res.get("content", []) if c.get("type") == "image"]
    if "error" in r:
        return "error: " + r["error"].get("message", ""), True, images
    return text, bool(res.get("isError")), images


def ctl(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S)
    finally:
        dog.call_started = None


def callouts(**args):
    t, err, _ = call("callouts", **args)
    try:
        return (json.loads(t) if not err else {"error": t}), err
    except ValueError:
        return {"error": t}, True


def by_number(listing, n):
    for c in listing.get("callouts", []):
        if c["number"] == n:
            return c
    return None


try:
    check("callouts op=list" in m.instructions and "keep" in m.instructions, "instructions: read callouts first, keep scopes untouched")
    t, err, _ = call("run_command", command="Box 0,0,0 20,20,0 10")
    check(not err, "a box", t)
    scene = ctl({"cmd": "scene"})
    box = scene["objects"][0]["id"]
    t, err, _ = call("list_faces", id=box)
    top = None
    for line in t.splitlines():
        if line.startswith("{"):
            row = json.loads(line)
            if abs(row.get("center", row.get("centre", [0, 0, 0]))[2] - 10) < 1e-6 or row.get("normal") == [0, 0, 1]:
                top = row["index"]
    check(top is not None, "list_faces gives the top face", t[:500])

    # ---- add: a part, a sphere, a box, a cage, a polyhedron
    r, err = callouts(op="add", kind="ask", part={"id": box, "face": top}, text="Is this the face to raise?")
    check(not err and r.get("number") == 1, "add on a face: number 1", r)
    r, err = callouts(op="add", kind="keep", sphere={"centre": [0, 0, 0], "radius": 4}, text="keep this corner")
    check(not err and r.get("number") == 2, "add a sphere region: number 2", r)
    r, err = callouts(op="add", kind="change", box={"min": [15, 15, -1], "max": [25, 25, 12]}, text="round here")
    check(not err and r.get("number") == 3, "add a box region", r)
    r, err = callouts(op="add", kind="change", cage={"size": [10, 10, 10], "points": [3, 3, 3], "degree": 1,
                                                     "plane": {"origin": [30, 0, 0], "x": [1, 0, 0], "y": [0, 1, 0]}})
    check(not err and r.get("number") == 4 and len(r["callout"]["scope"]["cage"]["control_points"]) == 27, "add a 3x3x3 cage region", r)
    r, err = callouts(op="add", kind="ask", polyhedron={"points": [[0, 0, 0], [1, 0, 0], [0, 1, 0]], "faces": [[0, 1, 2]]})
    check(err and "not closed" in r.get("error", ""), "an open polyhedron is refused", r)
    r, err = callouts(op="add", kind="maybe", at=[0, 0, 0])
    check(err, "a kind that is not change, keep or ask is refused", r)

    # ---- list: scope as it is now, what regions hold
    lst, err = callouts()
    check(not err and lst.get("open") == 4, "list: four open", lst)
    c1 = by_number(lst, 1)
    check(c1 and c1["kind"] == "ask" and c1["author"] == "ai" and c1["scope"]["faces"] == [top], "list: callout 1 on the top face, by the AI", c1)
    c2 = by_number(lst, 2)
    check(c2 and any(e["id"] == box and e["inside"] == "part" for e in c2.get("inside_now", [])), "list: the sphere holds part of the box", c2)
    c3 = by_number(lst, 3)
    check(c3 and c3["scope"]["type"] == "polyhedron" and c3["scope"]["valid"] and any(e["id"] == box for e in c3.get("inside_now", [])),
          "list: the box region (a polyhedron of 8 points) holds part of the box", c3)
    t, err, _ = call("get_scene")
    check("4 open callouts" in t, "get_scene: 4 open callouts", t[-300:])

    # ---- update: points moved, a sphere to points
    r, err = callouts(op="update", number=4, move_points=[{"index": 13, "to": [35, 5, 5]}, {"index": 22, "to": [37, 5, 18]}])
    check(not err and r["callout"]["scope"]["cage"]["control_points"][22] == [37, 5, 18], "update move_points on the cage", r)
    r, err = callouts(op="update", number=2, to_points=True)
    check(not err and r["callout"]["scope"]["type"] == "polyhedron" and len(r["callout"]["scope"]["polyhedron"]["points"]) == 26,
          "update to_points: the sphere becomes 26 points", r)

    # ---- the user's own (the command typed), which the AI cannot delete
    t, err, _ = call("run_command", command="Callout Kind=Keep Scope=Sphere 40,40,0 3 user_note")
    lst, _ = callouts()
    c5 = by_number(lst, 5)
    check(c5 and c5["author"] == "user" and c5["kind"] == "keep", "the Callout command puts a user's callout (5)", t + json.dumps(lst)[:500])
    r, err = callouts(op="delete", number=5)
    check(err and "user's" in r.get("error", ""), "an AI client cannot delete the user's callout", r)
    r, err = callouts(op="update", number=5, text="changed by AI")
    check(err, "nor change the user's words", r)
    r, err = callouts(op="delete", number=3)
    check(not err and by_number(callouts()[0], 3) is None, "it deletes its own", r)

    # ---- reply done, and one undo step each
    r, err = callouts(op="reply", number=1, done=True, text="raised by 5")
    c1 = by_number(callouts()[0], 1)
    check(not err and c1["status"] == "done" and c1["replies"][0]["author"] == "ai", "reply done=true: done, with the reply", c1)
    t, err, _ = call("undo")
    c1 = by_number(callouts()[0], 1)
    check(c1["status"] == "open" and "replies" not in c1, "undo takes the reply back (one step)", c1)
    t, err, _ = call("undo")
    check(by_number(callouts()[0], 3) is not None, "undo brings back the deleted callout 3", "")
    t, err, _ = call("redo")
    t, err, _ = call("redo")

    # ---- select_parts callout=N
    t, err, _ = call("select_parts", callout=1)
    check(not err and str(top) in t, "select_parts callout=1 picks the top face", t)
    t, err, _ = call("select_parts", mode="none")
    t, err, _ = call("select_parts", callout=99)
    check(err, "select_parts callout=99: no such callout", t)

    # ---- a screenshot with callouts still works
    t, err, imgs = call("screenshot", view="Perspective")
    check(not err and imgs, "screenshot with callouts", t)

    # ---- a region point dragged in the view: snapped onto the box's corner, one undo step
    r, err = callouts(op="add", kind="change", box={"min": [24, 24, 0], "max": [30, 30, 6]})
    n = r["number"]
    ctl({"cmd": "callouts", "op": "highlight", "select": n})
    pts = r["callout"]["scope"]["polyhedron"]["points"]
    # The region's point at (24, 24, 0) to the box's corner (20, 20, 0), in the Top view (End snaps on by default).
    corner = next(i for i, p in enumerate(pts) if p == [24, 24, 0])
    res = ctl({"cmd": "view", "name": "Top", "action": "drag", "at": [24, 24, 0], "to": [20.3, 20.2, 0]})
    lst, _ = callouts()
    moved = by_number(lst, n)["scope"]["polyhedron"]["points"][corner] if by_number(lst, n) else None
    check(moved == [20, 20, 0], "a region point dragged snaps exactly onto the box's corner", (res, moved))
    t, err, _ = call("undo")
    back = by_number(callouts()[0], n)["scope"]["polyhedron"]["points"][corner]
    check(back == [24, 24, 0], "one undo puts the dragged point back", back)
finally:
    dog.stop_flag = True
    try:
        m.p.terminate()
        m.p.wait(timeout=10)
    except Exception:  # noqa: BLE001
        pass
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass

print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
