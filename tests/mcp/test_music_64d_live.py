# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 64D (docs/commands/batch64_music_space.md "64D 给 AI 和分步图"): music to space for an AI, live in a test instance of
its own (socket /tmp/f64d.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A
watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless (Full): BWV 846 bars 1-4 (encoded here from its notes, as tests/music_scores_by_hand.h) and a hand-made ABA piece
read in; read_music op=summary carries what space is planned from; the instructions point to get_guide topic=music_space;
music.motifs -> music.map_motif and music.form -> music.map_form built through `nodes` with no conversion; diagram
source=music (four tiles in order, exported); diagram op=sequence source=music (four storyboard frames). With --shots DIR an
instance with a window saves form64d_*.png: the four-step sheet of BWV 846, the motif transforms driven by the ABA piece's
real motifs, and the form sequence driven by its real sections.
    python3 tests/mcp/test_music_64d_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn64d-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f64d.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
NAMES = ["C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"]
ALTERS = [0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0]


def pitch(m):
    s = "<pitch><step>%s</step>" % NAMES[m % 12]
    if ALTERS[m % 12]:
        s += "<alter>1</alter>"
    return s + "<octave>%d</octave></pitch>" % (m // 12 - 1)


def bwv846():
    """Bach, Prelude in C major BWV 846 (public domain), bars 1-4, as tests/music_scores_by_hand.h writes it."""
    chords = [[60, 64, 67, 72, 76], [60, 62, 69, 74, 77], [59, 62, 67, 74, 77], [60, 64, 67, 72, 76]]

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


def aba():
    """The hand-made ABA piece of tests/test_music_64d.cpp: A a theme, the theme a fifth up, a held C5, a closing C E G;
    B the theme inverted, then augmented twice; A again."""
    a = [[(60, 4), (62, 2), (64, 2), (60, 4), (67, 4)], [(67, 4), (69, 2), (71, 2), (67, 4), (74, 4)], [(72, 8), (-1, 8)],
         [(60, 4), (64, 4), (67, 4), (-1, 4)]]
    b = [[(72, 4), (70, 2), (68, 2), (72, 4), (65, 4)], [(60, 8), (62, 4), (64, 4)], [(60, 8), (67, 8)], [(-1, 16)]]
    x = ('<?xml version="1.0"?><score-partwise version="4.0"><part-list><score-part id="P1"><part-name>Line</part-name></score-part>'
         '</part-list><part id="P1">')
    for k, bar in enumerate(a + b + a):
        x += '<measure number="%d">' % (k + 1)
        if k == 0:
            x += '<attributes><divisions>4</divisions><key><fifths>0</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time></attributes>'
        for p, d in bar:
            tail = "<duration>%d</duration><voice>1</voice></note>" % d
            x += ("<note><rest/>" + tail) if p < 0 else ("<note>" + pitch(p) + tail)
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
    images = [c.get("data") for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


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


def write_scores(folder):
    paths = {}
    for name, text in (("bwv846", bwv846()), ("aba", aba())):
        paths[name] = os.path.join(folder, name + ".musicxml")
        with open(paths[name], "w", encoding="utf-8") as f:
            f.write(text)
        t, e, _ = call("read_music", op="read", path=paths[name], name=name)
        check(not e, "%s read" % name, t[:300])
    return paths


def build(nodes, links, clear=True):
    """The nodes tool's build op (MCP's own, card 34E): {"ok", "text"}."""
    t, e, _ = call("nodes", op="build", clear=clear, nodes=nodes, links=links)
    return {"ok": not e, "text": t}


def node_errors():
    r = ask({"cmd": "nodes", "op": "state"})
    return [n for n in r.get("nodes", []) if n.get("error")]


HOOK = [[0, 0, 0], [3600, 0, 0], [3600, 2400, 0], [2000, 2400, 0]]  # an asymmetric hook: its turns show the mirrors


def motif_graph(score, beat, step):
    return build([{"name": "rd", "kind": "music.read", "set": {"Name": score}},
                  {"name": "mo", "kind": "music.motifs"},
                  {"name": "base", "kind": "crv.polyline", "set": {"Points": HOOK}},
                  {"name": "mm", "kind": "music.map_motif", "set": {"Beat Length": beat, "Pitch Step": step, "Motif": 1}}],
                 ["rd.Events -> mo.Events", "rd.Bars -> mo.Bars", "mo.Marks -> mm.Occurrences", "base.Polyline -> mm.Shape"])


def form_graph(score, beat):
    return build([{"name": "rd", "kind": "music.read", "set": {"Name": score}},
                  {"name": "fo", "kind": "music.form"},
                  {"name": "mf", "kind": "music.map_form", "set": {"Beat Length": beat, "Gap": 1500}}],
                 ["rd.Events -> fo.Events", "rd.Bars -> fo.Bars", "fo.Sections -> mf.Sections", "rd.Events -> mf.Events"])


TITLES = ["SCORE  乐谱", "RHYTHM  节奏", "GRID  网格", "MASS  体量"]

# ---- headless, Full
folder = start("headless", True)
try:
    paths = write_scores(folder)
    check("get_guide topic=music_space" in m.instructions, "the instructions point to get_guide topic=music_space")
    t, e, _ = call("read_music", op="summary", name="bwv846")
    print(t.split("\n{")[0], flush=True)
    for w in ["time 4/4", "key C major", "4 bars, 64 notes", "Metre: 4/4 (simple quadruple): 4 big beats (0, 1, 2, 3); strong 0, medium 2",
              "Phrases: 1: bars 1-4 (end, cadence V7-I)", "Motifs: 1 (a variant keeps the theme's contour and rhythm",
              "M1: 6 notes, rising broken chord (arpeggio)", "1 theme, 3 repeats, 4 variants", "Intervals: melodic P4 4:3",
              "Density: even, 4 notes a beat in every bar (no peak)", "sections A (bars 1-4, beats 0-16)", "Roles: A entrance",
              'Space: sections "A 0 16"', "music.map_motif (Motif=1 for M1)"]:
        check(not e and w in t, "summary BWV 846: " + w, t[:2000])
    j = json_of(t)
    sec = (j.get("form", {}).get("sections") or [{}])[0]
    check(sec.get("role") == "entrance" and sec.get("length") == 16 and j.get("density", {}).get("even") is True and
          j.get("form", {}).get("sections_text") == "A 0 16", "summary JSON: the section's role and length, the density even", str(j)[:800])
    t, e, _ = call("read_music", op="summary", name="aba")
    check(not e and "Roles: A entrance, B development, A return (no climax" in t and "ternary (ABA)" in t, "summary ABA: entrance, development, return (a calm B is no climax)", t[:2000])
    t, e, _ = call("get_guide", topic="music_space")
    check(not e and "Which node for which intent" in t and "music.map_form" in t and "diagram source=music" in t, "get_guide topic=music_space", t[:600])
    # 64B into 64C through nodes, no conversion.
    r = motif_graph("bwv846", 1000, 100)
    check(r.get("ok") and not node_errors(), "BWV 846: Motifs -> Motif Transforms built", str(r)[:600] + str(node_errors())[:600])
    r = ask({"cmd": "nodes", "op": "bake", "ids": ["mm"]})
    check(r.get("ok") and r.get("baked") == 8, "BWV 846: 8 motif shapes baked", str(r)[:400])
    r = motif_graph("aba", 1000, 100)
    check(r.get("ok") and not node_errors(), "ABA: Motifs -> Motif Transforms built", str(r)[:600])
    r = ask({"cmd": "nodes", "op": "bake", "ids": ["mm"]})
    check(r.get("ok") and r.get("baked") == 6, "ABA: 6 motif shapes baked", str(r)[:400])
    for score, n in (("bwv846", 1), ("aba", 3)):
        r = form_graph(score, 1000)
        check(r.get("ok") and not node_errors(), "%s: Form -> Form to Sequence built" % score, str(r)[:600] + str(node_errors())[:600])
        r = ask({"cmd": "nodes", "op": "bake", "ids": ["mf"], "out": "Masses"})
        check(r.get("ok") and r.get("baked") == n, "%s: %d sequence masses baked" % (score, n), str(r)[:400])
    # The four-step sheet.
    out = os.path.join(folder, "sheet.svg")
    t, e, imgs = call("diagram", source="music", name="bwv846", export=out)
    print(t[:900], flush=True)
    check(not e and all(x in t for x in TITLES) and [t.find(x) for x in TITLES] == sorted(t.find(x) for x in TITLES),
          "diagram source=music: four tiles in order", t[:900])
    check(os.path.exists(out) and "体量" in open(out, encoding="utf-8").read(), "the sheet exported as SVG", out)
    t, e, _ = call("diagram", source="music")
    check(e and "several scores" in t, "two scores kept: source=music asks which", t[:300])
    t, e, _ = call("diagram", op="sequence", source="music", name="aba", show=False)
    check(not e and "4 steps written to the storyboard" in t and "SCORE" in t and "MASS" in t, "op=sequence source=music: four storyboard frames", t[:500])
    r = ask({"cmd": "storyboard", "op": "get"})
    frames = r.get("board", r).get("frames", []) if isinstance(r, dict) else []
    check(len(frames) == 4 and "music.map_bays" in json.dumps(frames), "the frames carry the nodes that make each step", str(r)[:800])
finally:
    stop_instance()

# ---- with a window: the pictures
if shots:
    folder = start("window", False, tier="Full")
    try:
        write_scores(folder)
        t, e, imgs = call("diagram", source="music", name="bwv846", image_scale=1.6)
        check(not e and imgs, "the four-step sheet of BWV 846", t[:400])
        save_png(imgs[0] if imgs else None, "form64d_sheet_bwv846.png")
        # The motif transforms of the ABA piece's real motif (theme, a fifth up, inverted, augmented, returned).
        r = motif_graph("aba", 1000, 250)
        check(r.get("ok") and not node_errors(), "window: ABA motif graph", str(r)[:400])
        r = ask({"cmd": "nodes", "op": "bake", "ids": ["mm"]})
        check(r.get("ok") and r.get("baked") == 6, "window: ABA motif shapes baked", str(r)[:300])
        ask({"cmd": "nodes", "op": "close"})
        ask({"cmd": "run", "text": "SelNone"})
        evallib.wait_idle(sock, 30)
        ask({"cmd": "run", "text": "ZoomExtents All"})
        evallib.wait_idle(sock, 30)
        r = ask({"cmd": "screenshot", "view": "Top"})
        check(r.get("ok"), "the motif shot", str(r.get("error")))
        save_png(r.get("png"), "form64d_motif_transforms_aba.png")
        ask({"cmd": "run", "text": "SelAll"})
        ask({"cmd": "run", "text": "Delete"})
        evallib.wait_idle(sock, 30)
        # The form sequence of its real sections, as buildings (Building Rules).
        r = build([{"name": "rd", "kind": "music.read", "set": {"Name": "aba"}},
                   {"name": "fo", "kind": "music.form"},
                   {"name": "mf", "kind": "music.map_form", "set": {"Beat Length": 1500, "Gap": 3000, "Height": 6000}},
                   {"name": "b", "kind": "arch.building", "set": {"Function": "office", "Detail": "simple"}}],
                  ["rd.Events -> fo.Events", "rd.Bars -> fo.Bars", "fo.Sections -> mf.Sections", "rd.Events -> mf.Events", "mf.Masses -> b.Masses"])
        check(r.get("ok") and not node_errors(), "window: ABA form graph into Building Rules", str(r)[:400] + str(node_errors())[:400])
        r = ask({"cmd": "nodes", "op": "bake", "ids": ["mf"], "out": "Zones"})
        r2 = ask({"cmd": "nodes", "op": "bake", "ids": ["b"]})
        check(r.get("ok") and r.get("baked") == 3 and r2.get("ok"), "window: zones and buildings baked", str(r)[:300] + str(r2)[:300])
        ask({"cmd": "nodes", "op": "close"})
        ask({"cmd": "run", "text": "SelNone"})
        evallib.wait_idle(sock, 30)
        ask({"cmd": "run", "text": "ZoomExtents All"})
        evallib.wait_idle(sock, 30)
        r = ask({"cmd": "screenshot", "view": "Perspective"})
        check(r.get("ok"), "the sequence shot", str(r.get("error")))
        save_png(r.get("png"), "form64d_form_sequence_aba.png")
    finally:
        stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
