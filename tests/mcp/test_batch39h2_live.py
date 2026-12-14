# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39H2 (docs/commands/batch39_plan.md §39H): ExtrudeSubD pushed in, regions, and the guide's socket example, live
in a test instance of DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS
is never touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

- row 5: ExtrudeSubD with a negative distance makes a recess with a rim (Inset=Auto) and says so; Inset=0 warns of a
  knife-edge rim (zero thickness); deeper than the body warns of self-intersection with the distance to the far side;
- row 6: two faces that meet only at a corner point, Mode=Region: two regions, each with its own walls, and the answer
  says how many; SplitAngle=45 splits a region round a box's corner;
- row 7: the guide's socket example (mesh_subd, "A socket end on a SubD rod") runs as written, and the ball sits in the
  socket (inside the rim, clear of the wall).

    python3 tests/mcp/test_batch39h2_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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
scratch = tempfile.mkdtemp(prefix="dn39h2-")
sock = os.path.join(tempfile.gettempdir(), "dn39h2-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail).replace("\n", "\n     ")))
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


def objects():
    t, _ = call("get_scene")
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def clear():
    call("send_input", key="Escape")
    if objects():
        run("SelAll")
        run("Delete")


def subd_info(oid):
    t, _ = call("get_object", id=oid)
    try:
        return json.loads(t[t.index("{"):])
    except ValueError:
        return {}


def top_faces(oid, z):
    return call("select_parts", id=oid, kind="faces", where={"z": z})


try:
    # ---- row 5: pushed in
    clear()
    run("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 4000,4000,0 4000")
    box = objects()[0]["id"]
    top_faces(box, 4000)
    t, err = run("ExtrudeSubD Mode=Region -2000")
    info = subd_info(box)
    check(not err and "a recess with a rim 400 wide" in t and "Warning" not in t,
          "row 5: ExtrudeSubD -2000 makes a recess with a rim (inset 400 first, Auto) and says so, no warning", t)
    check(info.get("closed") is True and info.get("faces") == 40,
          "row 5: the SubD stays closed, 24 + 8 (rim ring) + 8 (walls) faces", json.dumps(info)[:600])
    t, err = call("check", ids=[box], checks=["valid", "closed"])
    check(not err and t.startswith("PASS"), "row 5: check valid / closed pass", t[:800])
    call("undo")
    top_faces(box, 4000)
    t, err = run("ExtrudeSubD Mode=Region Inset=0 -2000")
    check("Warning: pushed in with no inset" in t and "zero thickness" in t, "row 5: Inset=0 warns of a knife-edge rim (zero thickness)", t)
    call("undo")
    top_faces(box, 4000)
    t, err = run("ExtrudeSubD Mode=Region -6000")
    check("self-intersecting" in t and "the nearest is 4000 away" in t, "row 5: deeper than the box warns of self-intersection (the far side 4000 away)", t)
    call("undo")

    # ---- row 6: faces meeting only at a corner point
    t, err = call("list_faces", id=box, where={"z": 4000})
    rows = [json.loads(line) for line in t.splitlines() if line.startswith("{")]
    diag = [r["index"] for r in rows if (r["centre"][0] < 2000) == (r["centre"][1] < 2000)]
    check(len(diag) == 2, "row 6: two top faces on a diagonal (they share only the top's middle point)", t[:800])
    call("select_parts", id=box, faces=diag)
    t, err = run("ExtrudeSubD Mode=Region 1000")
    info = subd_info(box)
    check(not err and "2 regions" in t and "1 pair meets only at a corner point, extruded separately" in t,
          "row 6: Mode=Region extrudes them as 2 regions and says so", t)
    check(info.get("faces") == 32 and info.get("closed") is True, "row 6: each with its own 4 walls (24 + 8 faces), closed", json.dumps(info)[:600])
    call("undo")
    t, err = call("select_parts", id=box, kind="faces", where={"box": {"min": [0, 0, 2000], "max": [4001, 4001, 4000]}, "normal": [1, 1, 0], "angle": 50})
    t, err = run("ExtrudeSubD Mode=Region SplitAngle=45 1000")
    info = subd_info(box)
    check(not err and "2 regions" in t and "split where they turn more than 45 degrees" in t and info.get("faces") == 36,
          "row 6: SplitAngle=45 extrudes the upper +x and +y faces as two wings (not one collar round the corner)", t + "\n" + json.dumps(info)[:400])
    clear()

    # ---- row 7: the guide's socket example, as written
    guide = json.load(open(os.path.join(HERE, "..", "..", "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    topic = next(t for t in guide["topics"] if t["name"] == "mesh_subd")
    ex = [e for e in topic["examples"] if e["what"].startswith("A socket end on a SubD rod")]
    check(len(ex) == 1 and ex[0].get("needs") == "MCP", "row 7: the guide has the socket example (needs MCP)")
    if ex:
        made, err_at = [], ""
        for i, c in enumerate(ex[0]["calls"]):
            if "run_command" in c:
                t, err = run(c["run_command"])
            elif "select_parts" in c:
                sp = dict(c["select_parts"])
                sp["id"] = made[sp["id"] - 1]
                t, err = call("select_parts", **sp)
            else:
                t, err = "a kind of call this test does not run", True
            if err or t.startswith("error:"):
                err_at = "call %d: %s" % (i + 1, t[:800])
                break
            for o in objects():
                if o["id"] not in made:
                    made.append(o["id"])
        check(not err_at and len(made) == 2, "row 7: the socket example runs as written (a SubD and a ball)", err_at)
        if len(made) == 2:
            rod = subd_info(made[0])
            boxes = {o["id"]: o for o in objects()}
            t, err = call("check", ids=[made[0]], checks=["valid", "closed"])
            check(not err and t.startswith("PASS") and rod.get("closed") is True, "row 7: the rod with its socket is one closed SubD", t[:600])
            t, err = call("check", ids=[made[0]], against=[made[1]], checks=["clearance"])
            check(not err and ("clear" in t.lower()) and "intersect" not in t.lower(), "row 7: the ball is clear of the socket's wall", t[:800])
            rmax = boxes[made[0]]["max"][2]
            bmin, bmax = boxes[made[1]]["min"][2], boxes[made[1]]["max"][2]
            check(bmin < rmax < bmax, "row 7: the ball sits in the socket (its bottom below the rim, its top above)",
                  "rim %s ball %s .. %s" % (rmax, bmin, bmax))
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
