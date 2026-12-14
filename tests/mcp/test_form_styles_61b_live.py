# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 61B (docs/commands/batch61_form_styles.md): the hard-surface and organic hard-surface languages through MCP,
live in a test instance of its own (socket /tmp/f61b.sock, scratch settings, scratch Claude Desktop config; the user's
Sophicfire is never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

describe_style kind=form lists the 18 new languages by family; one designer described (inherits its kind, says how it
differs); find_styles by words and by a designer; describe_style kind=form name=moves lists boss, rib and emboss as made;
intent op=form_style with three of them on a box and a blob (each step an undo step; style_fit passes); check style_fit
with the new measures. With --shots DIR it also makes the comparison pictures: every 61B language on 61A's four shapes
(a long box, a flat cylinder, a blob, a thick curve), one picture each, named form61b_<language>_<shape>.png, and prints
each result's style_fit, faces and time. --only a,b limits the languages.

    python3 tests/mcp/test_form_styles_61b_live.py [app] [scratch folder] [--shots DIR] [--only a,b]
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
shape_only = None  # --shape box: that shape alone (a driver runs one language and shape an instance, so one that runs
if "--shape" in argv:  # past the watchdog loses only its own picture)
    i = argv.index("--shape")
    shape_only = argv[i + 1]
    del argv[i:i + 2]
pictures_only = "--pictures-only" in argv  # skip the checks (a driver making the pictures one by one)
if pictures_only:
    argv.remove("--pictures-only")
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn61b-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/f61b.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90

KINDS = ["restrained-industrial", "consumer-unibody", "military-heavy", "scifi-panelling", "brutalist-hard-surface", "automotive-surface",
         "streamline", "biomechanical", "organic-essentialism", "ergonomic-sport", "shell-carapace"]
DESIGNERS = ["dieter-rams", "luigi-colani", "ross-lovegrove", "marc-newson", "karim-rashid", "syd-mead", "hadid-objects"]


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


inst = evallib.Instance(app, sock, scratch, tier="Full" if shots else "Modeling", headless=True).start()  # Full: save_as for weighing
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


def newest_id():
    objs = ask({"cmd": "scene"}).get("objects", [])
    return max(o["id"] for o in objs) if objs else 0


SHAPES = [("box", ["Box 0,0,0 120,40,0 24"], (60, 20, 12), 120),
          ("cylinder", ["Cylinder 1000,20,0 32 12"], (1000, 20, 6), 70),
          ("blob", ["Ellipsoid 2000,20,22 2040,20,22 2000,48,22 22"], (2000, 20, 22), 85),
          ("tube", ["InterpCrv 2945,20,9 2980,42,9 3020,8,9 3055,30,9 Enter"], (3000, 20, 9), 115)]
if shape_only:
    SHAPES = [s for s in SHAPES if s[0] == shape_only]


def make_shapes():
    ids = []
    for name, lines, centre, size in SHAPES:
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


try:
    if not pictures_only:
        # ---- the library through describe_style / find_styles
        t, e = call("describe_style", kind="form")
        check(not e and all(k in t for k in KINDS + DESIGNERS), "describe_style kind=form lists the 18 languages", t[:800])
        t, e = call("describe_style", kind="form", name="hadid-objects")
        check(not e and "inherits: streamline" in t and "thrust" in t and "differs" in t.lower(), "describe_style hadid-objects: its parent, the thrust, how it differs", t[:900])
        t, e = call("describe_style", kind="form", name="moves")
        check(not e and "boss (凸台): Bosses standing" in t and "rib (肋): Raised bands" in t and "emboss (" in t, "describe_style kind=form name=moves: boss, rib, emboss made", t[:600])
        t, e = call("describe_style", kind="form", name="criteria")
        check(not e and all(k in t for k in ["bosses", "bands", "dips", "end_taper", "feature_lines", "detail_zone"]), "describe_style kind=form name=criteria: the new measures", t[:600])
        t, e = call("find_styles", query="carapace plates gaps", kind="form")
        check(not e and "shell-carapace" in t.splitlines()[1], "find_styles kind=form by words", t[:400])
        t, e = call("find_styles", query="", architect="Colani", kind="form")
        check(not e and "luigi-colani" in t, "find_styles kind=form by a designer", t[:400])

        # ---- applying: three languages on a box and a blob
        call("run_command", command="Box 0,0,0 120,40,0 24")
        box = newest_id()
        t, e = call("intent", op="form_style", id=box, style="military-heavy")
        check(not e and "4 of 4 steps done" in t and "style_fit military-heavy: 5 of 5 pass" in t, "intent form_style military-heavy on a box", t[:1200])
        res = newest_id()
        t, e = call("undo")
        check(not e and "FormStyle 4/4: boss" in t, "undo takes back the bolts only", t[:300])
        call("redo")
        t, e = call("check", ids=[res], checks=["style_fit"], style="military-heavy")
        check(not e and "5 of 5 criteria of military-heavy pass" in t, "check style_fit military-heavy", t[:600])
        t, e = call("check", ids=[res], checks=["style_fit"], style="consumer-unibody")
        check("FAIL" in t, "check style_fit: a near relative does not fit", t[:600])
        call("run_command", command="Box 300,0,0 420,40,0 24")
        box2 = newest_id()
        t, e = call("intent", op="form_style", id=box2, style="biomechanical")
        check(not e and "style_fit biomechanical: 4 of 4 pass" in t, "intent form_style biomechanical on a box", t[:1200])
        call("run_command", command="Ellipsoid 600,0,22 640,0,22 600,28,22 22")
        blob2 = newest_id()
        t, e = call("intent", op="form_style", id=blob2, style="shell-carapace", dry_run=True)
        check(not e and "dry run" in t and "of 3 steps" in t, "intent form_style shell-carapace dry_run", t[:900])

    # ---- the comparison pictures
    if shots:
        os.makedirs(shots, exist_ok=True)
        for lang in (only or (KINDS + DESIGNERS)):
            call("run_command", command="SelAll")
            call("run_command", command="Delete")
            ids = make_shapes()
            for sid, (name, _l, _c, _s) in zip(ids, SHAPES):
                t0 = time.time()
                t, e = call("intent", op="form_style", id=sid, style=lang)
                first = t.splitlines()[0] if t else ""
                print("   %s %s (%.1f s): %s" % (lang, name, time.time() - t0, first[:170]), flush=True)
                for line in t.splitlines():
                    if line.startswith("style_fit") or ": gap" in line or ": failed" in line or ": skipped" in line:
                        print("     " + line[:220], flush=True)
            call("run_command", command="SelNone")
            # The four results kept as a file in the scratch folder, for weighing (control points, --bench-orbit).
            t, e = call("save_as", path=os.path.join(scratch, "form61b_%s%s.3dm" % (lang, "_" + shape_only if shape_only else "")))
            print("   saved: %s" % (t.splitlines()[0][:160] if t else ""), flush=True)
            for (name, lines, c, size) in SHAPES:
                eye = [c[0] - 0.75 * size, c[1] - 1.45 * size, c[2] + 0.95 * size]
                call("set_camera", view="Perspective", eye=eye, target=list(c), lens=50)
                r = ask({"cmd": "screenshot", "view": "Perspective"})
                if r.get("ok"):
                    path = os.path.join(shots, "form61b_%s_%s.png" % (lang, name))
                    with open(path, "wb") as f:
                        f.write(base64.b64decode(r["png"]))
                    print("   picture: " + path, flush=True)
                else:
                    print("   no picture: " + str(r.get("error")), flush=True)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
