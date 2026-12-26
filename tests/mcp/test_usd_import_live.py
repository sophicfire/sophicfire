# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card USD-IN (docs/commands/usd_import.md): USD files read through MCP, live in a test instance of its own (socket
/tmp/fusdin.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog
stops it above 3 GB or when one call takes more than 90 s. Every file is inside the scratch folder.
Headless, Modeling: the instructions, the guide and the command's description say how USD is read; Import is not run.
Headless, Full: a hand-written USD text file (a mesh, an exact ball with a material, a subdivision cage, three instances
of one prototype, a camera) comes in with run_command "Import ..." and is checked object by object; undo and redo; a file
that says neither unit nor up axis; files that are not USD, missing or cut short refused, the model left alone; a model
written with export op=usd and read back; where Blender is installed, a scene written by a Blender of this test's own
(in the background) as .usda, .usdc and .usdz; a mesh of a million faces and 20,000 instances, timed.
Headless, Full, reading kept to the scratch folder (no --read-files): a USD file there that refers to a file elsewhere
brings nothing of it in, as text and as binary.
    python3 tests/mcp/test_usd_import_live.py [app] [scratch folder]
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnusdin-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fusdin.sock"
failed = 0
LIMIT_MB, LIMIT_S = 3000, 90
BLENDER = "/Applications/Blender.app/Contents/MacOS/Blender"
USDCAT = "/usr/bin/usdcat" if os.access("/usr/bin/usdcat", os.X_OK) else shutil.which("usdcat")
HEAD = '#usda 1.0\n(\n    metersPerUnit = 1\n    upAxis = "Z"\n)\n\n'


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1800].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


class Watchdog:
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
                print("WATCHDOG: killing the instance (%.0f MB, call running %s)" % (mb, over), flush=True)
                self.inst.proc.kill()
            time.sleep(0.25)


inst = dog = m = None


def start(sub, tier, read_everywhere=True):
    global inst, dog, m
    folder = os.path.join(scratch, sub)
    inst = evallib.Instance(app, sock, folder, tier=tier, headless=True)
    inst.read_everywhere = read_everywhere
    inst.start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, folder)
    return folder


