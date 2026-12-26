# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card IFC (docs/commands/ifc.md): IFC through MCP, live in a test instance of its own (socket /tmp/fifc.sock, scratch
settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog stops it above 1.5 GB or when
one call takes more than 90 s. Every file is inside the scratch folder.
Headless, Modeling: export op=ifc refused (it needs Full); the tool list, the instructions, the guide.
Headless, Full (the scratch folder given with --files): a house made with intent (two levels, four walls, a door, a
window, a slab), a plain cylinder given the class IfcColumn and a property, a line; export op=ifc (classes, storeys, the
read-back check, the line left out and said, the ending added, schema=IFC2X3, a wrong schema and a wrong ending refused);
the model emptied and the file brought back with run_command "Import ..." (counts by class, layers by storey and class,
user text, volumes); a file that is not IFC refused and the model left alone; the Export command with an .ifc path.
    python3 tests/mcp/test_ifc_live.py [app] [scratch folder]
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnifc-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fifc.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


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


def start(sub, tier):
    global inst, dog, m
    folder = os.path.join(scratch, sub)
    inst = evallib.Instance(app, sock, folder, tier=tier, headless=True).start()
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
        print("   run_command %s: %s" % (line, t[:300]))
    return t


def newest():
    return max(o["id"] for o in objects())


def intent(**args):
    t, err = call("intent", **args)
    if err:
        print("   intent %s: %s" % (args.get("op"), t[:400]))
    return t, err


