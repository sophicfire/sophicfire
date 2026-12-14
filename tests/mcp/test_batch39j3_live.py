# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39J3 (docs/commands/batch39_plan.md §39J, rows 10 and 11): edges picked by where they are, face names that
follow their faces, Cylinder to a point, Polyline closing itself, and plan's references, live in a test instance of
DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A
watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

- row 10: intent fillet where={"z": "max"} rounds the top edges with no index (the answer lists them); select_parts and
  send_input part= take where= too ("max", face=, near=); a face named with name_object stays on its face through the
  fillet, a push and a boolean, and a step that leaves no face where a named one was says the name was lost;
- row 11: 'Cylinder 0,0,10 5 40,0,10' lies along x in one call; a Polyline that closed itself takes an Enter after it
  without an error or a repeat; plan's answer lists what "$N" and "$name" stand for.

    python3 tests/mcp/test_batch39j3_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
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
scratch = tempfile.mkdtemp(prefix="dn39j3-")
sock = os.path.join(tempfile.gettempdir(), "dn39j3-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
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
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def run(line):
    return call("run_command", command=line)


def new_id(text):
    for line in text.splitlines():
        if line.startswith("new: id "):
            return int(line.split()[2].rstrip(","))
    return None


def fresh():
    call("send_input", key="Escape")
    call("select_parts", mode="none")
    run("SelAll")
    run("Delete")


def rows(text):
    out = []
    for line in text.splitlines():
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


def indices(text):
    return sorted(r.get("index") for r in rows(text))


def field(text, key):
    for line in text.splitlines():
        if line.startswith(key + ": "):
            return line[len(key) + 2:]
    return None


def picked(text):
    """select_parts' 'Picked edges (object:index): 3:0, 3:4' as the indices."""
    for line in text.splitlines():
        if line.startswith("Picked "):
            rest = line.split(": ", 1)[1]
            return [] if rest == "none" else sorted(int(x.split(":")[1]) for x in rest.split(", "))
    return None


def details(i):
    t, _ = call("get_object", id=i)
    for line in t.splitlines():
        if line.startswith("{"):
            try:
                return json.loads(line)
            except ValueError:
                pass
    try:
        return json.loads(t)
    except ValueError:
        return {}


def named_faces(i):
    """get_object's named faces as {name: face index}."""
    d = details(i)
    out = {}
    for f in d.get("named_faces", d.get("faces_named", [])) or []:
        if isinstance(f, dict) and f.get("name"):
            out[f["name"]] = f.get("face")
    return out


def face_where(i, where):
    t, err = call("list_faces", id=i, where=where)
    return indices(t) if not err else None


def running():
    """The command waiting now ('' for none), from get_state's JSON."""
    t, _ = call("get_state")
    try:
        return json.loads(t).get("running", "")
    except ValueError:
        return t


try:
    # ---- row 10: edges by where they are; names on faces
    fresh()
    t, err = run("Box 0,0,0 30,20,0 8")
    box = new_id(t)
    check(box is not None, "a box 30 x 20 x 8", t)
    top = face_where(box, {"z": "max"})
    check(top is not None and len(top) == 1, "list_faces where={\"z\": \"max\"}: the top, no level needed", str(top))
    top = top or face_where(box, {"z": 8})
    front = face_where(box, {"normal": [0, -1, 0], "angle": 5})
    right = face_where(box, {"x": "max"}) or face_where(box, {"x": 30})
    check(top and len(top) == 1 and front and len(front) == 1 and right and len(right) == 1,
          "list_faces where={\"z\": \"max\"} / {\"x\": \"max\"}: the top and the right side, no index needed", "%s %s %s" % (top, front, right))
    t, err = call("name_object", id=box, face=top[0], name="top")
    t2, err2 = call("name_object", id=box, face=front[0], name="front")
    t3, err3 = call("name_object", id=box, face=right[0], name="end")
    check(not err and not err2 and not err3, "three faces named: top, front, end", t + t2 + t3)

    t, err = call("list_edges", id=box, where={"z": "max"})
    check(not err and field(t, "matched") == "4", "list_edges where={\"z\": \"max\"}: the 4 top edges", t[:500])
    t, err = call("intent", op="fillet", id=box, where={"z": "max"}, radius=2)
    check(not err and "4 edges where" in t and "picked by where they are" in t and "straight edge" in t,
          "intent fillet where={\"z\": \"max\"}: the top edges rounded with no index, the answer says which", t[:1500])
    f = details(box).get("faces")
    check(f == 10, "the box has 10 faces after the fillet", str(f))
    names = named_faces(box)
    check(names.get("top") == (face_where(box, {"z": 8}) or [None])[0] and names.get("front") == (face_where(box, {"normal": [0, -1, 0], "angle": 5}) or [None])[0],
          "after the fillet the names are on the top (smaller) and the front (shorter)", json.dumps(names))

    # A push on the right end: the top and the front grow, the end moves; all three names stay on their faces.
    end = (face_where(box, {"x": 30}) or [None])[0]
    t, err = call("push_face", id=box, faces=[end], distance=6)
    names = named_faces(box)
    check(not err and names.get("end") == (face_where(box, {"x": 36}) or [None])[0] and names.get("top") == (face_where(box, {"z": 8}) or [None])[0]
          and "front" in names, "after push_face the end (moved), the top and the front keep their names", t[:300] + "\n" + json.dumps(names))

    # A boolean: a hole through the top. The result keeps the names (found by the surfaces they were on).
    t, err = run("Cylinder 10,10,-1 3 20")
    cyl = new_id(t)
    call("select", ids=[box])
    t, err = run("BooleanDifference")
    if "running: (none)" not in t:
        call("select", ids=[cyl])
        t, err = call("send_input", key="Enter")
    body = None
    for line in t.splitlines():
        if (line.startswith("new: id ") or line.startswith("changed: id ")) and ("Brep" in line or "olysurface" in line):
            body = int(line.split()[2])
    body = body or box
    names = named_faces(body)
    check(names.get("top") == (face_where(body, {"z": 8}) or [None])[0] and "front" in names and "end" in names and "was lost" not in t,
          "after BooleanDifference the top with a hole in it is still 'top' (front and end too)", t[:800] + "\n" + json.dumps(names))

    # A step that leaves no face where 'end' was: said, and not moved to another face.
    # A block joined over the whole end: the end face is inside the union, so no face of the result lies where it was.
    t, err = run("Box 30,-5,-2 50,25,-2 12")
    cover = new_id(t)
    call("select", ids=[body, cover])
    t, err = run("BooleanUnion")
    names_after = {}
    for line in t.splitlines():
        if line.startswith("new: id ") or line.startswith("changed: id "):
            names_after = named_faces(int(line.split()[2]))
    check("face name 'end'" in t and "was lost" in t and "end" not in names_after and "top" in names_after and "front" in names_after,
          "a union over the whole end says 'face name 'end' ... was lost'; the name is on no other face, top and front keep theirs",
          t[:1500] + "\n" + json.dumps(names_after))

    # send_input part= with where=: edges given to a waiting FilletEdge.
    fresh()
    t, err = run("Box 0,0,0 20,20,0 10")
    b2 = new_id(t)
    t, err = run("FilletEdge Radius=1")
    t, err = call("send_input", part={"id": b2, "where": {"face": {"normal": [0, 0, -1]}}})
    check(not err and "Edges" in t and "given to FilletEdge" in t, "send_input part={id, where={face: bottom}}: the 4 bottom edges given to FilletEdge", t[:600])
    t, err = call("send_input", key="Enter")
    check(not err and details(b2).get("faces") == 10, "Enter rounds them", t[:400])
    t, err = call("select_parts", id=b2, kind="edges", where={"near": [20, 10, 10.5]})
    check(not err and picked(t) is not None and len(picked(t)) == 1, "select_parts where={\"near\": [x, y, z]}: the one edge nearest the point", t[:400])

    # ---- row 11: Cylinder to a point, Polyline closed then Enter, plan's references
    fresh()
    t, err = run("Cylinder 0,0,10 5 40,0,10")
    cid = new_id(t)
    size = None
    for line in t.splitlines():
        if line.startswith("new: id "):
            size = line.split("Brep", 1)[-1].strip() if "Brep" in line else line
    check(not err and cid is not None and "running: (none)" in t and size and size.startswith("40 x 10 x 10"),
          "'Cylinder 0,0,10 5 40,0,10': along x, 40 long, made in the one call (no stop for a height)", t[:500])
    t, err = run("Cylinder 100,0,0 5 30")
    check(not err and "x 30" in (t.splitlines()[0] if t else ""), "a number is still the height", t[:300])

    t, err = run("Polyline 0,0,0 10,0,0 10,10,0")
    t, err = call("send_input", text="0,0,0")
    closed = new_id(t)
    check(not err and closed is not None and "running: (none)" in t, "Polyline closed on its first point: made, nothing waiting", t[:400])
    t, err = call("send_input", key="Enter")
    check(not err and "did nothing" in t and not running(), "an Enter after it: not an error, Polyline not repeated", t[:400])
    t, err = run("Enter")
    check(not err and "did nothing" in t and not running(), "run_command 'Enter' after it: the key, not an error ('there is no command Enter')", t[:400])
    t, err = call("send_input", text="Enter")
    check(not err and "did nothing" in t and not running(),
          "send_input text='Enter' after it: the key, no command started (it typed 'Enter' and ran Centermark)", t[:400])
    t, err = run("Polyline 20,0,0 30,0,0 30,10,0 20,0,0 Enter")
    check(not err and new_id(t) is not None and not t.startswith("error") and "running: (none)" in t,
          "'Polyline ... back to the start, then Enter' in one line: made, no error, nothing repeated", t[:500])

    t, err = call("plan", mode="dry_run", steps=[{"name": "plate", "calls": [{"tool": "run_command", "command": "Box 0,0,0 40,20,0 6"}]},
                                                 {"name": "peg", "calls": [{"tool": "run_command", "command": "Cylinder 20,10,6 3 10"}]}])
    check(not err and "references" in t and '"$1" = #' in t and '"$plate" = #' in t and '"$peg" = #' in t,
          "plan's answer lists \"$1\", \"$plate\" and \"$peg\" with their objects", t[-900:])
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
