# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39Y (docs/commands/batch39_plan.md §39Y): the fast path from a generated mesh, live in a test instance of
Sophicfire of its own (own short socket under /tmp, scratch settings, scratch Claude Desktop config; the user's
Sophicfire is never touched; Full permission, the import question answered Yes as a user would). A watchdog kills the
instance above 1.5 GB or when one call takes over 90 s. The mesh is made here: a stool-like chair of boxes (four legs,
a seat slab, two back posts and a rail), written as an .obj the way generators do (+Y up), turned 90 degrees so its
mirror plane is not x = 0, at half size.

1. reference_mesh op=import orient=true level=450: upright (+y up taken), the mirror plane found and turned onto
   x = 0, on the ground, the seat's top at 450 above the bottom; one object.
2. mesh_skeleton: four ends (the feet), the seat a plate (about 20 thick), not dozens of branches; create=true makes
   the centre lines and the plate's outline as named curves.
3. mesh_skeleton op=sections z=[200]: four loops (the legs), 30 x 30 each.

    python3 tests/mcp/test_batch39y_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path.insert(0, os.path.join(ROOT, "tools", "eval"))
import evallib  # noqa: E402
import reference  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39y-")
sock = "/tmp/dn39y-%d.sock" % os.getpid()
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail).replace("\n", "\n     ")[:3000]))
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


def boxes():
    """The chair in Z-up millimetres: (x0, y0, z0, x1, y1, z1) each."""
    b = []
    for sx in (-1, 1):
        for sy in (-1, 1):
            b.append((sx * 200 - 15, sy * 180 - 15, 0, sx * 200 + 15, sy * 180 + 15, 452))
        b.append((sx * 200 - 15, 165, 452, sx * 200 + 15, 195, 800))  # back posts
    b.append((-215, -195, 450, 215, 195, 470))  # seat slab
    b.append((-215, 165, 760, 215, 195, 800))  # back rail
    return b


def write_obj(path):
    """Half size, turned 90 degrees about up (its mirror plane then y = 0), written +Y up as generators do (x, z, -y)."""
    lines, n = [], 0
    for (x0, y0, z0, x1, y1, z1) in boxes():
        c = [(x, y, z) for z in (z0, z1) for y in (y0, y1) for x in (x0, x1)]
        for (x, y, z) in c:
            X, Y, Z = -y * 0.5, x * 0.5, z * 0.5  # turned 90 degrees, half size
            lines.append("v %g %g %g" % (X, Z, -Y))
        for f in ((1, 3, 4, 2), (5, 6, 8, 7), (1, 2, 6, 5), (3, 7, 8, 4), (1, 5, 7, 3), (2, 4, 8, 6)):
            lines.append("f " + " ".join(str(n + i) for i in f))
        n += 8
    open(path, "w").write("\n".join(lines) + "\n")


inst = evallib.Instance(app, sock, scratch, tier="Full").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, answer=None, **args):
    log = []
    th = threading.Thread(target=reference.answer_question, args=(sock, answer, log)) if answer else None
    if th:
        th.start()
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    if th:
        th.join()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    if "is asking the user to allow" in text:
        end = time.time() + 60
        while time.time() < end:
            st = evallib.ask(sock, {"cmd": "state"})
            if not st.get("file_command", "").startswith("waiting") and not st.get("playing"):
                break
            time.sleep(0.2)
    return text, bool(res.get("isError")) or "error" in r


def objects():
    t, _ = call("get_scene")
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


try:
    # ---- 1. import, put right
    obj = os.path.join(scratch, "chair.obj")
    write_obj(obj)
    t, err = call("reference_mesh", answer="Yes", op="import", path=obj, orient=True, level=450)
    text = t
    check(not err and "Put right (Orient)" in text, "1: import with orient puts it right", text[-1500:])
    check("taken as +y up" in text and "Mirror plane: a clear mirror" in text and "x = 0" in text, "1: +y up taken, mirror found and turned onto x = 0",
          text[-1500:])
    objs = objects()
    mesh = [o for o in objs if o.get("kind") == "Mesh"]
    check(len(mesh) == 1, "1: one mesh", objs)
    if mesh:
        o = mesh[0]
        lo, hi, size = o["min"], o["max"], o["size"]
        # Seat top (470 at full size) at 450: scale 450/470 of the full-size chair 430 wide (x after the turn), 800 tall.
        k = 450 / 470.0
        check(abs(lo[2]) < 0.5 and abs(size[2] - 800 * k) < 3, "1: on the ground, sized by the seat (height %.1f)" % size[2], o)
        check(abs(lo[0] + hi[0]) < 1 and abs(size[0] - 430 * k) < 3 and abs(size[1] - 390 * k) < 3, "1: mirror plane x = 0, left-right along x", o)
        mid = o["id"]

        # ---- 2. skeleton: four feet, the seat a plate
        t, err = call("mesh_skeleton", id=mid)
        check(not err and "1 plate" in t and "Plate p0" in t, "2: the seat is a plate", t[:2500])
        ends = len(re.findall(r"n\d+ end at", t))
        check(ends == 4, "2: four ends (the feet): %d" % ends, t[:2500])
        th = re.search(r"about ([0-9.]+) thick", t)
        check(th and 8 < float(th.group(1)) < 40, "2: the plate's thickness about 19", th.group(0) if th else t[:800])
        nb = re.search(r"(\d+) branches", t)
        check(nb and int(nb.group(1)) <= 14, "2: a handful of branches, not dozens", t[:400])
        before = len(objects())
        t, err = call("mesh_skeleton", id=mid, create=True)
        after = objects()
        names = [o.get("name", "") for o in after]
        check(not err and len(after) > before and any(n.startswith("skeleton b") for n in names) and "plate p0" in names,
              "2: create=true makes named centre lines and the plate's outline", names)

        # ---- 3. sections at 200: the four legs
        t, err = call("mesh_skeleton", op="sections", id=mid, z=[200])
        check(not err and "z = 200: 4 loops" in t, "3: four legs at z = 200", t[:1200])
        sizes = re.findall(r"centre \([^)]*\), ([0-9.]+) x ([0-9.]+)", t)
        check(len(sizes) == 4 and all(abs(float(a) - 30 * k * 0.5 * 2) < 3 for a, _ in sizes), "3: each about 29 across", sizes)
finally:
    dog.stop_flag = True
    try:
        m.close()
    except Exception:
        pass
    inst.stop()
    print("peak %.0f MB%s" % (dog.peak, ", killed: " + dog.killed if dog.killed else ""))
    print("FAILED %d" % failed if failed else "all passed")
    sys.exit(1 if failed else 0)
