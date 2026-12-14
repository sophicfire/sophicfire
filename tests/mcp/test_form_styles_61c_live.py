# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 61C (docs/commands/batch61_form_styles.md "61C"): the sculpture languages through MCP, live in a test instance of
its own (socket /tmp/f61c.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

describe_style kind=form lists the sculpture languages and their parents; the moves are made (no NOT MADE YET for the
sculpture moves); find_styles by a sculptor and by words; intent op=form_style with a few languages (dry run, each
operation an undo step, the made-in-core moves said so); check style_fit. With --shots DIR it also makes the comparison
pictures: card 61A's four shapes (a long box, a flat cylinder, a blob, a thick curve) in each sculpture language, one
picture each (form61c_<language>_<shape>.png).

The --bench-orbit file is written by the core test (FORM_BENCH=file.3dm dnurbs_tests form61c_bench_file): a Modeling
client may not write files.

    python3 tests/mcp/test_form_styles_61c_live.py [app] [scratch folder] [--shots DIR] [--only lang,lang]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = [a for a in sys.argv[1:]]
shots = None
only = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
if "--only" in argv:
    i = argv.index("--only")
    only = argv[i + 1].split(",")
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn61c-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/f61c.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90

# Pairs whose run in the app can go past the watchdog's 90 s (the OCCT fillet on a tapered cylinder, scallops on a thick
# curve: the kernel cannot be stopped inside them); the core test runs them under its own time limit.
SKIP = {("steel-rock", "cylinder"), ("steel-rock", "tube")}

LANGS = ["henry-moore", "barbara-hepworth", "constantin-brancusi", "isamu-noguchi", "slice-stack", "steel-band", "mirror-void",
         "body-blocks", "open-lattice", "serial-stack", "line-net", "steel-rock", "welded-plates", "carved-landscape", "crumpled-sheet"]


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


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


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


def newest_id():
    objs = objects()
    return max(o["id"] for o in objs) if objs else 0


SHAPES = [("box", ["Box 0,0,0 120,40,0 24"]),
          ("cylinder", ["Cylinder 1000,20,0 32 12"]),
          ("blob", ["Ellipsoid 2000,20,22 2040,20,22 2000,48,22 22"]),
          ("tube", ["InterpCrv 2945,20,9 2980,42,9 3020,8,9 3055,30,9 Enter"])]


def make_shapes():
    ids = []
    for name, lines in SHAPES:
        for line in lines:
            call("run_command", command=line)
        sid = newest_id()
        if name == "tube":
            call("select", ids=[sid])
            call("run_command", command="Pipe Flat 9 9 Enter")
            pipe = newest_id()
            call("select", ids=[sid])
            call("run_command", command="Delete")
            sid = pipe
        ids.append(sid)
    return ids


def bbox_of(oid):
    objs = ask({"cmd": "object", "ids": [oid]}).get("objects", [])
    if objs and isinstance(objs[0].get("box"), dict):
        b = objs[0]["box"]
        if len(b.get("min", [])) == 3 and len(b.get("max", [])) == 3:
            return b["min"], b["max"]
    return None


try:
    # ---- the library through describe_style / find_styles
    t, e = call("describe_style", kind="form")
    check(not e and all(l in t for l in LANGS), "describe_style kind=form lists the 15 sculpture languages", t[:800])
    t, e = call("describe_style", kind="form", name="moves")
    made = all(("%s (" % op) in t for op in ["slice_stack", "stack", "fold_plate", "bridge", "grow", "band", "voxelize", "lattice", "plates", "crumple", "net", "strings"])
    not_made = [l for l in t.splitlines() if "NOT MADE YET" in l]
    check(not e and made and not any(l.startswith("- " + op + " ") for l in not_made for op in ["slice_stack", "stack", "fold_plate", "bridge", "grow"]),
          "describe_style name=moves: the sculpture moves are made", "\n".join(not_made))
    t, e = call("describe_style", kind="form", name="criteria")
    check(not e and all(x in t for x in ["twist", "developable_share", "concave_share", "slab_levels", "pieces", "repeat", "upright"]), "the sculpture measures listed", t[-800:])
    t, e = call("describe_style", name="slice-stack")
    check(not e and t.startswith("kind: form") and "henry-moore" in t, "describe_style slice-stack: a form language inheriting Moore", t[:400])
    t, e = call("find_styles", query="", architect="Richard Serra", kind="form")
    check(not e and "steel-band" in t.splitlines()[1], "find_styles by a sculptor (Serra)", t[:300])
    t, e = call("find_styles", query="scholar's rock stainless steel", kind="form")
    check(not e and "steel-rock" in t.splitlines()[1], "find_styles by words (scholar's rock)", t[:300])

    # ---- intent op=form_style on the generic box
    call("run_command", command="Box 0,0,0 120,40,0 24")
    box = newest_id()
    t, e = call("intent", op="form_style", id=box, style="slice-stack", dry_run=True)
    check(not e and "dry run" in t and "core slice_stack" in t, "dry run: slices said to be made in core", t[:900])
    t, e = call("intent", op="form_style", id=box, style="barbara-hepworth")
    check(not e and "5 of 5 steps done" in t and "style_fit barbara-hepworth" in t, "Hepworth on a box: five steps", t[:1200])
    res = newest_id()
    t, e = call("undo")
    check(not e and "FormStyle 5/5" in t, "undo takes back the strings only", t[:300])
    t, e = call("redo")
    t, e = call("check", ids=[res], checks=["style_fit"], style="barbara-hepworth")
    check(not e and "4 of 4 criteria of barbara-hepworth pass" in t, "check style_fit Hepworth", t[:700])
    t, e = call("check", ids=[res], checks=["style_fit"], style="henry-moore")
    check("FAIL" in t and "through_holes" in t, "check style_fit Moore on Hepworth's result fails (one hole only)", t[:700])
    t, e = call("intent", op="form_style", id=res, style="steel-band")
    check(not e and "standing band" in t and "made again from its hidden shape" in t, "on the result: another language from the same shape", t[:900])
    t, e = call("check", ids=[res], checks=["style_fit"], style="steel-band")
    check(not e and "of steel-band pass" in t, "check style_fit steel-band", t[:600])

    # ---- the comparison pictures and the weight
    if shots:
        os.makedirs(shots, exist_ok=True)
        times = {}
        for lang in (only or LANGS):
            call("run_command", command="SelAll")
            call("run_command", command="Delete")
            ids = make_shapes()
            results = []
            for sid, (name, _) in zip(ids, SHAPES):
                if (lang, name) in SKIP:
                    print("   %s on %s: left out in the app (slow kernel step, see SKIP)" % (lang, name), flush=True)
                    results.append(sid)
                    continue
                t0 = time.time()
                t, e = call("intent", op="form_style", id=sid, style=lang)
                times[(lang, name)] = time.time() - t0
                first = t.splitlines()[0] if t else ""
                print("   %s on %s (%.1f s): %s" % (lang, name, times[(lang, name)], first[:170]), flush=True)
                for line in t.splitlines():
                    if line.startswith("style_fit") or ": gap" in line or ": failed" in line or ": skipped" in line:
                        print("     " + line[:240], flush=True)
                results.append(newest_id() if not e else sid)
            call("run_command", command="SelNone")
            for rid, (name, _) in zip(results, SHAPES):
                bb = bbox_of(rid)
                if bb:
                    lo, hi = bb
                    c = [(lo[k] + hi[k]) / 2 for k in range(3)]
                    size = max(hi[k] - lo[k] for k in range(3))
                else:
                    c, size = [0, 0, 0], 120
                eye = [c[0] - 1.1 * size, c[1] - 2.0 * size, c[2] + 1.0 * size]
                call("set_camera", view="Perspective", eye=eye, target=c, lens=50)
                r = ask({"cmd": "screenshot", "view": "Perspective"})
                if r.get("ok"):
                    path = os.path.join(shots, "form61c_%s_%s.png" % (lang, name))
                    with open(path, "wb") as f:
                        f.write(base64.b64decode(r["png"]))
                    print("   picture: " + path, flush=True)
                else:
                    print("   no picture: " + str(r.get("error")), flush=True)
        slow = sorted(times.items(), key=lambda kv: -kv[1])[:5]
        print("   slowest: " + ", ".join("%s/%s %.1f s" % (k[0], k[1], v) for k, v in slow), flush=True)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
