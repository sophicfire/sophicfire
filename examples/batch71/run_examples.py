#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 71G (docs/commands/batch71_blender_unreal.md "71G"): the three batch-71 examples, built in a test instance of
their own through MCP and checked with Sophicfire's own readers (no Blender, no Unreal):

  tower   a 45C rule building (tower_usd.txt) exported to USD: OUT/tower/tower.usda
  ring    a ring with a stone in a bezel (ring_gltf.txt) exported to glTF: OUT/ring/ring.glb
  tool    a node graph (lift_tool.dnnodes) saved as the command LiftScale and run three times (lift_tool_runs.txt),
          then exported to USD: OUT/tool/lift_tool.usda

    python3 examples/batch71/run_examples.py OUT [tower ring tool] [--app APP] [--shots DIR]

OUT is a folder of your own: each example gets OUT/<name>/ for its instance's settings and its files (the instance is
headless and may write only there). Every instance has its own socket (/tmp/f71g.sock), a scratch settings folder and a
scratch Claude Desktop config; one runs at a time; a watchdog stops it above 1.5 GB or when one call takes over 90 s.
--shots DIR: a window instance builds each example again for a shaded picture (form71g_<name>.png).
"""
import base64
import json
import os
import re
import struct
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

SOCK = "/tmp/f71g.sock"
LIMIT_MB, LIMIT_S = 1500, 90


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
                print("WATCHDOG: stopping the instance (%.0f MB, call over %d s: %s)" % (mb, LIMIT_S, bool(over)), flush=True)
                self.inst.proc.kill()
            time.sleep(0.25)


class Session:
    """One test instance and its MCP client."""

    def __init__(self, app, folder, tier, headless):
        os.makedirs(folder, exist_ok=True)
        self.inst = evallib.Instance(app, SOCK, folder, tier=tier, headless=headless).start()
        self.dog = Watchdog(self.inst)
        self.mcp = evallib.Mcp(app, SOCK, folder)

    def call(self, tool, **args):
        self.dog.call_started = time.time()
        try:
            r = self.mcp.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
        return text, bool(res.get("isError")) or "error" in r

    def run(self, line):
        t, err = self.call("run_command", command=line)
        if err:
            raise SystemExit("run_command %s failed:\n%s" % (line, t[:1200]))
        return t

    def lines(self, path):
        """A command file's lines, played one by one as ReadCommandFile would (comments left out)."""
        for line in open(path, encoding="utf-8"):
            line = line.strip()
            if line and not line.startswith("#"):
                self.run(line)

    def shot(self, path):
        self.run("Zoom Extents")
        r = evallib.ask(SOCK, {"cmd": "screenshot", "view": "Perspective", "display": "shaded"}, timeout=LIMIT_S)
        if r.get("png"):
            with open(path, "wb") as f:
                f.write(base64.b64decode(r["png"]))
            print("   picture: " + path)
        else:
            print("   no picture: %s" % r.get("error"))

    def close(self):
        try:
            self.mcp.close()
        finally:
            self.dog.stop_flag = True
            print("   peak memory %.0f MB" % self.dog.peak, flush=True)
            if self.inst.headless:
                self.inst.quit()
            self.inst.stop()


# ------------------------------------------------------------------------------------------- the files, read again
def glb_ok(path):
    """The .glb header and its two chunks, by the glTF 2.0 specification."""
    data = open(path, "rb").read()
    magic, version, length = struct.unpack_from("<4sII", data, 0)
    jlen, jtype = struct.unpack_from("<II", data, 12)
    doc = json.loads(data[20:20 + jlen].decode("utf-8"))
    ok = magic == b"glTF" and version == 2 and length == len(data) and jtype == 0x4E4F534A
    return ok, "glb %d bytes, %d meshes, %d nodes, asset %s" % (len(data), len(doc.get("meshes", [])), len(doc.get("nodes", [])),
                                                                 doc.get("asset", {}).get("version"))


def usda_ok(path):
    text = open(path, encoding="utf-8").read()
    ok = text.startswith("#usda 1.0") and 'upAxis = "Z"' in text and "metersPerUnit = 1" in text
    return ok, "usda %d bytes, %d meshes, %d instanceable" % (len(text.encode("utf-8")), len(re.findall(r'\bdef Mesh\b', text)),
                                                            text.count("instanceable = true"))


def export(s, op, path):
    t, err = s.call("export", op=op, path=path, selection="all")
    print("   export: " + t.split("\n")[0])
    for line in t.split("\n")[1:]:
        if "Read back" in line or "differ" in line.lower():
            print("   " + line.strip())
    good = not err and "match" in t and os.path.exists(path)
    ok, what = (glb_ok if op == "gltf" else usda_ok)(path) if os.path.exists(path) else (False, "no file")
    print("   read again here: %s (%s)" % (what, "ok" if ok else "NOT ok"))
    return good and ok


# ------------------------------------------------------------------------------------------------------ the examples
def build_tower(s):
    s.lines(os.path.join(HERE, "tower_usd.txt"))


def build_ring(s):
    s.lines(os.path.join(HERE, "ring_gltf.txt"))


def build_tool(s):
    s.lines(os.path.join(HERE, "lift_tool_boxes.txt"))
    t, err = s.call("nodes", op="paste", text=open(os.path.join(HERE, "lift_tool.dnnodes"), encoding="utf-8").read())
    if err:
        raise SystemExit("nodes op=paste: " + t[:800])
    t, err = s.call("nodes", op="save_tool", command="LiftScale", name="Lift and scale", name_zh="抬高放大",
                    description="Scales the picked objects about the origin by Size and lifts them by Height.",
                    menu="Tools", toolbar=True)
    if err:
        raise SystemExit("nodes op=save_tool: " + t[:800])
    print("   saved: " + t.split("\n")[0])
    s.call("nodes", op="close")
    s.lines(os.path.join(HERE, "lift_tool_runs.txt"))


EXAMPLES = {
    "tower": (build_tower, "usd", "tower.usda"),
    "ring": (build_ring, "gltf", "ring.glb"),
    "tool": (build_tool, "usd", "lift_tool.usda"),
}


def main():
    argv = list(sys.argv[1:])
    app, shots = evallib.default_app(), None
    if "--app" in argv:
        i = argv.index("--app")
        app = argv[i + 1]
        del argv[i:i + 2]
    if "--shots" in argv:
        i = argv.index("--shots")
        shots = argv[i + 1]
        del argv[i:i + 2]
    if not argv:
        raise SystemExit(__doc__)
    out = os.path.abspath(argv[0])
    names = argv[1:] or list(EXAMPLES)
    failed = []
    for name in names:
        build, op, file = EXAMPLES[name]
        print("== %s" % name, flush=True)
        folder = os.path.join(out, name)
        s = Session(app, folder, "Full", True)
        try:
            build(s)
            scene = [o for o in evallib.ask(SOCK, {"cmd": "scene"}).get("objects", []) if not o.get("hidden")]
            print("   %d objects shown" % len(scene))
            if not export(s, op, os.path.join(folder, file)):
                failed.append(name)
        finally:
            s.close()
        if shots:
            os.makedirs(shots, exist_ok=True)
            s = Session(app, os.path.join(out, name + "-window"), "Modeling", False)
            try:
                build(s)
                s.run("SelNone")
                s.shot(os.path.join(shots, "form71g_%s.png" % name))
            finally:
                s.close()
    print("FAILED: " + ", ".join(failed) if failed else "all examples exported and read back the same")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
