# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 62B (docs/commands/batch62_live_modeling.md "62B"): reference copies through MCP, live in a test instance of its
own (socket /tmp/f62b.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s.
Copy Reference=Yes on a stacked box, each copy's own layer, get_object's "shares base and first 2 layers with objects
...", modifiers op=list marking the shared layers, the original's base edited (push_face on the shown base) and every copy
following, undo and redo, MakeUnique and SelReferences typed, a save and the file opened again with the sharing kept.
With --shots DIR it saves the pictures (form62b_*.png): the original and three reference copies with their own layers,
shaded in Perspective before and after the base edit (ZoomExtents first), and the main window with a copy's Properties
panel showing its shared layers.
    python3 tests/mcp/test_modifiers_62b_live.py [app] [scratch folder] [--shots DIR]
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

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn62b-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f62b.sock"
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


def start(sub, tier, headless):
    global inst, dog, m
    inst = evallib.Instance(app, sock, os.path.join(scratch, sub), tier=tier, headless=headless).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, os.path.join(scratch, sub))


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


def size_of(i):
    for o in objects():
        if o["id"] == i:
            return o.get("size")
    return None


def moved_by(a, b):
    """How much a bounding box's size changed (the largest of its three sides' changes)."""
    return max(abs(x - y) for x, y in zip(a, b)) if a and b else -1


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


OWN = [("Bend", {"Degrees": 40}), ("Twist", {"Degrees": 180}), ("Bend", {"Degrees": -70, "Direction": [0, 1, 0]})]


def build():
    """A 4 x 4 x 24 box twisted and tapered, and three reference copies, each with its own third layer."""
    t, e = call("run_command", command="Box 0,0,0 4,4,0 24")
    orig = max(o["id"] for o in objects())
    call("modifiers", op="add", id=orig, type="Twist", params={"Degrees": 90})
    call("modifiers", op="add", id=orig, type="Taper", params={"Factor": 0.5})
    call("select", ids=[orig])
    t, e = call("run_command", command="Copy Reference=Yes 0,0,0 14,0,0 28,0,0 42,0,0 Enter")
    copies = sorted(o["id"] for o in objects() if o["id"] != orig)
    for c, (typ, params) in zip(copies, OWN):
        t2, e2 = call("modifiers", op="add", id=c, type=typ, params=params)
        check(not e2 and "m3 " + typ in t2, "copy %d: its own %s as layer 3" % (c, typ), t2[:500])
    return orig, copies, t


def edit_base(orig, distance):
    """The original's base made taller: Edit base on, its top pushed up, off."""
    t, e = call("modifiers", op="edit_base", id=orig, on=True)
    t2, e2 = call("push_face", id=orig, faces=["top"], distance=distance, boolean="none")
    t3, e3 = call("modifiers", op="edit_base", id=orig, on=False)
    return not e and not e2 and not e3, t + "\n" + t2 + "\n" + t3


def shoot(name, view=True):
    for line in ["SelNone", "ZoomExtents"]:
        call("run_command", command=line)
    r = ask({"cmd": "screenshot", "view": "Perspective", "display": "shaded"})
    check(r.get("ok"), "picture " + name, str(r.get("error")))
    save_png(r.get("png"), name)


