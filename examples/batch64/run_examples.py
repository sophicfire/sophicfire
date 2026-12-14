#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 64E (docs/commands/batch64_music_space.md "64E"): the four batch-64 examples, each built in a test instance of
its own through MCP and checked. Every one reads a score (read_music op=read), builds a node graph of its own file
(nodes op=build: facade.json, sequence.json, pattern.json, ring.json), bakes it and checks what came out; the graph is
saved as OUT/<name>/<name>.dnnodes for the node editor. They are examples, not recipes: change the numbers or the
mapping nodes and build again.

  facade    BWV 846 bars 1-16 of the 32 encoded (bwv846.musicxml): a 64 m facade, every note an opening in its
            pitch's row, a pilaster at every bar line
  sequence  the rondo (rondo.musicxml): its form A B A C A as a sequence of five buildings, entrance - development -
            climax (C, the densest) - return, along an arc
  pattern   the motif and its variations (motif.musicxml): one copy of a base shape per statement, mirrored, reversed
            and scaled as the variation, cut into a framed tracery panel with two staff rails, raised as a relief
  ring      the same motif round a ring (millimetres): its statements bent round a band (tracery.map ring) between
            two rims, and every note of the piece on a circle (music.map_time circle), a block as long as the note
            standing out as far as its pitch

    python3 examples/batch64/run_examples.py OUT [facade sequence pattern ring] [--app APP] [--shots DIR]

OUT is a folder of your own: each example gets OUT/<name>/ (the score is copied there; the headless instance may read
only there). Every instance has its own socket (/tmp/f64e.sock), a scratch settings folder and a scratch Claude Desktop
config; one runs at a time; a watchdog stops it above 1.5 GB or when one call takes over 90 s.
--shots DIR: a window instance builds each example again for shaded pictures (form64e_<name>*.png).
"""
import base64
import json
import os
import shutil
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

SOCK = "/tmp/f64e.sock"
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
        self.folder = folder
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

    def must(self, tool, **args):
        t, err = self.call(tool, **args)
        if err:
            raise SystemExit("%s %s failed:\n%s" % (tool, json.dumps(args, ensure_ascii=False)[:300], t[:1500]))
        return t

    def ask(self, req):
        self.dog.call_started = time.time()
        try:
            return evallib.ask(SOCK, req, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None

    def run(self, line):
        self.ask({"cmd": "run", "text": line})
        evallib.wait_idle(SOCK, 60)

    def shot(self, path, view="Perspective"):
        self.run("SelNone")
        self.run("ZoomExtents All")
        r = self.ask({"cmd": "screenshot", "view": view, "display": "shaded"})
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
            try:  # a window instance stopped leaves its socket file behind
                os.remove(SOCK)
            except OSError:
                pass


# ----------------------------------------------------------------------------------------------------- one example
def spec_of(name):
    with open(os.path.join(HERE, name + ".json"), encoding="utf-8") as f:
        return json.load(f)


def build(s, name):
    """Reads the score, builds the graph, bakes what the spec names. Returns {node.output: count baked}."""
    spec = spec_of(name)
    score = os.path.join(s.folder, spec["score"] + ".musicxml")
    shutil.copy(os.path.join(HERE, spec["score"] + ".musicxml"), score)
    t = s.must("read_music", op="read", path=score, name=spec["score"])
    print("   " + t.split("\n")[0])
    t = s.must("nodes", op="build", clear=True, nodes=spec["nodes"], links=spec["links"])
    errors = [n for n in s.ask({"cmd": "nodes", "op": "state"}).get("nodes", []) if n.get("error")]
    if errors:
        raise SystemExit("node errors: " + json.dumps(errors, ensure_ascii=False)[:1500])
    if s.inst.headless:  # with a window, saving asks the user once (nobody sits at a test instance)
        s.call("nodes", op="save", path=os.path.join(s.folder, name + ".dnnodes"))
    baked = {}
    for b in spec["bake"]:
        req = {"cmd": "nodes", "op": "bake", "ids": [b["id"]]}
        if b.get("out"):
            req["out"] = b["out"]
        r = s.ask(req)
        if not r.get("ok"):
            raise SystemExit("bake %s failed: %s" % (json.dumps(b), json.dumps(r)[:600]))
        baked["%s.%s" % (b["id"], b.get("out", ""))] = r.get("baked", 0)
    s.ask({"cmd": "nodes", "op": "close"})
    return spec, baked


def shown(s):
    return [o for o in evallib.ask(SOCK, {"cmd": "scene"}).get("objects", []) if not o.get("hidden")]


def check(spec, baked, objs):
    """The spec's expected counts, and every baked object valid."""
    ok = True
    for key, want in spec.get("expect", {}).items():
        got = baked.get(key)
        good = got == want if isinstance(want, int) else (got is not None and want[0] <= got <= want[1])
        print("   %s %s: %s (want %s)" % ("ok" if good else "NOT ok", key, got, want))
        ok = ok and good
    lo = [min(o["min"][k] for o in objs) for k in range(3)] if objs else None
    hi = [max(o["max"][k] for o in objs) for k in range(3)] if objs else None
    print("   %d objects shown, extent %s .. %s" % (len(objs), lo, hi))
    if spec.get("extent") and objs:
        elo, ehi, tol = spec["extent"]["min"], spec["extent"]["max"], spec["extent"].get("tol", 1)
        good = all(abs(lo[k] - elo[k]) <= tol and abs(hi[k] - ehi[k]) <= tol for k in range(3))
        print("   %s extent (want %s .. %s)" % ("ok" if good else "NOT ok", elo, ehi))
        ok = ok and good
    return ok


EXAMPLES = ["facade", "sequence", "pattern", "ring"]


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
    names = argv[1:] or EXAMPLES
    failed = []
    for name in names:
        print("== %s" % name, flush=True)
        s = Session(app, os.path.join(out, name), "Full", True)
        try:
            spec, baked = build(s, name)
            if not check(spec, baked, shown(s)):
                failed.append(name)
        finally:
            s.close()
        if shots:
            os.makedirs(shots, exist_ok=True)
            s = Session(app, os.path.join(out, name + "-window"), "Full", False)
            try:
                spec, _ = build(s, name)
                for view in spec.get("views", ["Perspective"]):
                    s.shot(os.path.join(shots, "form64e_%s%s.png" % (name, "" if view == "Perspective" else "_" + view.lower())), view)
            finally:
                s.close()
    print("FAILED: " + ", ".join(failed) if failed else "all examples built and checked")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
