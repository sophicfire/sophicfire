# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 51C (docs/commands/batch51_light_bim.md, 51C 设计选项): design options, live, through MCP as an AI client does
it. A shared site plate and podium; an option group "Tower" with three schemes the AI models straight into options A, B
and C (design_options op=work_in, then ordinary commands): a slab block, a round tower, two slim towers. Each scheme's
floors cut with FloorsFromMass (the slabs follow their masses into the option). The comparison table (one column an
option, the schedule's numbers), the schedule tool counting only the primary option (switching changes it), the
comparison sheet and the side-by-side picture, the panel; accept B (the others deleted) and undo. Pictures of each.
A test instance of its own (socket /tmp/sf51c.sock, scratch settings and Claude Desktop config; the user's Sophicfire is
never touched); a watchdog stops it above 1.5 GB, when one call takes more than 90 s or after 90 s without a call.

    python3 tests/mcp/test_options_51c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
"""
import base64
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn51c-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf51c.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after IDLE_S without a call."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        self.last = time.time()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            now = time.time()
            over = self.call_started and now - self.call_started > LIMIT_S
            idle = not self.call_started and now - self.last > IDLE_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]
    images = [c.get("data") for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def run(line):
    return call("run_command", command=line)[0]


def ask(req, timeout=80):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None
        dog.last = time.time()


def shot(name):
    r = ask({"cmd": "screenshot"}, 60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def last_id():
    return objects()[-1]["id"]


def gfa():
    t = call("schedule")[0]
    mm = re.search(r"gfa_m2: ([0-9][0-9,.]*)", t)
    return float(mm.group(1).replace(",", "")) if mm else None, t


try:
    run("SetDisplayMode Shaded")
    run("MaxViewport")
    # ---- shared: the site plate and a podium
    run("Box -40000,-30000,-300 80000,50000,0 300")
    site = last_id()
    run("Box -10000,-5000,0 50000,25000,0 6000")
    podium = last_id()
    t, e, _ = call("design_options", op="create", group="Tower", options=["A", "B", "C"])
    check(not e and "Tower" in t and "A (primary" in t, "create: group Tower with A, B, C", t)
    # ---- A: a slab block
    t, e, _ = call("design_options", op="work_in", group="Tower", option="A")
    check(not e, "work in A", t)
    run("Box 0,0,6000 40000,16000,6000 42000")
    a = last_id()
    call("select", ids=[a])
    t = run("FloorsFromMass Levels=New Ground=6000 First=4500 Typical=3600 Count=22")
    check("FloorsFromMass:" in t, "A's floors", t[:400])
    # ---- B: a round tower
    call("design_options", op="work_in", group="Tower", option="B")
    run("Cylinder 20000,10000,6000 13000 66000")
    b = last_id()
    call("select", ids=[b])
    t = run("FloorsFromMass Levels=All")
    check("FloorsFromMass:" in t, "B's floors", t[:400])
    # ---- C: two slim towers
    call("design_options", op="work_in", group="Tower", option="C")
    run("Box 2000,2000,6000 14000,14000,6000 78000")
    c1 = last_id()
    run("Box 26000,4000,6000 38000,16000,6000 54000")
    c2 = last_id()
    call("select", ids=[c1, c2])
    t = run("FloorsFromMass Levels=All")
    check("FloorsFromMass:" in t, "C's floors", t[:400])
    t, e, _ = call("design_options")
    check(re.search(r"A \(hidden\): \d+ objects", t) and re.search(r"C \(primary, shown\): \d+ objects", t), "list: C primary, A and B hidden, slabs in their options", t)
    # ---- the comparison table and the schedule
    t, e, _ = call("design_options", op="table", group="Tower")
    check(not e and "Floor area (m2):" in t and "C*" in t and "Volume (m3):" in t, "table: a column an option, C primary", t)
    print("     " + t.replace("\n", "\n     "))
    rows = {ln.split(":")[0].strip(): ln for ln in t.splitlines()}
    g_c, st = gfa()
    fa = re.findall(r"\b([ABC]) ([0-9][0-9 ]*)", rows.get("Floor area (m2)", ""))
    vals = {k: float(v.replace(" ", "")) for k, v in fa}
    check(g_c is not None and abs(vals.get("C", -1) - g_c) < 1.5, "schedule GFA %s = table's C %s" % (g_c, vals.get("C")), st[:500])
    call("design_options", op="switch", group="Tower", option="A")
    g_a, st = gfa()
    check(g_a is not None and abs(vals.get("A", -1) - g_a) < 1.5 and abs(g_a - g_c) > 100, "switch to A: the schedule counts A only (%s)" % g_a, st[:500])
    # ---- pictures: the view, the comparison sheet, side by side, the panel
    run("SelNone")
    call("set_camera", view="Perspective", eye=[-70000, -90000, 70000], target=[20000, 10000, 25000], lens=35)
    time.sleep(1.0)
    check(shot("51c_view_primary_A"), "picture: the model with A primary")
    t, e, imgs = call("design_options", op="image", group="Tower", kind="diagram", export=os.path.join(shots, "51c_comparison_sheet.png"))
    check(not e and imgs and "OPTION A" in t, "comparison sheet: a tile an option", t[:600])
    call("design_options", op="image", group="Tower", kind="diagram", export=os.path.join(shots, "51c_comparison_sheet.svg"))
    t, e, imgs = call("design_options", op="image", group="Tower", kind="side_by_side", tile_width=420,
                      export=os.path.join(shots, "51c_side_by_side.png"))
    check(not e and imgs, "side by side as the viewport draws them", t[:300])
    r = ask({"cmd": "options_ui", "what": "panel", "group": "Tower", "grab": os.path.join(shots, "51c_panel.png")})
    check(r.get("saved") and len(r.get("rows", [])) == 3, "the panel: three options", r)
    r = ask({"cmd": "options_ui", "what": "compare", "group": "Tower", "mode": 0, "grab": os.path.join(shots, "51c_compare_window.png")})
    check(r.get("saved"), "the comparison window", r)
    r = ask({"cmd": "options_ui", "what": "compare", "group": "Tower", "mode": 1, "grab": os.path.join(shots, "51c_compare_window_sheet.png"), "close": True})
    check(r.get("saved"), "the comparison window, sheet", r)
    # ---- take one out and put it back
    t, e, _ = call("design_options", op="take_out", ids=[c2])
    check(not e and "1 objects taken out" in t, "take out C's second tower", t[:300])
    call("undo")
    # ---- accept B: the others deleted, one undo step back
    n_before = len(objects())
    t, e, _ = call("design_options", op="accept", group="Tower", option="B")
    check(not e and "deleted" in t, "accept B", t[:400])
    ids = [o["id"] for o in objects()]
    check(b in ids and a not in ids and c1 not in ids and site in ids and podium in ids, "B kept with the shared site and podium, A and C gone")
    t, e, _ = call("design_options")
    check("No design options" in t, "no groups left", t)
    call("undo")
    check(len(objects()) == n_before, "undo brings the options back (%d objects)" % len(objects()))
    t, e, _ = call("design_options")
    check("Tower" in t, "the group is back", t[:300])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
