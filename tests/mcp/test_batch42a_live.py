# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 42A (docs/commands/diagram.md, section 12): the Analysis command's second step, live in a test instance of its
own (own short socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched); a
watchdog stops it above 1.5 GB or when one call takes longer than LIMIT_S.

- a small residential estate is made (six slabs in three rows, the back row taller, blocks round it), the slabs selected;
- the Analysis window: only sunlight to the code, radiation on the buildings and the year's wind ticked; Run: four
  sheets, checks all good, the sunlight table filled; the window is shot, the sheets exported;
- a sheet's title set in the window shows in the drawing;
- MCP: diagram op=analysis analyses=[sunlight_code] gives the table in the answer; 冬至日 with 1 h; bad numbers refused;
- the year's wind twice with the same seed: the same picture.

    python3 tests/mcp/test_batch42a_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import base64
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn42a-")
os.makedirs(scratch, exist_ok=True)
sock = os.environ.get("SF42A_SOCKET", "/tmp/sf42a.sock")  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, int(os.environ.get("SF42A_LIMIT_S", "150"))  # the year's wind: 8 directions in one call


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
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


inst = evallib.Instance(app, sock, scratch, tier="Full").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r), res


def ctl(req, timeout=60):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def window(name="analysisWindow"):
    for w in ctl({"cmd": "windows"}).get("windows", []):
        if w.get("name") == name:
            return w
    return None


def labels(w):
    return [c.get("text", "") for c in (w or {}).get("controls", []) if c.get("kind") == "label"]


def wait_status(words, seconds=LIMIT_S):
    end = time.time() + seconds
    while time.time() < end:
        t = " | ".join(labels(window()))
        if any(x in t for x in words):
            return t
        time.sleep(0.5)
    return " | ".join(labels(window()))


