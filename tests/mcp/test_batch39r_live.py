# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39R (docs/commands/batch39_plan.md §39R): the user's graph through MCP, live in a test instance of Sophicfire of
its own (own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

Pick from Model (the 20 curves) -> Explode Curve -> MeshFromLines (flattened) -> Face Frames (2.8, not by ratio, Joints
Point and then Node) -> Thicken Mesh (3.31) -> Doo-Sabin / Loop / Catmull-Clark (Level 3, Keep Borders No). Each
result baked and checked (`check` printable and wall); a close view of each is saved when a folder for the pictures is
given (never committed).

    python3 tests/mcp/test_batch39r_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [pictures folder]

An older build without Joints (before the card) runs the Point half only, for the pictures before.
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

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
shots = sys.argv[2] if len(sys.argv) > 2 else ""
scratch = tempfile.mkdtemp(prefix="dn39r-")
sock = "/tmp/r39-%d.sock" % os.getpid()  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90

BOTTOM = [(-14.0808, 27.8446, 0), (-36.0958, 6.38155, 0), (-7.0886, -20.3465, 0), (25.6099, -11.9739, 0), (34.9174, 12.0922, 0),
          (25.156, 27.3672, 0)]
TOP = [(-14.0808, 38.0194, 10.4023), (-55.4034, 6.38155, 26.1098), (-7.0886, -20.3465, 22.4975), (25.6099, -23.4911, 23.0574),
       (49.9742, 12.0922, 24.5574), (25.156, 37.049, 26.1098)]
APEX = (6.09569, 12.9857, 27.775)
LINES = [(TOP[3], BOTTOM[2]), (TOP[3], BOTTOM[3]), (TOP[4], BOTTOM[4]), (BOTTOM[3], TOP[4]), (TOP[5], BOTTOM[4]), (TOP[5], BOTTOM[5]),
         (TOP[0], BOTTOM[0]), (TOP[1], BOTTOM[1]), (TOP[2], BOTTOM[2]), (TOP[2], BOTTOM[1]), (BOTTOM[1], TOP[0]), (TOP[0], BOTTOM[5])]
SCHEMES = [("ds", "mesh.doo_sabin"), ("lp", "mesh.loop"), ("cc", "mesh.catmull_clark")]


def pt(p):
    return ",".join("%g" % c for c in p)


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
        except (subprocess.CalledProcessError, ValueError):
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


def rows(text):
    out = []
    for line in text.splitlines():
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


def scene_ids():
    return [int(r["id"]) for r in rows(call("get_scene")[0]) if "id" in r]


def wall_of(text):
    w = re.search(r'"thinnest":\s*([0-9.eE+-]+)', text)
    return float(w.group(1)) if w else -1.0


results = {}
baked = {}
try:
    ids = []
    for ring in (BOTTOM, TOP):
        t, _ = call("run_command", command="Polyline " + " ".join(pt(p) for p in ring) + " Close")
        ids += [int(x) for x in re.findall(r"new: id (\d+)", t)]
    for p in TOP:
        t, _ = call("run_command", command="Line %s %s" % (pt(APEX), pt(p)))
        ids += [int(x) for x in re.findall(r"new: id (\d+)", t)]
    for a, b in LINES:
        t, _ = call("run_command", command="Line %s %s" % (pt(a), pt(b)))
        ids += [int(x) for x in re.findall(r"new: id (\d+)", t)]
    check(len(ids) == 20, "the user's 20 curves drawn", ids)

    nodes = [{"name": "pick", "kind": "model.pick", "refs": {"object_ids": ids}},
             {"name": "ex", "kind": "curve.explode"},
             {"name": "mfl", "kind": "cmd:mesh.mesh_from_lines"},
             {"name": "fr", "kind": "mesh.frame", "set": {"Width": 2.8, "By Ratio": False}},
             {"name": "th", "kind": "mesh.thicken", "set": {"Distance": 3.31, "Both Sides": False}}]
    links = ["pick.Geometry -> ex.Curve", "ex.Segments -> mfl.Geometry [flatten]", "mfl.Result -> fr.Mesh", "fr.Mesh -> th.Mesh"]
    for name, kind in SCHEMES:
        nodes.append({"name": name, "kind": kind, "set": {"Level": 3, "Keep Borders": False}})
        links.append("th.Mesh -> %s.Mesh" % name)
    t, err = call("nodes", op="build", clear=True, nodes=nodes, links=links)
    print("---- build\n" + "\n".join("   | " + l for l in t.splitlines()[:20]))
    check(not err, "the graph builds", t[:800])

    for joints in ("Point", "Node"):
        if joints == "Node":
            t, err = call("nodes", op="build", nodes=[{"name": "fr", "set": {"Joints": "Node"}}])
            if err or "Joints" not in json.dumps(rows(call("nodes", op="state")[0])):
                print("---- this build has no Joints input: Point only (%s)" % t[:200])
                break
        t, err = call("nodes", op="state")
        st = {r.get("props", {}).get("name", ""): r for r in rows(t)}
        for name in ("fr", "th") + tuple(n for n, _ in SCHEMES):
            check("error" not in st.get(name, {}), "%s joints: %s computes" % (joints, name), json.dumps(st.get(name, {}))[:600])
        print("---- %s joints: thicken %s" % (joints, json.dumps(st.get("th", {}))[:700]))
        for name in ("th",) + tuple(n for n, _ in SCHEMES):
            before = set(scene_ids())
            t, err = call("nodes", op="bake", ids=[st.get(name, {}).get("id", 0)])
            new = [i for i in scene_ids() if i not in before]
            check(len(new) == 1, "%s joints: %s baked as one object" % (joints, name), t[:300])
            if not new:
                continue
            baked[(joints, name)] = new[0]
            # Printable without a wall limit (closed, facing out, nothing through itself); the wall measured apart.
            c, _ = call("check", ids=[new[0]], checks=["printable"])
            printable = '"summary":"printable"' in c.replace(" ", "")
            wall = wall_of(call("check", ids=[new[0]], checks=["wall"])[0])
            results[(joints, name)] = (printable, wall)
            print("   %s %s: printable %s, thinnest wall %.3f" % (joints, name, printable, wall))
            check(printable, "%s joints: %s printable (closed, facing out, nothing through itself)" % (joints, name), c[:1500])

    # The previews off (an empty graph), then each baked object alone, close up, for the pictures.
    call("nodes", op="build", clear=True, nodes=[], links=[])
    if shots:
        os.makedirs(shots, exist_ok=True)
        tag = os.environ.get("R39_TAG", "after")
        everything = scene_ids()
        for (joints, name), oid in baked.items():
            call("run_command", command="Show")
            call("select", ids=[i for i in everything if i != oid])
            call("run_command", command="Hide")
            call("select", ids=[])
            call("set_camera", view="Perspective", eye=[-95, -60, 60], target=[-20, 10, 12])
            t, err, pngs = raw("screenshot", {"view": "Perspective", "max_width": 1100})
            if pngs:
                path = os.path.join(shots, "39r_%s_%s_%s.png" % (tag, joints.lower(), name))
                open(path, "wb").write(pngs[0])
                print("   picture " + path)
        call("run_command", command="Show")
finally:
    print("---- results (joints, node): printable, thinnest wall")
    for k, v in results.items():
        print("   %-6s %-3s %-5s %.3f" % (k[0], k[1], v[0], v[1]))
    print("peak memory %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
