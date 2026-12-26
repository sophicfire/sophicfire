# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card STEP-IGES (docs/commands/step_iges.md): STEP and IGES through MCP, live in a test instance of its own (socket
/tmp/fstepiges.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog
stops it above 1.5 GB or when one call takes more than 90 s. Every file is inside the scratch folder.
Headless, Modeling: export op=step refused (it needs Full).
Headless, Full (the scratch folder given with --files): a named box, a named cylinder, a line and a mesh; export op=step
and op=iges (the read-back check, the mesh left out and said, the ending added, schema=AP242, a wrong schema and a wrong
ending refused); the model emptied and the files brought back with run_command "Import ..." (counts, closed, volumes,
names); a file that is not STEP refused and the model left alone; only a mesh: nothing written; the Export command with a
.step path; the guide and the tool's description.
    python3 tests/mcp/test_step_iges_live.py [app] [scratch folder]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnstep-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fstepiges.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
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


try:
    # ---- Modeling: refused
    folder = start("modeling", "Modeling")
    t, err = call("export", op="step", path=os.path.join(folder, "x.step"), selection="all")
    check(err and "Full" in t, "Modeling: export op=step refused, it needs Full", t)
    r = m.rpc("tools/list", {})
    desc = [x for x in r.get("result", {}).get("tools", []) if x["name"] == "export"][0]
    check("step" in desc["inputSchema"]["properties"]["op"]["enum"] and "iges" in desc["inputSchema"]["properties"]["op"]["enum"] and
          "schema" in desc["inputSchema"]["properties"], "tools/list: export has op=step, op=iges and schema", desc["inputSchema"]["properties"]["op"])
    check("export op=step|iges" in m.instructions and "topic=cad_files" in m.instructions, "the instructions say how to write and read STEP and IGES")
    t, err = call("get_guide", topic="cad_files")
    check(not err and "export op=step path=" in t and "Import /whole/path/part.step" in t and "it differs" in t, "get_guide topic=cad_files", t[:400])
    t, err = call("describe_tool", name="export")
    check(not err and "op=step" in t and "op=iges" in t and "AP242" in t, "describe_tool export says op=step, op=iges, the schemas", t[:600])
    stop_instance()

    # ---- Full, headless, files in its --files folder
    folder = start("full", "Full")
    run("Box 0,0,0 10,20,0 5")
    box = newest()
    call("name_object", id=box, name="base")
    run("Cylinder 30,0,0 4 12")
    cyl = newest()
    call("name_object", id=cyl, name="post")
    run("Line 0,-10,0 30,-10,0")
    line = newest()
    run("MeshBox XFaces=2 YFaces=2 ZFaces=2 0,50,0 5,55,0 5")
    mesh = newest()
    run("SelNone")
    check(len(objects()) == 4, "the model: a box, a cylinder, a line and a mesh", objects())

    step = os.path.join(folder, "part.step")
    t0 = time.time()
    t, err = call("export", op="step", path=step, selection="all")
    print("   export op=step: %.2f s\n   %s" % (time.time() - t0, t.replace("\n", "\n   ")))
    check(not err and os.path.exists(step) and os.path.getsize(step) > 1000, "export op=step writes the file", t)
    check("Exported 3 objects" in t and "2 closed polysurfaces" in t and "1 curve" in t and "STEP AP214" in t, "the answer: 3 objects, 2 closed, 1 curve, AP214", t)
    check("Left out: 1 x a mesh" in t, "the mesh is left out and said", t)
    check("it matches" in t and "read back: matches" in t, "the file is read back and matches", t)
    head = open(step, encoding="utf-8", errors="replace").read(3000)
    check("ISO-10303-21" in head and "Sophicfire" in head, "the file is STEP and names Sophicfire as its origin", head[:400])

    t, err = call("export", op="iges", path=os.path.join(folder, "part"), selection=[box, cyl, line])
    igs = os.path.join(folder, "part.igs")
    print("   export op=iges:\n   %s" % t.replace("\n", "\n   "))
    check(not err and os.path.exists(igs) and "IGES 5.3" in t and "it matches" in t, "export op=iges adds .igs, writes and matches", t)

    t, err = call("export", op="step", path=os.path.join(folder, "p242.stp"), selection=[box], schema="AP242")
    check(not err and "STEP AP242" in t and "it matches" in t and os.path.exists(os.path.join(folder, "p242.stp")), "schema=AP242 into a .stp", t)
    t, err = call("export", op="step", path=os.path.join(folder, "bad.step"), selection=[box], schema="AP999")
    check(err and "AP214" in t and not os.path.exists(os.path.join(folder, "bad.step")), "a schema that is not one is refused, nothing written", t)
    t, err = call("export", op="step", path=os.path.join(folder, "bad.obj"), selection=[box])
    check(err and ".step or .stp" in t, "op=step with an .obj path is refused", t)
    t, err = call("export", op="step", path=os.path.join(folder, "mesh.step"), selection=[mesh])
    check(err and "Nothing was written" in t and not os.path.exists(os.path.join(folder, "mesh.step")), "only a mesh: nothing written, and why", t)
    t, err = call("export", op="step", path="/tmp/outside_files_%d.step" % os.getpid(), selection=[box])
    check(err and not os.path.exists("/tmp/outside_files_%d.step" % os.getpid()), "a path outside the folder given with --files is refused", t)

    # The Export command with a .step path (a file command).
    call("select", ids=[box, cyl])
    cmd_step = os.path.join(folder, "by_command.step")
    t = run("Export " + cmd_step)
    check(os.path.exists(cmd_step) and "it matches" in t, "Export <path>.step on the selection", t)

    # ---- Back in: the model emptied, the files imported
    before = {o["id"]: o for o in objects()}
    vol = {}
    for i, name in ((box, "base"), (cyl, "post")):
        g, _ = call("get_object", id=i)
        mm = re.search(r'"volume":\s*([0-9.eE+-]+)', g)
        vol[name] = float(mm.group(1)) if mm else -1
    check(abs(vol["base"] - 1000) < 1e-6 and abs(vol["post"] - 603.18579) < 1e-3, "the model's volumes (1000 and 603.186)", vol)
    for path, kind in ((step, "STEP AP214"), (igs, "IGES")):
        run("SelAll")
        run("Delete")
        check(len(objects()) == 0, "the model emptied")
        t0 = time.time()
        t = run("Import " + path)
        print("   Import %s: %.2f s\n   %s" % (os.path.basename(path), time.time() - t0, t.replace("\n", "\n   ")))
        obs = objects()
        check("Imported 3 objects" in t and kind in t and "2 closed polysurfaces" in t and "1 curve" in t, "Import %s: 3 objects, 2 closed, 1 curve" % os.path.basename(path), t)
        check("as the model" in t and "2 names" in t, "the answer says the unit and the names", t)
        check(len(obs) == 3, "three objects in the model", obs)
        got = {}
        for o in obs:
            g, _ = call("get_object", id=o["id"])
            name = re.search(r'"name":\s*"([^"]*)"', g)
            mm = re.search(r'"volume":\s*([0-9.eE+-]+)', g)
            closed = re.search(r'"closed":\s*(true|false)', g)
            if name and name.group(1):
                got[name.group(1)] = (float(mm.group(1)) if mm else -1, closed.group(1) if closed else "?")
        check(set(got) == {"base", "post"}, "the names came back", got)
        for name in ("base", "post"):
            v, c = got.get(name, (-1, "?"))
            check(c == "true" and abs(v - vol[name]) <= 1e-6 * vol[name], "%s: closed, volume %.9g (the model's %.9g)" % (name, v, vol[name]), got)

    # ---- A file that is not STEP: refused, the model left alone
    n = len(objects())
    bad = os.path.join(folder, "notstep.step")
    with open(bad, "w") as fh:
        fh.write("this is not a STEP file\n")
    t, _ = call("run_command", command="Import " + bad)
    check("Nothing was imported" in t and len(objects()) == n, "a file that is not STEP: refused with the reason, the model as it was", t)
    t, _ = call("run_command", command="Import " + os.path.join(folder, "nosuch.igs"))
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
