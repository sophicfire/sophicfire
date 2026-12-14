# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 64B (docs/commands/batch64_music_space.md "64B 分析节点"): a score's structure through MCP, live in a test instance of
its own (socket /tmp/f64b.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless (Full): BWV 846 bars 1-4 (encoded here from its notes, as tests/music_scores_by_hand.h) read in; read_music
op=summary (one chord a bar, the arpeggio motif twice a bar, a V7-I cadence), op=motifs (every statement), op=form; an
unknown op. With --shots DIR an instance with a window saves form64b_*.png: the analysis nodes in the node editor with the
summary, the motif marks and the density curve baked and seen from the top, and the File menu with Read Music....
    python3 tests/mcp/test_music_64b_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn64b-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f64b.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def bwv846():
    """Bach, Prelude in C major BWV 846 (public domain), bars 1-4, as tests/music_scores_by_hand.h writes it."""
    chords = [[60, 64, 67, 72, 76], [60, 62, 69, 74, 77], [59, 62, 67, 74, 77], [60, 64, 67, 72, 76]]
    names = ["C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"]
    alters = [0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0]

    def pitch(m):
        s = "<pitch><step>%s</step>" % names[m % 12]
        if alters[m % 12]:
            s += "<alter>1</alter>"
        return s + "<octave>%d</octave></pitch>" % (m // 12 - 1)

    def note(m, dur, voice, extra=""):
        return "<note>%s<duration>%d</duration>%s<voice>%d</voice></note>" % (pitch(m), dur, extra, voice)

    def rest(dur, voice):
        return "<note><rest/><duration>%d</duration><voice>%d</voice></note>" % (dur, voice)
    x = ('<?xml version="1.0"?><score-partwise version="4.0"><work><work-title>Praeludium I (BWV 846), bars 1-4</work-title></work>'
         '<part-list><score-part id="P1"><part-name>Clavier</part-name></score-part></part-list><part id="P1">')
    for b, c in enumerate(chords):
        x += '<measure number="%d">' % (b + 1)
        if b == 0:
            x += ('<attributes><divisions>4</divisions><key><fifths>0</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time>'
                  '</attributes><sound tempo="66"/>')
        for _ in range(2):
            x += rest(2, 1)
            for _ in range(2):
                x += note(c[2], 1, 1) + note(c[3], 1, 1) + note(c[4], 1, 1)
            x += "<backup><duration>8</duration></backup>" + note(c[0], 8, 5)
            x += ("<backup><duration>8</duration></backup>" + rest(1, 6) + note(c[1], 3, 6, '<tie type="start"/>') +
                  note(c[1], 4, 6, '<tie type="stop"/>'))
        x += "</measure>"
    return x + "</part></score-partwise>"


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


def start(sub, headless, tier="Full"):
    global inst, dog, m
    folder = os.path.join(scratch, sub)
    inst = evallib.Instance(app, sock, folder, tier=tier, headless=headless).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, folder)
    return folder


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


def json_of(text):
    line = text.strip().split("\n")[-1]
    try:
        return json.loads(line)
    except ValueError:
        return {}


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


# ---- headless, Full
folder = start("headless", True)
try:
    piece = os.path.join(folder, "bwv846.musicxml")
    with open(piece, "w", encoding="utf-8") as f:
        f.write(bwv846())
    tools = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    rm = next((t for t in tools if t["name"] == "read_music"), {})
    ops = rm.get("inputSchema", {}).get("properties", {}).get("op", {}).get("enum", [])
    check(ops == ["read", "events", "summary", "motifs", "form"], "read_music offers summary, motifs and form", ops)
    check("op=summary name= (card 64B)" in m.instructions, "the instructions say what op=summary gives")
    t, e = call("read_music", op="read", path=piece, name="bwv846")
    check(not e and "1 part (3 voices), 4 bars, 64 notes" in t, "BWV 846 bars 1-4 read", t[:400])
    t, e = call("read_music", op="summary")
    print(t.split("\n{")[0], flush=True)
    check(not e and "Harmony: C | Dm7/C | G7/B | C - 1 chord a bar" in t, "summary: one chord a bar", t[:1500])
    check("M1: 6 notes, rising broken chord (arpeggio), contour ++-++, 6 sixteenths; 8 statements in part 1 voice 1, every 2 beats (2 a bar)" in t,
          "summary: the arpeggio motif twice a bar", t[:1500])
    check("Phrases: 1: bars 1-4 (end, cadence V7-I)" in t and "Metre: 4/4 (simple quadruple)" in t, "summary: one phrase closing V7-I; the metre", t[:1500])
    j = json_of(t)
    check(j.get("harmonic_rhythm") == "1 chord a bar" and j.get("form", {}).get("kind") == "one section" and j.get("density", {}).get("peak_bar") == 1,
          "summary JSON", str(j)[:600])
    t, e = call("read_music", op="motifs", name="bwv846")
    j = json_of(t)
    occ = (j.get("motifs") or [{}])[0].get("occurrences", [])
    check(not e and len(occ) == 8 and occ[0].get("relation") == "theme" and [o.get("bar") for o in occ] == [1, 1, 2, 2, 3, 3, 4, 4],
          "op=motifs: every statement, twice a bar", t[:800])
    t, e = call("read_music", op="form")
    j = json_of(t)
    check(not e and j.get("form", {}).get("bar_labels") == ["a", "b", "c", "a"] and "bar 4 brings back bar 1" in j.get("form", {}).get("notes", []),
          "op=form: bar 4 brings bar 1 back", t[:600])
    t, e = call("read_music", op="harmony")
    check(e and "summary, motifs or form" in t, "an unknown op names the ops", t[:200])
finally:
    stop_instance()

# ---- with a window: the analysis nodes, the marks and the curve baked, the File menu
if shots:
    folder = start("window", False, tier="Full")
    try:
        piece = os.path.join(folder, "bwv846.musicxml")
        with open(piece, "w", encoding="utf-8") as f:
            f.write(bwv846())
        t, e = call("read_music", op="read", path=piece, name="bwv846")
        check(not e, "window: read", t[:200])
        r = ask({"cmd": "nodes", "op": "open"})
        check(r.get("ok"), "node editor open", str(r)[:300])
        rd = ask({"cmd": "nodes", "op": "add", "kind": "music.read", "x": 20, "y": 200}).get("id")
        ask({"cmd": "nodes", "op": "set", "id": rd, "port": "Name", "value": "bwv846"})
        ids = {}
        for k, (x, y) in {"music.bars": (380, -40), "music.phrases": (380, 330), "music.motifs": (380, 640), "music.intervals": (780, -40),
                          "music.density": (780, 280), "music.form": (780, 640), "music.summary": (1180, 300)}.items():
            r = ask({"cmd": "nodes", "op": "add", "kind": k, "x": x, "y": y})
            ids[k] = r.get("id")
            check(r.get("ok") and ids[k], "%s added" % k, str(r)[:200])
            ask({"cmd": "nodes", "op": "connect", "from": rd, "out": "Events", "to": ids[k], "in": "Events"})
            if k != "music.intervals":
                ask({"cmd": "nodes", "op": "connect", "from": rd, "out": "Bars", "to": ids[k], "in": "Bars"})
        ask({"cmd": "nodes", "op": "set", "id": ids["music.density"], "port": "Height", "value": "4"})
        r = ask({"cmd": "nodes", "op": "state"})
        errs = [n for n in r.get("nodes", []) if n.get("error")]
        check(r.get("ok") and not errs, "all analysis nodes run", str(errs)[:600])
        r = ask({"cmd": "nodes", "op": "select", "ids": [ids["music.summary"]]})
        time.sleep(1.0)
        r = ask({"cmd": "screenshot", "window": "Node Editor"})
        check(r.get("ok"), "the node editor shot", str(r.get("error")))
        save_png(r.get("png"), "form64b_node_editor_summary.png")
        # The motif marks (x = beat, y = pitch) and the density curve (y = 4 x notes a beat) baked, seen from the top.
        r = ask({"cmd": "nodes", "op": "bake", "ids": [ids["music.motifs"], ids["music.density"]]})
        print("   bake: %s" % str(r)[:400], flush=True)
        check(r.get("ok") and r.get("baked", 0) >= 9, "motif marks and density curve baked", str(r)[:400])
        ask({"cmd": "nodes", "op": "close"})
        ask({"cmd": "run", "text": "SelNone"})
        evallib.wait_idle(sock, 30)
        ask({"cmd": "run", "text": "ZoomExtents All"})
        evallib.wait_idle(sock, 30)
        r = ask({"cmd": "screenshot", "view": "Top"})
        check(r.get("ok"), "the marks and curve shot", str(r.get("error")))
        save_png(r.get("png"), "form64b_marks_density_top.png")
        r = ask({"cmd": "screenshot", "menus": ["menu.file"]})
        check(r.get("ok"), "the File menu shot", str(r.get("error")))
        save_png(r.get("png"), "form64b_file_menu.png")
    finally:
        stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
