# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39H3 (docs/commands/batch39_plan.md §39H, rows 8 and 9): picking edges by a plane and by a loop, and the edge
commands finishing on picked edges, live in a test instance of DNURBS of its own (own socket, scratch settings, scratch
Claude Desktop config; the user's DNURBS is never touched). A watchdog stops the instance above 1.5 GB or when one call
takes more than 90 s.

- row 8: list_edges plane={"z": ...} / {"origin", "normal"} and loop=e / {"edge", "face"} / {"edge", "tangent"} on a
  box and on a box with rounded upright corners; select_parts takes the same and picks the same edges; a SubD's too;
  the answers say how many matched and which loop;
- row 9: edges picked, then run_command 'FilletEdge Radius=2' (ChamferEdge Distance=1, BlendEdge Distance=1): done
  with no Enter, one undo step; with no size it waits and a number typed next finishes it.

    python3 tests/mcp/test_batch39h3_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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
scratch = tempfile.mkdtemp(prefix="dn39h3-")
sock = os.path.join(tempfile.gettempdir(), "dn39h3-%d.sock" % os.getpid())  # short: a socket path has a length limit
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


def field(text, key):
    for line in text.splitlines():
        if line.startswith(key + ": "):
            return line[len(key) + 2:]
    return None


def indices(text):
    return sorted(r.get("index") for r in rows(text))


def picked(text):
    """select_parts' 'Picked edges (object:index): 3:0, 3:4' as the indices."""
    for line in text.splitlines():
        if line.startswith("Picked "):
            rest = line.split(": ", 1)[1]
            return [] if rest == "none" else sorted(int(x.split(":")[1]) for x in rest.split(", "))
    return None


def faces_of(i):
    t, _ = call("get_object", id=i)
    for line in t.splitlines():
        if '"faces"' in line or line.startswith("{"):
            try:
                return json.loads(line).get("faces")
            except ValueError:
                pass
    return None


def waiting():
    t, _ = call("get_state")
    return t


try:
    # ---- row 8: a box 20 x 20 x 10
    fresh()
    t, err = run("Box 0,0,0 20,20,0 10")
    box = new_id(t)
    check(box is not None, "a box 20 x 20 x 10", t)
    all_edges = rows(call("list_edges", id=box)[0])
    front = next((r["index"] for r in all_edges
                  if r.get("start") and r.get("end") and abs(r["start"][2] - 10) < 1e-9 and abs(r["end"][2] - 10) < 1e-9
                  and abs(r["start"][1]) < 1e-9 and abs(r["end"][1]) < 1e-9), None)
    check(front is not None, "list_edges gives the front top edge", json.dumps(all_edges[:3]))
    t, err = call("list_edges", id=box, plane={"z": 10})
    top4 = indices(t)
    check(not err and field(t, "matched") == "4" and len(top4) == 4, "list_edges plane={\"z\": 10}: the 4 top edges, 'matched: 4'", t[:600])
    t, err = call("list_edges", id=box, plane={"origin": [3, 3, 10], "normal": [0, 0, 1]})
    check(not err and indices(t) == top4, "plane as origin + normal: the same 4", t[:400])
    t, err = call("list_edges", id=box, plane={"origin": [0, 0, 10], "normal": [0, 10, 20]})
    check(not err and field(t, "matched") == "2", "a slanted plane through the front top and back bottom edges: those 2", t[:400])
    t, err = call("list_edges", id=box, loop=front)
    check(not err and indices(t) == top4 and "boundary loop of face" in (field(t, "loop") or ""),
          "list_edges loop=e: the top face's loop (its 4 edges), the answer says which loop and the other face", t[:600])
    other = (field(t, "loop") or "").split("other face is ")[-1].split(":")[0]
    t, err = call("list_edges", id=box, loop={"edge": front, "face": int(other) if other.isdigit() else -1})
    check(not err and field(t, "matched") == "4" and front in indices(t) and indices(t) != top4,
          "loop={edge, face}: the front face's loop, through the same edge", t[:600])
    t, err = call("list_edges", id=box, loop={"edge": front, "face": int(other) if other.isdigit() else -1}, plane={"z": 10})
    check(not err and indices(t) == [front], "loop and plane together: of the front loop, the edge on the top", t[:400])
    t, err = call("list_edges", id=box, loop=99)
    check(err and "not one of this polysurface's edges" in t, "a wrong edge is said", t)
    t, err = call("select_parts", id=box, kind="edges", plane={"z": 10})
    check(not err and picked(t) == top4 and "4 edges met the condition" in t, "select_parts kind=edges plane=: the same 4 picked, says how many", t)
    t, err = call("select_parts", id=box, loop=front)
    check(not err and picked(t) == top4 and "Loop: the boundary loop of face" in t, "select_parts loop=e (edges with no kind): the same 4", t)

    # ---- row 9: picked edges, then the command with a size: done with no Enter, one undo step
    for line, want in (("FilletEdge Radius=2", "filleted"), ("ChamferEdge Distance=1 Style=Equal", "chamfered"), ("BlendEdge Distance=1", "blended")):
        call("select_parts", id=box, kind="edges", plane={"z": 10})
        t, err = run(line)
        st = waiting()
        n = faces_of(box)
        check(not err and want in t and "Command: none" not in t and "Press Enter" not in st and (n or 0) > 6,
              "picked edges, run_command '%s': %s at once, no Enter (%s faces)" % (line, want, n), t + "\n" + st)
        t, err = call("undo")
        check(not err and faces_of(box) == 6, "one undo takes '%s' back" % line, t)
    call("select_parts", id=box, kind="edges", plane={"z": 10})
    t, err = run("FilletEdge")
    check(not err and "FilletEdge" in waiting() and faces_of(box) == 6, "picked edges, FilletEdge with no size: it waits", t)
    t, err = call("send_input", text="1.5")
    check(not err and faces_of(box) == 10 and "Press Enter" not in waiting(), "a number typed next: done", t)
    call("undo")

    # ---- row 8 on rounded corners: the 4 upright edges rounded, the top's loop is 8 tangent edges
    ups = [r["index"] for r in rows(call("list_edges", id=box)[0])
           if r.get("start") and r.get("end") and abs(abs(r["start"][2] - r["end"][2]) - 10) < 1e-9]
    check(len(ups) == 4, "the 4 upright edges", str(ups))
    call("select_parts", id=box, edges=ups)
    t, err = run("FilletEdge Radius=3")
    check(not err and faces_of(box) == 10, "upright corners rounded R3 in one call", t)
    t, err = call("list_edges", id=box, plane={"z": 10})
    rim = indices(t)
    check(not err and len(rim) == 8, "the top's rim: 4 lines and 4 arcs on z=10", t[:600])
    t, err = call("list_edges", id=box, loop={"edge": rim[0], "tangent": True})
    check(not err and indices(t) == rim and "tangent chain" in (field(t, "loop") or ""), "loop tangent=true from one rim edge: all 8, round the corners", t[:600])
    t, err = call("list_edges", id=box, loop=rim[0])
    check(not err and indices(t) == rim, "loop=e: the top face's loop is the same 8", t[:400])
    t, err = call("select_parts", id=box, loop={"edge": rim[0], "tangent": True})
    check(not err and picked(t) == rim, "select_parts takes the tangent loop too", t)
    t, err = run("FilletEdge Radius=1")
    check(not err and (faces_of(box) or 0) > 10 and "Press Enter" not in waiting(), "and FilletEdge Radius=1 rounds the whole rim at once", t)

    # ---- a SubD: plane and loop are its where keys
    fresh()
    t, err = run("SubDBox 0,0,0 20,20,0 20")
    sd = new_id(t)
    t, err = call("list_edges", id=sd, plane={"z": 20})
    n_top = int(field(t, "matched") or 0)
    check(not err and n_top > 0, "a SubD box: list_edges plane={\"z\": 20} lists its top edges", t[:400])
    e0 = indices(t)[0] if indices(t) else 0
    t, err = call("list_edges", id=sd, loop=e0)
    check(not err and int(field(t, "matched") or 0) > 1, "loop=e on a SubD: its edge loop", t[:400])
    t, err = call("select_parts", id=sd, loop=e0)
    check(not err and "edges" in t and "met the condition" in t, "select_parts loop= on a SubD picks the edge loop", t[:400])
    t, err = call("list_edges", id=sd, loop={"edge": e0, "tangent": True})
    check(err and "polysurface's" in t, "tangent= on a SubD is refused with why", t)
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
