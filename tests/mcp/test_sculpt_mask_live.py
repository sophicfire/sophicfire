# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card SCULPT-AI-G (docs/commands/sculpt_ai.md, section 9), live, in a headless test instance of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):

- sculpt op=mask with no rule reads what is masked (nothing yet); rule=normal toward +Z within 30 degrees on a ball
  masks the exact share of the area to within 2%, and the answer carries it as JSON after "report:";
- the four modes, each once (Replace, Add, Subtract, Intersect), against the shares they must give;
- grow then shrink by the same distance gives the same share again; feather, sharpen, invert, clear, cavity;
- range by axis, point, curve and plane; box, sphere, curvature, group;
- a stroke leaves the masked half alone (the stroke's own report and the points);
- extract makes a closed mesh of the masked part; a SubD takes the rules too;
- what is refused says why and changes nothing; undo takes one step back;
- the guides: describe_command, get_guide topic=sculpt, describe_tool sculpt.

    python3 tests/mcp/test_sculpt_mask_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import math
import os
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnsculptmask-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dnsm-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2000].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def report_of(text):
    for line in text.splitlines():
        if line.startswith("report: "):
            return json.loads(line[len("report: "):])
    return None


def cap(degrees):
    """The share (percent) of a ball's area within this polar angle of a pole."""
    return 100 * (1 - math.cos(math.radians(degrees))) / 2


