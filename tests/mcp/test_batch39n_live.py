# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39N (docs/commands/batch39_plan.md §39N): a mesh as a reference mass, the card's seven acceptance rows, live in a
test instance of DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is
never touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s. Every model and file
is made here (the noisy mesh is the guide's own example, run as it is written).

1. A GLB written here (a parent node moved 2 m, a child scaled 0.5 and moved 1 m up, glTF's +Y up): reference_mesh
   op=import puts it at x 2000..2500, y 0..500, z 1000 (mm) and the answer says the count, faces, size and scaling.
2. Marked as a reference: get_scene says reference and locked; check without ids leaves it out; relations from a box
   beside it does not list it; op=reference on=false turns it off.
3. The noisy mass turned on its side and 2.7x too big: op=align up=+x height=400 stands it up 400 high on the
   construction plane, centred, says the scale and the turn, and one undo puts it back.
4. op=fit on the noisy mass: the box's top plane, the cylinder and the sphere within 2 %; shape=sphere on the cylinder
   says it is not like a sphere and names the cylinder as the next best.
5. op=regions: lists plane, sphere, cylinder, in the order of their areas (9600 > 7854 > 7540).
6. Three reference images (Front, Right, Top screenshots) placed in their views: reference_image op=overlay
   views=[Front, Right, Top] answers each view's overlap in one call.
7. The guide's mesh example, run call by call as written: a cylinder r 20 h 60, a sphere r 25 and a box 120 x 80 x 40,
   each within 2 % of the shapes the mesh was made from.

    python3 tests/mcp/test_batch39n_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path.insert(0, os.path.join(ROOT, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39n-")
sock = os.path.join(tempfile.gettempdir(), "dn39n-%d.sock" % os.getpid())
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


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


inst = evallib.Instance(app, sock, scratch, tier="Full").start()  # Full: Import reads a file
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def raw(tool, args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    pngs = [base64.b64decode(c["data"]) for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")) or "error" in r, pngs


def call(tool, **args):
    t, err, _ = raw(tool, args)
    return t, err


def run(line):
    return call("run_command", command=line)


def objects():
    t, _ = call("get_scene")
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def clear():
    call("send_input", key="Escape")
    objs = objects()
    if any(o.get("reference") for o in objs):
        call("reference_mesh", op="reference", on=False)
    if objs:
        run("SelAll")
        run("Delete")


def numbers(text):
    i = text.rfind("numbers: ")
    return json.loads(text[i + 9:].splitlines()[0]) if i >= 0 else {}


def write_glb(path):
    """A 1 x 1 m square (two triangles) in glTF's XZ plane under a parent moved (2, 0, 0); the child scaled 0.5, moved (0, 1, 0)."""
    pos = struct.pack("<12f", 0, 0, 0, 1, 0, 0, 1, 0, -1, 0, 0, -1)
    idx = struct.pack("<6H", 0, 1, 2, 0, 2, 3)
    binary = pos + idx
    binary += b"\0" * (-len(binary) % 4)
    gltf = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
            "nodes": [{"name": "parent", "translation": [2, 0, 0], "children": [1]},
                      {"name": "plate", "mesh": 0, "translation": [0, 1, 0], "scale": [0.5, 0.5, 0.5]}],
            "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
            "accessors": [{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, -1], "max": [1, 0, 0]},
                          {"bufferView": 1, "componentType": 5123, "count": 6, "type": "SCALAR"}],
            "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 48}, {"buffer": 0, "byteOffset": 48, "byteLength": 12}],
            "buffers": [{"byteLength": len(binary)}]}
    js = json.dumps(gltf).encode()
    js += b" " * (-len(js) % 4)
    out = b"glTF" + struct.pack("<II", 2, 12 + 8 + len(js) + 8 + len(binary))
    out += struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(binary), 0x004E4942) + binary
    with open(path, "wb") as f:
        f.write(out)


def guide_example():
    guide = json.load(open(os.path.join(ROOT, "data", "mcp", "modeling_guide.json")))
    topic = [t for t in guide["topics"] if t.get("name") == "mesh_subd"][0]
    return [e for e in topic["examples"] if "noisy mesh" in e["what"]][0]["calls"]


def make_mass():
    """The guide example's first call (the noisy mesh, made with run_code), as written; the mesh's id."""
    first = guide_example()[0]
    t, err = call("run_code", **first["run_code"])
    ids = [o["id"] for o in objects() if o["kind"] == "Mesh"]
    return ids[-1] if ids else None, t, err


def num_after(text, word):
    mm = re.search(word + r"\s+(-?[\d.eE+-]+)", text)
    return float(mm.group(1)) if mm else None


def point_after(text, word):
    mm = re.search(word + r"\s+\((-?[\d.eE+-]+), (-?[\d.eE+-]+), (-?[\d.eE+-]+)\)", text)
    return [float(mm.group(i)) for i in (1, 2, 3)] if mm else None


def near(a, b, rel=0.02):
    return a is not None and abs(a - b) <= rel * abs(b)


def close_pt(p, q, tol):
    return p is not None and sum((a - b) ** 2 for a, b in zip(p, q)) ** 0.5 <= tol


try:
    # ---- 1. GLB import with node transforms, metres
    glb = os.path.join(scratch, "plate.glb")
    write_glb(glb)
    t, err = call("reference_mesh", op="import", path=glb, as_reference=False)
    o = objects()
    ok = len(o) == 1 and all(abs(a - b) < 1e-3 for a, b in zip(o[0]["min"] + o[0]["max"], [2000, 0, 1000, 2500, 500, 1000]))
    check(not err and ok, "1: the GLB's plate at x 2000..2500, y 0..500, z 1000 mm (%s .. %s)" % (o[0]["min"] if o else "-", o[0]["max"] if o else "-"), t)
    check("1 mesh (2 faces" in t and "scaled by 1000" in t and "turned +Z up" in t and "size 500 x 500 x 0" in t,
          "1: the answer says the count, faces, size and the scaling", t)
    t, err = call("reference_mesh", op="import", path=glb)
    o = objects()
    check(len(o) == 2 and o[1].get("reference") and o[1].get("locked"), "1: as_reference (the default) marks the import", t)

    # ---- 2. reference state
    clear()
    mass, t, err = make_mass()
    check(mass is not None and not err, "2: the guide's noisy mesh made (run_code; it marks it a reference)", t[:300])
    call("reference_mesh", op="reference", id=mass, on=False)
    t, err = call("reference_mesh", op="reference", id=mass)
    row = [x for x in objects() if x["id"] == mass][0]
    check(not err and row.get("reference") and row.get("locked"), "2: get_scene marks it reference and locked", row)
    t, err = run("Box 230,0,0 270,40,0 40")  # within reach of the mass (its box ends at x 225)
    box = [x["id"] for x in objects() if x["kind"] != "Mesh"][0]
    t, err = call("check", checks=["closed"])
    ids_checked = [r.get("id") for r in (json.loads(x) for x in t.splitlines() if x.startswith("{"))]
    check(not err and box in ids_checked and mass not in ids_checked, "2: check without ids checks the box and leaves the reference out (%s)" % ids_checked, t[:600])
    t, err = call("relations", ids=[box])
    check(not re.search(r"\b%d and %d\b|\b%d and %d\b" % (box, mass, mass, box), t), "2: relations from the box beside it does not list the reference", t[:400])
    t, err = call("select", ids=[mass])
    check('"selected": 0' in t or err, "2: the reference cannot be selected (locked)", t[:200])
    t, err = call("reference_mesh", op="reference", on=False)
    row = [x for x in objects() if x["id"] == mass][0]
    check(not row.get("reference") and not row.get("locked"), "2: on=false turns it off (and unlocks it)", t)

    # ---- 3. align and size
    clear()
    mass, _, _ = make_mass()
    call("reference_mesh", op="reference", id=mass, on=False)  # unlocked, to be turned and scaled
    call("run_code", code="dn.rotate([%d], 90, {axis: [0, 1, 0]}); dn.scale([%d], 2.7); dn.move([%d], [300, -500, 120]);" % (mass, mass, mass))
    call("reference_mesh", op="reference", id=mass)
    before = [x for x in objects() if x["id"] == mass][0]
    t, err = call("reference_mesh", op="align", id=mass, up="+x", height=400)
    after = [x for x in objects() if x["id"] == mass][0]
    sz, mn, mx = after["size"], after["min"], after["max"]
    check(not err and abs(sz[2] - 400) < 1e-3 and abs(mn[2]) < 1e-3 and abs(mn[0] + mx[0]) < 1e-3 and abs(mn[1] + mx[1]) < 1e-3,
          "3: up=+x height=400: 400 high, on z 0, centred (size %s, min %s)" % (sz, mn), t)
    # Upright again: the mass is 120 x 80 wide and 100 tall (box 40 + cylinder 60) -> its x extent 260 (box + sphere) scaled
    check(sz[0] > sz[2] and after.get("reference"), "3: it stands as made (wider than tall) and is still a reference", sz)
    check("scaled by" in t and "+x up to +z" in t and "90 degrees about y" in t, "3: the answer says the scale and the turn", t)
    call("undo")
    back = [x for x in objects() if x["id"] == mass][0]
    check(all(abs(a - b) < 1e-6 for a, b in zip(back["min"] + back["max"], before["min"] + before["max"])), "3: one undo puts it back", back)

    # ---- 4. fit
    clear()
    mass, _, _ = make_mass()
    call("reference_mesh", op="reference", id=mass)
    # (where=top would take the cylinder's top too: the box's top by a box round it.)
    t, err = call("reference_mesh", op="fit", id=mass, box=[0, 0, 35, 120, 80, 45], shape="plane")
    p = point_after(t, "through")
    check(not err and p and abs(p[2] - 40) <= 0.02 * 40 and ": good" in t, "4: the box's top plane at z 40 (%s)" % p, t[:400])
    t, err = call("reference_mesh", op="fit", id=mass, grow=[60, 40, 70])
    r, c = num_after(t, "radius"), point_after(t, "centre")
    check(not err and "Best: cylinder" in t and near(r, 20) and close_pt(c, [40, 40, 70], 0.02 * 60), "4: the cylinder r %s centre %s" % (r, c), t[:500])
    check(near(num_after(t, "length"), 60), "4: the cylinder's length 60 (%s)" % num_after(t, "length"))
    t, err = call("reference_mesh", op="fit", id=mass, grow=[225, 40, 25])
    r, c = num_after(t, "radius"), point_after(t, "centre")
    check(not err and "Best: sphere" in t and near(r, 25) and close_pt(c, [200, 40, 25], 0.02 * 25), "4: the sphere r %s centre %s" % (r, c), t[:500])
    t, err = call("reference_mesh", op="fit", id=mass, grow=[60, 40, 70], shape="sphere")
    check("not like a sphere" in t and "next best is cylinder" in t, "4: shape=sphere on the cylinder: not like a sphere, the cylinder next", t[:600])
    check("mean error" in t and "max" in t and "faces" in t, "4: the answer has the errors and the face count", t[:300])

    # ---- 5. regions
    t, err = call("reference_mesh", op="regions", id=mass)
    a, b, c = t.find("sphere (good)"), t.find("cylinder (good)"), t.find("1. plane (good)")
    check(not err and c >= 0 and a > c and b > a, "5: plane, then sphere, then cylinder by area", t[:1500])
    check("again: MeshFit" in t and "free-form" not in t, "5: each region with a MeshFit line, none free-form", t[-400:])

    # ---- 6. three views' reference images, one overlay call
    clear()
    run("Box 0,0,0 120,80,0 40")
    run("Cylinder 40,40,40 20 60")
    run("Sphere 200,40,25 25")
    run("SelNone")  # no gumball in the pictures
    paths = {}
    for view in ("Front", "Right", "Top"):
        call("set_camera", view=view, fit=True)  # framed as ZoomExtents
        t, err, pngs = raw("screenshot", {"view": view})
        if pngs:
            paths[view] = os.path.join(scratch, view + ".png")
            with open(paths[view], "wb") as f:
                f.write(pngs[0])
    for view, path in paths.items():
        t, err = call("reference_image", op="place", view=view, path=path, mode="screen")
    t, err, pngs = raw("reference_image", {"op": "overlay", "views": ["Front", "Right", "Top"]})
    ious = re.findall(r"(Front|Right|Top): overlap ([\d.]+)", t)
    check(not err and len(ious) == 3 and len(pngs) == 3, "6: one overlay call gives three views' overlaps and pictures (%s)" % ious, t[:800])
    check(len(ious) == 3 and all(float(v) > 0.6 for _, v in ious), "6: each view's own screenshot (wireframe lines) overlaps well, over 0.6", ious)
    for view in paths:
        call("reference_image", op="remove", view=view)

    # ---- 7. the guide's example, as written
    clear()
    made = []
    for c in guide_example():
        (tool, args), = c.items()
        t, err = call(tool, **args) if isinstance(args, dict) else call(tool, command=args)
        made.append((tool, err, t[:200]))
    bad = [x for x in made if x[1]]
    check(not bad, "7: every call of the guide's example runs", bad)
    solids = [x for x in objects() if x["kind"] != "Mesh"]
    sizes = sorted([tuple(round(v, 1) for v in x["size"]) for x in solids])
    want = sorted([(40.0, 40.0, 60.0), (50.0, 50.0, 50.0), (120.0, 80.0, 40.0)])
    ok = len(sizes) == 3 and all(all(near(a, b) for a, b in zip(s, w)) for s, w in zip(sizes, want))
    check(ok, "7: a cylinder 40 x 40 x 60, a sphere 50 across and the box 120 x 80 x 40, within 2 %% (%s)" % sizes, made)
    t, err = call("check", checks=["closed"])
    check(not err and t.startswith("PASS"), "7: check passes on the solids (the reference left out)", t[:400])
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
