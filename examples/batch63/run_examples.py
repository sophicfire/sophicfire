#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 63D (docs/commands/batch63_pattern_cloth.md "63D"): the five batch-63 cloth examples, each an MCP script
(<name>.json: the calls in order, as an AI client would make them), built in a test instance of its own and checked:

  ring_lantern  the ring reference case (WEINKLE's structure, our own numbers): two rigid square frames, four panels
                round them, 12 seams, an upward force; set as a SubD
  membrane      a four-point tensile membrane: a square with its edges cut in, pinned two high and two low, shrunk 0.95
                so it is taut; the stretch map
  cushion       a soft cushion: two squares sewn round and inflated (Balloon's pressure); set as a SubD
  tablecloth    a cloth dropped onto a table (a top and four legs) and hanging down its sides
  lampshade     a pleated lampshade: six panels gathered onto a small rigid hexagon at the top, sewn to a larger one at
                the bottom; set as a SubD, its patterns cut out to OUT/lampshade/lampshade_patterns.dxf

    python3 examples/batch63/run_examples.py OUT [names] [--app APP] [--shots DIR]

OUT is a folder of your own: each example gets OUT/<name>/ for its instance's settings and its files (the instance is
headless and may write only there). Every instance has its own socket (/tmp/f63d.sock), a scratch settings folder and a
scratch Claude Desktop config; one runs at a time; a watchdog stops it above 1.5 GB or when one call takes over 90 s.
--shots DIR: a window instance builds each example again for a picture in Rendered display (form63d_<name>.png).
The examples are examples: change the sizes, forces and seams; they are not recipes for each kind of thing.
"""
import base64
import json
import os
import re
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

SOCK = "/tmp/f63d.sock"
LIMIT_MB, LIMIT_S = 1500, 90
NAMES = ["ring_lantern", "membrane", "cushion", "tablecloth", "lampshade"]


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

    def ask(self, req):
        self.dog.call_started = time.time()
        try:
            return evallib.ask(SOCK, req, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None

    def objects(self):
        return self.ask({"cmd": "scene"}).get("objects", [])

    def close(self):
        try:
            self.mcp.close()
        finally:
            self.dog.stop_flag = True
            print("   peak memory %.0f MB" % self.dog.peak, flush=True)
            pid = self.inst.proc.pid if self.inst.proc else None
            self.inst.quit()
            self.inst.stop()
            # The socket answers until the process is gone (a window instance takes a moment): wait, 20 tries at most.
            for _ in range(20):
                try:
                    if pid:
                        os.kill(pid, 0)
                except OSError:
                    break
                time.sleep(0.5)


def load(name):
    with open(os.path.join(HERE, name + ".json"), encoding="utf-8") as f:
        return json.load(f)


def play(s, ex, out, window=False):
    """The example's calls in order; the answers of sim, bake, stretch and patterns_out kept by op."""
    said, bad = {}, []
    for c in ex["calls"]:
        args = json.loads(json.dumps(c["args"], ensure_ascii=False).replace("{OUT}", out))
        if window and args.get("op") == "patterns_out":
            args.pop("path", None)  # a window instance has no --files folder: the DXF is written headless only
        t, err = s.call(c["tool"], **args)
        if err:
            bad.append("%s %s: %s" % (c["tool"], json.dumps(args, ensure_ascii=False)[:200], t[:400]))
        if c["tool"] == "cloth" and args.get("op") in ("sim", "bake", "stretch", "patterns_out"):
            said[args["op"]] = t
    return said, bad


def box_of(objs):
    if not objs:
        return None
    return [min(o["min"][k] for o in objs) for k in range(3)], [max(o["max"][k] for o in objs) for k in range(3)]


def cloth_results(s):
    return [o for o in s.objects() if o.get("layer") == "布料" and not (o.get("name") or "").endswith("定形")]


def check(s, name, ex, said, out):
    """[(ok, what, detail)] for the example."""
    items = []
    exp = ex["expect"]
    lst, _ = s.call("cloth", op="list")
    m = re.search(r"(\d+) pattern pieces, (\d+) seams", lst)
    items.append((m is not None and int(m.group(1)) == exp["pieces"] and int(m.group(2)) == exp.get("seams", 0),
                  "%s pieces, %s seams" % (exp["pieces"], exp.get("seams", 0)), lst.split("\n")[0]))
    sim = said.get("sim", "")
    items.append(("FLOWN APART" not in sim and "particles" in sim, "draped (not flown apart)", sim[:300]))
    if exp.get("seams"):
        items.append(("seams: all %d closed" % exp["seams"] in sim, "every seam closed", sim[:600]))
    if exp.get("bake"):
        b = said.get("bake", "")
        mm = re.search(r"(\d+) of (\d+) seam edges creased", b)
        items.append((mm is not None and mm.group(1) == mm.group(2) and int(mm.group(2)) > 0, "set as a SubD, every seam edge creased", b[:300]))
    cloth = box_of(cloth_results(s))
    if name == "tablecloth" and cloth:
        lo, hi = cloth
        items.append((exp["table_top"] < hi[2] < exp["table_top"] + 40, "lies on the table top (its top %.0f)" % hi[2], ""))
        items.append((lo[2] < exp["table_top"] - 150 and lo[0] < -650 and hi[0] > 650 and lo[1] < -450 and hi[1] > 450,
                      "hangs down every side (lowest %.0f, x %.0f..%.0f, y %.0f..%.0f)" % (lo[2], lo[0], hi[0], lo[1], hi[1]), ""))
    if name == "membrane" and cloth:
        lo, hi = cloth
        items.append((lo[2] > 300 and hi[2] < 700 and hi[2] - lo[2] > 250, "a saddle between the pins (z %.0f..%.0f)" % (lo[2], hi[2]), ""))
        items.append(("Stretch map on" in said.get("stretch", ""), "stretch map", said.get("stretch", "")[:300]))
    if name == "cushion":
        bake = [o for o in s.objects() if (o.get("name") or "").endswith("定形")]
        b = box_of(bake)
        items.append((b is not None and b[1][2] - b[0][2] > 60, "puffed up (%s thick)" % ("%.0f" % (b[1][2] - b[0][2]) if b else "?"), json.dumps(b)))
    if name == "ring_lantern" and cloth:
        lo, hi = cloth
        items.append((hi[0] - lo[0] > 160 and hi[2] > 600, "a lantern between the frames (x %.0f..%.0f, z %.0f..%.0f)" % (lo[0], hi[0], lo[2], hi[2]), ""))
    if name == "lampshade":
        p = said.get("patterns_out", "")
        mm = re.search(r"(\d+) pattern pieces", p)
        items.append((mm is not None and int(mm.group(1)) >= 6, "patterns cut out", p[:300]))
        dxf = os.path.join(out, "lampshade_patterns.dxf")
        items.append((os.path.exists(dxf) and "read back" in p and "INCOMPLETE" not in p, "DXF written and read back", dxf))
    return items


def picture(s, path):
    # The cloth (and the bake, when there is one) alone. The pattern pieces' marks (names, seams) are drawn in every view
    # even with the pieces hidden, so the pieces and their placements are deleted for the picture (the results stay).
    objs = s.objects()
    pieces = [o["id"] for o in objs if o.get("layer") in ("版片", "版片摆放")]
    if pieces:
        s.call("select", ids=pieces)
        s.call("run_command", command="Delete")
    objs = s.objects()
    bake = [o["id"] for o in objs if (o.get("name") or "").endswith("定形")]
    keep = set(bake or [o["id"] for o in cloth_results(s)])
    keep |= {o["id"] for o in objs if o.get("layer") not in ("布料", "裁片")}  # the table
    others = [o["id"] for o in objs if o["id"] not in keep]
    s.call("run_command", command="SelNone")
    if others:
        s.call("select", ids=others)
        s.call("run_command", command="Hide")
    s.call("run_command", command="SelNone")
    s.call("run_command", command="ZoomExtents All")
    evallib.wait_idle(SOCK, 10)
    r = s.ask({"cmd": "screenshot", "view": "Perspective", "display": "rendered"})
    if r.get("png"):
        with open(path, "wb") as f:
            f.write(base64.b64decode(r["png"]))
        print("   picture: " + path, flush=True)
    else:
        print("   no picture: %s" % r.get("error"), flush=True)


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
    names = argv[1:] or NAMES
    failed = []
    for name in names:
        ex = load(name)
        print("== %s: %s" % (name, ex["what"]), flush=True)
        folder = os.path.join(out, name)
        t0 = time.time()
        s = Session(app, folder, "Full", True)
        try:
            said, bad = play(s, ex, folder)
            for b in bad:
                print("   call failed: " + b, flush=True)
            for op in ("sim", "bake", "stretch", "patterns_out"):
                if op in said:
                    print("   %s:\n      %s" % (op, said[op].replace("\n", "\n      ")), flush=True)
            items = check(s, name, ex, said, folder)
            for ok, what, detail in items:
                print("   %s %s%s" % ("ok  " if ok else "FAIL", what, "" if ok or not detail else "\n        " + detail.replace("\n", "\n        ")), flush=True)
            if bad or not all(i[0] for i in items):
                failed.append(name)
        finally:
            s.close()
        print("   %.0f s" % (time.time() - t0), flush=True)
        if shots:
            os.makedirs(shots, exist_ok=True)
            s = Session(app, os.path.join(out, name + "-window"), "Modeling", False)
            try:
                play(s, ex, folder, window=True)
                picture(s, os.path.join(shots, "form63d_%s.png" % name))
            finally:
                s.close()
    print("FAILED: " + ", ".join(failed) if failed else "all examples built and checked")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