def near(got, want, relative):
    return got is not None and abs(got - want) <= relative * abs(want)


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
mcp = None
try:
    mcp = evallib.Mcp(app, sock, scratch)
    call = mcp.call

    def run(line):
        return call("run_command", {"command": line})

    def mask(**args):
        """sculpt op=mask: (the report's masked percent, the report, the text, the error flag)."""
        args["op"] = "mask"
        t, err = call("sculpt", args)
        r = report_of(t)
        if r is None:
            try:
                r = json.loads(t)
            except ValueError:
                r = {}
        return r.get("masked_percent"), r, t, err

    def ids():
        return [json.loads(line)["id"] for line in call("get_scene", {})[0].splitlines() if line.startswith('{"id"')]

    t, err = run("MeshSphere VerticalFaces=40 AroundFaces=80 0,0,0 10")
    check(not err, "a ball of 3200 faces, radius 10", t[:300])
    run("SelNone")

    # Reading, before anything is masked.
    pct, r, t, err = mask(id=1)
    check(not err and pct == 0 and r.get("masked_points") == 0 and r.get("points", 0) > 3000 and near(r.get("area"), 4 * math.pi * 100, 0.01) and "masked_box" not in r,
          "op=mask with no rule reads: nothing masked, %s points, area %s" % (r.get("points"), r.get("area")), t[:400])
    pct, r, t, err = mask(id=1, read=True, rule="normal", direction=[0, 0, 1])
    check(not err and pct == 0 and "ran:" not in t, "read=true only reads, whatever else is given", t[:300])

    # The card's acceptance: +Z within 30 degrees, the area against the exact value.
    pct, r, t, err = mask(id=1, rule="normal", direction=[0, 0, 1], angle=30)
    box = r.get("masked_box", {})
    check(not err and near(pct, cap(30), 0.02), "rule=normal +Z within 30 degrees: %s%% of the area (exact %.4f%%)" % (pct, cap(30)), t[:600])
    check("ran: MaskByNormal Direction=0,0,1 Angle=30 Id=1" in t and "points masked" in t and "% of the area" in t,
          "the answer names the command it ran and says the same in words", t[:600])
    check(box.get("min", [0, 0, 0])[2] > 8 and abs(box.get("max", [0, 0, 0])[2] - 10) < 0.01 and near(box.get("size", [0])[0], 10, 0.1) and r.get("masked_points", 0) > 0,
          "the report gives the masked part's box (%s) and points (%s)" % (box.get("size"), r.get("masked_points")), r)
    pct2, r2, t2, err = mask(id=1)
    check(r2 == r, "op=mask read gives the same report afterwards", (r, r2))
    pct, r, t, err = mask(id=1, rule="normal", direction="-X", angle=60)
    check(not err and near(pct, cap(60), 0.02) and r.get("masked_box", {}).get("max", [9])[0] < -4, "direction by its word (-X), 60 degrees: %s%% (exact %.4f%%)" % (pct, cap(60)), t[:400])

    # The four modes, each once.
    upper = dict(id=1, rule="range", axis="Z", range=[0, None])
    front = dict(id=1, rule="range", axis="X", range=[0, None])
    pct, r, t, err = mask(**upper)
    check(not err and near(pct, 50, 0.01) and "MaskByRange Axis=Z From=0 Id=1" in t, "Replace (the default): the upper half, %s%%" % pct, t[:400])
    pct, r, t, err = mask(mode="Add", **front)
    check(not err and near(pct, 75, 0.01) and "Mode=Add" in t and "(before: 50" in t, "Add: the upper half and the half with x over 0, %s%%" % pct, t[:400])
    mask(**upper)
    pct, r, t, err = mask(mode="Subtract", **front)
    check(not err and near(pct, 25, 0.02) and r["masked_box"]["max"][0] < 1 and r["masked_box"]["min"][2] > -1, "Subtract: the upper half without x over 0, %s%%" % pct, t[:400])
    mask(**upper)
    pct, r, t, err = mask(mode="Intersect", **front)
    check(not err and near(pct, 25, 0.02) and r["masked_box"]["min"][0] > -1 and r["masked_box"]["min"][2] > -1, "Intersect: upper and x over 0, %s%%" % pct, t[:400])
    mask(**upper)
    pct, r, t, err = mask(mode="Replace", **front)
    check(not err and near(pct, 50, 0.01) and r["masked_box"]["min"][2] < -9.9, "Replace: only the half with x over 0, %s%%" % pct, t[:400])

    # Grow then shrink; feather and sharpen; invert; clear.
    polar = math.degrees(2 * math.asin(0.25))
    pct0, r0, t, err = mask(id=1, rule="sphere", centre=[0, 0, 10], radius=5)
    check(not err and near(pct0, cap(polar), 0.02), "rule=sphere: within 5 of the pole, %s%% (exact %.4f%%)" % (pct0, cap(polar)), t[:400])
    pct, r, t, err = mask(id=1, rule="grow", distance=2)
    grown = cap(polar + math.degrees(2.0 / 10))
    check(not err and near(pct, grown, 0.02), "grow by 2: %s%% (exact %.4f%%)" % (pct, grown), t[:400])
    pct, r, t, err = mask(id=1, rule="shrink", distance=2)
    check(not err and near(pct, pct0, 0.005) and r.get("masked_points") == r0.get("masked_points"),
          "shrink by 2: back to %s%% (was %s%%), the same %s points held" % (pct, pct0, r.get("masked_points")), t[:400])
    mask(**upper)
    pct, r, t, err = mask(id=1, rule="feather", width=4)
    soft = r.get("partly_masked_points", 0)
    check(not err and near(pct, 50, 0.01) and soft >= 400, "feather over 4: the same share (%s%%), %s points partly held" % (pct, soft), t[:400])
    pct, r, t, err = mask(id=1, rule="sharpen")
    check(not err and near(pct, 50, 0.01) and r.get("partly_masked_points", 0) < soft / 3, "sharpen: a line again (%s points partly)" % r.get("partly_masked_points"), t[:400])
    pct, r, t, err = mask(id=1, rule="range", axis="Z", range=[5, None])
    pct, r, t, err = mask(id=1, rule="invert")
    check(not err and near(pct, 75, 0.01) and "ran: MaskInvert Id=1" in t, "invert: %s%%" % pct, t[:400])
    t, err = call("undo", {})
    pct, r, t2, err = mask(id=1)
    check(near(pct, 25, 0.01), "undo takes the inversion back (%s%%)" % pct, (t[:200], t2[:200]))
    pct, r, t, err = mask(id=1, rule="clear")
    check(not err and pct == 0 and "Mask cleared on 1 object." in t, "clear: nothing masked", t[:400])
    pct, r, t, err = mask(id=1, rule="cavity", amount=2)
    check(not err and "ran: MaskByCavity Amount=2 Id=1" in t and "report: " in t, "cavity runs MaskByCavity with the amount", t[:400])

    # Ranges of distances; box; curvature.
    pct, r, t, err = mask(id=1, rule="range", point=[0, 0, 10], range=[None, 5])
    check(not err and near(pct, cap(polar), 0.02), "range from a point: within 5, %s%%" % pct, t[:400])
    pct, r, t, err = mask(id=1, rule="range", plane=[0, 0, 5, 0, 0, 1], range=[0, None])
    check(not err and near(pct, 25, 0.01), "range from a plane: above z 5, %s%%" % pct, t[:400])
    t, err = run("Line 0,0,-20 0,0,20")
    curve = [i for i in ids() if i != 1][-1]
    run("SelNone")
    pct, r, t, err = mask(id=1, rule="range", curve=curve, range=[None, 5])
    check(not err and near(pct, 2 * cap(30), 0.02), "range from a curve (the Z axis): within 5 of it, %s%% (exact %.4f%%)" % (pct, 2 * cap(30)), t[:400])
    pct, r, t, err = mask(id=1, rule="box", box=[[0, 0, 0], [20, 20, 20]])
    check(not err and near(pct, 12.5, 0.02), "box: the octant, %s%%" % pct, t[:400])
    pct, r, t, err = mask(id=1, rule="curvature", kind="Convex", radius=12)
    check(not err and near(pct, 100, 0.01), "curvature Convex radius 12 on a ball of radius 10: all of it (%s%%)" % pct, t[:400])
    pct, r, t, err = mask(id=1, rule="curvature", kind="Convex", radius=8)
    check(not err and pct is not None and pct < 1 and "nothing is masked" in t, "curvature Convex radius 8: nothing, and it says so", t[:400])
    pct, r, t, err = mask(id=1, rule="group", group=1)
    check("has no face groups" in t and "Nothing was changed" in t, "group on a mesh with no groups: refused with why", t[:400])

    # A stroke leaves the masked half alone.
    mask(**front)
    t, err = call("sculpt", {"op": "mark", "id": 1, "name": "before"})
    t, err = call("sculpt", {"id": 1, "brush": "Inflate", "radius": 6, "depth": 1, "points": [[0, 0, 10]]})
    check(not err and "mask" in t.lower(), "a stroke across the mask's border says masked points were under the brush", t[:900])
    t, err = call("sculpt", {"op": "evaluate", "id": 1, "since": "before", "picture": False})
    ev = report_of(t) or {}
    places = ev.get("places", [])
    check(not err and places and all(p.get("centre", [1])[0] < 0.5 for p in places), "what changed lies on the free side (x under 0): %s" % [p.get("centre") for p in places][:3], t[:900])

    # Extract: the masked part as an object of its own.
    mask(id=1, rule="normal", direction=[1, 0, 0], angle=40)
    before = ids()
    pct, r, t, err = mask(id=1, rule="extract", thickness=0.5)
    new = [i for i in ids() if i not in before]
    check(not err and len(new) == 1 and "closed, volume" in t and "made from the masked part of object 1" in t, "extract makes one closed mesh (object %s)" % new, t[:500])
    if new:
        t, err = call("get_object", {"id": new[0]})
        check(not err and '"closed":true' in t.replace(" ", ""), "get_object: the new mesh is closed", t[:500])

    # A SubD takes the rules too; several objects at once.
    t, err = run("SubDSphere 40,0,0 10")
    sub = [i for i in ids() if i not in before and i not in new][-1]
    run("SelNone")
    pct, r, t, err = mask(id=[1, sub], rule="range", axis="Z", range=[0, None])
    objs = r.get("objects", [])
    check(not err and len(objs) == 2 and all(o.get("masked_points", 0) > 0 for o in objs) and near(objs[0].get("masked_percent"), 50, 0.02),
          "a mesh and a SubD in one call: %s" % [(o.get("id"), o.get("masked_percent")) for o in objs], t[:600])

    # Refusals: say why, change nothing.
    before_pct = mask(id=1)[0]
    for args, part in (
        (dict(id=1, rule="normal"), "direction=[dx, dy, dz]"),
        (dict(id=1, rule="range", range=[0, 5]), "one of axis="),
        (dict(id=1, rule="range", axis="Z"), "range=[from, to]"),
        (dict(id=1, rule="grow"), "distance="),
        (dict(id=1, rule="sideways"), "rule is curvature, normal, range"),
        (dict(id=1, rule="grow", distance=1, mode="Add"), "mode goes with a rule that makes a part"),
        (dict(id=1, rule="normal", direction=[0, 0, 1], mode="Xor"), "Mode is Replace, Add, Subtract or Intersect"),
        (dict(id=1, rule="range", axis="Z", range=[5, 1]), "From is more than To"),
        (dict(id=99, rule="invert"), "no object with id 99"),
        (dict(id=curve, rule="normal", direction=[0, 0, 1]), "is not a mesh, SubD, surface or polysurface"),
    ):
        pct, r, t, err = mask(**args)
        check(part in t and mask(id=1)[0] == before_pct, "refused with why: %s" % part, t[:500])
    t, err = call("get_state", {})
    check("running: (none)" in t or '"running": null' in t or "Command" in t, "no command left waiting", t[:300])

    # The guides.
    t, err = call("describe_command", {"name": "MaskByNormal"})
    check(not err and "Direction" in t and "Mode" in t and "Intersect" in t and "6.7" in t, "describe_command MaskByNormal", t[:900])
    t, err = call("describe_command", {"name": "MaskByRange"})
    check(not err and "Curve" in t and "Plane" in t and "From" in t, "describe_command MaskByRange", t[:900])
    t, err = call("describe_command", {"name": "MaskExtract"})
    check(not err and "Thickness" in t and "walls" in t, "describe_command MaskExtract", t[:900])
    t, err = call("get_guide", {"topic": "sculpt"})
    check(not err and "Masks by rule" in t and "rule=curvature kind=Concave" in t and "feather width=" in t, "get_guide topic=sculpt has the step on masks by rule", t[:300])
    t, err = call("describe_tool", {"name": "sculpt"})
    check(not err and "op=mask" in t and "rule=normal" in t and "percent of the area" in t, "describe_tool sculpt names op=mask and its rules", t[-1200:])
    t, err = call("find_commands", {"query": "mask by curvature"})
    check(not err and "MaskByCurvature" in t, "find_commands finds MaskByCurvature", t[:400])
finally:
    if mcp:
        mcp.close()
    inst.quit()
    inst.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
