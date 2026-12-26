# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Roadmap item 10 (three.js forms with no exact NURBS rebuilt the way they are generated), live through MCP, in a
headless test instance of its own (own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire
is never touched):

- every example of get_guide topic=threejs runs through run_code as written and leaves what its `makes` says;
- a torus knot under the default as: a closed surface, rebuilt, within the model's tolerance of three.js's vertices;
- a ParametricGeometry with a crease: the default keeps the mesh and says how far off the rebuild is;
- dn.rebuildMesh on a mesh already in the model: a closed polysurface, the deviation given, the mesh replaced, one
  undo step for the run;
- the texts an AI reads say so: describe_script_api name=three and name=rebuildMesh, the run_code tool's description.

    python3 tests/mcp/test_three_rebuild_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import os
import sys
import tempfile
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnthree10-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dnsq-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2000].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def returned(text):
    for line in text.splitlines():
        if line.startswith("returned: "):
            return json.loads(line[len("returned: "):])
    return None


def word(o):
    """An object as a guide's `makes` names it."""
    kind = o.get("kind", "")
    if kind == "Mesh":
        return "mesh"
    if kind == "Brep":
        one = o.get("faces", 2) == 1
        return ("closed " if o.get("closed") else "") + ("surface" if one else "polysurface")
    return kind.lower()


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
mcp = None
try:
    mcp = evallib.Mcp(app, sock, scratch)
    call = mcp.call

    def objects():
        rows = [json.loads(line) for line in call("get_scene", {})[0].splitlines() if line.startswith('{"id"')]
        out = []
        for o in rows:  # get_object: closed, faces
            more = [json.loads(line) for line in call("get_object", {"id": o["id"]})[0].splitlines() if line.startswith('{"id"')]
            out.append(more[0] if more else o)
        return out

    def clear():
        for o in objects():
            call("select", {"ids": [o["id"]]})
            call("run_command", {"command": "Delete"})

    guide = json.load(open(os.path.join(REPO, "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    topic = [x for x in guide["topics"] if x["name"] == "threejs"][0]
    for ex in topic["examples"]:
        clear()
        t0 = time.time()
        for c in ex["calls"]:
            t, err = call(c["tool"], c["arguments"])
            check(not err and "error:" not in t.splitlines()[0], "runs: " + ex["what"][:90], t[:900])
        made = objects()
        counts = {}
        for o in made:
            counts[word(o)] = counts.get(word(o), 0) + 1
        got = ", ".join("%d %s%s" % (n, k, "" if n == 1 else ("es" if k.endswith("mesh") else "s")) for k, n in sorted(counts.items()))
        want = ", ".join(sorted(x.strip() for x in ex["makes"].replace(" and ", ", ").split(",")))
        got = ", ".join(sorted(x.strip() for x in got.split(",")))
        check(got == want, "  makes '%s' (%.1f s)" % (ex["makes"], time.time() - t0), "got: %s | %s" % (got, json.dumps(made)[:600]))

    # A torus knot, the default as.
    clear()
    t, err = call("run_code", {"about": "knot", "code": "const g = new THREE.TorusKnotGeometry(40, 12, 160, 20, 2, 3);\nconst r = dn.addThree(new THREE.Mesh(g));\nreturn { part: r.parts[0], meshed: r.meshed, tol: dn.tolerance() };"})
    r = returned(t) or {}
    part = r.get("part", {})
    print("  knot:", json.dumps(part)[:500])
    check(not err and part.get("as") == "nurbs" and part.get("rebuilt") is True and part.get("exact") is False and r.get("meshed") == [],
          "a torus knot under the default as is NURBS, rebuilt, nothing left a mesh", t[:800])
    check(0 <= part.get("deviation", -1) <= r.get("tol", 0), "its deviation (%s) is within the model's tolerance (%s)" % (part.get("deviation"), r.get("tol")))
    scene = objects()
    check(len(scene) == 1 and word(scene[0]) == "closed surface", "the model has one closed surface", scene)

    # A parametric surface with a crease: the default keeps the mesh and says why.
    clear()
    t, err = call("run_code", {"about": "klein", "code": "const { ParametricGeometry } = dn.three.addon('geometries/ParametricGeometry');\nconst { klein } = dn.three.addon('geometries/ParametricFunctions');\nconst a = dn.addThree(new THREE.Mesh(new ParametricGeometry(klein, 60, 30)));\nconst b = dn.addThree(new THREE.Mesh(new ParametricGeometry(klein, 60, 30)), { as: 'nurbs' });\nreturn { a: a.parts[0].as, meshed: a.meshed, b: b.parts[0] };"})
    r = returned(t) or {}
    print("  klein:", json.dumps(r)[:700])
    check(not err and r.get("a") == "mesh" and len(r.get("meshed", [])) == 1 and "farther from the three.js form than the model's tolerance" in r["meshed"][0]
          and "as: 'nurbs'" in r["meshed"][0], "three.js's klein under the default as stays a mesh and says how far off the rebuild is", t[:900])
    check(r.get("b", {}).get("as") == "nurbs" and r.get("b", {}).get("deviation", 0) > 0.001, "as: 'nurbs' makes it and gives the deviation", r.get("b"))

    # A mesh already in the model.
    clear()
    t, err = call("run_code", {"about": "a mesh", "code": "const g = new THREE.SphereGeometry(20, 48, 32), p = g.getAttribute('position');\nfor (let i = 0; i < p.count; i++) p.setX(i, p.getX(i) * (1 + 0.3 * Math.sin(p.getY(i) / 6)));\nreturn dn.addThree(new THREE.Mesh(g), { as: 'nurbs', name: 'Blob' }).meshed;"})
    r = returned(t)
    scene = objects()
    check(not err and len(scene) == 1 and word(scene[0]) == "mesh" and r and "vertices were changed" in r[0],
          "vertices moved with setX (no needsUpdate) are seen: as: 'nurbs' keeps the mesh and says why", t[:700])
    mesh = scene[0]["id"]
    t0 = time.time()
    t, err = call("run_code", {"about": "rebuild the mesh", "code": "return dn.rebuildMesh(%d, { quads: 300 });" % mesh})
    took = time.time() - t0
    r = returned(t) or {}
    print("  rebuildMesh (%.1f s):" % took, json.dumps(r)[:500])
    scene = objects()
    check(not err and len(scene) == 1 and word(scene[0]) == "closed polysurface" and r.get("removed") == [mesh],
          "dn.rebuildMesh replaces the mesh with one closed polysurface", [t[:700], scene])
    check(0 < r.get("deviation", -1) < 0.4, "the mesh's vertices lie within %s of it (a ball of radius 20)" % r.get("deviation"))
    call("undo", {})
    scene = objects()
    check(len(scene) == 1 and word(scene[0]) == "mesh", "one undo brings the mesh back", scene)

    # The texts.
    t, err = call("describe_script_api", {"name": "three"})
    check(not err and "Rebuilt, not converted" in t and "a circle of the tube's radius swept along the knot's own curve" in t and "as: 'rebuild'" in t
          and "stay meshes. as: 'auto' (the default) makes NURBS where they are exact, meshes elsewhere" not in t,
          "describe_script_api name=three: rebuilt forms, deviation, as: 'rebuild'", t[:300])
    t, err = call("describe_script_api", {"name": "rebuildMesh"})
    check(not err and "QuadRemesh" in t and "deviation" in t and "keep: true" in t, "describe_script_api name=rebuildMesh", t[:600])
    t, err = call("describe_tool", {"name": "run_code"})
    check(not err and "rebuilds a torus knot or a ParametricGeometry the way it is generated" in t and "as: 'rebuild'" in t, "describe_tool run_code says so", t[-1200:])
finally:
    if mcp:
        mcp.close()
    inst.quit()
    inst.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
