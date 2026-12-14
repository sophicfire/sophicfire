# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39P (docs/commands/batch39_plan.md §39P): the user's node graph rebuilt through MCP, live in a test instance of
Sophicfire of its own (own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

Pick from Model (the 20 curves) -> Explode Curve -> MeshFromLines (command node) -> Face Frames (2.8, not by ratio)
-> Thicken Mesh (1.71). Checked: without Flatten the command node's error says its input has 20 branches and to
Flatten it; with the link flattened the mesh is 18 triangles, Thicken gives a closed mesh with no warning; baked, the
object is a closed mesh whose volume is positive (faces out) and `check` finds no faces through each other.

    python3 tests/mcp/test_batch39p_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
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

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39p-")
sock = "/tmp/p39-%d.sock" % os.getpid()  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90

BOTTOM = [(-14.0808, 27.8446, 0), (-36.0958, 6.38155, 0), (-7.0886, -20.3465, 0), (25.6099, -11.9739, 0), (34.9174, 12.0922, 0),
          (25.156, 27.3672, 0)]
TOP = [(-14.0808, 38.0194, 10.4023), (-55.4034, 6.38155, 26.1098), (-7.0886, -20.3465, 22.4975), (25.6099, -23.4911, 23.0574),
       (49.9742, 12.0922, 24.5574), (25.156, 37.049, 26.1098)]
APEX = (6.09569, 12.9857, 27.775)
LINES = [(TOP[3], BOTTOM[2]), (TOP[3], BOTTOM[3]), (TOP[4], BOTTOM[4]), (BOTTOM[3], TOP[4]), (TOP[5], BOTTOM[4]), (TOP[5], BOTTOM[5]),
         (TOP[0], BOTTOM[0]), (TOP[1], BOTTOM[1]), (TOP[2], BOTTOM[2]), (TOP[2], BOTTOM[1]), (BOTTOM[1], TOP[0]), (TOP[0], BOTTOM[5])]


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


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r


def rows(text):
    out = []
    for line in text.splitlines():
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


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

    graph = {"clear": True,
             "nodes": [{"name": "pick", "kind": "model.pick", "refs": {"object_ids": ids}},
                       {"name": "ex", "kind": "curve.explode"},
                       {"name": "mfl", "kind": "cmd:mesh.mesh_from_lines"},
                       {"name": "fr", "kind": "mesh.frame", "set": {"Width": 2.8, "By Ratio": False}},
                       {"name": "th", "kind": "mesh.thicken", "set": {"Distance": 1.71, "Both Sides": False}, "watch": "Mesh"}],
             "links": ["pick.Geometry -> ex.Curve", "ex.Segments -> mfl.Geometry", "mfl.Result -> fr.Mesh", "fr.Mesh -> th.Mesh"]}
    t, err = call("nodes", op="build", **graph)
    print("---- build, no Flatten\n" + "\n".join("   | " + l for l in t.splitlines()[:30]))
    check("20 branches" in t and "Flatten Geometry" in t, "item 1: the command node's error says 20 branches and to Flatten Geometry", t[:1500])

    t, err = call("nodes", op="build", links=["ex.Segments -> mfl.Geometry [flatten]"])
    print("---- build, flattened\n" + "\n".join("   | " + l for l in t.splitlines()[:30]))
    t, err = call("nodes", op="state")
    st = {r.get("props", {}).get("name", ""): r for r in rows(t)}
    th = json.dumps(st.get("th", {}))
    mfl = json.dumps(st.get("mfl", {}))
    check("error" not in st.get("mfl", {}) and "error" not in st.get("th", {}), "flattened: MeshFromLines and Thicken compute", mfl[:600] + "\n" + th[:600])
    check("warning" not in th.lower(), "Thicken gives no warning (no edges of three faces, no faces turned or cut back)", th[:800])

    before = set(int(r["id"]) for r in rows(call("get_scene")[0]) if "id" in r)
    t, err = call("nodes", op="bake", ids=[st.get("th", {}).get("id", 0)])
    after = [int(r["id"]) for r in rows(call("get_scene")[0]) if "id" in r]
    new = [i for i in after if i not in before]
    check(len(new) == 1, "baked: one object", t[:400])
    if new:
        o, _ = call("get_object", id=new[0])
        print("---- baked object\n" + "\n".join("   | " + l for l in o.splitlines()[:25]))
        vol = re.search(r'"volume":\s*(-?[0-9.]+)', o)
        check(re.search(r'"closed":\s*true', o) and vol and float(vol.group(1)) > 0, "the baked mesh is closed and its volume positive (faces out)", o[:800])
        c, _ = call("check", ids=[new[0]], checks=["valid", "closed", "printable"])
        print("---- check\n" + "\n".join("   | " + l for l in c.splitlines()[:20]))
        check("3 passed, 0 failed" in c and "consistent, facing out" in c and re.search(r'"none found","pass":true,"test":"self_intersection"', c),
              "check printable: closed, facing out, no faces through each other", c[:1500])
finally:
    print("peak memory %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    check(not dog.killed, "the watchdog did not have to stop the instance")
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