def stop_instance():
    try:
        m.close()
    finally:
        dog.stop_flag = True
        print("   peak memory %.0f MB" % dog.peak, flush=True)
        inst.quit()
        inst.stop()


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def ask(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def run(line):
    t, err = call("run_command", command=line)
    if err:
        print("   run_command %s: %s" % (line[:120], t[:400]))
    return t


def empty():
    run("SelAll")
    run("Delete")
    return len(objects()) == 0


def named(obs, name):
    return [o for o in obs if o.get("name") == name]


def detail(o):
    g, _ = call("get_object", id=o["id"])
    return g


def number(text, key):
    mm = re.search(r'"%s":\s*(-?[0-9.eE+-]+)' % re.escape(key), text)
    return float(mm.group(1)) if mm else None


def write(path, text):
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(text)
    return path


YARD = HEAD + '''class Xform "Leg"
{
    def Cube "Wood"
    {
        double size = 0.5
    }
}

def Xform "Yard"
{
    def Xform "Shed"
    {
        double3 xformOp:translate = (5, 0, 0)
        uniform token[] xformOpOrder = ["xformOp:translate"]

        def Mesh "Box"
        {
            point3f[] points = [(0, 0, 0), (2, 0, 0), (2, 3, 0), (0, 3, 0), (0, 0, 4), (2, 0, 4), (2, 3, 4), (0, 3, 4)]
            int[] faceVertexCounts = [4, 4, 4, 4, 4, 4]
            int[] faceVertexIndices = [0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4, 1, 2, 6, 5, 2, 3, 7, 6, 3, 0, 4, 7]
            uniform token subdivisionScheme = "none"
            custom string userProperties:maker = "hand"
        }

        def Mesh "Cage"
        {
            point3f[] points = [(10, 0, 0), (12, 0, 0), (12, 2, 0), (10, 2, 0), (10, 0, 2), (12, 0, 2), (12, 2, 2), (10, 2, 2)]
            int[] faceVertexCounts = [4, 4, 4, 4, 4, 4]
            int[] faceVertexIndices = [0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4, 1, 2, 6, 5, 2, 3, 7, 6, 3, 0, 4, 7]
            uniform token subdivisionScheme = "catmullClark"
        }
    }

    def Sphere "Ball" (
        prepend apiSchemas = ["MaterialBindingAPI"]
    )
    {
        double radius = 1
        rel material:binding = </Yard/Looks/Red>
        double3 xformOp:translate = (0, 10, 1)
        uniform token[] xformOpOrder = ["xformOp:translate"]
    }

    def Xform "L1" (
        instanceable = true
        prepend references = </Leg>
    )
    {
        double3 xformOp:translate = (0, -5, 0)
        uniform token[] xformOpOrder = ["xformOp:translate"]
    }

    def Xform "L2" (
        instanceable = true
        prepend references = </Leg>
    )
    {
        double3 xformOp:translate = (2, -5, 0)
        uniform token[] xformOpOrder = ["xformOp:translate"]
    }

    def Xform "L3" (
        instanceable = true
        prepend references = </Leg>
    )
    {
        double3 xformOp:translate = (4, -5, 0)
        uniform token[] xformOpOrder = ["xformOp:translate"]
    }

    def Camera "Cam"
    {
    }

    def Scope "Looks"
    {
        def Material "Red"
        {
            token outputs:surface.connect = </Yard/Looks/Red/S.outputs:surface>

            def Shader "S"
            {
                uniform token info:id = "UsdPreviewSurface"
                color3f inputs:diffuseColor = (0.8, 0.1, 0.1)
                float inputs:metallic = 1
                float inputs:roughness = 0.2
                token outputs:surface
            }
        }
    }
}
'''

try:
    # ---- Modeling: what is said; Import is a file command and is not run
    folder = start("modeling", "Modeling")
    check("Import /whole/path/scene.usdz" in m.instructions, "the instructions say how a USD file comes in")
    t, err = call("get_guide", topic="render_elsewhere")
    check(not err and "Import /whole/path/scene.usdz" in t and "subdivisionScheme catmullClark" in t and "binary, read through" in t and "animation is not read" in t,
          "get_guide topic=render_elsewhere says how USD comes in and what is not read", t[-900:])
    t, err = call("describe_command", name="Import")
    check(not err and ".usdz" in t and ".usdc" in t, "describe_command Import names the USD kinds", t[:500])
    yard = write(os.path.join(folder, "yard.usda"), YARD)
    t, err = call("run_command", command="Import " + yard)
    check(len(objects()) == 0, "Modeling: Import of a file is not run", t)
    stop_instance()

    # ---- Full
    folder = start("full", "Full")
    st = ask({"cmd": "state"})
    print("   units: %s" % st.get("units"))
    yard = write(os.path.join(folder, "yard.usda"), YARD)
    t0 = time.time()
    t = run("Import " + yard)
    print("   Import yard.usda: %.2f s\n   %s" % (time.time() - t0, t.replace("\n", "\n   ")))
    obs = objects()
    check("Imported 6 objects from yard.usda (USD)" in t and "1 mesh" in t and "1 SubD" in t and "1 solid" in t and "3 block instances" in t, "Import: 6 objects, counted by kind", t)
    check("1 block made (1 object inside)" in t and "Not brought in: 1 x Camera." in t, "one block for the three instances; the camera said as not brought in", t)
    check("The file is in meters, scaled by 1000 into millimeters; Z is up." in t, "the unit and the up axis are said", t)
    check(len(obs) == 6, "six objects in the model", [(o.get("id"), o.get("name"), o.get("type"), o.get("layer")) for o in obs])
    box = (named(obs, "Box") or [None])[0]
    g = detail(box) if box else ""
    print("   get_object Box: %s" % g[:900].replace("\n", " "))
    v = number(g, "volume")
    check(box is not None and v is not None and abs(v - 24e9) < 1e3 and re.search(r'"closed":\s*true', g), "Box: a closed mesh of 2 x 3 x 4 m = 2.4e10 mm3", g[:700])
    check(re.search(r'"layer_path":\s*"Yard::Shed"', g) and '"usd_path"' in g and "/Yard/Shed/Box" in g and '"maker"' in g and '"hand"' in g,
          "Box: on the layer Yard > Shed, with its place in the file and the file's own property as user text", g[:900])
    bb = re.search(r'"box":\s*(\{[^}]*\}|\[[^\]]*\](?:\s*,\s*\[[^\]]*\])?)', g)
    check("5000" in g and "7000" in g, "Box: moved to x 5000..7000 by its parent's transform", (bb.group(0) if bb else g[:500]))
    cage = (named(obs, "Cage") or [None])[0]
    g = detail(cage) if cage else ""
    check(cage is not None and re.search(r'"kind":\s*"SubD"', g), "Cage: a SubD, as the file marks it a subdivision cage", g[:400])
    ball = (named(obs, "Ball") or [None])[0]
    g = detail(ball) if ball else ""
    v = number(g, "volume")
    want = 4.0 / 3 * 3.141592653589793 * 1e9
    check(ball is not None and v is not None and abs(v - want) < 1e-5 * want, "Ball: an exact sphere of radius 1 m (%.6g mm3)" % want, g[:500])
    check('"#e75959"' in g and '"usd_material"' in g and '"Red"' in g and '"Metallic"' in g and '"Roughness"' in g,
          "Ball: the material's colour (0.8, 0.1, 0.1 linear = 231, 89, 89), its name, metallic and roughness as user text", g[:900])
    legs = [o for o in obs if o.get("name") in ("L1", "L2", "L3")]
    g = detail(legs[0]) if legs else ""
    check(len(legs) == 3 and "Leg" in g and re.search(r"[Bb]lock|[Ii]nstance", g), "L1, L2, L3: instances of the block Leg", g[:500])
    # One undo step takes all of it back, the block too; redo brings it again.
    call("undo")
    check(len(objects()) == 0, "undo: the import is one step", objects())
    call("redo")
    check(len(objects()) == 6, "redo: the six objects again")
    check(empty(), "the model emptied")

    # A file that says neither its unit nor which way is up: centimetres, Y up (USD's own rule), and that is said.
    bare = write(os.path.join(folder, "bare.usd"), '#usda 1.0\n\ndef Xform "A"\n{\n    double3 xformOp:translate = (0, 5, 1)\n    uniform token[] xformOpOrder = ["xformOp:translate"]\n\n'
                 '    def Cube "C"\n    {\n        double size = 2\n    }\n}\n')
    t = run("Import " + bare)
    obs = objects()
    g = detail(obs[0]) if obs else ""
    v = number(g, "volume")
    check(len(obs) == 1 and v is not None and abs(v - 8000) < 1e-3 and "does not say its unit" in t and "turned Z up" in t and "-20" in g and "60" in g,
          "a .usd text file with no unit and no up axis: centimetres and Y up assumed and said (a cube of 20 mm at y -20..0, z 40..60)", t + "\n" + g[:500])
    check(empty(), "the model emptied")

    # Files that cannot be read: refused with the reason, the model as it was.
    run("Box 0,0,0 10,10,0 10")
    n = len(objects())
    for name, content, why in [("garbage.usda", "this is not USD\n", "it is not a USD file"), ("cut.usda", '#usda 1.0\ndef Xform "A"\n{\n    def Cube "C"\n    {\n        double size = ', "line"),
                               ("empty.usdz", "", "is empty"), ("nogeo.usda", HEAD + 'def Xform "A"\n{\n    def Camera "Cam"\n    {\n    }\n}\n', "no geometry")]:
        t, _ = call("run_command", command="Import " + write(os.path.join(folder, name), content))
        check("Nothing was imported" in t or "is empty" in t, "%s: refused" % name, t)
        check(why in t and len(objects()) == n, "%s: the reason is said (%s), the model as it was" % (name, why), t)
    t, _ = call("run_command", command="Import " + os.path.join(folder, "nosuch.usdc"))
    check("There is no file" in t and len(objects()) == n, "a file that is not there: said, the model as it was", t)
    check(empty(), "the model emptied")

    # ---- Our own export read back
    run("Box 0,0,0 1000,2000,0 3000")
    a = max(o["id"] for o in objects())
    call("name_object", id=a, name="Tower")
    run("Sphere 5000,0,0 500")
    b = max(o["id"] for o in objects())
    call("name_object", id=b, name="Dome")
    for ext in ("usda", "usdz"):
        own = os.path.join(folder, "own." + ext)
        t, err = call("export", op="usd", path=own, selection="all")
        check(not err and os.path.exists(own), "export op=usd writes own.%s" % ext, t[:400])
    check(empty(), "the model emptied")
    for ext in ("usda", "usdz"):
        t = run("Import " + os.path.join(folder, "own." + ext))
        obs = objects()
        tower, dome = named(obs, "Tower"), named(obs, "Dome")
        g = detail(tower[0]) if tower else ""
        v = number(g, "volume")
        check(len(obs) == 2 and tower and dome and v is not None and abs(v - 6e9) < 1e-4 * 6e9 and "binary" not in t,
              "own.%s read back without the USD tool: Tower and Dome, the tower's volume 6e9 mm3" % ext, t + "\n" + g[:400])
        check(empty(), "the model emptied")

    # ---- A scene written by Blender (a Blender of this test's own, in the background)
    if os.access(BLENDER, os.X_OK):
        bdir = os.path.join(folder, "blender")
        os.makedirs(bdir, exist_ok=True)
        script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "usd_blender_scene.py")
        try:
            subprocess.run([BLENDER, "-b", "--factory-startup", "--python", script, "--", bdir], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120, check=False)
        except subprocess.TimeoutExpired:
            pass
        for ext in ("usda", "usdc", "usdz"):
            f = os.path.join(bdir, "scene." + ext)
            if not os.path.exists(f):
                check(False, "Blender wrote scene.%s" % ext)
                continue
            t0 = time.time()
            t = run("Import " + f)
            print("   Import Blender's scene.%s: %.2f s\n   %s" % (ext, time.time() - t0, t.replace("\n", "\n   ")))
            obs = objects()
            check("Imported 7 objects" in t and "Blender v" in t and "5 meshes" in t and "1 SubD" in t and "1 curve" in t, "Blender's scene.%s: 7 objects (5 meshes, a SubD, a curve)" % ext, t)
            check(("; binary" in t) == (ext != "usda") and "read through" not in t and "1 x Camera" in t and "1 x DistantLight" in t and "scaled by 1000 into millimeters; Z is up" in t,
                  "scene.%s: how it was read, the camera and the light not brought in, the unit" % ext, t)
            names = sorted(o.get("name") for o in obs)
            check(names == ["Arc", "Block", "Disc", "Post", "Soft", "TileA", "TileB"], "scene.%s: Blender's object names" % ext, names)
            blk = named(obs, "Block")
            g = detail(blk[0]) if blk else ""
            v = number(g, "volume")
            check(v is not None and abs(v - 48e9) < 1e3 and "9000" in g and "11000" in g and "6000" in g and '"#e75959"' in g, "scene.%s: Block is 2 x 4 x 6 m at x 9000..11000 in red" % ext, g[:700])
            post = named(obs, "Post")
            g = detail(post[0]) if post else ""
            v = number(g, "volume")
            check(v is not None and 0.99 * 12.566e9 < v < 12.567e9 and '"Metallic"' in g, "scene.%s: Post, a cylinder of 32 sides (a little under 1.2566e10 mm3), metallic" % ext, g[:700])
            soft = named(obs, "Soft")
            g = detail(soft[0]) if soft else ""
            check(re.search(r'"kind":\s*"SubD"', g), "scene.%s: Soft (a cube with a subdivision modifier) is a SubD" % ext, g[:400])
            check(empty(), "the model emptied")
    else:
        print("   Blender is not installed here: no file of Blender's was tried")

    # ---- Large files: a mesh of a million faces, 20,000 instances
    n = 1000
    big = os.path.join(folder, "big.usda")
    with open(big, "w") as fh:
        fh.write(HEAD + 'def Mesh "Big"\n{\n    point3f[] points = [')
        fh.write(", ".join("(%d, %d, %.2f)" % (i, j, ((i * 7 + j * 13) % 10) * 0.01) for j in range(n + 1) for i in range(n + 1)))
        fh.write("]\n    int[] faceVertexCounts = [" + ", ".join(["4"] * (n * n)) + "]\n    int[] faceVertexIndices = [")
        fh.write(", ".join("%d, %d, %d, %d" % (j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1, (j + 1) * (n + 1) + i) for j in range(n) for i in range(n)))
        fh.write(']\n    uniform token subdivisionScheme = "none"\n}\n')
    t0 = time.time()
    t = run("Import " + big)
    s = time.time() - t0
    print("   a mesh of 1,000,000 faces (%.0f MB of text): %.2f s, memory now %.0f MB\n   %s" % (os.path.getsize(big) / 1e6, s, dog.peak, t[:300]))
    check("Imported 1 object" in t and s < 30, "a million faces come in (%.2f s)" % s, t)
    t0 = time.time()
    st = ask({"cmd": "state"})
    check(time.time() - t0 < 5 and not st.get("running"), "the instance answers at once afterwards")
    check(empty(), "the model emptied")
    many = os.path.join(folder, "many.usda")
    with open(many, "w") as fh:
        fh.write(HEAD + 'class Xform "Brick"\n{\n    def Cube "C"\n    {\n        double size = 1\n    }\n}\n\ndef Xform "Wall"\n{\n')
        for k in range(20000):
            fh.write('    def Xform "B%d" (\n        instanceable = true\n        prepend references = </Brick>\n    )\n    {\n        double3 xformOp:translate = (%d, %d, 0)\n'
                     '        uniform token[] xformOpOrder = ["xformOp:translate"]\n    }\n' % (k, (k % 200) * 2, (k // 200) * 2))
        fh.write("}\n")
    t0 = time.time()
    t = run("Import " + many)
    s = time.time() - t0
    print("   20,000 instances of one block: %.2f s, memory now %.0f MB\n   %s" % (s, dog.peak, t[:300]))
    check("Imported 20000 objects" in t and "1 block made" in t and s < 60, "20,000 instances come in as one block (%.2f s)" % s, t)
    t0 = time.time()
    st = ask({"cmd": "state"})
    check(time.time() - t0 < 5 and not st.get("running"), "the instance answers at once afterwards")
    stop_instance()

    # ---- Reading kept to the scratch folder: what a USD file refers to elsewhere is not read
    folder = start("kept", "Full", read_everywhere=False)
    elsewhere = tempfile.mkdtemp(prefix="dnusdin-elsewhere-")
    secret = write(os.path.join(elsewhere, "secret.usda"), '#usda 1.0\n(\n    defaultPrim = "Secret"\n    metersPerUnit = 1\n    upAxis = "Z"\n)\n\ndef Cube "Secret"\n{\n    double size = 7\n}\n')
    write(os.path.join(folder, "part.usda"), '#usda 1.0\n(\n    defaultPrim = "Part"\n    metersPerUnit = 1\n    upAxis = "Z"\n)\n\ndef Xform "Part"\n{\n    def Cube "Body"\n    {\n        double size = 2\n    }\n}\n')
    top = write(os.path.join(folder, "top.usda"), HEAD + 'def Xform "Room"\n{\n    def "Mine" (\n        references = @./part.usda@\n    )\n    {\n    }\n    def "Theirs" (\n        references = @' + secret +
                '@\n    )\n    {\n    }\n    def Sphere "Here"\n    {\n    }\n}\n')
    t, err = call("run_command", command="Import " + secret)
    check(len(objects()) == 0 and "folders" in t, "a file outside the folder: Import refused", t)
    t = run("Import " + top)
    names = sorted(o.get("name") for o in objects())
    check(names == ["Here", "Mine"] and "Not read, outside the folders this Sophicfire reads files from: secret.usda" in t, "a text file that refers to a file elsewhere: that file is not read, and it is said", t + "\n" + str(names))
    check(empty(), "the model emptied")
    if USDCAT:
        topc = os.path.join(folder, "top.usdc")
        subprocess.run([USDCAT, "-o", topc, top], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60, check=False)
        t = run("Import " + topc)
        names = sorted(o.get("name") for o in objects())
        check(names == ["Here", "Mine"] and "; binary" in t and "Not read, outside the folders" in t, "the same file as binary: read, the file elsewhere not read", t + "\n" + str(names))
    else:
        print("   no usdcat here: the binary file under the folder limit was not tried")
    shutil.rmtree(elsewhere, ignore_errors=True)
    st = ask({"cmd": "state"})
    check(not st.get("running"), "no command left waiting", st)
    stop_instance()
except Exception as e:  # noqa: BLE001
    check(False, "the test ran to its end", repr(e))
    try:
        stop_instance()
    except Exception:  # noqa: BLE001
        pass

print("\n%d failed" % failed)
sys.exit(1 if failed else 0)
