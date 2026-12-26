# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card SCULPT-AI-A (docs/commands/sculpt_ai.md, section 2): the `sculpt` tool, live through `--mcp --headless` (a
Sophicfire of its own with no window, scratch settings and Claude Desktop config, its socket in a scratch folder; the
user's Sophicfire is never touched; each call given at most 120 s).

1. The tool is listed, and describe_tool gives it.
2. dry=true on a mesh sphere: the report as text and as JSON, the depth reached within 5%, the model's revision and
   the object unchanged, no undo step.
3. The same for real: the same numbers, the object changed, one undo step: undo once is the sphere again, redo once
   the stroke.
4. Move by=[0,0,2]: the place moved by exactly that.
5. A point far off with on="Space": the note, nothing changed.

6. Card SCULPT-AI-B: op=mark, a stroke, op=evaluate since the mark: the peak the stroke's own report gave, one place, a
   picture; the model's revision and undo steps as they were; op=marks; no mark: an error that says how to make one.
7. Card SCULPT-AI-C: op=probe. Curvature of the sphere 1 / 10 both ways, convex; a section at z=0 a loop 20 wide; depth
   from the top a grid whose middle is nearest; normals; a curve cannot be read; all of it reads (revision unchanged).

    python3 tests/mcp/test_sculpt_ai_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import select
import shutil
import subprocess
import sys
import tempfile

exe = sys.argv[1]
scratch = tempfile.mkdtemp(prefix="sf-sculpt-ai-")
settings = os.path.join(scratch, "settings")
os.makedirs(settings)
cfg = os.path.join(scratch, "claude_desktop_config.json")
with open(cfg, "w") as f:
    f.write("{}\n")
env = dict(os.environ, DNURBS_SETTINGS_DIR=settings, DNURBS_CLAUDE_DESKTOP_CONFIG=cfg)
env.pop("DNURBS_CONTROL_SOCKET", None)
failed = 0
ids = [100]


def check(cond, what, detail=""):
    global failed
    print(("ok   " if cond else "FAIL ") + what + ("" if cond or not detail else "\n     " + str(detail).replace("\n", "\n     ")[:3000]))
    failed += 0 if cond else 1


log = open(os.path.join(scratch, "log.txt"), "w+")
q = subprocess.Popen([exe, "--mcp", "--headless", "--control-socket", os.path.join(scratch, "h.sock"), "--recovery-dir", os.path.join(scratch, "rec")],
                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, text=True, env=env)


def talk(msg, timeout=120):
    q.stdin.write(json.dumps(msg) + "\n")
    q.stdin.flush()
    if "id" not in msg:
        return None
    ready, _, _ = select.select([q.stdout], [], [], timeout)
    line = q.stdout.readline() if ready else ""
    return json.loads(line) if line else {"error": {"message": "no answer"}}


def call(tool, args=None):
    ids[0] += 1
    r = talk({"jsonrpc": "2.0", "id": ids[0], "method": "tools/call", "params": {"name": tool, "arguments": args or {}}})
    res = r.get("result", {})
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text"), bool(res.get("isError")) or "error" in r


def report_of(text):
    """The JSON the sculpt tool adds after 'report: '."""
    for line in text.splitlines():
        if line.startswith("report: "):
            return json.loads(line[len("report: "):])
    return None


def state():
    return json.loads(call("get_state")[0])


def objects(tool, args=None):
    """The objects get_scene and get_object list, one a line."""
    return [json.loads(line) for line in call(tool, args)[0].splitlines() if line.startswith('{"id"')]


def box_top():
    o = objects("get_object", {"id": sphere})
    return o[0]["box"]["max"][2] if o else None


