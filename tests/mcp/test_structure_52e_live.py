# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 52E (docs/commands/batch52_structure.md, "52E"): the structure tool and the structure diagrams live. A dome, a
freeform roof, a hyperbolic paraboloid and a box made by run_command; structure op=systems (the works with a line on why),
suggest, funicular, compare (in memory: nothing added; then draw=true), layout (one undo step), diagram (steps, axon,
section, plan, views, compare) written as .png / .svg and answered as a picture; the gate (Read Only may suggest, compare
and draw in memory, not lay out); the guide topic and its MCP example. A test instance of its own (socket
/tmp/sf52e.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it
above 1.5 GB, when one call takes more than 90 s or after 90 s with no call. The pictures go to the shots folder.

    python3 tests/mcp/test_structure_52e_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn52e-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf52e.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after IDLE_S with no call."""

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
            busy = self.call_started and time.time() - self.call_started > LIMIT_S
            idle = not self.call_started and time.time() - self.last > IDLE_S
            if (mb > LIMIT_MB or busy or idle) and self.inst.proc and self.inst.proc.poll() is None:
                print("watchdog: stopping the test instance (%.0f MB%s%s)" % (mb, ", a call too long" if busy else "", ", idle" if idle else ""))
                self.inst.proc.kill()
            time.sleep(0.25)


def start(tier):
    inst = evallib.Instance(app, sock, os.path.join(scratch, tier), tier=tier).start()
    return inst, Watchdog(inst), evallib.Mcp(app, sock, os.path.join(scratch, tier))


inst, dog, m = start("Modeling")


def call_raw(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    return r.get("result", {})


def call(tool, **args):
    res = call_raw(tool, **args)
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(res)[:3000]


def data_of(t):
    i = t.rfind("\n\nJSON:\n")
    return json.loads(t[i + 8:]) if i >= 0 else {}


def objects():
    rows = []
    for line in call("get_scene").splitlines():
        if line.startswith("{"):
            try:
                rows.append(json.loads(line))
            except ValueError:
                pass
    return [r for r in rows if "id" in r]


def clear():
    call("run_command", command="SelAll")
    call("run_command", command="Delete")


def new_ids(t):
    mm = re.search(r"new object ids: \[([^\]]*)\]", t)
    return [int(x) for x in mm.group(1).replace(",", " ").split()] if mm else []


def picture(name, **args):
    """The diagram written as .png and .svg; True when both are there and not tiny."""
    ok = True
    for ext in ("png", "svg"):
        path = os.path.join(shots, "%s.%s" % (name, ext))
        t = call("structure", path=path, **args)
        ok = ok and "written:" in t and os.path.exists(path) and os.path.getsize(path) > 4000
        if not ok:
            print(t[:800])
    return ok


def srf_grid(nu, nv, pts):
    return "SrfPtGrid %d %d " % (nu, nv) + " ".join("%.3f,%.3f,%.3f" % p for p in pts)


def dome():
    t = call("run_command", command="InterpCrv 15,0,0 13.86,0,5.74 10.61,0,10.61 5.74,0,13.86 0,0,15 Enter")
    crv = new_ids(t)
    call("select", ids=crv)
    t = call("run_command", command="Revolve 0,0,0 0,0,10 360")
    d = new_ids(t)
    call("select", ids=crv)
    call("run_command", command="Delete")
    return d


try:
    st = evallib.ask(sock, {"cmd": "state"})
    check(isinstance(st, dict), "the test instance answers", st)
    call("run_command", command="Units Scale=No Meters")

    # ---- the systems and their works
    t = call("structure", op="systems")
    d = data_of(t)
    check(len(d.get("systems", [])) == 16, "op=systems: the 16 systems", t[:400])
    check(all(len(s["references"]) >= 3 and all(r.get("why") for r in s["references"]) for s in d.get("systems", [])),
          "every system has three works or more, each with a line on why")
    t = call("structure", op="systems", system="timber_gridshell_bent")
    check("Multihalle Mannheim" in t and "1975" in t, "op=systems system=: Frei Otto's Mannheim multihalle", t[:400])

    # ---- a dome: ask first (nothing added), then build
    clear()
    dm = dome()
    check(len(dm) == 1, "a dome revolved", dm)
    n0 = len(objects())
    t = call("structure", op="suggest", ids=dm)
    d = data_of(t).get("suggest", {})
    check("Concept only" in t and d.get("candidates"), "op=suggest: candidates and the concept-only line", t[:600])
    cands = [c["system"] for c in d.get("candidates", [])]
    check("regular_skin" in cands, "regular frame + skin always among the candidates", cands)
    check(d.get("features", {}).get("curvature_share", {}).get("positive", 0) > 0.5, "the dome reads as dome", d.get("features"))
    check(all(c.get("references") for c in d.get("candidates", [])), "each candidate with two works", d.get("candidates"))
    t = call("structure", op="funicular", ids=dm)
    f = data_of(t).get("funicular", {})
    check(f.get("reading") in ("small", "medium"), "op=funicular: the dome follows a compression shape (small or medium)", t[:600])
    marks = [x.get("pct") for x in f.get("marks", [])]
    check(len(marks) == len(set(map(str, marks))), "the marks each value once", marks)
    t = call("structure", op="compare", ids=dm)
    d = data_of(t)
    check("leave | out of range" in t and len(d.get("compare", [])) >= 3, "op=compare: the table with leave and out of range", t[:900])
    check(d.get("why_first") and "ranks above" in d["why_first"], "op=compare says why the first ranks above the next", d.get("why_first"))
    check(len(objects()) == n0, "suggest, funicular and compare added nothing to the model")
    check(picture("52e_dome_steps", op="diagram", ids=dm, system="steel_gridshell", kind="steps"), "the dome's step diagram (.png, .svg)")
    check(picture("52e_dome_steps_zh", op="diagram", ids=dm, system="steel_gridshell", kind="steps", zh=True), "and in Chinese")
    for k in ("axon", "section", "plan", "views"):
        check(picture("52e_dome_" + k, op="diagram", ids=dm, system="steel_gridshell", kind=k), "the dome's %s" % k)
    check(picture("52e_dome_compare", op="compare", ids=dm), "the dome's comparison sheet")
    r = call_raw("structure", op="diagram", ids=dm, system="thin_concrete_shell", kind="axon", image=True)
    imgs = [c for c in r.get("content", []) if c.get("type") == "image"]
    texts = "\n".join(c.get("text", "") for c in r.get("content", []) if c.get("type") == "text")
    check(len(imgs) == 1 and "AXON" in texts, "image=true answers the picture", texts[:400])
    check(len(objects()) == n0, "the diagrams added nothing either")
    t = call("structure", op="layout", ids=dm, system="steel_gridshell", solids=False)
    d = data_of(t).get("layout", {})
    check("Quick numbers" in t and d.get("layer", "").startswith("Structure layout::"), "op=layout draws it with its quick numbers", t[:600])
    n1 = len(objects())
    check(n1 > n0 + 20, "the members are in the model", (n0, n1))
    call("undo")
    check(len(objects()) == n0, "one undo takes the layout away", len(objects()))
    call("redo")

    # ---- a freeform roof: steps, compare sheet
    clear()
    rows = [[0, 0, 0, 0, 0], [0, 9, 4, 9, 0], [0, 12, 5, 12, 0], [0, 9, 4, 9, 0], [0, 0, 0, 0, 0]]
    t = call("run_command", command=srf_grid(5, 5, [(10 * i, 6 * j, rows[j][i]) for j in range(5) for i in range(5)]))
    free = new_ids(t)
    t = call("structure", op="funicular", ids=free)
    check(data_of(t).get("funicular", {}).get("reading") in ("medium", "large"), "the freeform roof is off the compression shape", t[:500])
    check(picture("52e_freeform_steps", op="diagram", ids=free, kind="steps"), "the freeform roof's step diagram")
    check(picture("52e_freeform_compare", op="compare", ids=free), "the freeform roof's comparison sheet")
    check(picture("52e_freeform_section", op="diagram", ids=free, kind="section"), "the freeform roof's section")
    t = call("structure", op="compare", ids=free, draw=True, solids=False)
    check("side by side" in t and len(objects()) > 50, "compare draw=true lays them out side by side", t[:400])

    # ---- a hypar: tension and compression lines
    clear()
    t = call("run_command", command="SrfPt -14,-14,8 14,-14,0 14,14,8 -14,14,0")
    sad = new_ids(t)
    t = call("structure", op="diagram", ids=sad, system="hypar_shell", kind="steps")
    d = data_of(t).get("diagram", {})
    check(d.get("tension_lines", 0) >= 4 and d.get("force_lines", 0) > d.get("tension_lines", 0), "the saddle: tension and compression lines", d)
    check(picture("52e_hypar_steps", op="diagram", ids=sad, system="hypar_shell", kind="steps"), "the hypar's step diagram")

    # ---- a box: the frame inside, the form see-through
    clear()
    t = call("run_command", command="Box 0,0,0 30,20,0 9")
    bx = new_ids(t)
    t = call("structure", op="funicular", ids=bx)
    check(data_of(t).get("funicular", {}).get("reading") == "large", "the box roof is far from a compression shape", t[:400])
    t = call("structure", op="suggest", ids=bx)
    first = (data_of(t).get("suggest", {}).get("candidates") or [{}])[0].get("system")
    check(first == "regular_skin", "large deviation: regular frame + skin first (honest, no forced shell)", first)
    check(picture("52e_box_frame_axon", op="diagram", ids=bx, system="regular_skin", kind="axon"), "the box's frame in axonometric")

    # ---- errors
    t = call("structure", op="layout", ids=[999999])
    check("no object" in t, "an unknown id is said", t)
    t = call("structure", op="diagram", ids=bx, kind="cutaway")
    check("kind is" in t or "enum" in t.lower() or "error" in t.lower(), "an unknown kind is refused", t)
    t = call("structure", op="layout", ids=bx, system="no_such")
    check("no system" in t, "an unknown system is said", t)

    # ---- the guide topic: method, the MCP example runs
    t = call("get_guide", topic="structure")
    check("Read the form first" in t and "honest" in t.lower() and "structure op=compare" in t, "get_guide structure: the method", t[:600])
    clear()
    call("run_command", command="Units Scale=No Millimeters")  # the guide writes millimetres, as a new model has
    guide = json.load(open(os.path.join(HERE, "..", "..", "data", "mcp", "modeling_guide.json")))
    topic = [x for x in guide["topics"] if x["name"] == "structure"][0]
    ex = [e for e in topic["examples"] if e.get("needs") == "MCP"][0]
    ok = True
    made = []

    def mapped(v):
        if isinstance(v, str) and re.fullmatch(r"#\d+", v):
            return made[int(v[1:]) - 1]
        if isinstance(v, list):
            return [mapped(x) for x in v]
        if isinstance(v, dict):
            return {k: mapped(x) for k, x in v.items()}
        return v

    for c in ex["calls"]:
        before = set(o["id"] for o in objects())
        t = call(c["tool"], **mapped(c["arguments"]))
        made += sorted(set(o["id"] for o in objects()) - before)
        ok = ok and not t.startswith("error")
    # Only what it made counts: the hidden design options of compare draw=true above (card 51C) are not cleared.
    check(ok and len(made) == 2, "the guide's MCP example runs and adds only the curve and the dome", "%d objects, made %s, last: %s" % (len(objects()), made, t[:400]))
    m.close()
    inst.stop()
    dog.stop_flag = True

    # ---- Read Only: suggest and diagrams in memory pass, layout is refused
    inst, dog, m = start("Read")
    call("run_command", command="Units Scale=No Meters")
    clear()
    t = call("run_command", command="SrfPt -14,-14,8 14,-14,0 14,14,8 -14,14,0")
    ids = [o["id"] for o in objects()]
    if ids:
        t = call("structure", op="suggest", ids=ids)
        check("Concept only" in t, "Read Only: suggest answers", t[:300])
        t = call("structure", op="layout", ids=ids)
        check("Read Only" in t, "Read Only: layout is refused", t[:300])
    else:
        check("Read Only" in t, "Read Only: run_command refused, so no form (the gate holds)", t[:300])
        t = call("structure", op="systems")
        check(len(data_of(t).get("systems", [])) == 16, "Read Only: op=systems answers", t[:300])
finally:
    dog.stop_flag = True
    try:
        m.close()
    except Exception:  # noqa: BLE001
        pass
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass

print("peak memory %.0f MB" % dog.peak)
print("FAILED %d" % failed if failed else "all passed")
sys.exit(1 if failed else 0)
