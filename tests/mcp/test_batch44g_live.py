# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 44G (docs/commands/diagram.md, section 15), live in a test instance of its own (own short socket, scratch
settings, scratch Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB or
when one call takes longer than LIMIT_S.

- MCP draw: a curve given the role operated draws nothing: the checks say so with its id and the fix;
- roles frame=i: an earlier frame's mark changed in one call (back to the frame, set, kept again, later frames played
  again), the next draw shows it;
- get_object on a clipping plane: its normal, which side it cuts away and which it keeps; Flip turns it round; a section
  drawing's notes say which side it keeps;
- the Analysis window's Pick viewpoints...: two clicks in a viewport and a right click give two viewpoints; Esc keeps
  the ones it had;
- op=analysis hours among tall blocks: drawn in plan and said in the notes.

    python3 tests/mcp/test_batch44g_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn44g-")
os.makedirs(scratch, exist_ok=True)
sock = os.environ.get("SF44G_SOCKET", "/tmp/sf44g.sock")  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, int(os.environ.get("SF44G_LIMIT_S", "120"))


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


def ids_now():
    return [o["id"] for o in ctl({"cmd": "scene"}).get("objects", [])]


def window(name="analysisWindow"):
    for w in ctl({"cmd": "windows"}).get("windows", []):
        if w.get("name") == name:
            return w
    return None


def labels(w):
    return [c.get("text", "") for c in (w or {}).get("controls", []) if c.get("kind") == "label"]


try:
    st = ctl({"cmd": "state"})
    units = str(st.get("units", "")).lower()
    k = 1000.0 if units.startswith("mill") else 1.0

    # ① A curve with a mass role draws nothing.
    call("run_command", command="Box 0,0,0 %g,%g,0 %g" % (20 * k, 16 * k, 12 * k))
    call("run_command", command="Rectangle %g,%g,0 %g,%g,0" % (-5 * k, -5 * k, 25 * k, 21 * k))
    ids = ids_now()
    mass, curve = ids[0], ids[1]
    call("diagram", op="roles", ids=[curve], role="operated")
    t, _ = call("diagram", source="model", image=False)
    check("object %d (a curve, role operated) draws nothing" % curve in t and "role lot" in t, "a curve with role operated: said, with the fix", t[:900])
    call("diagram", op="roles", ids=[curve], role="lot")
    t, _ = call("diagram", source="model", image=False)
    check("checks: all good" in t, "as a lot line: all good", t[:900])
    call("select", ids=ids)
    call("run_command", command="Delete")

    # ⑦ roles frame=i: two steps, then the first step's arrow turned black in one call.
    t, _ = call("diagram", op="sequence", steps=[{"title": "SITE  场地", "caption": "地块"}, {"title": "EXTRUDE  挤出", "caption": "挤出"}], replace=True)
    call("run_command", command="Rectangle 0,0,0 %g,%g,0" % (40 * k, 30 * k))
    call("run_command", command="Line %g,%g,0 %g,%g,0" % (-20 * k, -20 * k, -5 * k, -5 * k))
    lot, arrow = ids_now()[-2:]
    call("diagram", op="roles", ids=[lot], role="lot")
    call("diagram", op="roles", ids=[arrow], role="arrow_red")
    t, _ = call("diagram", op="step_done", frame=0)
    call("run_command", command="Box 0,0,0 %g,%g,0 %g" % (40 * k, 30 * k, 15 * k))
    t, _ = call("diagram", op="step_done", frame=1)
    t, _ = call("diagram", op="roles", frame=0, ids=[arrow], role="arrow")
    check("Set in frame index 0" in t and "arrow" in t and "Later frames played again" in t, "roles frame=0: set in the first frame in one call", t[:900])
    t, _ = call("diagram", source="storyboard", image=False)
    check("01 SITE" in t and "1 arrow" in t and "arrow_red" not in t and "checks: all good" in t, "the next draw shows the black arrow in tile 01", t[:1200])
    t, _ = call("diagram", op="roles", frame=5, ids=[arrow], role="arrow")
    check("not a built frame" in t, "roles frame=5 refused", t[:300])

    # ⑨ A clipping plane: get_object says which side it keeps; Flip turns it round; a section's notes say it.
    call("run_command", command="ClippingPlane %g,%g,0 %g,%g,0" % (-30 * k, -10 * k, 70 * k, 40 * k))  # on the ground, its normal up
    cp = ids_now()[-1]
    t, _ = call("get_object", id=cp)
    check("keeps" in t and "cuts_away" in t and "normal" in t, "get_object: the clipping plane's normal and kept side", t[:900])
    before = t
    call("select", ids=[cp])
    t, _ = call("run_command", command="Flip")
    t2, _ = call("get_object", id=cp)
    check("flipped" in t and t2 != before, "Flip turns the clipping plane round", (t[:300], t2[:600]))
    t, _ = call("diagram", source="model", view="section", image=False)
    check("keeps the side its normal" in t, "the section's notes say which side it keeps", t[:900])
    call("select", ids=[cp])
    call("run_command", command="Delete")

    # ⑧ Pick viewpoints in a viewport.
    call("select", ids=[ids_now()[-1]])
    r = ctl({"cmd": "run", "text": "Analysis"})
    time.sleep(1.0)
    w = window()
    check(w is not None, "the Analysis window is open", r)
    r = ctl({"cmd": "press", "window": "analysisWindow", "target": "analysisEyesPick"})
    check(r.get("ok", True), "pressed Pick viewpoints...", r)
    time.sleep(0.5)
    views = ctl({"cmd": "ui"}).get("viewports", [])
    top = next((v for v in views if v.get("name", "").lower().startswith("top")), views[0] if views else None)
    if top:
        x, y, wd, ht = top["rect"]
        for dx in (-0.15, 0.15):
            ctl({"cmd": "click", "at": [int(x + wd * (0.5 + dx)), int(y + ht * 0.6)]})
            time.sleep(0.3)
        ctl({"cmd": "click", "at": [int(x + wd * 0.5), int(y + ht * 0.5)], "right": True})
        time.sleep(0.5)
    t = " | ".join(labels(window()))
    check("2 viewpoints" in t, "two clicks and a right click: 2 viewpoints", t)
    # Esc keeps the ones it had.
    ctl({"cmd": "press", "window": "analysisWindow", "target": "analysisEyesPick"})
    time.sleep(0.3)
    if top:
        ctl({"cmd": "click", "at": [int(x + wd * 0.4), int(y + ht * 0.4)]})
    ctl({"cmd": "key", "key": "Escape"})
    time.sleep(0.5)
    t = " | ".join(labels(window()))
    check("2 viewpoints" in t, "Esc keeps the two", t)

    # ⑥ Sun hours among tall blocks: plan, said.
    for i, (x0, y0) in enumerate([(60, 0), (90, 0), (60, 30), (90, 30)]):
        call("run_command", command="Box %g,%g,0 %g,%g,0 %g" % (x0 * k, y0 * k, (x0 + 14) * k, (y0 + 14) * k, 70 * k))
    towers = ids_now()[-4:]
    t, _ = call("diagram", op="analysis", ids=towers, analyses=["hours"], image=False, quality=1)
    check("drawn in plan" in t, "sun hours among tall blocks: drawn in plan, said", t[:1200])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
