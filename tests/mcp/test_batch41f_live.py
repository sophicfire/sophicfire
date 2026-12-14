# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 41F (docs/commands/diagram.md, section 11): the Analysis command, live in a test instance of its own (own short
socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above
1.5 GB or when one call takes more than 90 s.

- two buildings and four surrounding blocks are made (in the model's units), the buildings selected;
- the Analysis icon in the tool row under the viewports is pressed: the Analysis window opens with 2 buildings;
- Run: progress, then four sheets with checks all good; the window is shot (and the sheets written as PNG);
- Run again on Fine and Stop: it stops;
- Open in Node Editor puts the graph (with a Pick from Model node) in the editor, and Diagram Source=Analysis draws it;
- MCP: diagram op=analysis ids=[...] gives four sheets in one step, exported; bad numbers are refused plainly;
- `Analysis Export=...` on the command line writes the file with no window.

    python3 tests/mcp/test_batch41f_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import base64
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn41f-")
os.makedirs(scratch, exist_ok=True)
sock = os.environ.get("SF41F_SOCKET", "/tmp/sf41f.sock")  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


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


def wait_status(words, seconds=80):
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

    for b in [(10, 30, 62, 46, 24), (70, 12, 88, 30, 54), (-38, 4, -14, 40, 15), (0, 76, 44, 96, 12), (114, 8, 136, 40, 10), (54, 74, 96, 94, 20)]:
        box(*b)
    scene = ctl({"cmd": "scene"})
    objs = scene.get("objects", [])
    ids = [o["id"] for o in objs]
    check(len(ids) == 6, "six boxes in the model", json.dumps(scene)[:500])
    buildings = ids[:2]
    t, _ = call("select", ids=buildings)
    check("error" not in t.lower()[:60], "the two buildings selected", t[:300])

    # The icon in the tool row under the viewports.
    r = ctl({"cmd": "press", "window": "main", "target": "toolRowAnalysis"})
    check(r.get("ok"), "pressed the Analysis icon in the tool row", r)
    time.sleep(1.0)
    w = window()
    check(w is not None, "the Analysis window opened")
    check(any("2 buildings" in x for x in labels(w)), "it took the selection: 2 buildings", labels(w))
    shot(os.path.join(scratch, "01_main_window_tool_row.png"))
    r = ctl({"cmd": "press", "window": "analysisWindow", "target": "analysisRun"})
    check(r.get("ok"), "Run pressed", r)
    t0 = time.time()
    status = wait_status(["sheets in", "failed", "Nothing"])
    secs = time.time() - t0
    check("4 sheets in" in status and "all good" in status, "four sheets, checks all good (%.1f s)" % secs, status)
    shot(os.path.join(scratch, "02_analysis_window.png"), window="analysisWindow")

    # Fine, then Stop.
    ctl({"cmd": "set", "window": "analysisWindow", "target": "analysisQuality", "value": "Fine"})
    ctl({"cmd": "press", "window": "analysisWindow", "target": "analysisRun"})
    time.sleep(1.5)
    r = ctl({"cmd": "press", "window": "analysisWindow", "target": "analysisStop"})
    status = wait_status(["Stopped", "sheets in"], 40)
    check("Stopped" in status, "Run on Fine, then Stop: stopped", status)
    ctl({"cmd": "set", "window": "analysisWindow", "target": "analysisQuality", "value": "Normal"})

    # Open in Node Editor, then the 41D path draws the same graph.
    r = ctl({"cmd": "press", "window": "analysisWindow", "target": "analysisOpenNodes"})
    check(r.get("ok"), "Open in Node Editor pressed", r)
    time.sleep(1.0)
    g = ctl({"cmd": "nodes", "op": "state", "wait": False})
    kinds = [n.get("kind", "") for n in g.get("nodes", [])] if isinstance(g.get("nodes"), list) else []
    check("model.pick" in kinds and any(x.endswith("diagram.wind") for x in kinds), "the editor has the graph with a Pick from Model node",
          json.dumps(g)[:600])
    path = os.path.join(scratch, "from_editor.svg")
    t = ""
    for _ in range(120):  # the editor computes in the background (wind: seconds)
        t, _ = call("run_command", command="Diagram Source=Analysis Export=%s" % path)
        if "still computing" not in t:
            break
        time.sleep(0.5)
    check(os.path.exists(path) and "4 analysis sheets" in t, "Diagram Source=Analysis draws the editor's graph: 4 sheets", t[:600])

    # MCP in one step.
    mpath = os.path.join(scratch, "mcp_analysis.png")
    t, res = call("diagram", op="analysis", ids=buildings, hour=10, wind_direction=200, export=mpath, image_scale=0.5)
    check(t.startswith("4 tile(s)") and os.path.exists(mpath), "MCP diagram op=analysis: 4 tiles, exported", t[:800])
    check("all good" in t, "its checks pass", t[:800])
    check(any(c.get("type") == "image" for c in res.get("content", [])), "the answer carries the picture")
    t, _ = call("diagram", op="analysis", ids=buildings, analyses=["sun", "sight"], image=False)
    check(t.startswith("2 tile(s)") and "SUN" in t and "SIGHT" in t, "analyses=[sun, sight]: 2 tiles", t[:600])
    t, _ = call("diagram", op="analysis", ids=buildings, latitude=123, image=False)
    check("out of range" in t, "latitude 123 is refused plainly", t[:300])
    t, _ = call("diagram", op="analysis", ids=[ids[0] + 999], image=False)
    check("error" in t.lower()[:20], "ids of nothing: refused", t[:300])

    # The command line, no window.
    cpath = os.path.join(scratch, "cmdline.pdf")
    t, _ = call("run_command", command="Analysis Export=%s" % cpath)
    for _ in range(120):
        if os.path.exists(cpath):
            break
        time.sleep(0.5)
    check(os.path.exists(cpath), "Analysis Export=...pdf writes the file", t[:400])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