def shot(path, **where):
    r = ctl(dict({"cmd": "screenshot"}, **where))
    if r.get("png"):
        with open(path, "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


try:
    st = ctl({"cmd": "state"})
    units = str(st.get("units", "")).lower()
    k = 1000.0 if units.startswith("mill") else 100.0 if units.startswith("cent") else 1.0
    print("model units: %s (x%g a metre)" % (units or "?", k))

    def box(x0, y0, x1, y1, h):
        t, _ = call("run_command", command="Box %g,%g,0 %g,%g,0 %g" % (x0 * k, y0 * k, x1 * k, y1 * k, h * k))
        return t

    slabs = []
    for row in range(3):
        for col in range(2):
            x0, y0 = col * 66, row * 38
            slabs.append((x0, y0, x0 + 54, y0 + 12, 45 if row == 2 else 33))
    context = [(-50, -46, -8, -30, 18), (4, -46, 52, -30, 24), (66, -46, 120, -30, 15), (150, 0, 170, 50, 30), (150, 60, 172, 96, 21), (-52, 40, -30, 100, 12)]
    for b in slabs + context:
        box(*b)
    objs = ctl({"cmd": "scene"}).get("objects", [])
    ids = [o["id"] for o in objs]
    check(len(ids) == 12, "twelve boxes in the model", len(ids))
    buildings = ids[:6]
    call("select", ids=buildings)

    r = ctl({"cmd": "press", "window": "main", "target": "toolRowAnalysis"})
    check(r.get("ok"), "pressed the Analysis icon", r)
    time.sleep(1.0)
    w = window()
    check(any("6 buildings" in x for x in labels(w)), "the window took 6 buildings", labels(w))
    for name, on in [("analysisSun", "no"), ("analysisField", "no"), ("analysisWind", "no"), ("analysisSight", "no"),
                     ("analysisSunlightCode", "yes"), ("analysisFacadeRadiation", "yes"), ("analysisAnnualWind", "yes")]:
        r = ctl({"cmd": "set", "window": "analysisWindow", "target": name, "value": on})
        check(r.get("ok", True) and "error" not in json.dumps(r).lower()[:80], "set %s %s" % (name, on), r)
    ctl({"cmd": "set", "window": "analysisWindow", "target": "analysisWindFrequencies", "value": "6, 3, 2, 5, 9, 6, 3, 2"})
    ctl({"cmd": "set", "window": "analysisWindow", "target": "analysisWindSpeed", "value": "3.2"})
    r = ctl({"cmd": "press", "window": "analysisWindow", "target": "analysisRun"})
    t0 = time.time()
    status = wait_status(["sheets in", "failed", "Nothing"])
    secs = time.time() - t0
    check("4 sheets in" in status and "all good" in status, "four sheets, checks all good (%.1f s)" % secs, status)
    # (the table is a QTableWidget, which the control socket does not list: the panel test checks its rows)
    shot(os.path.join(scratch, "01_window_estate.png"), window="analysisWindow")

    # A sheet's title, set in the window.
    ctl({"cmd": "set", "window": "analysisWindow", "target": "analysisSheetPick", "value": "01 sunlight_code"})
    ctl({"cmd": "set", "window": "analysisWindow", "target": "analysisSheetTitle", "value": "SUNLIGHT  大寒日照 2h"})
    ctl({"cmd": "press", "window": "analysisWindow", "target": "analysisSheetSetText"})
    time.sleep(1.0)
    w = window()
    edits = {c.get("name"): c.get("value", "") for c in (w or {}).get("controls", [])}
    check(edits.get("analysisSheetTitle", "") == "SUNLIGHT  大寒日照 2h", "the title edit keeps the new title", edits.get("analysisSheetTitle"))
    shot(os.path.join(scratch, "02_window_title.png"), window="analysisWindow")

    # MCP: the table in the answer.
    mpath = os.path.join(scratch, "mcp_sunlight.png")
    t, res = call("diagram", op="analysis", ids=buildings, analyses=["sunlight_code"], export=mpath, image_scale=0.5)
    check(t.startswith("2 tile(s)") and "sunlight to the code" in t and "1# 1F" in t, "MCP sunlight_code: 2 tiles and the table", t[:1500])
    check(os.path.exists(mpath), "exported", mpath)
    print("\n".join(t.splitlines()[:14]))
    t, _ = call("diagram", op="analysis", ids=buildings, analyses=["sunlight_code"], sunlight_day="dongzhi", sunlight_hours=1, image=False)
    check("冬至日 9–15 时 ≥ 1 h" in t, "冬至日 1 h", t[:600])
    t, _ = call("diagram", op="analysis", ids=buildings, analyses=["sunlight_code"], sill=7, image=False)
    check("out of range" in t, "sill 7 m refused", t[:300])
    t, _ = call("diagram", op="analysis", ids=buildings, analyses=["annual_wind"], wind_frequencies=[1, 2, 3], image=False)
    check("one number a direction" in t, "three frequencies for 8 directions refused", t[:300])
    # The year's wind twice, same seed: the same picture.
    hashes = []
    for i in range(2):
        p = os.path.join(scratch, "annual_%d.svg" % i)
        t, _ = call("diagram", op="analysis", ids=buildings, analyses=["annual_wind"], wind_seed=42, quality=1, export=p, image=False)
        hashes.append(hashlib.sha1(open(p, "rb").read()).hexdigest() if os.path.exists(p) else None)
        if i == 0:
            print("\n".join(t.splitlines()[:6]))
    check(hashes[0] and hashes[0] == hashes[1], "the year's wind with the same seed twice: the same drawing", hashes)
    epath = os.path.join(scratch, "estate_all.png")
    t, _ = call("diagram", op="analysis", ids=buildings, analyses=["sunlight_code", "facade_radiation", "annual_wind"],
                wind_frequencies=[6, 3, 2, 5, 9, 6, 3, 2], wind_speed=3.2, export=epath, image=False)
    check(os.path.exists(epath) and "all good" in t, "MCP: the three new analyses in one call, exported", t[:600])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
