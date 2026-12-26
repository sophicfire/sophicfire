# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The Tracery panel in the window (docs/commands/tracery.md section 19), live and timed. A window design through the
command line, the TraceryPanel command (the page shown, again: back to Layers), what the panel lists, a value dragged as
its slider drags it (every move with the views painted and timed; the release one undo step), a count and a choice
changed, the replay walked stage by stage (timed), a step failed while dragging (its reason shown), the making check
with its places, the buttons, a pattern and a solid in the list, undo. A test instance of its own with a window (socket
/tmp/ftracpanel.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog
stops it above 1.5 GB, when one call takes more than 60 s or after 60 s with no call.

    python3 tests/mcp/test_tracery_panel_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dntracpanel-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/ftracpanel.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 60


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after LIMIT_S with no call at all."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag, self.last = inst, 0.0, None, False, time.time()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            idle = not self.call_started and time.time() - self.last > LIMIT_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=False).start()
dog = Watchdog(inst)


def ctl(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None
        dog.last = time.time()


def run(text):
    r = ctl({"cmd": "run", "text": text})
    evallib.wait_idle(sock, 30)
    return r


def panel(**req):
    return ctl(dict({"cmd": "tracery_panel_ui"}, **req))


def shot(name):
    r = ctl({"cmd": "screenshot"}, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name), "wb") as f:
            f.write(base64.b64decode(r["png"]))
    return bool(r.get("ok"))


def root(state, name):
    for r in state.get("roots", []):
        if r["name"] == name:
            return r
    return {}


def opts(state):
    return {o["name"]: o["value"] for o in state.get("options", [])}


def frames(label, r):
    f = r.get("frames", {})
    print("     [%s] %s" % (label, ", ".join("%s %s" % (k, round(v, 2) if isinstance(v, float) else v) for k, v in f.items())))
    return f


try:
    # ---- the command shows the page, again: back to Layers
    look = ctl({"cmd": "look"})
    before = look.get("panel")
    run("TraceryPanel")
    look = ctl({"cmd": "look"})
    check(look.get("panel") == "Tracery", "TraceryPanel shows the Tracery page", "before %s, now %s" % (before, look.get("panel")))
    s = panel(op="state")
    parts = s.get("parts", {})
    check(s.get("ok") and s.get("shown") and s.get("list") == [] and "No tracery" in s.get("summary", ""), "an empty model: the panel says so", json.dumps(s)[:400])
    check(parts.get("start") and not parts.get("design") and not parts.get("values") and not parts.get("steps") and not parts.get("list"),
          "an empty model shows the examples to start from and nothing that has nothing to work on", json.dumps(parts))
    check(0 < s.get("fit_width", 0) <= s.get("width", 0), "the examples fit the panel column",
          "contents need %s, the column is %s" % (s.get("fit_width"), s.get("width")))
    time.sleep(0.2)
    shot("tracery_panel_0_empty.png")
    run("TraceryPanel")
    check(ctl({"cmd": "look"}).get("panel") != "Tracery", "TraceryPanel again: back to Layers")
    run("TraceryPanel")

    # ---- a design made on the command line appears by itself
    run("Tracery Example=Window 0,0,0")
    time.sleep(0.3)  # the panel follows a burst of changes once, a moment later
    s = panel(op="state", refresh=False)  # no refresh asked for: what the panel shows because it followed by itself
    check(s.get("shown") and s.get("current") and s.get("steps", 0) > 10, "the panel followed the new design by itself",
          json.dumps({k: s.get(k) for k in ("shown", "current", "steps")}))
    s = panel(op="state")
    name = s.get("current")
    check(bool(name) and len(s.get("list", [])) == 1 and s["list"][0]["what"] == "Design", "the design is listed and shown", json.dumps(s.get("list")))
    check(s.get("steps", 0) > 10 and s.get("failed") == 0 and s.get("summary") == "", "its steps all worked out: nothing to say about them", s.get("summary"))
    check(s.get("pictures") == [True], "the list shows its small picture", json.dumps(s.get("pictures")))
    o = opts(s)
    parts = s.get("parts", {})
    check(parts.get("design") and not parts.get("values") and parts.get("steps") and not parts.get("steps_open") and not parts.get("start"),
          "a design: the Tracery command's pictures and sliders, its steps folded away, no raw values", json.dumps(parts))
    check(o.get("Frame") == "Arch" and o.get("Motif") == "Foils" and "Arch" in o and "Lights" in o and "Jambs" in o
          and "Levels" not in o and "Height" not in o and "Hub" not in o, "only what applies to a pointed arch with foils is shown", json.dumps(o))
    print("     %s: %d steps, %d products, %d stages; %s" % (name, s.get("steps"), s.get("products"), s.get("stages"), ", ".join("%s=%s" % kv for kv in o.items())))
    check(0 < s.get("fit_width", 0) <= s.get("width", 0), "its contents fit the panel column (nothing cut off at the right)",
          "contents need %s, the column is %s" % (s.get("fit_width"), s.get("width")))
    run("SelNone")
    run("ZoomExtents")
    time.sleep(0.3)
    shot("tracery_panel_1_design.png")

    # ---- a size dragged as the slider drags it: every move timed with the four views painted
    S0 = float(o["Size"])
    r = panel(op="option", name="Size", **{"from": S0, "to": S0 * 1.4, "steps": 60})
    f = frames("drag Size, 61 moves, four views", r)
    check(r.get("ok") and r.get("undo_added") == 1, "the drag is one undo step", json.dumps({k: r.get(k) for k in ("ok", "error", "undo_added")}))
    check(abs(float(opts(r)["Size"]) - S0 * 1.4) < 1e-6, "the value is kept", opts(r).get("Size"))
    check(f.get("mean_ms", 1e9) < 33, "a move with the views painted takes under 33 ms on average (30 a second)", json.dumps(f))
    check(f.get("core_max_ms", 1e9) < 16, "working out the graph, curves and bars takes under 16 ms a move", json.dumps(f))
    drag_frames = f
    w0 = float(o["BarWidth"])
    r = panel(op="option", name="BarWidth", **{"from": w0, "to": w0 * 0.5, "steps": 40})
    f = frames("drag BarWidth, 41 moves", r)
    check(r.get("ok") and r.get("undo_added") == 1 and f.get("mean_ms", 1e9) < 33, "the bar width dragged: one undo step, quick", json.dumps(f))
    r = panel(op="option", name="BarWidth", keep=False, **{"from": w0 * 0.5, "to": w0 * 3, "steps": 10})
    check(r.get("ok") and r.get("undo_added") == 0 and abs(float(opts(r)["BarWidth"]) - w0 * 0.5) < 1e-6, "a drag given up changes nothing",
          json.dumps({"undo_added": r.get("undo_added"), "BarWidth": opts(r).get("BarWidth")}))
    run("Undo")
    run("Undo")
    time.sleep(0.2)
    s2 = panel(op="state")
    check(abs(float(opts(s2)["Size"]) - S0) < 1e-6 and abs(float(opts(s2)["BarWidth"]) - w0) < 1e-6, "two undos put both values back",
          "Size %s BarWidth %s" % (opts(s2).get("Size"), opts(s2).get("BarWidth")))

    # ---- (batch 3) the count dragged: the model holds the new foils at every move, not only at the release
    n0, curves0, undo0 = int(o["Count"]), s2.get("curves"), s2["undo_steps"]
    r = panel(op="option", name="Count", hold=True, **{"from": n0, "to": n0 + 6, "steps": 6})
    f = frames("drag Count %d to %d, held" % (n0, n0 + 6), r)
    cw = r.get("curves_while", [])
    check(len(cw) == 7 and cw == sorted(cw) and len(set(cw)) >= 6 and cw[-1] > curves0, "the count dragged: more curves in the model at every move, the slider still down",
          json.dumps(cw))
    check(f.get("mean_ms", 1e9) < 50, "a move that adds curves takes under 50 ms with the views painted", json.dumps(f))
    count_frames = f
    time.sleep(0.2)
    shot("tracery_panel_1b_count_held.png")
    r = panel(op="release", keep=True)
    check(r.get("undo_steps") == undo0 + 1 and opts(r).get("Count") == str(n0 + 6) and r.get("failed") == 0, "released: the whole drag is one undo step",
          json.dumps({"undo_steps": r.get("undo_steps"), "before": undo0, "Count": opts(r).get("Count")}))
    run("Undo")
    time.sleep(0.2)
    r = panel(op="state")
    check(opts(r).get("Count") == str(n0) and r.get("curves") == curves0, "one undo: the count and the curves as they were",
          json.dumps({"Count": opts(r).get("Count"), "curves": r.get("curves"), "before": curves0}))
    r = panel(op="option", name="Count", keep=False, **{"from": n0, "to": n0 + 3, "steps": 3})
    check(r.get("undo_steps") == undo0 and r.get("curves") == curves0 and opts(r).get("Count") == str(n0), "dragged and given up: nothing changed, nothing recorded",
          json.dumps({"undo_steps": r.get("undo_steps"), "curves": r.get("curves")}))

    # ---- a choice and a picture kept at once; the rows follow what applies
    r = panel(op="option", name="Lights", value="0")
    check(r.get("ok") and opts(r).get("Lights") == "0" and r.get("failed") == 0 and r.get("undo_added") == 1, "lights set to 0: the steps written again, all worked out",
          r.get("summary"))
    run("Undo")
    time.sleep(0.2)
    r = panel(op="option", name="Frame", value="Circle")
    o2 = opts(r)
    check(r.get("ok") and o2.get("Frame") == "Circle" and r.get("failed") == 0 and "Arch" not in o2 and "Lights" not in o2 and "Jambs" not in o2,
          "the round frame chosen: the arch's rows are gone", json.dumps(o2))
    time.sleep(0.2)
    shot("tracery_panel_2_circle.png")
    run("Undo")
    time.sleep(0.2)
    r = panel(op="option", name="Count", value=99)
    check(r.get("ok") is False and r.get("notice", "").startswith("Not taken") and r.get("undo_added") == 0, "a value it does not take: said at the top of the page, nothing changed",
          r.get("notice"))
    r = panel(op="option", name="NoSuch", value=3)
    check(r.get("ok") is False, "an option that is not there is refused")
    r = panel(op="option", name="Count", value=n0)
    check(r.get("notice") == "", "the line is gone with the next value that is taken", r.get("notice"))

    # ---- a command is running: the page says so by itself and what to do; its values wait
    ctl({"cmd": "run", "text": "Line"})
    time.sleep(0.8)
    r = panel(op="state", refresh=False)
    check("command is running" in r.get("notice", "") and "Esc" in r.get("notice", ""), "a command started: the page says so and how to go on", r.get("notice"))
    r = panel(op="option", name="Size", value=S0 * 2)
    check(r.get("ok") is False and abs(float(opts(r)["Size"]) - S0) < 1e-6, "its values wait while the command runs", opts(r).get("Size"))
    time.sleep(0.2)
    shot("tracery_panel_2b_busy.png")
    ctl({"cmd": "key", "key": "Escape"})
    time.sleep(0.8)
    r = panel(op="state", refresh=False)
    check(r.get("notice") == "", "the command ended: the line is gone by itself", r.get("notice"))

    # ---- the replay, stage by stage, timed (a design's steps are folded: opened to look at them)
    r = panel(op="steps", open=True)
    check(r.get("parts", {}).get("steps_open") and len(r.get("rows", [])) > 10, "How it is constructed opened: the steps' table", str(len(r.get("rows", []))))
    r = panel(op="play")
    f = frames("replay, every stage, four views", r)
    stages = r.get("stages", 0)
    check(f.get("stages") == stages + 1 and f.get("mean_ms", 1e9) < 33, "every stage of the replay painted, under 33 ms each on average", json.dumps(f))
    play_frames = f
    r = panel(op="stage", stage=stages - 6)
    print("     stage %d: %s" % (stages - 6, r.get("caption")))
    time.sleep(0.2)
    shot("tracery_panel_3b_replay_late.png")
    r = panel(op="stage", stage=0)
    check("given values" in r.get("caption", "") and "frame =" not in r.get("caption", ""), "the first stage is said in words, not as a row of numbers", r.get("caption"))
    r = panel(op="stage", stage=max(3, stages // 2))
    check(r.get("overlay") and r.get("caption", "").startswith("Step %d of %d" % (max(3, stages // 2) + 1, stages)) and "faded" in r.get("caption", ""),
          "a stage shown: drawn over the model, captioned, and it says why the model is faded", r.get("caption"))
    time.sleep(0.2)
    shot("tracery_panel_3_replay.png")
    r = panel(op="steps", open=False)
    check(not r.get("overlay") and not r.get("parts", {}).get("steps_open"), "the part folded: the replay is over, the model shown whole")
    r = panel(op="steps", open=True)
    r = panel(op="stage", stage=3)
    r = panel(op="stage", stage=stages)
    check(not r.get("overlay"), "the slider at its end: nothing drawn over the model")
    r = panel(op="steps", open=False)

    # ---- a drag into a value it does not take stays where it was; given up, the model is as it was
    r = panel(op="option", name="Size", keep=False, **{"from": S0, "to": -S0, "steps": 12})
    check(r.get("ok") and r.get("failed") == 0 and r.get("undo_added") == 0, "dragged into a value that cannot be built and given up: as it was",
          json.dumps({k: r.get(k) for k in ("failed", "undo_added", "summary")}))

    # ---- the making check
    r = panel(op="check", use="jewellery", metal="silver")
    rows = [c["cells"][0] for c in r.get("check", [])]
    check(r.get("ok") and "Narrowest wire" in rows and "Pieces" in rows, "the check as a table", json.dumps(r.get("check"))[:500])
    print("     check: %s (%.1f ms)" % ("; ".join("%s %s" % (c["cells"][0], c["cells"][1]) for c in r.get("check", [])), r.get("check_ms", 0)))
    r = panel(op="option", name="BarWidth", value=2)
    r = panel(op="check", use="panel")
    under = [u for c in r.get("check", []) for u in c.get("under", [])]
    check(len(under) > 0 and "under 3 mm" in under[0], "bars of 2 for a cut panel: every rib too narrow is a row", json.dumps(r.get("check"))[:600])
    r = panel(op="mark", index=0)
    check(r.get("ok") and r.get("overlay"), "a click on a problem shows where it is", json.dumps({k: r.get(k) for k in ("ok", "error", "mark", "overlay")}))
    time.sleep(0.2)
    shot("tracery_panel_4_check.png")
    run("Undo")

    # ---- the buttons start the commands that go on from it
    r = panel(op="press", button="Solid")
    st = ctl({"cmd": "state"})
    check("TracerySolid" in json.dumps(st), "Solid starts TracerySolid with its own panel", json.dumps(st)[:300])
    check(ctl({"cmd": "look"}).get("panel") == "Generative", "with its own panel in the column while it runs")
    r = ctl({"cmd": "key", "key": "Escape"})
    time.sleep(0.3)
    s = panel(op="state", refresh=False)
    check(ctl({"cmd": "state"}).get("prompt") == "Command" and s.get("shown") and s.get("current") == name,
          "Escape ends it: the Tracery panel is back, as it was", json.dumps(r)[:200] + " | " + json.dumps({k: s.get(k) for k in ("shown", "current")}))
    run("TracerySolid Source=%s Method=Steps Steps=2 Height=6 Enter" % name)
    time.sleep(0.3)
    s = panel(op="state")
    whats = [e["what"] for e in s.get("list", [])]
    check(len(whats) == 2 and whats[0] == "Design" and whats[1].startswith("Solid of "), "a solid grown from it is listed under it", json.dumps(s.get("list")))
    solid = s["list"][1]["name"]

    # ---- (batch 3) a pattern or a solid says what it is made from and leads there; a tracery deleted with what is made from it
    r = panel(op="choose", name=solid)
    check("is a solid grown from %s" % name in r.get("summary", "") and not r.get("parts", {}).get("design") and not r.get("parts", {}).get("values")
          and not r.get("parts", {}).get("steps"), "the solid chosen: one line says what it is, none of the design's values under it", r.get("summary"))
    time.sleep(0.2)
    shot("tracery_panel_4b_solid.png")
    objects0, undo0 = r.get("objects"), r.get("undo_steps")
    r = panel(op="delete", name=name)
    check(r.get("with") == [solid] and r.get("deleting") == name and solid in r.get("delete_text", ""), "Delete asks first and names what goes with it",
          json.dumps({k: r.get(k) for k in ("with", "deleting", "delete_text")}))
    time.sleep(0.2)
    shot("tracery_panel_4c_delete.png")
    r = panel(op="answer_delete", yes=False)
    check(not r.get("done") and r.get("undo_added") == 0 and r.get("objects") == objects0 and r.get("deleting") == "", "Keep: nothing deleted")
    r = panel(op="delete", name=name)
    r = panel(op="answer_delete", yes=True)
    check(r.get("done") and r.get("undo_added") == 1 and r.get("list") == [] and r.get("objects") == 0 and r.get("parts", {}).get("start"),
          "Delete: the design, its curves, its bars and its solid gone in one undo step; the examples are back",
          json.dumps({k: r.get(k) for k in ("done", "undo_added", "list", "objects")}))
    run("Undo")
    time.sleep(0.3)
    r = panel(op="state")
    check(len(r.get("list", [])) == 2 and r.get("objects") == objects0, "one undo: all of it back", json.dumps({k: r.get(k) for k in ("list", "objects")}))

    # ---- a second, plain step graph: a value that breaks a step
    run('TraceryGraph "new Rose trefoil" Enter')
    time.sleep(0.3)
    r = panel(op="choose", name="Rose")
    check(r.get("ok") and r.get("current") == "Rose" and any(e["what"] == "Step graph" for e in r.get("list", [])), "a plain step graph is listed and chosen",
          json.dumps(r.get("list")))
    check(0 < r.get("fit_width", 0) <= r.get("width", 0), "a graph with a point among its values fits the column too",
          "contents need %s, the column is %s" % (r.get("fit_width"), r.get("width")))
    r = panel(op="set", name="R", value=-5)
    under = [u for c in r.get("rows", []) for u in c.get("under", [])]
    check(r.get("failed", 0) >= 1 and any(u.startswith("Failed: ") for u in under) and "failed" in r.get("summary", ""),
          "a step that cannot be built: red, with its reason under its row", r.get("summary") + " | " + json.dumps(under)[:300])
    time.sleep(0.2)
    shot("tracery_panel_5_failed.png")
    run("Undo")
    time.sleep(0.2)
    r = panel(op="state")
    check(r.get("failed") == 0, "undo: all worked out again", r.get("summary"))

    # ---- batch 2 (section 19.2): the table and the views linked, steps added, changed and removed. On the trefoil
    # (R 100 about its plane's origin; F the top foil, Fs its three copies).
    VIEW = "Perspective"

    def click(x, y, **more):
        return panel(op="click", viewport=VIEW, at=[x, y], **more)

    def fields(r):
        return (r.get("editor") or {}).get("fields")

    r = panel(op="state")
    check(r.get("tools") == {"AddStep": True, "ChangeStep": False, "RemoveStep": False, "Construction": True} and not r.get("takes_clicks"),
          "with nothing chosen: Add and Construction are there, Change and Remove wait for a row", json.dumps(r.get("tools")))
    rows0, undo0 = len(r.get("rows", [])), r.get("undo_steps")
    r = panel(op="focus", name="F")
    check(r.get("focus") == "F" and r.get("row") == "F" and r.get("overlay") and r.get("tools", {}).get("ChangeStep"),
          "a row chosen: its step strong in the views, Change and Remove offered", json.dumps({k: r.get(k) for k in ("focus", "row", "overlay", "tools")}))
    time.sleep(0.2)
    shot("tracery_panel_6_row_chosen.png")
    r = panel(op="construction", on=True)
    check(r.get("construction") and r.get("takes_clicks"), "Construction: every circle, line and point of it in the views")
    r = click(70.7, 70.7)
    check(r.get("focus") == "Outer" and r.get("row") == "Outer", "a click on the outer circle in the view: the table goes to its row",
          json.dumps({k: r.get(k) for k in ("focus", "row", "screen", "error")}))
    r = click(-23.2, -66.98)
    check(r.get("focus") == "Fs", "a click on the second copy of the foil: the row of the array it belongs to", json.dumps({k: r.get(k) for k in ("focus", "screen")}))
    r = click(0, 100, hover=True)
    check(r.get("hover") == "A" and r.get("focus") == "Fs", "the mouse over a point: named there, nothing chosen yet", json.dumps({k: r.get(k) for k in ("hover", "focus")}))
    hover_ms = r.get("hover_ms", -1)
    time.sleep(0.2)
    shot("tracery_panel_7_construction.png")
    r = panel(op="construction", on=False)
    r = click(70.7, 70.7, hover=True)
    check(not r.get("takes_clicks") and r.get("hover") == "", "Construction off: the views are the model's again")

    # a step added: a circle about O, O clicked in the view, the radius typed; shown before it is kept
    r = panel(op="edit", name="")
    ed = r.get("editor") or {}
    check(ed.get("open") and ed.get("form") == "circle C RADIUS" and ed.get("armed") == 0 and not ed.get("reads") and r.get("takes_clicks"),
          "Add step: a form to fill in, its first field waiting for a click in a view", json.dumps(ed)[:400])
    check(0 < r.get("fit_width", 0) <= r.get("width", 0), "the form fits the column", "contents need %s, the column is %s" % (r.get("fit_width"), r.get("width")))
    check(len(ed.get("forms", [])) > 30, "every way a step is written is in its list", str(len(ed.get("forms", []))))
    time.sleep(0.2)
    ed = (panel(op="state", refresh=False).get("editor") or {})
    check(ed.get("ok_in_view") and ed.get("form_in_view"), "the form is scrolled into view, from its list to its Add button", json.dumps({k: ed.get(k) for k in ("ok_in_view", "form_in_view")}))
    r = click(0, 0)
    check(fields(r) and fields(r)[0] == "O" and r["editor"].get("armed") == -1, "O clicked in the view: its name in the field", json.dumps(r.get("editor"))[:300])
    r = panel(op="fields", fields={"1": "R/4"})
    ed = r.get("editor") or {}
    check(ed.get("reads") and ed.get("line") == "C1 = circle O R/4" and "radius 25" in ed.get("status", "") and r.get("undo_steps") == undo0 and len(r.get("rows", [])) == rows0,
          "the line is tried as it is filled in: what it makes is said, nothing kept yet", json.dumps(ed)[:300])
    paint_ms = r.get("paint_ms", -1)
    time.sleep(0.2)
    shot("tracery_panel_8_new_step.png")
    r = panel(op="fields", fields={"0": "Zz"})
    check(not r["editor"].get("reads") and r["editor"].get("status", "").startswith("Does not read"), "a name that is not there: said, not kept", r["editor"].get("status"))
    r = panel(op="fields", fields={"0": "O"})
    r = panel(op="commit")
    commit_ms = r.get("ms", -1)
    check(r.get("done") and r.get("undo_added") == 1 and len(r.get("rows", [])) == rows0 + 1 and r.get("focus") == "C1" and not r["editor"].get("open"),
          "Add: the step is in the table, one undo step, its row chosen", json.dumps({k: r.get(k) for k in ("done", "undo_added", "focus", "summary")}))
    # a curve drawn on it, the circle clicked in the view
    r = panel(op="edit", name="", form="draw circle CIRCLE")
    r = click(25 * 0.7071, 25 * 0.7071)
    check(fields(r) and fields(r)[0] == "C1", "the new circle clicked in the view for the curve drawn on it", json.dumps(r.get("editor"))[:300])
    r = panel(op="fields", fields={"extra": "offsets -1,1 nocentre"})
    check(r["editor"].get("reads") and "2 curves" in r["editor"].get("status", ""), "two offsets: two curves, said before they are made", r["editor"].get("status"))
    objects0 = ctl({"cmd": "look"}).get("objects")
    r = panel(op="commit")
    objects1 = ctl({"cmd": "look"}).get("objects")
    check(r.get("done") and r.get("undo_added") == 1 and r.get("products") == 3, "kept: a third product",
          json.dumps({k: r.get(k) for k in ("done", "undo_added", "products")}) + " objects %s -> %s" % (objects0, objects1))
    time.sleep(0.2)
    shot("tracery_panel_9_added.png")

    # a step changed: its radius; then a change that would break what is built on it, said and given up
    r = panel(op="edit", name="C1", fields={"1": "R/2"})
    check(r["editor"].get("line") == "C1 = circle O R/2" and r["editor"].get("reads"), "Change: the same form, filled with what the step is", json.dumps(r.get("editor"))[:300])
    r = panel(op="commit")
    check(r.get("done") and r.get("undo_added") == 1 and any(c["cells"][0] == "C1" and "radius 50" in c["cells"][2] for c in r.get("rows", [])),
          "the change kept: the table says radius 50", json.dumps([c["cells"] for c in r.get("rows", []) if c["cells"][0] == "C1"]))
    r = panel(op="edit", name="R", fields={"0": "-5"})
    check("no longer work" in r["editor"].get("status", "") and "Outer" in r["editor"].get("status", ""),
          "a change that breaks steps built on it: said before it is kept", r["editor"].get("status"))
    r = panel(op="cancel")
    check(r.get("undo_added") == 0 and r.get("failed") == 0 and not r["editor"].get("open"), "given up: nothing changed")

    # a step removed: what goes with it is said first; kept, then removed, then undone
    r = panel(op="remove", name="F")
    check(r.get("with") == ["Fs", "T", "T'", "foil"] and "Fs, T, T', foil" in r.get("remove_text", "") and r.get("overlay"),
          "Remove F: what is built on it and goes with it is said first", r.get("remove_text"))
    time.sleep(0.2)
    check(panel(op="state", refresh=False).get("tools", {}).get("remove_in_view"), "the question is scrolled into view")
    shot("tracery_panel_10_remove.png")
    r = panel(op="answer", yes=False)
    check(not r.get("done") and r.get("undo_added") == 0 and r.get("removing") == "", "Keep: nothing removed")
    rows1 = len(r.get("rows", []))
    r = panel(op="remove", name="F")
    r = panel(op="answer", yes=True)
    remove_ms = r.get("ms", -1)
    check(r.get("done") and r.get("undo_added") == 1 and len(r.get("rows", [])) == rows1 - 5 and r.get("failed") == 0,
          "Remove: the step and the four built on it are gone, one undo step", json.dumps({k: r.get(k) for k in ("done", "undo_added", "summary")}))
    run("Undo")
    time.sleep(0.2)
    r = panel(op="state")
    check(len(r.get("rows", [])) == rows1 and r.get("failed") == 0, "undo: all of them back", r.get("summary"))
    # typed lines and the panel are the same thing: a step added by TraceryGraph is in the table, one added here reads there
    run('TraceryGraph "use Rose" "Q9 = mid O A" Enter')
    time.sleep(0.3)
    r = panel(op="state")
    check(any(c["cells"][0] == "Q9" for c in r.get("rows", [])), "a step typed with TraceryGraph is in the table",
          json.dumps([c["cells"][0] for c in r.get("rows", [])]))
    # ---- (batch 3) new from a picture in the panel: made beside what is there, chosen, ready to change
    r = panel(op="new", example="rosette")
    o = opts(r)
    check(r.get("ok") and r.get("undo_added") == 1 and r.get("current") not in ("", name, "Rose") and o.get("Motif") == "Petals" and r.get("parts", {}).get("design"),
          "an example's picture: that design made and chosen, its pictures and sliders under it", json.dumps({"current": r.get("current"), "options": o}))
    print("     new from a picture: %.1f ms" % r.get("ms", -1))
    time.sleep(0.3)
    shot("tracery_panel_9_new.png")
    r = panel(op="choose", name="Rose")
    check(r.get("parts", {}).get("values") and r.get("parts", {}).get("steps_open") and not r.get("parts", {}).get("design"),
          "a step graph: its values and its steps, open", json.dumps(r.get("parts")))
    n_before = r.get("curves")
    r = panel(op="drag", name="n", hold=True, **{"from": 3, "to": 6, "steps": 3})
    check(r.get("curves_before_release", 0) > n_before, "a step graph's count dragged: the foils are in the model before the release",
          "%s before, %s while held" % (n_before, r.get("curves_before_release")))
    r = panel(op="release", keep=False)
    check(r.get("curves") == n_before, "given up: as it was", str(r.get("curves")))
    print("     TIMES batch 3: Count dragged (curves added) mean %.2f ms max %.2f ms (core mean %.2f max %.2f)" % (
        count_frames.get("mean_ms", -1), count_frames.get("max_ms", -1), count_frames.get("core_mean_ms", -1), count_frames.get("core_max_ms", -1)))
    print("     TIMES batch 2: hover %.2f ms, the views painted with a step being written %.1f ms, Add %.1f ms, Remove %.1f ms" % (hover_ms, paint_ms, commit_ms, remove_ms))

    mem = ctl({"cmd": "memory"})
    print("     peak %.0f MB resident (watchdog), memory %s" % (dog.peak, json.dumps(mem)[:200]))
    print("     TIMES drag Size mean %.2f ms max %.2f ms (core mean %.2f max %.2f, release %.1f); replay mean %.2f max %.2f ms" % (
        drag_frames.get("mean_ms", -1), drag_frames.get("max_ms", -1), drag_frames.get("core_mean_ms", -1), drag_frames.get("core_max_ms", -1),
        drag_frames.get("release_ms", -1), play_frames.get("mean_ms", -1), play_frames.get("max_ms", -1)))
finally:
    dog.stop_flag = True
    inst.stop()

print("%d failed" % failed)
sys.exit(1 if failed else 0)
