# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39J2 (docs/commands/batch39_plan.md §39J): SubD sockets that really open and are counted, several regions scaled
each about its own centre, clearance between a SubD and a ball, live in a test instance of DNURBS of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops the instance above
1.5 GB or when one call takes more than 90 s. Every model here is made in the test (a block with three arms).

- row 7: find_commands 'cup' / 'socket' / 'opening' / 杯口 finds the method; describe_command ExtrudeSubD has it; a SubD
  bar with three arm ends made sockets (intent op=socket in one step, and ExtrudeSubD Inset= by hand): check reports 3
  openings; through=true: open rims; get_object counts them too;
- row 8: three picked SubD ends, Scale Individual=Yes: each about its own centre, one undo step;
- row 9: check clearance between a SubD and a ball gives a distance, the same as measured on the limit surface.

    python3 tests/mcp/test_batch39j2_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import math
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
scratch = tempfile.mkdtemp(prefix="dn39j2-")
sock = os.path.join(tempfile.gettempdir(), "dn39j2-%d.sock" % os.getpid())  # short: a socket path has a length limit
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


def info(oid):
    t, _ = call("get_object", id=oid)
    try:
        return json.loads(t[t.index("{"):])
    except ValueError:
        return {}


ENDS = [({"normal": [1, 0, 0], "box": {"min": [29, -11, -1], "max": [31, 11, 21]}}),
        ({"normal": [-1, 0, 0], "box": {"min": [-31, -11, -1], "max": [-29, 11, 21]}}),
        ({"normal": [0, 1, 0], "box": {"min": [-11, 29, -1], "max": [11, 31, 21]}})]
FAR = [{"box": {"min": [59, -40, -10], "max": [61, 40, 30]}},
       {"box": {"min": [-61, -40, -10], "max": [-59, 40, 30]}},
       {"box": {"min": [-40, 59, -10], "max": [40, 61, 30]}}]


def three_arms():
    """A block 60 x 60 x 20 with three arms pulled out 30 (+x, -x, +y); gives its id, the arm ends picked."""
    clear()
    run("SubDBox XFaces=3 YFaces=3 ZFaces=1 -30,-30,0 30,30,0 20")
    oid = objects()[0]["id"]
    for i, w in enumerate(ENDS):
        call("select_parts", id=oid, kind="faces", where=w, **({} if i == 0 else {"mode": "add"}))
    run("ExtrudeSubD Mode=Region 30")
    return oid


def ends_box(oid, k):
    t, _ = call("list_vertices", id=oid, where=FAR[k])
    pts = [json.loads(line).get("point") or json.loads(line).get("position") for line in t.splitlines() if line.startswith("{")]
    pts = [p for p in pts if p]
    if not pts:
        return None
    lo = [min(p[i] for p in pts) for i in range(3)]
    hi = [max(p[i] for p in pts) for i in range(3)]
    return lo, hi


