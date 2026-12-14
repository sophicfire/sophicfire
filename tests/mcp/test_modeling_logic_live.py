# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): modeling logic through MCP, in a test instance of DNURBS of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s.

- every example of get_guide logic (and any other example that says needs "MCP") runs, call by call, from an empty
  model, and makes what it says;
- plan with steps by level: the layered table, until_level / from_level, products named after their steps, "$name";
- view_proportions against numbers worked out by hand, after a screenshot from a set view;
- reference_image: a picture of the model (its own screenshot: no outside images) placed in a view, overlaid, the camera
  from vanishing points, taken off.

    python3 tests/mcp/test_modeling_logic_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import os
import re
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
scratch = tempfile.mkdtemp(prefix="dn35l-")
sock = os.path.join(tempfile.gettempdir(), "dn35l-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
STAR = "★"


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


def mcall(tool, args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    images = [c for c in res.get("content", []) if c.get("type") == "image"]
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r, images


def call(tool, **args):
    t, err, _ = mcall(tool, args)
    return t, err


def scene():
    t, _ = call("get_scene")
    rows = {}
    for line in t.splitlines():
        if line.startswith("{"):
            o = json.loads(line)
            rows[o["id"]] = o
    return rows


def numbers(text):
    for line in text.splitlines():
        if line.startswith("numbers: "):
            return json.loads(line[len("numbers: "):])
    return {}


def clear():
    """An empty model (and no command waiting)."""
    call("send_input", key="Escape")
    if scene():
        call("run_command", command="SelAll")
        call("run_command", command="Delete")


def makes_count(makes):
    return sum(int(n) for n in re.findall(r"(\d+) ", makes))


def mapped(v, made):
    """'#N' (a whole string) is the example's object N."""
    if isinstance(v, str) and re.fullmatch(r"#\d+", v):
        n = int(v[1:])
        return made[n - 1] if 0 < n <= len(made) else v
    if isinstance(v, list):
        return [mapped(x, made) for x in v]
    if isinstance(v, dict):
        return {k: mapped(x, made) for k, x in v.items()}
    return v


def run_example(e):
    """Runs one guide example as an MCP client would; '' when it made what it says."""
    clear()
    made = []
    known = set(scene())
    for i, c in enumerate(e["calls"]):
        at = "call %d" % (i + 1)
        if "tool" in c:
            tool, args = c["tool"], mapped(c.get("arguments", {}), made)
        elif "run_command" in c:
            tool, args = "run_command", {"command": c["run_command"]}
        elif "select" in c:
            s = c["select"]
            tool, args = "select", ({"mode": "none"} if s == "none" else {"all": True} if s == "all" else {"ids": [made[n - 1] for n in s]})
        elif "select_parts" in c:
            sp = dict(c["select_parts"])
            sp["id"] = made[sp["id"] - 1]
            tool, args = "select_parts", sp
        elif "send_input" in c:
            si = json.loads(json.dumps(c["send_input"]))
            for k in ("object", "part"):
                if k in si:
                    si[k]["id"] = made[si[k]["id"] - 1]
            tool, args = "send_input", si
        else:
            return at + ": a kind of call this test does not run: %s" % json.dumps(c)
        text, err, _ = mcall(tool, args)
        if err or text.startswith("error:"):
            return "%s %s %s: %s" % (at, tool, json.dumps(args, ensure_ascii=False)[:200], text[:1500])
        if tool == "plan" and "not met" in text:
            return "%s plan: an expect not met\n%s" % (at, text[:1500])
        now = scene()
        for oid in sorted(set(now) - known):
            made.append(oid)
        known = set(now)
    rows = scene()
    want = makes_count(e["makes"])
    if len(rows) != want:
        return "the model holds %d objects, the example says %s (%d)" % (len(rows), e["makes"], want)
    return ""


try:
    # ---- the connect instructions and the guide
    check("get_guide logic" in m.instructions and "until_level=masses" in m.instructions and "view_proportions" in m.instructions,
          "instructions: for anything non-trivial, get_guide logic and plan by levels first")
    t, err = call("get_guide")
    check(not err and "- logic: " in t, "get_guide lists the logic topic")
    t, err = call("get_guide", topic="logic")
    check(not err and "## Sections" in t and all("(%s)" % n in t for n in ("levels", "image", "forming", "steps", "selectors", "changes", "matching")),
          "get_guide logic: its seven sections", t[:400])
    t, err = call("get_guide", topic="logic/levels")
    check(not err and "Relations:" in t and "## Sections" not in t and "plan {" in t, "get_guide logic/levels: one section with its example", t[:300])
    t, err = call("get_guide", topic="logic/nothing")
    check(err, "get_guide logic/nothing: no such section")

    # ---- every example that runs through MCP only (the logic topic's, and any other's)
    guide = json.load(open(os.path.join(HERE, "..", "..", "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    # Card 39F: the depth example (a disc's two rims read as points) copied as is gives its radius and thickness; run
    # first, while the Perspective view is as a new window has it (an example below turns two-point perspective on).
    depth_ex = [e for sec in next(t for t in guide["topics"] if t["name"] == "logic")["sections"] if sec["name"] == "image"
                for e in sec.get("examples", []) if e["what"].startswith("Depth from one picture")]
    check(len(depth_ex) == 1, "guide logic/image: the depth-from-ellipses example (39F)")
    if depth_ex:
        clear()
        for c in depth_ex[0]["calls"][:-1]:
            mcall(c["tool"], c["arguments"])
        t, err, _ = mcall(depth_ex[0]["calls"][-1]["tool"], depth_ex[0]["calls"][-1]["arguments"])
        mt = re.search(r"the centres are \S+ apart, (\d+) along", t)
        rt = re.search(r"half axes (\d+) x", t)
        # The points were read on a 988 x 714 picture of a view of that shape: the numbers hold in a view of that shape.
        cam, _, _ = mcall("get_camera", {"view": "Perspective"})
        size = json.loads(cam).get("size", [0, 1]) if cam.startswith("{") else [0, 1]
        same_shape = abs(size[0] / size[1] - 988 / 714) < 0.01
        check(not err and mt and rt and (not same_shape or (abs(int(mt.group(1)) - 300) <= 9 and abs(int(rt.group(1)) - 1000) <= 20)),
              "guide 39F example: the two rims give a radius and a thickness (in a view shaped as the picture: 1000 and 300 within 2% / 3%; "
              "this view " + str(size) + ")", t[:1500])

    # Card 39G2: the measuring examples (segments with along, an ellipse from points, an ellipse from a file and a box)
    # copied as is give the sizes they show; run here too, while the Perspective view is a new window's.
    image_ex = {e["what"].split(":")[0]: e for sec in next(t for t in guide["topics"] if t["name"] == "logic")["sections"]
                if sec["name"] == "image" for e in sec.get("examples", [])}
    want_39g2 = {"Lengths on the image with segments=": [r"thickness: [\d.]+ px -> ([\d.]+) along z", r"width: [\d.]+ px -> ([\d.]+) on the plane z=6"],
                 "An ellipse from points": [r"half axes (\d+) x (\d+)"],
                 "An ellipse from an image file and a box": [r"half axes (\d+) x (\d+)"]}
    want_vals = {"Lengths on the image with segments=": [6, 60], "An ellipse from points": [1000, 1000], "An ellipse from an image file and a box": [1000, 1000]}
    for key, pats in want_39g2.items():
        e = image_ex.get(key)
        check(e is not None, "guide logic/image: the 39G2 example '%s'" % key)
        if not e:
            continue
        clear()
        for c in e["calls"][:-1]:
            mcall(c["tool"], c["arguments"])
        t, err, _ = mcall(e["calls"][-1]["tool"], e["calls"][-1]["arguments"])
        got = [float(v) for p in pats for v in (re.search(p, t).groups() if re.search(p, t) else ())]
        cam, _, _ = mcall("get_camera", {"view": "Perspective"})
        size = json.loads(cam).get("size", [0, 1]) if cam.startswith("{") else [0, 1]
        same_shape = abs(size[0] / size[1] - 988 / 714) < 0.01 or "path" in e["calls"][-1]["arguments"]
        ok = not err and len(got) == len(want_vals[key]) and (not same_shape or all(abs(g - w) <= 0.05 * w for g, w in zip(got, want_vals[key])))
        check(ok, "guide 39G2 example '%s': %s (want %s within 5%% in a view shaped as the picture; this view %s)" % (key, got, want_vals[key], size), t[:1500])

    examples = []
    for topic in guide["topics"]:
        for e in topic.get("examples", []):
            if e.get("needs") == "MCP" or topic["name"] == "logic":
                examples.append((topic["name"], e))
        for sec in topic.get("sections", []):
            for e in sec.get("examples", []):
                examples.append(("%s/%s" % (topic["name"], sec["name"]), e))
    ran = 0
    for where, e in examples:
        why = run_example(e)
        ran += 1
        check(not why, "guide %s: %s" % (where, e["what"]), why)
    check(ran >= 7, "%d guide examples ran" % ran)
    # ---- plan with steps by level
    clear()
    steps = [
        {"level": "structure", "kind": "post with a ball", "symmetry": "y",  # card 39X: a run by levels needs one
         "strategy": {"approach": "solid cutting", "why": "plain blocks", "steps": ["box the post", "a ball against it", "cut the hole"]},
         "parts": [{"name": "post", "seen": True}, {"name": "ball", "seen": True}]},
        {"level": "relations", "what": "a post about three times as tall as wide, a ball against its side",
         "ratios": {"whole.w/whole.h": 0.667}, "unsure": ["ball touching or apart?"]},
        {"level": "masses", "name": "post", "what": "a box", "params": {STAR + "height": 300},
         "calls": [{"tool": "run_command", "command": "Box -50,-50,0 50,50,0 300"}]},
        {"level": "masses", "name": "ball", "what": "a sphere touching the post", "depends": ["post"],
         "calls": [{"tool": "run_command", "command": "Sphere 100,0,200 50"}]},
        {"level": "details", "name": "post", "what": "a hole through the post", "inputs": ["post"],
         "calls": [{"tool": "run_command", "command": "Box -10,-60,90 10,60,0 20"},  # a square hole right through, along Y
                   {"tool": "select", "ids": ["$post"]},
                   {"tool": "run_command", "command": "BooleanDifference"},
                   {"tool": "select", "ids": ["$3"]},
                   {"tool": "send_input", "key": "Enter"}]},
    ]
    t, err = call("plan", steps=steps)  # dry_run
    check(not err and "Layered plan: 4 steps (relations 1, masses 2, details 1)" in t and "| 2 | a box | post |" in t
          and STAR + "height=300" in t and "ball touching or apart?" in t and "compare={\"whole.w/whole.h\":0.667}" in t,
          "plan dry_run with steps: the layered table first", t[:1500])
    check("step 2 'post': product #" in t and "named 'post'" in t, "dry run: the product named after its step", t)
    check(not scene(), "dry run: the model is as it was")
    t, err = call("plan", mode="run", steps=steps, until_level="masses")
    rows = scene()
    names = sorted(o.get("name", "") for o in rows.values())
    check(not err and names == ["ball", "post"] and "Stopped after masses as asked" in t and "from_level=details" in t
          and "call 3: not run (step 4, level details" in t, "run until_level=masses: the post and the ball, named; details not run", t[:2500])
    post_id = [i for i, o in rows.items() if o.get("name") == "post"][0]
    t, err = call("view_proportions", view="Front", compare={"whole.w/whole.h": 0.667, "ball.h/post.h": 0.3333, "gap(ball,post)/whole.h": 0})
    n = numbers(t)
    cmp_ = n.get("compare", {})
    check(not err and cmp_.get("ball.h/post.h", {}).get("ok") and cmp_.get("gap(ball,post)/whole.h", {}).get("ok")
          and abs(cmp_.get("whole.w/whole.h", {}).get("got", 0) - 0.667) < 0.01, "the masses checked in Front: post, ball and their contact", t)
    t, err = call("plan", mode="run", steps=steps, from_level="details")
    rows = scene()
    check(not err and len(rows) == 2 and "call 1: not run" in t and "call 2: not run" in t and '"ids":[%d]' % post_id in t.replace(" ", ""),
          "from_level=details: the earlier levels not run, \"$post\" found by name", t[:2500])
    post = [o for o in rows.values() if o.get("name") == "post"]
    check(len(post) == 1, "the post with its hole keeps its name", json.dumps(rows))
    # Old plans are as before.
    t, err = call("plan", calls=[{"tool": "run_command", "command": "Box 0,0,0 1,1,0 1"}])
    check(not err and "Layered plan" not in t and "dry run: all 1 calls" in t, "plan with calls only: as before")
    t, err = call("plan", steps=[{"level": "relations", "what": "only words"}])
    check(not err and "No step has calls" in t, "steps without calls: the table is the answer")
    t, err = call("plan", steps=[{"level": "walls"}])
    check(err and "none of relations" in t, "a level that is none of the four: refused")

    # ---- view_proportions after a screenshot from a set view, against numbers worked out by hand
    clear()
    call("run_command", command="Box 0,0,0 100,100,0 200")
    call("run_command", command="Box 150,0,0 250,100,0 100")
    ids = sorted(scene())
    call("name_object", id=ids[0], name="tall")
    call("name_object", id=ids[1], name="low")
    t, err = call("set_camera", view="Front")
    t, err, imgs = mcall("screenshot", {"view": "Front"})
    check(not err and imgs, "a screenshot of the Front view")
    t, err = call("view_proportions", view="Front", compare={"whole.w/whole.h": 1.25, "low.h/tall.h": 0.5, "gap(tall,low)/whole.h": 0.25,
                                                              "tall.w/tall.h": 0.5, "low.left/whole.w": 0.6})
    n = numbers(t)
    parts = {p["label"]: p for p in n.get("parts", [])}
    whole = n.get("whole", {})
    check(not err and abs(whole.get("aspect", 0) - 1.25) < 0.01 and abs(parts["tall"]["h"] - 1) < 0.01 and abs(parts["low"]["h"] - 0.5) < 0.01
          and abs(parts["low"]["x"][0] - 0.6) < 0.01, "view_proportions: the whole 250 x 200, tall 100 x 200, low 100 x 100 at 0.6", t)
    check(all(v.get("ok") for v in n.get("compare", {}).values()) and "compare: 5 of 5 within tolerance" in t,
          "view_proportions compare: the five ratios worked out by hand", t)
    check(n.get("units_per_pixel", 0) > 0 and abs(n.get("symmetry", 1) - 0.5) < 0.05, "parallel view: units per pixel; not symmetric", t)
    t, err = call("view_proportions", view="Front", names=["low"])
    check(not err and numbers(t).get("parts", [{}])[0].get("label") == "low", "names=[low]: one part")
    t, err = call("view_proportions", view="Front", compare={"whole.w/whole.h": 1.0})
    check(not err and "OFF" in t and "+25.0%" in t, "a ratio 25% off is told as OFF", t)

    # ---- reference_image: the model's own picture as the reference
    shot, err, imgs = mcall("screenshot", {"view": "Front"})
    ref = os.path.join(scratch, "front_ref.png")
    with open(ref, "wb") as f:
        f.write(base64.b64decode(imgs[0]["data"]))
    t, err = call("reference_image", op="place", view="Front", path=ref, width=400, opacity=0.5)
    check(not err and "background image" in t and "on its construction plane" in t and "opacity 0.5" in t, "place on Front's plane at 50%", t)
    t, err, imgs = mcall("reference_image", {"op": "overlay", "view": "Front"})
    check(not err and imgs and "over Front" in t, "overlay: the view's own image over a screenshot", t)
    t, err, imgs = mcall("reference_image", {"op": "overlay", "view": "Front", "path": ref, "side": "side_by_side", "max_width": 800})
    check(not err and imgs and "Left:" in t, "overlay side_by_side", t)
    t, err = call("reference_image", op="place", view="Perspective", path=ref)
    check(not err and "fixed to the screen" in t, "place in Perspective: fixed to the screen, fitted", t)
    t, err = call("reference_image", op="remove", view="Perspective")
    check(not err and "taken off" in t, "remove", t)
    t, err = call("reference_image", op="place", view="Front", path=os.path.join(scratch, "missing.png"))
    check(err and "cannot be read" in t, "a missing file is told", t)
    # The camera from vanishing points (a camera 30 degrees from +x, focal 800 px, a 1600 x 1000 photo).
    import math
    a = math.radians(30)
    vp = [[800 + 800 * math.tan(a), 500], [800 - 800 / math.tan(a), 500]]
    t, err = call("reference_image", op="camera", view="Perspective", vanishing=vp, image_size=[1600, 1000])
    check(not err and "looking 30.0 deg" in t and "Not put on the view" in t, "op=camera without a target: told, not set", t)
    t, err = call("reference_image", op="camera", view="Perspective", vanishing=vp, image_size=[1600, 1000], target=[125, 50, 100], distance=1200)
    cam, _ = call("get_camera", view="Perspective")
    camj = json.loads(cam)
    d = camj.get("direction", [0, 0, 0])
    check(not err and "camera set" in t and abs(d[0] - math.cos(a)) < 0.01 and abs(d[1] - math.sin(a)) < 0.01 and camj.get("twopoint"),
          "op=camera with a target: the Perspective camera looks 30 degrees from +x, two-point", t + "\n" + cam)
    t, err = call("view_proportions", view="Perspective")
    check(not err and "perspective" in t and numbers(t).get("whole", {}).get("shown"), "view_proportions in Perspective", t)
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
