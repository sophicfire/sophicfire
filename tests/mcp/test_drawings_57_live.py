# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 57 (docs/commands/batch57_plan.md, 57E): drawings and sheets through MCP, as an AI client does it. A 40 x 15 m
box made into a residential building (BuildingFromMass) and then into architecture objects (ArchFromBuilding: levels,
slabs, walls, windows, columns on a grid); drawings op=make_set makes a plan of each floor, two sections, two elevations
and an axon diagram, lays them on two A1 sheets and writes a two-page PDF; the drawings are read back, one sheet looked
at as a picture, a drawing changed, the model changed (an annex added) and the set exported again. Timings and page
sizes printed; the PDFs (and the sheets as pictures) go to the scratch / shots folders, never into the repository.
A test instance of its own (socket /tmp/sf57.sock, scratch settings and Claude Desktop config; the user's Sophicfire is
never touched); a watchdog stops it above 2 GB, when one call takes more than 120 s or after 120 s without a call.

    python3 tests/mcp/test_drawings_57_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn57-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf57.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 2000, 120, 120
timings = []


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2500].replace("\n", "\n     ")))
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


def call(tool, what=None, **args):
    dog.call_started = time.time()
    t0 = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    if what:
        timings.append((what, time.time() - t0))
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]
    images = [c.get("data") for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def run(line):
    return call("run_command", command=line)[0]


def save_png(b64, name):
    with open(os.path.join(shots, name), "wb") as f:
        f.write(base64.b64decode(b64))


def pdf_pages(path):
    with open(path, "rb") as f:
        data = f.read()
    boxes = re.findall(rb"/MediaBox \[0 0 ([0-9.]+) ([0-9.]+)\]", data)
    return [(float(w) * 25.4 / 72, float(h) * 25.4 / 72) for w, h in boxes], len(data)


pdf = os.path.join(scratch, "drawings57.pdf")
try:
    # ---- the building: a box made into a residential building, then into architecture objects
    run("Box 0,0,0 40000,15000,0 16200")
    t = run("SelLast")
    t = run("BuildingFromMass Function=Residential Structure=None Facade=Windows")
    check("BuildingFromMass" in t, "BuildingFromMass", t[:400])
    t = run("SelNone")
    t = run("ArchFromBuilding Parts=all Columns=Grid Spacing=8400 Enter")
    check("ArchFromBuilding" in t, "ArchFromBuilding", t[:600])

    # ---- the set at once
    t, e, imgs = call("drawings", "make_set", op="make_set", project="Sophicfire housing", sections=2,
                      elevations=["south", "east"], axon=True, paper="A1", path=pdf, image=True)
    print(t)
    check(not e and "A-101" in t and "A-201" in t, "make_set: two sheets", t[:2500])
    check(os.path.exists(pdf), "the PDF is written")
    if os.path.exists(pdf):
        pages, size = pdf_pages(pdf)
        print("PDF pages (mm):", ["%.0f x %.0f" % p for p in pages], "bytes", size)
        check(len(pages) == 2 and all(abs(w - 841) < 0.5 and abs(h - 594) < 0.5 for w, h in pages), "two A1 pages", pages)
    check(not re.search(r"note: .*needs", t), "everything placed", t[:2500])
    check(imgs, "make_set answers the first sheet as a picture")
    if imgs:
        save_png(imgs[0], "form57_live_answer.png")
    plans = re.findall(r"^    (\d+F Plan) \(plan", t, re.M)
    check(len(plans) >= 3, "a plan of each floor with walls (%d)" % len(plans), t[:1500])
    check("Axon (diagram" in t, "the axon diagram on the first sheet", t[:1500])

    # ---- read back, look, change
    t, e, _ = call("drawings", "list", op="list")
    check(not e and "Section A" in t and "A-201" in t and "levels:" in t, "list", t[:1500])
    for sheet, name in (("A-101", "form57_live_sheet1.png"), ("A-201", "form57_live_sheet2.png")):
        t, e, imgs = call("drawings", "draw " + sheet, op="draw", name=sheet, image=True)
        check(not e and imgs, "draw %s as a picture" % sheet, t[:500])
        if imgs:
            save_png(imgs[0], name)
    t, e, imgs = call("drawings", "draw 2F Plan", op="draw", name="2F Plan", image=True)
    check(not e and imgs and "cut" in t, "draw one plan", t[:800])
    if imgs:
        save_png(imgs[0], "form57_live_plan.png")
    print(t)
    t, e, _ = call("drawings", "change", op="change", name="Section A", drawing={"hidden": True})
    check(not e and "changed" in t, "change a drawing", t[:600])
    t, e, _ = call("drawings", None, op="create", drawing={"kind": "roof"})
    check(e and "error:" in t, "a bad kind refused", t[:300])

    # ---- the model changed: a low annex added to the east, exported again (drawn again from the model)
    run("Box 40000,0,0 52000,10000,0 6000")
    t, e, _ = call("drawings", "export", op="export", path=pdf)
    check(not e and "exported 2 sheet" in t, "export again", t[:1500])
    print(t)
    t, e, _ = call("drawings", "export svg", op="export", path=os.path.join(scratch, "drawings57.svg"))
    check(not e and "drawings57-1.svg" in t and "drawings57-2.svg" in t, "export SVG", t[:600])
    t, e, _ = call("drawings", "export png", op="export", path=os.path.join(shots, "form57_live_export.png"), dpi=60)
    check(not e and "form57_live_export-1.png" in t, "export PNG", t[:600])
    # Undo takes the change back.
    call("undo")
    t, e, _ = call("drawings", None, op="list")
    check("hidden" not in t.split("Section A", 1)[-1].split("\n", 1)[0], "undo takes the change back", t[:800])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)
    for what, s in timings:
        print("time %-14s %.2f s" % (what, s))
print("%d failed" % failed)
sys.exit(1 if failed else 0)