try:
    # ---- Modeling: refused
    folder = start("modeling", "Modeling")
    t, err = call("export", op="ifc", path=os.path.join(folder, "x.ifc"), selection="all")
    check(err and "Full" in t, "Modeling: export op=ifc refused, it needs Full", t)
    r = m.rpc("tools/list", {})
    desc = [x for x in r.get("result", {}).get("tools", []) if x["name"] == "export"][0]
    props = desc["inputSchema"]["properties"]
    check("ifc" in props["op"]["enum"] and "IFC4" in props["schema"]["enum"] and "IFC2X3" in props["schema"]["enum"], "tools/list: export has op=ifc and schema IFC4 / IFC2X3", props["op"])
    check("export op=ifc" in m.instructions and "topic=ifc_files" in m.instructions, "the instructions say how to write and read IFC")
    t, err = call("get_guide", topic="ifc_files")
    check(not err and "export op=ifc path=" in t and "Import /whole/path/house.ifc" in t and "ifc_class" in t and "it differs" in t, "get_guide topic=ifc_files", t[:400])
    t, err = call("get_guide")
    check(not err and "ifc_files" in t, "get_guide lists the topic ifc_files", t[-600:])
    t, err = call("describe_tool", name="export")
    check(not err and "op=ifc" in t and "IFC2X3" in t and "IfcBuildingElementProxy" in t, "describe_tool export says op=ifc, the schemas, the classes", t[:600])
    t, err = call("describe_command", name="Import")
    check(not err and ".ifc" in t, "describe_command Import names .ifc", t[:400])
    stop_instance()

    # ---- Full, headless, files in its --files folder
    folder = start("full", "Full")
    st = ask({"cmd": "state"})
    print("   units: %s" % st.get("units"))
    t, err = intent(op="levels", count=2, storey_height=3000)
    check(not err, "intent op=levels count=2", t)
    t, err = intent(op="walls", corners=[[0, 0], [10000, 6000]], thickness=200)
    check(not err, "intent op=walls: four walls", t)
    walls = [o for o in objects() if "wall" in json.dumps(o).lower()]
    t, err = intent(op="room", name="Hall", at=[5000, 3000], volume=True)
    check(not err, "intent op=room Hall", t)
    t, err = intent(op="door", room="Hall", side="S")
    check(not err, "intent op=door on the south wall", t)
    t, err = intent(op="window", room="Hall", side="E", sill=900)
    check(not err, "intent op=window on the east wall", t)
    t, err = intent(op="slab")
    check(not err, "intent op=slab", t)
    run("Cylinder 20000,0,0 300 3000")
    cyl = newest()
    call("name_object", id=cyl, name="Column C1")
    call("select", ids=[cyl])
    run("SetUserText ifc_class IfcColumn")
    run("SetUserText Pset_ColumnCommon.LoadBearing true")
    run("SetUserText ifc_material ConcreteC30")
    run("Line 0,-5000,0 10000,-5000,0")
    line = newest()
    run("SelNone")
    print("   the model: %d objects" % len(objects()))

    ifc = os.path.join(folder, "house.ifc")
    t0 = time.time()
    t, err = call("export", op="ifc", path=ifc, selection="all")
    print("   export op=ifc: %.2f s\n   %s" % (time.time() - t0, t.replace("\n", "\n   ")))
    check(not err and os.path.exists(ifc) and os.path.getsize(ifc) > 2000, "export op=ifc writes the file", t)
    check("IFC4" in t and "4 IfcWall" in t and "1 IfcDoor" in t and "1 IfcWindow" in t and "1 IfcSlab" in t and "1 IfcColumn" in t and "1 IfcSpace" in t and
          "IfcBuildingElementProxy" not in t, "the answer: 4 walls, a door, a window, a slab, a column, a space (the room, once)", t)
    check("Level 1 at 0" in t and "Level 2 at 3000" in t and "the model's levels" in t, "the storeys are the model's levels", t)
    check("Left out:" in t and "a curve" in t, "the line is left out and said", t)
    check("it matches" in t, "the file is read back and matches", t)
    head = open(ifc, encoding="utf-8", errors="replace").read()
    check(head.startswith("ISO-10303-21;") and "FILE_SCHEMA(('IFC4'))" in head and "'Sophicfire'" in head, "the file is IFC4 and names Sophicfire as its origin", head[:400])
    check("IFCCOLUMN(" in head and "'Column C1'" in head and "IFCMATERIAL('ConcreteC30'" in head and "'Pset_ColumnCommon'" in head and "IFCBOOLEAN(.T.)" in head,
          "the column: its class, name, material and property are in the file")

    t, err = call("export", op="ifc", path=os.path.join(folder, "old"), selection="all", schema="IFC2X3")
    old = os.path.join(folder, "old.ifc")
    check(not err and os.path.exists(old) and "IFC2X3" in t and "it matches" in t, "schema=IFC2X3 adds .ifc, writes and matches", t)
    check("FILE_SCHEMA(('IFC2X3'))" in open(old, encoding="utf-8", errors="replace").read(2000), "the file says IFC2X3")
    t, err = call("export", op="ifc", path=os.path.join(folder, "bad.ifc"), selection="all", schema="IFC5")
    check(err and "IFC4 (the default) or IFC2X3" in t and not os.path.exists(os.path.join(folder, "bad.ifc")), "a schema that is not one is refused, nothing written", t)
    t, err = call("export", op="ifc", path=os.path.join(folder, "bad.step"), selection="all")
    check(err and "writes .ifc, not .step" in t, "op=ifc with a .step path is refused", t)
    t, err = call("export", op="ifc", path=os.path.join(folder, "line.ifc"), selection=[line])
    check(err and "Nothing to write" in t and not os.path.exists(os.path.join(folder, "line.ifc")), "only a line: nothing written, and why", t)
    t, err = call("export", op="ifc", path="/tmp/outside_files_%d.ifc" % os.getpid(), selection="all")
    check(err and not os.path.exists("/tmp/outside_files_%d.ifc" % os.getpid()), "a path outside the folder given with --files is refused", t)

    # The Export command with an .ifc path (a file command).
    call("select", ids=[cyl])
    cmd_ifc = os.path.join(folder, "by_command.ifc")
    t = run("Export " + cmd_ifc)
    check(os.path.exists(cmd_ifc) and "it matches" in t and "1 IfcColumn" in t, "Export <path>.ifc on the selection", t)

    # ---- Back in: the model emptied, the file imported
    g, _ = call("get_object", id=cyl)
    mm = re.search(r'"volume":\s*([0-9.eE+-]+)', g)
    cyl_volume = float(mm.group(1)) if mm else -1
    run("SelAll")
    run("Delete")
    check(len(objects()) == 0, "the model emptied", objects())
    t0 = time.time()
    t = run("Import " + ifc)
    print("   Import house.ifc: %.2f s\n   %s" % (time.time() - t0, t.replace("\n", "\n   ")))
    obs = objects()
    check("Imported 9 elements" in t and "IFC4" in t and "written by Sophicfire" in t, "Import: 9 elements from an IFC4 file written by Sophicfire", t)
    check("4 IfcWall" in t and "1 IfcDoor" in t and "1 IfcWindow" in t and "1 IfcSlab" in t and "1 IfcColumn" in t and "1 IfcSpace" in t, "the classes are counted", t)
    check("Storeys: Level 1 at 0, Level 2 at 3000" in t, "the storeys with their elevations", t)
    check(len(obs) == 9, "nine objects in the model", [(o.get("id"), o.get("name"), o.get("layer")) for o in obs])
    by_class = {}
    for o in obs:
        g, _ = call("get_object", id=o["id"])
        cls = re.search(r'"ifc_class":\s*"([^"]*)"', g)
        by_class.setdefault(cls.group(1) if cls else "?", []).append(g)
    check(sorted(by_class) == ["IfcColumn", "IfcDoor", "IfcSlab", "IfcSpace", "IfcWall", "IfcWindow"], "each object carries its class as user text", sorted(by_class))
    space = (by_class.get("IfcSpace") or [""])[0]
    check('"Hall"' in space and re.search(r'"layer_on":\s*false', space) and re.search(r'"layer_path":\s*"Level 1::Space"', space) and "dnurbs.room_volume" not in space and
          "switched off" in t, "the room came back as the space Hall on Level 1 > Space, a layer that is switched off", space[:700])
    col = (by_class.get("IfcColumn") or [""])[0]
    check('"Column C1"' in col and "Pset_ColumnCommon.LoadBearing" in col and "ConcreteC30" in col and re.search(r'"ifc_storey":\s*"Level 1"', col),
          "the column: its name, property, material and storey came back", col[:900])
    mm = re.search(r'"volume":\s*([0-9.eE+-]+)', col)
    v = float(mm.group(1)) if mm else -1
    check(cyl_volume > 0 and abs(v - cyl_volume) < 0.01 * cyl_volume and v <= cyl_volume, "the column's volume %.6g against the cylinder's %.6g (triangles: a little under)" % (v, cyl_volume), col[:600])
    wall = (by_class.get("IfcWall") or [""])[0]
    check(re.search(r'"closed":\s*true', wall) and "Sophicfire.thickness" in wall and re.search(r'"colour_from":\s*"layer"', wall), "a wall: a closed polysurface with its thickness as a property, its colour its sublayer's", wall[:900])
    mm = re.search(r'"layer_path":\s*"([^"]*)"', wall)
    check(mm and mm.group(1) == "Level 1::Wall", "the walls are on Level 1 > Wall", wall[:600])

    # ---- A file that is not IFC: refused, the model left alone
    n = len(objects())
    bad = os.path.join(folder, "notifc.ifc")
    with open(bad, "w") as fh:
        fh.write("this is not an IFC file\n")
    t, _ = call("run_command", command="Import " + bad)
    check("Nothing was imported" in t and len(objects()) == n, "a file that is not IFC: refused with the reason, the model as it was", t)
    t, _ = call("run_command", command="Import " + os.path.join(folder, "nosuch.ifc"))
    check("There is no file" in t and len(objects()) == n, "a file that is not there: said, the model as it was", t)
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
