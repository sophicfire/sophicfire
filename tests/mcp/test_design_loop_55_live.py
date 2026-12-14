# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Batch 55 (docs/commands/batch55_plan.md): the AI's design loop, live, as an AI client runs it. A site (a 90 x 70 m plate
named Site) with a tall neighbour to the south; a sweep of 12 variants of one call, intent op=mass with building=true
(BuildingFromMass on the mass), over its width, height and twist; each built on a copy and taken back; scored by floor
area, winter sun on the facades and compactness with a height limit; the table and the contact sheet; re-ranked with
other weights (nothing built); the sheet of the first six written to a file; the first three kept as design options (one
undo step); the reasons written into the file and the report; undo takes them back. Pictures form55_*.png.

A test instance of its own (socket /tmp/sf55.sock, scratch settings and Claude Desktop config; the user's Sophicfire is
never touched); a watchdog stops it above 3 GB, when one call takes more than 400 s or after 120 s without a call.

    python3 tests/mcp/test_design_loop_55_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn55-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf55.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 3000, 400, 120


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2500].replace("\n", "\n     ")), flush=True)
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
                rss, cpu, tm = subprocess.check_output(["ps", "-o", "rss=,%cpu=,time=", "-p", str(self.inst.proc.pid)]).decode().split()
                mb = int(rss) / 1024.0
                self.cpu = "%s%% cpu, %s cpu time" % (cpu, tm)
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            now = time.time()
            over = self.call_started and now - self.call_started > LIMIT_S
            idle = not self.call_started and now - self.last > IDLE_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
                print("watchdog: stopping the instance (%.0f MB, %s, over=%s, idle=%s)" % (mb, getattr(self, "cpu", "?"), over, idle), flush=True)
                if over:  # where it was stuck, for the report
                    subprocess.call(["sample", str(self.inst.proc.pid), "3", "-file", os.path.join(scratch, "stuck_sample.txt")],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()  # headless: kept awake (card 64E); a window instance is App-Napped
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


def ask(req, timeout=120):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None
        dog.last = time.time()


def save(name, data):
    path = os.path.join(shots, name + ".png")
    with open(path, "wb") as f:
        f.write(base64.b64decode(data))
    return path


def state():
    s = ask({"cmd": "state"})
    return s.get("revision"), s.get("undo", {}).get("steps"), len(ask({"cmd": "scene"}).get("objects", []))


TEMPLATE = [{"tool": "intent", "op": "mass", "ops": "twist {twist}", "size": ["{w*1000}", "{d*1000}"], "height": "{h*1000}",
             "at": ["{-w*500}", "{-d*500}"], "building": True}]
SCORE = [{"metric": "gfa", "goal": "max", "weight": 2}, {"metric": "sun", "goal": "max"}, {"metric": "compactness", "goal": "min"},
         {"metric": "height", "limit": [None, 50]}]

try:
    # the site and the neighbour south of it
    out = run("Box -45000,-35000,-200 45000,35000,-200 200")
    objs = ask({"cmd": "scene"}).get("objects", [])
    check(len(objs) == 1, "the site plate made", out)
    t, err, _ = call("name_object", id=objs[-1]["id"], name="Site")
    run("Box -30000,-70000,0 30000,-55000,0 60000")
    rev0, undo0, n0 = state()

    # 1. the sweep: 12 variants (w 2 x h 3 x twist 2)
    t0 = time.time()
    text, err, imgs = call("design_loop", op="sweep", name="Tower", brief="an office tower on a riverside plot, about 10 000 m2, "
                           "winter sun on the facades, under 50 m", calls=TEMPLATE,
                           params={"w": [30, 40], "d": [20], "h": [36, 45, 54], "twist": [0, 30]},
                           score=SCORE, metrics=["floors", "far", "envelope", "sun_ok", "check:curved"])
    loop_s = time.time() - t0
    print(text[:6000])
    check(not err and "12 of 12 combinations" in text, "sweep: 12 variants built", text[:3000])
    rows = [l for l in text.splitlines() if re.match(r"^(\d+|-) \| V\d\d \|", l)]
    check(len(rows) == 12, "sweep: a table row a variant", "\n".join(rows))
    check(all("failed" not in r for r in rows), "sweep: no variant failed", "\n".join(r for r in rows if "failed" in r))
    check(any("over: height" in r for r in rows), "sweep: the 54 m ones over the height limit", "\n".join(rows))
    check(rows and rows[0].startswith("1 | "), "sweep: ranked, the first first", rows[:2])
    check("is first with" in text, "sweep: why the first is first", text[:1500])
    check(len(imgs) == 1, "sweep: the contact sheet answered")
    if imgs:
        save("form55_sweep_sheet", imgs[0])
    rev1, undo1, n1 = state()
    check((rev1, undo1, n1) == (rev0, undo0, n0), "sweep: the model, its undo history and revision as they were", ((rev0, undo0, n0), (rev1, undo1, n1)))
    mm = re.search(r"in ([0-9.]+) s: ([0-9.]+) s a variant to build on a copy and take back, ([0-9.]+) s to measure", text)
    per_build, per_measure = (float(mm.group(2)), float(mm.group(3))) if mm else (None, None)
    rss = re.search(r"memory: ([0-9]+) MB", text)
    print("TIMING whole loop %.1f s (client), per variant build %s s, measure+draw %s s, memory %s MB, peak rss %.0f MB"
          % (loop_s, per_build, per_measure, rss.group(1) if rss else "?", dog.peak), flush=True)
    first = [int(x) for x in re.findall(r"^\d+ \| V(\d\d) \|", text, re.M)]

    # 2. re-ranked: compactness counts most now; nothing built
    text2, err, imgs2 = call("design_loop", op="score", name="Tower",
                             score=[{"metric": "compactness", "goal": "min", "weight": 3}, {"metric": "gfa", "goal": "max"},
                                    {"metric": "height", "limit": [None, 50]}])
    check(not err and "ranked again (nothing built)" in text2, "score: ranked again", text2[:1500])
    second = [int(x) for x in re.findall(r"^\d+ \| V(\d\d) \|", text2, re.M)]
    check(second and second != first, "score: another order", (first, second))
    check(state() == (rev0, undo0, n0), "score: nothing changed")
    if imgs2:
        save("form55_rescored_sheet", imgs2[0])
    # back to the first score
    call("design_loop", op="score", name="Tower", score=SCORE, image=False)

    # 3. the sheet of the first six to a file, the table as CSV
    png = os.path.join(shots, "form55_top6_sheet.png")
    csv = os.path.join(scratch, "tower.csv")
    text3, err, imgs3 = call("design_loop", op="sheet", name="Tower", top=6, export=png, table_export=csv, columns=3)
    check(not err and os.path.exists(png) and os.path.exists(csv), "sheet: written", text3[:1000])
    check(os.path.exists(csv) and open(csv).read().count("\n") == 13, "sheet: the table as CSV, a row a variant")

    # 4. keep the first three as design options (one undo step)
    top3 = first[:3]
    text4, err, _ = call("design_loop", op="keep", name="Tower", ids=top3)
    print(text4)
    check(not err and "as one undo step" in text4, "keep: three variants built as design options", text4[:1500])
    _, undo2, n2 = state()
    check(undo2 == undo0 + 1 and n2 > n0, "keep: one undo step, objects added", (undo0, undo2, n0, n2))
    tab, err, _ = call("design_options", op="table", group="Tower")
    check(not err and all("V%02d" % i in tab for i in top3), "keep: design_options compares them", tab[:1500])
    t5, err, imgs5 = call("design_options", op="image", group="Tower")
    if imgs5:
        save("form55_kept_options", imgs5[0])
    run("ZoomExtents All")
    _, _, shot = call("screenshot", view="Perspective", max_width=1200)
    if shot:
        save("form55_kept_model", shot[0])

    # 5. the reasons and the report
    text6, err, _ = call("design_loop", op="rationale", name="Tower", chosen=top3[0],
                         why="The most floor area under the 50 m limit with the south facades still in the sun; the twist keeps the "
                             "neighbour's shadow off the lower floors.",
                         against={"V%02d" % top3[1]: "Less area for the same height.", "V%02d" % top3[2]: "More facade to build for the area."},
                         next="Facade moves and a podium on the river side.")
    check(not err and "kept in the file" in text6, "rationale: written", text6)
    md = os.path.join(scratch, "tower.md")
    text7, err, _ = call("design_loop", op="report", name="Tower", export=md)
    check(not err and "## Chosen: V%02d" % top3[0] in text7 and "Less area" in text7 and os.path.exists(md), "report: the written record", text7[:2000])
    print(text7[:3000])

    # 6. undo: the reasons, then the kept options
    call("undo")
    call("undo")
    _, undo3, n3 = state()
    check(n3 == n0 and undo3 == undo0, "undo twice: the options and the record gone", (n0, n3, undo0, undo3))

    # 7. a variant that fails is noted, the rest go on; a bad template is refused before anything is built
    text8, err, _ = call("design_loop", op="sweep", name="Bad", commands=["Box 0,0,0 {w},{w},0 {h}", "NoSuchCommand {w}"], params={"w": [1000, 2000], "h": [3000]},
                         image=False)
    check("failed" in text8 and "2 failed" in text8, "sweep: failing variants noted", text8[:1500])
    text9, err, _ = call("design_loop", op="sweep", commands=["Box {nope}"], params={"w": [1]})
    check(err and "Nothing was done" in text9, "sweep: an unknown value refused before building", text9)
    check(state() == (rev0, undo0 + 0, n0) or state()[2] == n0, "the model as it was")
    print("peak rss %.0f MB" % dog.peak)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()

print("FAILED %d" % failed if failed else "all passed")
sys.exit(1 if failed else 0)