try:
    # ---- row 7: finding the method
    for q in ("cup end on a subd", "socket", "make an opening in the end", "杯口"):
        t, err = call("find_commands", query=q)
        check(not err and "intent op=socket" in t and "ExtrudeSubD Inset=" in t, "row 7: find_commands '%s' finds the socket method" % q, t[:600])
    t, err = call("describe_command", name="ExtrudeSubD")
    check(not err and "socket" in t and "Inset=2 -8" in t and "intent op=socket" in t, "row 7: describe_command ExtrudeSubD has the socket recipe", t[:400])
    t, err = call("describe_tool", name="intent", full=True)
    check(not err and '"op": "socket"' in t.replace("\\", ""), "row 7: describe_tool intent has op=socket with an example", t[:300])

    # ---- row 7: three sockets in one step (intent op=socket) on the three arm ends
    bar = three_arms()
    before = info(bar).get("openings", {})
    check(before.get("count") == 0, "row 7: the bar before: 0 openings", json.dumps(before)[:400])
    # The ends: all faces whose middles lie at the arms' far ends.
    t, err = call("list_faces", id=bar)
    rows = [json.loads(line) for line in t.splitlines() if line.startswith("{")]
    ends = [r["index"] for r in rows if r["centre"][0] > 59 or r["centre"][0] < -59 or r["centre"][1] > 59]
    check(len(ends) == 3, "row 7: three end faces", t[:600])
    t, err = call("intent", op="socket", id=bar, faces=ends, wall=3, depth=12)
    check(not err and "3 sockets" in t and "3 openings: 3 recess mouths" in t, "row 7: intent op=socket makes 3 sockets and counts 3 openings", t)
    t, err = call("check", ids=[bar])
    check(not err and "openings" in t and "3 openings" in t, "row 7: check ids=[bar] reports 3 openings", t[:1500])
    o = info(bar).get("openings", {})
    check(o.get("count") == 3 and o.get("recesses") == 3 and o.get("open_rims") == 0, "row 7: get_object openings: 3 recess mouths", json.dumps(o)[:600])
    widths = [x.get("across", 0) for x in o.get("list", [])]
    check(len(widths) == 3 and all(5 < w < 20 for w in widths), "row 7: each a cavity 5 to 20 across (the end is 20, the walls 3; measured on the smooth surface): %s" % ", ".join("%.3g" % w for w in widths), widths)
    t, err = call("undo")
    check(info(bar).get("openings", {}).get("count") == 0, "row 7: one undo takes the three sockets back")

    # through=true: the floors taken out, real holes (open rims)
    t, err = call("intent", op="socket", id=bar, faces=ends, wall=3, depth=12, through=True)
    o = info(bar).get("openings", {})
    check(not err and o.get("open_rims") == 3 and o.get("count") == 3, "row 7: through=true: 3 open rims (holes in the surface)", t + "\n" + json.dumps(o)[:400])
    call("undo")

    # by hand, as the guide says: the ends picked, ExtrudeSubD Inset=3 -12
    for i, w in enumerate(FAR):
        call("select_parts", id=bar, kind="faces", where=w, **({} if i == 0 else {"mode": "add"}))
    t, err = run("ExtrudeSubD Mode=Region Inset=3 -12")
    check(not err and "3 regions" in t and "a recess with a rim 3 wide" in t, "row 7: by hand: ExtrudeSubD Inset=3 -12 on the three ends", t)
    t, err = call("check", ids=[bar], checks=["openings"])
    check(not err and "3 openings" in t, "row 7: check openings: 3", t[:800])

    # ---- row 8: Scale Individual=Yes on three picked ends
    bar = three_arms()
    boxes0 = [ends_box(bar, k) for k in range(3)]
    t, err = run("Scale Individual=Yes Enter 1.5")
    check(not err and "3 parts each scaled about its own centre" in t, "row 8: Scale Individual=Yes: 3 parts, each about its own centre", t)
    boxes1 = [ends_box(bar, k) for k in range(3)]
    ok = all(b0 and b1 for b0, b1 in zip(boxes0, boxes1))
    detail = []
    for b0, b1 in zip(boxes0, boxes1):
        if not (b0 and b1):
            continue
        c0 = [(b0[0][i] + b0[1][i]) / 2 for i in range(3)]
        c1 = [(b1[0][i] + b1[1][i]) / 2 for i in range(3)]
        s0 = math.dist(b0[0], b0[1])
        s1 = math.dist(b1[0], b1[1])
        detail.append((c0, c1, s0, s1))
        ok = ok and math.dist(c0, c1) < 1e-3 and abs(s1 - 1.5 * s0) < 1e-3
    check(ok, "row 8: each end's centre stayed, its size 1.5 times (centres moved %s)" % ", ".join("%.2g" % math.dist(d[0], d[1]) for d in detail), detail)
    t, err = call("get_history")
    t, err = call("undo")
    boxes2 = [ends_box(bar, k) for k in range(3)]
    check(all(b and abs(math.dist(b[0], b[1]) - math.dist(b0[0], b0[1])) < 1e-6 for b, b0 in zip(boxes2, boxes0)),
          "row 8: one undo takes all three back", t)

    # ---- row 9: clearance between a SubD and a ball, on the limit surface
    clear()
    run("SubDBox XFaces=2 YFaces=2 ZFaces=2 -10,-10,0 10,10,0 20")
    run("Sphere 0,0,40 5")
    ids = [o["id"] for o in objects()]
    t, err = call("check", ids=[ids[0]], against=[ids[1]], checks=["clearance"])
    import re
    mm = re.search(r"([0-9.]+) apart", t)
    check(not err and "not measured" not in t and mm is not None, "row 9: check clearance SubD - ball gives a distance", t[:800])
    # The limit surface's top: a SubD box 20 tall smooths to a top below 20; read it from get_object's box (the smooth
    # surface's) and compare: the ball's bottom is at 35.
    top = info(ids[0]).get("box", {}).get("max", [0, 0, 0])[2]
    if mm:
        d = float(mm.group(1))
        check(abs(d - (35 - top)) < 0.01 * (35 - top), "row 9: the distance is the ball's bottom less the smooth surface's top (%.4g vs %.4g)" % (d, 35 - top), t[:600])
    check("smooth (limit) surface" in t or "limit" in t, "row 9: the answer says it was measured on the smooth surface", t[:600])
    # ---- the guide's loops-at-heights example, as written: loops at 30 and 85
    guide = json.load(open(os.path.join(HERE, "..", "..", "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    topic = next(t for t in guide["topics"] if t["name"] == "mesh_subd")
    ex = [e for e in topic["examples"] if e["what"].startswith("Loops at measured heights")]
    check(len(ex) == 1, "guide: the loops-at-heights example is there")
    if ex:
        clear()
        made = []
        for c in ex[0]["calls"]:
            if "run_command" in c:
                t, err = run(c["run_command"])
            else:
                sp = dict(c["select_parts"])
                sp["id"] = made[sp["id"] - 1]
                t, err = call("select_parts", **sp)
            for o in objects():
                if o["id"] not in made:
                    made.append(o["id"])
        t, err = call("list_vertices", id=made[0])
        zs = set()
        for line in t.splitlines():
            if line.startswith("{"):
                v = json.loads(line)
                p = v.get("point") or v.get("position")
                if p:
                    zs.add(round(p[2], 6))
        zs = sorted(zs)
        check(30 in zs and 85 in zs and len(zs) == 4, "guide: loops at heights 30 and 85 (control points at z %s)" % zs, t[:500])

    # ---- surface weight: the three-socket bar's control faces
    bar = three_arms()
    plain = info(bar)
    t, err = call("list_faces", id=bar)
    rows = [json.loads(line) for line in t.splitlines() if line.startswith("{")]
    ends = [r["index"] for r in rows if r["centre"][0] > 59 or r["centre"][0] < -59 or r["centre"][1] > 59]
    call("intent", op="socket", id=bar, faces=ends, wall=3, depth=12)
    print("weight: control faces %s -> %s with the three sockets" % (plain.get("faces"), info(bar).get("faces")))
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