# ---- headless: the checks
start("headless", "Full", True)
try:
    t, e = call("modifiers", op="types")
    check("Reference copies (card 62B)" in m.instructions, "the instructions tell of reference copies")
    orig, copies, said = build()
    check(len(copies) == 3, "Copy Reference=Yes made three copies", said[:400])
    t, e = call("get_object", id=orig)
    want = "shares base and first 2 layers with objects %d, %d, %d" % tuple(copies)
    check(want in t, "get_object: " + want, t[-1500:])
    t, e = call("modifiers", op="list", id=copies[0])
    check("0 m1 Twist (shared)" in t and "1 m2 Taper (shared)" in t and "2 m3 Bend:" in t, "op=list marks the shared layers", t[:800])
    sizes = {c: size_of(c) for c in copies}
    ok, t = edit_base(orig, 12)
    check(ok, "the original's base edited (edit_base, push_face top 12, edit_base off)", t[:900])
    for c in copies:
        s = size_of(c)
        check(moved_by(s, sizes[c]) > 1, "copy %d followed (size %s -> %s)" % (c, sizes[c], s), (sizes[c], s))
        t, e = call("modifiers", op="list", id=c)
        check("2 m3 " in t, "copy %d kept its own layer 3" % c, t[:600])
    after = {c: size_of(c) for c in copies}
    for _ in range(3):  # edit_base off, the push, edit_base on: three steps
        call("undo")
    check(all(moved_by(size_of(c), sizes[c]) < 1e-6 for c in copies), "undo: every copy back", [size_of(c) for c in copies])
    for _ in range(3):
        call("redo")
    check(all(moved_by(size_of(c), after[c]) < 1e-6 for c in copies), "redo: every copy as after the edit again", [size_of(c) for c in copies])
    # A shared layer changed on a copy: all four change.
    t, e = call("modifiers", op="set", id=copies[1], layer="m1", params={"Degrees": 45})
    t2, _ = call("modifiers", op="list", id=orig)
    check(not e and "Degrees=45" in t2.split("m2")[0], "a shared layer set on a copy changes the original's", t2[:500])
    # An own layer put among the shared ones is refused.
    t, e = call("modifiers", op="move", id=copies[0], layer="m3", to=0)
    check(e and "cannot go among the layers" in t, "an own layer is refused among the shared ones", t[:400])
    # SelReferences, MakeUnique typed.
    call("select", ids=[copies[2]])
    t, e = call("run_command", command="SelReferences")

    check("4 objects share a base" in t, "SelReferences selects all four", t[:300])
    call("select", ids=[copies[2]])
    t, e = call("run_command", command="MakeUnique")
    check("made unique" in t, "MakeUnique", t[:300])
    before_unique, before_other = size_of(copies[2]), size_of(copies[0])
    ok, t = edit_base(orig, 6)
    check(ok and moved_by(size_of(copies[2]), before_unique) < 1e-6 and moved_by(size_of(copies[0]), before_other) > 1,
          "after MakeUnique it no longer follows (the others do)", (before_unique, size_of(copies[2]), before_other, size_of(copies[0])))
    # Saved and opened again: the sharing kept.
    path = os.path.join(scratch, "headless", "f62b_refs.3dm")  # a folder it was started with (--files)
    t, e = call("save_as", path=path)
    check(not e and os.path.exists(path), "save_as", t[:300])
    r = ask({"cmd": "run", "text": "-Open \"%s\"" % path})
    evallib.wait_idle(sock, 30)
    objs = objects()
    texts = {o["id"]: call("get_object", id=o["id"])[0] for o in objs}
    sharing = [i for i, tx in texts.items() if "shares base and first 2 layers with objects" in tx]
    check(len(sharing) == 3, "opened again: three objects still share (the made-unique one not)", list(texts)[:10])
    if sharing:
        o2 = min(sharing)
        h0 = {i: size_of(i) for i in sharing}
        ok, t = edit_base(o2, 4)
        check(ok and all(moved_by(size_of(i), h0[i]) > 0.5 for i in sharing), "and after opening, a base edit is followed",
              t[-600:] + "\n" + str([(h0[i], size_of(i)) for i in sharing]))
    r = ask({"cmd": "bench", "frames": 60})
    print("   bench (headless): " + str(r.get("result") or r.get("error")), flush=True)
finally:
    stop_instance()

# ---- with a window: the pictures
if shots:
    start("window", "Modeling", False)
    try:
        orig, copies, said = build()
        shoot("form62b_refs_before.png")
        ok, t = edit_base(orig, 16)
        check(ok, "window: the base edited", t[:400])
        shoot("form62b_refs_after.png")
        call("select", ids=[copies[0]])
        ask({"cmd": "run", "text": "EditModifiers"})
        evallib.wait_idle(sock, 30)
        r = ask({"cmd": "screenshot", "window": "main"})
        check(r.get("ok"), "the window with a copy's Properties panel", str(r.get("error")))
        save_png(r.get("png"), "form62b_properties_panel.png")
    finally:
        stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