try:
    r = talk({"jsonrpc": "2.0", "id": 1, "method": "initialize",
              "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test-sculpt-ai", "version": "1"}}})
    check(r.get("result", {}).get("serverInfo", {}).get("name") == "sophicfire", "initialize", r)
    talk({"jsonrpc": "2.0", "method": "notifications/initialized"})
    tools = {t["name"]: t for t in talk({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})["result"]["tools"]}
    check("sculpt" in tools and "points" in tools.get("sculpt", {}).get("inputSchema", {}).get("properties", {}), "1. the sculpt tool is listed")
    t, err = call("describe_tool", {"name": "sculpt"})
    check(not err and "points" in t and "dry" in t, "1. describe_tool sculpt", t)

    t, err = call("run_command", {"command": "MeshSphere VerticalFaces=40 AroundFaces=80 0,0,0 10"})
    check(not err, "a mesh sphere", t)
    sphere = objects("get_scene")[0]["id"]
    rev0, top0 = state().get("revision"), box_top()

    stroke = {"id": sphere, "brush": "Clay", "radius": 3, "depth": 0.5, "points": [[0, -3, 10], [0, 3, 10]]}
    t, err = call("sculpt", dict(stroke, dry=True))
    dry = report_of(t)
    check(not err and "dry run: nothing was changed" in t and dry is not None, "2. dry=true answers with the report", t)
    if dry:
        d = dry
        mid = d.get("normal", {}).get("middle")
        check(mid is not None and abs(mid - 0.5) <= 0.025, "2. the depth reached within 5%% (middle %s, strength %s, %s tries)" % (mid, d.get("strength"), d.get("tries")), d)
        vol = d.get("volume", {})
        check(vol.get("change", 0) > 0, "2. the volume given, and it grew (%s)" % vol.get("change"), vol)
    check(state().get("revision") == rev0 and box_top() == top0, "2. nothing changed: revision %s, top %s" % (rev0, top0))

    t, err = call("sculpt", stroke)
    real = report_of(t)
    check(not err and real is not None and "dry run" not in t, "3. the stroke for real", t)
    if real and dry:
        strip = lambda x: json.dumps({k: v for k, v in x.items() if k != "dry"}, sort_keys=True)
        check(strip(real) == strip(dry), "3. the same report as the dry run", strip(real) + "\n" + strip(dry))
    top1 = box_top()
    check(top1 is not None and top0 is not None and 0.3 < top1 - top0 < 0.7, "3. the object changed: its top %s -> %s" % (top0, top1))
    call("undo")
    check(box_top() == top0, "3. undo once: the sphere again")
    call("undo")
    check(state().get("objects") == 0, "3. the step before it was the sphere's making (one step for the stroke)")
    call("redo")
    call("redo")
    check(box_top() == top1, "3. redo: the stroke again")

    t, err = call("sculpt", {"id": sphere, "brush": "Move", "radius": 4, "by": [0, 0, 2], "points": [[10, 0, 0]], "dry": True})
    mv = report_of(t)
    if mv:
        d = mv
        moved = d.get("by", {}).get("moved")
        check(moved is not None and max(abs(moved[0]), abs(moved[1]), abs(moved[2] - 2)) < 1e-9, "4. Move by=[0,0,2]: the place moved %s" % moved, d)
    else:
        check(False, "4. Move by=[0,0,2]", t)

    rev = state().get("revision")
    t, err = call("sculpt", {"id": sphere, "brush": "Clay", "radius": 1, "depth": 0.3, "on": "Space", "points": [[0, 0, 25]]})
    check("Nothing within the radius at point 1" in t and state().get("revision") == rev, "5. a point far off: the note, nothing changed", t)
    t, err = call("sculpt", {"id": sphere, "brush": "Clay", "radius": 3, "depth": 0.5, "strength": 20, "points": [[0, 0, 10]]})
    check(err and "Nothing was changed" in t, "a refusal is an error and says nothing was changed", t)

    # ---- 6. card SCULPT-AI-B
    def call_all(tool, args):
        ids[0] += 1
        r = talk({"jsonrpc": "2.0", "id": ids[0], "method": "tools/call", "params": {"name": tool, "arguments": args}})
        res = r.get("result", {})
        content = res.get("content", [])
        return "\n".join(c.get("text", "") for c in content if c.get("type") == "text"), [c for c in content if c.get("type") == "image"], bool(res.get("isError"))

    t, err = call("run_command", {"command": "MeshSphere VerticalFaces=40 AroundFaces=80 40,0,0 10"})
    ball = [o["id"] for o in objects("get_scene") if o["id"] != sphere][0]
    t, err = call("sculpt", {"op": "evaluate", "id": ball})
    check(err and "has no mark" in t and "SculptMark" in t, "6. evaluate with no mark: an error that says how to make one", t)
    rev = state().get("revision")
    t, err = call("sculpt", {"op": "mark", "id": ball, "name": "block in"})
    check(not err and 'marked as "block_in"' in t and state().get("revision") == rev, "6. op=mark (a space in the name is an underscore), the model unchanged", t)
    t, err = call("sculpt", {"id": ball, "brush": "Clay", "radius": 3, "depth": 0.5, "points": [[40, 0, 10], [41, 0, 9.9]]})
    stroke = report_of(t)
    rev = state().get("revision")
    t, images, err = call_all("sculpt", {"op": "evaluate", "id": ball, "since": "block_in"})
    ev = report_of(t)
    check(not err and ev is not None and ev.get("same_points") is True, "6. op=evaluate answers with a report", t)
    if ev and stroke:
        peak = stroke.get("normal", {}).get("max_out") or stroke.get("depth_reached")
        check(peak and abs(ev["normal"]["max_out"] - peak) < 0.02 * peak, "6. the peak is the stroke's own: %s against %s" % (ev["normal"]["max_out"], peak), [ev, stroke])
        check(ev["places_in_all"] == 1 and ev["places"][0]["direction"] == "out" and abs(ev["places"][0]["centre"][2] - 10) < 1, "6. one place, out, at the top", ev["places"])
        check(ev["volume"]["added"] > 0 and ev["volume"]["taken"] == 0 and abs(ev["volume"].get("change", 0) - ev["volume"]["added"]) < 0.2 * ev["volume"]["added"],
              "6. volume added %s, measured change %s" % (ev["volume"]["added"], ev["volume"].get("change")), ev["volume"])
        check(ev["outlines"]["front"]["after"]["height"] > ev["outlines"]["front"]["before"]["height"], "6. the front outline is higher", ev["outlines"])
    check(len(images) == 1 and images[0].get("mimeType") == "image/png" and len(images[0].get("data", "")) > 1000, "6. a picture comes with it")
    check(state().get("revision") == rev, "6. evaluate changes nothing")
    t, images, err = call_all("sculpt", {"op": "evaluate", "id": ball, "picture": False})
    check(not err and not images and 'since mark "block_in"' in t, "6. picture=false: no picture; the newest mark by default", t)
    t, err = call("sculpt", {"op": "marks"})
    check(not err and "block_in: object %d, changed since" % ball in t, "6. op=marks", t)
    t, err = call("sculpt", {"op": "evaluate", "id": ball, "against": sphere})
    check(not err and "since object %d" % sphere in t, "6. against another object", t)

    # ---- 7. card SCULPT-AI-C
    t, err = call("run_command", {"command": "MeshSphere VerticalFaces=40 AroundFaces=80 80,0,0 10"})
    round_ = max(o["id"] for o in objects("get_scene"))
    rev = state().get("revision")

    def probe(args):
        text, e = call("sculpt", dict(args, op="probe"))
        try:
            head = json.loads(text.split("\ngrid:\n")[0].split("\nrevision:")[0])
        except ValueError:
            head = {}
        grid = [json.loads(line) for line in text.split("\ngrid:\n")[1].splitlines() if line.startswith("[")] if "\ngrid:\n" in text else None
        return head, grid, text, e

    h, g, t, err = probe({"id": round_, "at": [[90, 0, 0], [80, 7.07, 7.07]]})
    ks = [(p.get("k1"), p.get("k2"), p.get("shape")) for p in h.get("places", [])]
    check(not err and len(ks) == 2 and all(abs(k1 - 0.1) < 0.008 and abs(k2 - 0.1) < 0.008 and sh == "convex" for k1, k2, sh in ks), "7. curvature of a ball of 10: %s" % ks, t)
    h, g, t, err = probe({"id": round_, "centre": [80, 0, 10], "radius": 4})
    reg = h.get("region", {})
    check(not err and reg.get("parts", {}).get("convex", 0) > 0.95 and abs(reg.get("mean_curvature", {}).get("median", 0) - 0.1) < 0.008, "7. a region: all convex, 0.1", t)
    h, g, t, err = probe({"id": round_, "z": [0, 6], "outline": 8})
    loops = [c["loops"] for c in h.get("cuts", [])]
    check(not err and len(loops) == 2 and len(loops[0]) == 1 and abs(loops[0][0]["width"] - 20) < 0.1 and abs(loops[1][0]["width"] - 16) < 0.1 and len(loops[0][0].get("outline", [])) == 8,
          "7. sections at z=0 and z=6: 20 and 16 wide, 8 points of each", t)
    h, g, t, err = probe({"id": round_, "what": "depth", "from": "Top", "resolution": 10})
    check(not err and g and len(g) == 10 and len(g[0]) == 10 and h.get("cell") == 2 and g[0][0] is None and g[4][4] is not None and g[4][4] < 0.3 and g[4][1] > g[4][3] > g[4][4],
          "7. depth from the top: 10 x 10, the corners empty, the middle nearest", t)
    if g and h.get("corner"):
        c, cell = h["corner"], h["cell"]
        x = c[0] + 4.5 * cell * h["right"][0]
        zz = c[2] + g[4][4] * h["away"][2]
        check(abs(x - 79) < 1e-6 and abs(zz - (100 - 1 - 1) ** 0.5) < 0.15, "7. a cell is a model point: x %s, z %s" % (x, zz), h)
    t, images, err = call_all("sculpt", {"op": "probe", "id": round_, "what": "depth", "from": "Front", "resolution": 12})
    check(not err and len(images) == 1 and images[0].get("mimeType") == "image/png" and '"png"' not in t, "7. the depth grid comes as a picture too", t[:300])
    t, images, err = call_all("sculpt", {"op": "probe", "id": round_, "what": "depth", "from": "Front", "resolution": 12, "picture": False})
    check(not err and not images, "7. picture=false: the grid only")
    h, g, t, err = probe({"id": round_, "what": "normals", "from": [0, 0, -1], "resolution": 10})
    check(not err and g and g[4][4][2] > 0.95 and g[4][1][0] < -0.5 and g[1][4][1] > 0.5, "7. normals: the middle faces the viewer, the left turns left, the top up", t)
    h, g, t, err = probe({"id": round_, "at": [[90, 0, 0]], "z": [0]})
    check(not err and "not_used" in h and "z" in h["not_used"], "7. what belongs to another reading is said", t)
    t, err = call("run_command", {"command": "Line 0,0,50 1,0,50"})
    line = max(o["id"] for o in objects("get_scene"))
    rev = state().get("revision")
    h, g, t, err = probe({"id": line, "at": [[0, 0, 50]]})
    check(err and "cannot be read" in t, "7. a curve cannot be read", t)
    h, g, t, err = probe({"id": round_, "what": "section"})
    check(err and "say where to cut" in t, "7. a section with no plane says what to give", t)
    check(state().get("revision") == rev, "7. probes change nothing")
finally:
    q.stdin.close()
    try:
        q.wait(60)
    except subprocess.TimeoutExpired:
        q.kill()
    shutil.rmtree(scratch, ignore_errors=True)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
