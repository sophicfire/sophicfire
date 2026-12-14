# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 61A (docs/commands/batch61_form_styles.md): form languages through MCP, live in a test instance of its own
(socket /tmp/f61a.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s.

describe_style kind=form (the list, the format, the moves, the criteria, one language found by name without kind),
find_styles kind=form and without kind (the form languages after the architectural styles, marked [form]), intent
op=form_style on a box (each operation its own undo step, steps=, params= on the result, dry_run), check style_fit,
FormStyle through run_command, describe_node form.apply. With --shots DIR it also makes the comparison pictures: the
same four shapes (a long box, a flat cylinder, a blob, a thick curve) in each seed language, one picture each.

    python3 tests/mcp/test_form_styles_61a_live.py [app] [scratch folder] [--shots DIR]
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
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn61a-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/f61a.sock"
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
            if self.call_started and time.time() - self.call_started > 40 and os.environ.get("FORM_SAMPLE") and not getattr(self, "sampled", False):
                self.sampled = True  # where a slow call spends its time (macOS sample), for finding it
                subprocess.call(["sample", str(self.inst.proc.pid), "3", "-file", os.path.join(scratch, "slow_call.txt")],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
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


def newest_id():
    objs = ask({"cmd": "scene"}).get("objects", [])
    return max(o["id"] for o in objs) if objs else 0


# The comparison shapes, far apart so each picture shows one; (centre, size) frames the camera.
SHAPES = [("box", ["Box 0,0,0 120,40,0 24"], (60, 20, 12), 120),
          ("cylinder", ["Cylinder 1000,20,0 32 12"], (1000, 20, 6), 70),
          ("blob", ["Ellipsoid 2000,20,22 2040,20,22 2000,48,22 22"], (2000, 20, 22), 85),
          ("tube", ["InterpCrv 2945,20,9 2980,42,9 3020,8,9 3055,30,9 Enter"], (3000, 20, 9), 115)]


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
    # ---- describe_style / find_styles kind=form
    t, e = call("describe_style", kind="form")
    check(not e and "restrained-industrial" in t and "pierced-mass" in t and "Form languages in the library" in t, "describe_style kind=form: the list", t[:600])
    t, e = call("describe_style")
    check(not e and "classical" in t and "[form] pierced-mass" in t, "describe_style: architectural styles, then the form languages", t[-500:])
    t, e = call("describe_style", kind="form", name="schema")
    check(not e and '"recognition"' in t and '"sequence"' in t and "shares of the shape's own size" in t, "describe_style kind=form name=schema", t[:400])
    t, e = call("describe_style", kind="form", name="moves")
    check(not e and "groove (分缝线)" in t and "NOT MADE YET" in t, "describe_style kind=form name=moves", t[:400])
    t, e = call("describe_style", kind="form", name="criteria")
    check(not e and "fillet_tiers" in t and "through_holes" in t, "describe_style kind=form name=criteria", t[:400])
    t, e = call("describe_style", name="pierced-mass")
    check(not e and t.startswith("kind: form") and "inherits: neutral" in t and "recognition (判据):" in t, "describe_style finds a form language by name, says its kind", t[:400])
    t, e = call("describe_style", name="neutral")
    check(not e and t.startswith("Style neutral"), "describe_style neutral: the architectural one (both kinds have it)", t[:200])
    t, e = call("describe_style", kind="form", name="neutral")
    check(not e and "kind: form" in t, "describe_style kind=form neutral", t[:200])
    t, e = call("describe_style", kind="form", style=json.dumps({"id": "mine", "parent": "pierced-mass", "edges": {"frist": 0.2}}))
    check(e and "edges.frist: no such field (did you mean first?)" in t, "describe_style kind=form style=: a mistake named", t[:300])
    t, e = call("find_styles", query="hard surface split line", kind="form")
    check(not e and "- [form] restrained-industrial" in t.splitlines()[1], "find_styles kind=form", t[:400])
    t, e = call("find_styles", query="sculpture hole", architect="Hepworth", kind="form")
    check(not e and "pierced-mass" in t, "find_styles kind=form by a sculptor", t[:400])
    t, e = call("find_styles", query="pilotis ribbon windows")
    check(not e and t.splitlines()[0].startswith("- modernist") and "[form]" not in t, "find_styles plain words as before (no form language matches)", t[:300])
    t, e = call("find_styles", query="split line minimal")
    check(not e and "Form languages matching the words (kind=form):" in t and "[form] restrained-industrial" in t, "find_styles: form languages after the styles", t[-500:])
    t, e = call("describe_node", kind="form.apply")
    check(not e and "Params" in t and "Gaps" in t, "describe_node form.apply", t[:300])

    # ---- intent op=form_style, each operation its own undo step
    call("run_command", command="Box 0,0,0 120,40,0 24")
    box = newest_id()
    t, e = call("intent", op="form_style", id=box, style="restrained-industrial", dry_run=True)
    check(not e and "dry run" in t and "would do 5 of 5 steps" in t, "intent form_style dry_run", t[:500])
    n0 = len(ask({"cmd": "scene"}).get("objects", []))
    check(n0 == 1, "dry_run changed nothing")
    t, e = call("intent", op="form_style", id=box, style="restrained-industrial", steps=3)
    check(not e and "3 of 3 steps done; 4 undo steps" in t and "style_fit restrained-industrial" in t, "intent form_style steps=3", t[:900])
    res = newest_id()
    t, e = call("undo")
    check(not e and "FormStyle 3/3" in t, "undo takes back the last operation only", t[:300])
    t, e = call("redo")
    t, e = call("intent", op="form_style", id=res, params={"plan corners": {"size": 0.1}})
    check(not e and "made again from its hidden shape" in t and "R2.4 " in t and "3 of 3 steps" in t, "intent form_style on the result: params, its steps kept", t[:900])
    t, e = call("intent", op="form_style", id=res, steps=5)
    check(not e and "5 of 5 steps done" in t, "intent form_style on the result: all steps", t[:900])
    t, e = call("check", ids=[res], checks=["style_fit"], style="restrained-industrial")
    check(not e and "PASS" in t and "5 of 5 criteria of restrained-industrial pass" in t, "check style_fit", t[:600])
    t, e = call("check", ids=[res], checks=["style_fit"], style="pierced-mass")
    check("FAIL" in t and "through_holes 0, needs at least 1" in t, "check style_fit: a language it does not fit, with by how much", t[:600])
    t, e = call("intent", op="form_style", id=res, style="no-such")
    check(e and "no form language" in t, "intent form_style: an unknown language refused", t[:300])
    t, e = call("intent", op="form_style", id=res, style="pierced-mass", colour="red")
    check(e and "does not know the argument colour" in t, "intent form_style: an unknown argument refused", t[:300])
    # FormStyle through run_command
    call("select", ids=[res])
    t, e = call("run_command", command="FormStyle Fit")
    check("style_fit restrained-industrial: 5 of 5 pass" in t, "FormStyle Fit", t[:400])

    # ---- the comparison pictures
    if shots:
        os.makedirs(shots, exist_ok=True)
        for lang in ["neutral", "restrained-industrial", "pierced-mass"]:
            call("run_command", command="SelAll")
            call("run_command", command="Delete")
            ids = make_shapes()
            for sid in ids:
                t0 = time.time()
                t, e = call("intent", op="form_style", id=sid, style=lang)
                first = t.splitlines()[0] if t else ""
                print("   %s %d (%.1f s): %s" % (lang, sid, time.time() - t0, first[:170]), flush=True)
                for line in t.splitlines():
                    if line.startswith("style_fit") or ": gap" in line or ": failed" in line or ": skipped" in line:
                        print("     " + line[:220], flush=True)
            call("run_command", command="SelNone")
            for (name, lines, c, size) in SHAPES:
                eye = [c[0] - 0.75 * size, c[1] - 1.45 * size, c[2] + 0.95 * size]
                call("set_camera", view="Perspective", eye=eye, target=list(c), lens=50)
                r = ask({"cmd": "screenshot", "view": "Perspective"})
                if r.get("ok"):
                    path = os.path.join(shots, "form61a_%s_%s.png" % (lang, name))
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
