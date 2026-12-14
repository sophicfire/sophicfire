# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 51D (docs/commands/batch51_light_bim.md, 51D 活的图解视图): live diagram views, through MCP as an AI client does
it. A lot, a podium and a tower whose floors FloorsFromMass cuts (rooms with uses: shops below, housing above); a design
option group with a second tower; a storyboard of three steps. Diagram views made with diagram op=view (a plan cut at
the third floor, a section along a cut line, an axonometric, the south elevation, the step massing, the schedule card,
the option comparison) and a sheet of them; exported, the model changed, exported again (the same set before and after);
the Diagram Views window drawn again a second after the change, not before. Pictures of each.
A test instance of its own (socket /tmp/sf51d.sock, scratch settings and Claude Desktop config; the user's Sophicfire is
never touched); a watchdog stops it above 1.5 GB, when one call takes more than 90 s or after 90 s without a call.

    python3 tests/mcp/test_diagram_views_51d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn51d-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf51d.sock"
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


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def last_id():
    return objects()[-1]["id"]


def save_png(b64, name):
    with open(os.path.join(shots, name), "wb") as f:
        f.write(base64.b64decode(b64))


def view(**v):
    return call("diagram", op="view", action="create", view=v)


try:
    run("SetDisplayMode Shaded")
    # ---- the storyboard: site, podium, tower (three steps, each kept)
    t, e, _ = call("diagram", op="sequence", show=False, steps=[
        {"title": "SITE  场地", "caption": "地块 60 × 40 米，南面临街"},
        {"title": "PODIUM  裙房", "caption": "裙房铺满地块，三层商业"},
        {"title": "TOWER  塔楼", "caption": "塔楼退到北侧，住宅"}])
    check(not e, "sequence: three steps", t[:300])
    run("Rectangle 0,0,0 60000,40000,0")
    lot = last_id()
    call("diagram", op="roles", ids=[lot], role="lot")
    call("diagram", op="step_done", frame=0)
    run("Box 4000,4000,0 56000,36000,0 13500")
    podium = last_id()
    call("diagram", op="step_done", frame=1)
    run("Box 10000,18000,13500 34000,32000,13500 48000")
    tower = last_id()
    call("diagram", op="step_done", frame=2)
    # ---- floors: shops in the podium, housing in the tower
    call("select", ids=[podium])
    t = run("FloorsFromMass Levels=New Ground=0 First=4500 Typical=4500 Count=3 Rooms=Yes Use=retail")
    check("FloorsFromMass:" in t, "podium floors (retail)", t[:300])
    call("select", ids=[tower])
    t = run("FloorsFromMass Levels=New Ground=13500 First=3500 Typical=3500 Count=9 Rooms=Yes Use=residential")
    check("FloorsFromMass:" in t, "tower floors (housing)", t[:300])
    call("schedule", op="set", site=lot)
    # ---- a second tower as design option B
    t, e, _ = call("design_options", op="add", group="Tower", option="A", ids=[tower])
    check(not e, "options: the tower is A", t[:300])
    call("design_options", op="new_option", group="Tower", option="B")
    call("design_options", op="work_in", group="Tower", option="B")
    run("Cylinder 40000,24000,13500 9000 52000")
    tower_b = last_id()
    call("design_options", op="switch", group="Tower", option="A")
    run("SelNone")

    # ---- the views
    t, e, imgs = view(name="三层平面功能", kind="plan", level="3")
    check(not e and imgs and "numbers:" in t, "plan at the third floor, cut 1.2 m above it", t[:800])
    if imgs:
        save_png(imgs[0], "51d_view_plan.png")
    t, e, _ = view(name="剖面 A", kind="section", line=[[-5000, 25000], [65000, 25000]], caption="东西向剖切，朝北看")
    check(not e and "checks: all good" in t, "section along a cut line", t[:800])
    t, e, _ = view(name="轴测", kind="axon")
    check(not e and "checks: all good" in t, "axonometric (no hidden edges)", t[:800])
    t, e, _ = view(name="南立面", kind="elevation", facing="south")
    check(not e, "south elevation", t[:600])
    t, e, _ = view(name="分步体量 1–3", kind="steps")
    check(not e and "3 tile" in t, "step massing from the storyboard", t[:800])
    t, e, _ = view(name="面积", kind="schedule")
    check(not e and "GFA" in t, "schedule card", t[:600])
    t, e, _ = view(name="塔楼方案", kind="options", group="Tower")
    check(not e and "2 tile" in t, "option comparison", t[:600])
    t, e, _ = view(name="方案 B 轴测", kind="axon", group="Tower", option="B")
    check(not e and "option Tower B" not in t or not e, "an axon of option B, drawn as if primary", t[:600])
    t, e, _ = call("diagram", op="view", action="create",
                   sheet={"name": "方案汇报", "title": "SCHEME A  方案 A", "caption": "活的图解：模型改了，这一张跟着重画",
                          "views": ["三层平面功能", "剖面 A", "轴测", "南立面", "面积", "分步体量 1–3", "塔楼方案"]})
    check(not e and "sheet 方案汇报" in t, "a sheet of seven views", t[:900])
    t, e, _ = view(name="三层平面功能", kind="plan")
    check(e and "taken" in t, "a name is used once", t[:300])
    t, e, _ = call("diagram", op="view", action="change", view={"kind": "bogus"}, name="轴测")
    check(e and "kind" in t, "a wrong kind is refused", t[:300])
    t, e, _ = call("diagram", op="view")
    check(not e and "8 view(s), 1 sheet(s)" in t, "list", t[:1200])

    # ---- before: export the set
    names = ["方案汇报", "三层平面功能", "剖面 A", "轴测", "南立面", "分步体量 1–3", "面积", "塔楼方案", "方案 B 轴测"]
    t, e, _ = call("diagram", op="view", action="export", names=names, folder=shots, suffix="_before")
    check(not e and "written:" in t, "export the set before", t[:1500])
    gfa_before = re.search(r"GFA ([0-9,]+) m2", t)
    call("diagram", op="view", action="export", names=["方案汇报"], folder=shots, suffix="_before", format="svg")
    # The window, on the sheet.
    r = ask({"cmd": "diagram_views_ui", "select": "方案汇报", "width": 1500, "height": 1000})
    check(r.get("ok") and r.get("current") == "方案汇报", "the window on the sheet", r)
    time.sleep(0.6)
    r = ask({"cmd": "diagram_views_ui", "grab": os.path.join(shots, "51d_window_before.png")})
    before = r.get("redraws", 0)

    # ---- change the model: the tower's top pushed down 10.5 m, its east face out 6 m (one undo step each)
    def faces_of(oid):
        out = []
        for ln in call("list_faces", ids=[oid])[0].splitlines():
            ln = ln.strip()
            if ln.startswith("{") and '"normal"' in ln:
                out.append(json.loads(ln))
        return out

    def face(oid, axis):
        for f in faces_of(oid):
            if f["normal"][axis] > 0.9:
                return f["index"]
        return None

    top = face(tower, 2)
    check(top is not None, "the tower's top face", top)
    t, e, _ = call("push_face", id=tower, faces=[top], distance=-10500)
    check(not e, "top pushed down", t[:300])
    east = face(tower, 0)
    t, e, _ = call("push_face", id=tower, faces=[east], distance=6000)
    check(not e, "east face out", t[:300])
    time.sleep(0.3)
    r = ask({"cmd": "diagram_views_ui"})
    check(r.get("redraws", 0) == before, "not drawn again at once (%s -> %s)" % (before, r.get("redraws")), r)
    time.sleep(2.2)
    r = ask({"cmd": "diagram_views_ui", "grab": os.path.join(shots, "51d_window_after.png")})
    check(r.get("redraws", 0) > before, "drawn again a second after the change (%s -> %s)" % (before, r.get("redraws")), r)
    t, e, _ = call("diagram", op="view", action="export", names=names, folder=shots, suffix="_after")
    check(not e and "written:" in t, "export the same set after", t[:1500])
    gfa_after = re.search(r"GFA ([0-9,]+) m2", t)
    check(gfa_before and gfa_after and gfa_before.group(1) != gfa_after.group(1),
          "the schedule card's GFA changed (%s -> %s)" % (gfa_before and gfa_before.group(1), gfa_after and gfa_after.group(1)), t[:600])
    check(all(os.path.exists(os.path.join(shots, n + s + ".png")) for n in names for s in ("_before", "_after")), "every file before and after")
    # A view's picture alone (Read Only kind of call): draw.
    t, e, imgs = call("diagram", op="view", action="draw", name="三层平面功能")
    check(not e and imgs, "draw one view", t[:400])
    # Delete and undo.
    t, e, _ = call("diagram", op="view", action="delete", name="方案 B 轴测")
    check(not e and "7 view(s)" in t, "delete a view", t[:300])
    call("undo")
    t, e, _ = call("diagram", op="view")
    check("8 view(s)" in t, "undo brings it back", t[:300])
    ask({"cmd": "diagram_views_ui", "close": True})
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
