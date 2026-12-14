# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 64A (docs/commands/batch64_music_space.md "64A 读乐谱"): scores read through MCP, live in a test instance of its own
(socket /tmp/f64a.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog
stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time.
Headless (Full): read_music op=read inside the --files folder, refused outside it; op=events filtered and paged; the typed
ReadMusic; two scores need a name; undo; save_as; op=summary answers (card 64B). Headless (Modeling): the saved file opened again
(the score is back); a file read is refused; the model's scores are read. With --shots DIR an instance with a window saves form64a_*.png: the Read Music node with its attribute table.
The score files are written here (the card's own test piece); nothing is downloaded.
    python3 tests/mcp/test_music_64a_live.py [app] [scratch folder] [--shots DIR]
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
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn64a-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f64a.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90

# The card's test piece (tests/test_music_64a.cpp): two parts, a chord, ties, rests, 4/4 then 3/4, tempo 120 then 60.
PIECE = """<?xml version="1.0" encoding="UTF-8"?>
<score-partwise version="4.0">
  <part-list><score-part id="P1"><part-name>Melody</part-name></score-part><score-part id="P2"><part-name>Bass</part-name></score-part></part-list>
  <part id="P1">
    <measure number="1"><attributes><divisions>2</divisions><key><fifths>1</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time></attributes>
      <sound tempo="120"/>
      <note><pitch><step>C</step><octave>5</octave></pitch><duration>2</duration><voice>1</voice></note>
      <note><rest/><duration>2</duration><voice>1</voice></note>
      <note><pitch><step>E</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice></note>
      <note><chord/><pitch><step>G</step><octave>5</octave></pitch><duration>4</duration><voice>1</voice></note></measure>
    <measure number="2">
      <note><pitch><step>D</step><octave>5</octave></pitch><duration>2</duration><tie type="start"/><voice>1</voice></note>
      <note><pitch><step>D</step><octave>5</octave></pitch><duration>2</duration><tie type="stop"/><voice>1</voice></note>
      <note><rest/><duration>2</duration><voice>1</voice></note>
      <note><pitch><step>E</step><octave>5</octave></pitch><duration>2</duration><tie type="start"/><voice>1</voice></note></measure>
    <measure number="3"><attributes><time><beats>3</beats><beat-type>4</beat-type></time></attributes><sound tempo="60"/>
      <note><pitch><step>E</step><octave>5</octave></pitch><duration>2</duration><tie type="stop"/><voice>1</voice></note>
      <note><rest/><duration>2</duration><voice>1</voice></note>
      <note><pitch><step>F</step><alter>1</alter><octave>5</octave></pitch><duration>2</duration><voice>1</voice></note></measure>
  </part>
  <part id="P2">
    <measure number="1"><attributes><divisions>2</divisions><time><beats>4</beats><beat-type>4</beat-type></time></attributes>
      <note dynamics="77.78"><pitch><step>G</step><octave>3</octave></pitch><duration>8</duration><voice>1</voice></note></measure>
    <measure number="2"><note><rest/><duration>4</duration><voice>1</voice></note>
      <note dynamics="77.78"><pitch><step>B</step><octave>2</octave></pitch><duration>4</duration><voice>1</voice></note></measure>
    <measure number="3"><attributes><time><beats>3</beats><beat-type>4</beat-type></time></attributes>
      <note dynamics="77.78"><pitch><step>G</step><octave>2</octave></pitch><duration>6</duration><voice>1</voice></note></measure>
  </part>
</score-partwise>
"""


def midi_bytes():
    def vlq(v):
        out = [v & 0x7F]
        v >>= 7
        while v:
            out.insert(0, 0x80 | (v & 0x7F))
            v >>= 7
        return bytes(out)

    def chunk(t, body):
        return t + len(body).to_bytes(4, "big") + body
    track = b"".join([vlq(0), bytes([0xFF, 0x51, 3, 0x07, 0xA1, 0x20]), vlq(0), bytes([0x90, 60, 80]), vlq(480), bytes([60, 0]),
                      vlq(0), bytes([64, 80]), vlq(480), bytes([0x80, 64, 0]), vlq(0), bytes([0xFF, 0x2F, 0])])
    return chunk(b"MThd", (0).to_bytes(2, "big") + (1).to_bytes(2, "big") + (480).to_bytes(2, "big")) + chunk(b"MTrk", track)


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


def rows_of(text):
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
outside = tempfile.mkdtemp(prefix="dn64a-outside-")
try:
    piece = os.path.join(folder, "piece.musicxml")
    tune = os.path.join(folder, "tune.mid")
    with open(piece, "w", encoding="utf-8") as f:
        f.write(PIECE)
    with open(tune, "wb") as f:
        f.write(midi_bytes())
    far = os.path.join(outside, "far.musicxml")
    with open(far, "w", encoding="utf-8") as f:
        f.write(PIECE)
    tools = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    names = [t["name"] for t in tools]
    check(names and names[-1] == "read_music", "tools/list ends with read_music", names[-3:])
    check("Music (card 64A)" in m.instructions, "the instructions say how scores are read")
    t, e = call("read_music", op="read", path=piece)
    check(not e and "2 parts, 3 bars, 9 notes, 4 rests" in t and 'kept it in the model as "piece"' in t,
          "op=read inside --files: read and kept", t[:600])
    check("4/4, 3/4 (bar 3)" in t and "G major" in t and "120, 60 (bar 3) bpm" in t, "the changes said", t[:600])
    t, e = call("read_music", op="read", path=far)
    check(e and "headless" in t and "--files" in t, "op=read outside --files: refused", t[:400])
    t, e = call("read_music", op="events", bars=[2, 3], part=1)
    r = rows_of(t)
    check(not e and r.get("total") == 5 and r.get("rows", [[0]])[0][2] == 74 and r.get("done"), "op=events: the melody from bar 2 (5 rows)", t[:600])
    t, e = call("read_music", op="events", part="Bass", rests=False)
    r = rows_of(t)
    check(not e and r.get("total") == 3 and [row[2] for row in r.get("rows", [])] == [55, 47, 43], "op=events by part name, rests left out", t[:500])
    t, e = call("read_music", op="events", pitch=[70, 127], count=2)
    r = rows_of(t)
    check(not e and r.get("total") == 6 and len(r.get("rows", [])) == 2 and r.get("next_offset") == 2, "op=events paged", t[:500])
    t, e = call("read_music", op="events", part="Drums")
    check(e and "No part" in t and "1 Melody" in t, "an unknown part: the parts listed", t[:300])
    t, e = call("read_music", op="summary")
    check(not e and "Metre: 4/4 (simple quadruple)" in t, "op=summary: the structure (card 64B; tests/mcp/test_music_64b_live.py checks it)", t[:300])
    t, e = call("run_command", command="ReadMusic Name=tune \"%s\"" % tune)
    check(not e and "Read: tune (midi, tune.mid): 1 part, 1 bar, 2 notes" in t, "ReadMusic typed through run_command", t[:500])
    t, e = call("read_music", op="events")
    check(e and "Several scores" in t and "piece" in t and "tune" in t, "two scores: name needed", t[:300])
    t, e = call("read_music", op="read", name="tune")
    check(not e and '"bars":1' in t, "op=read name= alone: what the kept score holds", t[:300])
    t, e = call("undo")
    t, e = call("read_music", op="events")
    check(not e and rows_of(t).get("name") == "piece", "undo takes ReadMusic back (one score left)", t[:300])
    path = os.path.join(folder, "f64a_live.3dm")
    t, e = call("save_as", path=path)
    check(not e and os.path.exists(path), "save_as", t[:300])
    t, e = call("undo")
    t, e = call("read_music", op="events")
    check(e and "No score is kept" in t, "undo again: no score in the model", t[:200])
finally:
    stop_instance()

# ---- headless, Modeling: a file read needs Full
saved = path
folder = start("modeling", True, tier="Modeling")
try:
    # The saved model opened in a fresh instance: the score is back.
    ask({"cmd": "run", "text": "-Open \"%s\"" % saved})
    evallib.wait_idle(sock, 30)
    t, e = call("read_music", op="events", name="piece")
    check(not e and rows_of(t).get("total") == 13, "the saved model opened again: the score is back (13 events)",
          t[:300] + "\n" + "\n".join(ask({"cmd": "history"}).get("lines", [])[-6:]))
    piece = os.path.join(folder, "piece.musicxml")
    with open(piece, "w", encoding="utf-8") as f:
        f.write(PIECE)
    t, e = call("read_music", op="read", path=piece)
    check(e and "needs Full" in t, "Modeling: op=read path= refused", t[:300])
    t, e = call("read_music", op="events", name="other")
    check(e and "No score \"other\"" in t and "kept: piece" in t, "Modeling: op=events reads the model", t[:300])
finally:
    stop_instance()

# ---- with a window: the Read Music node and its attribute table
if shots:
    folder = start("window", False, tier="Full")
    try:
        piece = os.path.join(folder, "piece.musicxml")
        with open(piece, "w", encoding="utf-8") as f:
            f.write(PIECE)
        t, e = call("read_music", op="read", path=piece, name="piece")
        check(not e, "window: read", t[:200])
        r = ask({"cmd": "nodes", "op": "open"})
        check(r.get("ok"), "node editor open", str(r)[:300])
        r = ask({"cmd": "nodes", "op": "add", "kind": "music.read", "x": 40, "y": 60})
        node = r.get("id")
        check(r.get("ok") and node, "Read Music node added", str(r)[:300])
        r = ask({"cmd": "nodes", "op": "set", "id": node, "port": "Name", "value": "piece"})
        check(r.get("ok"), "Name set", str(r)[:300])
        r = ask({"cmd": "nodes", "op": "add", "kind": "music.events", "x": 520, "y": 60})
        filt = r.get("id")
        ask({"cmd": "nodes", "op": "connect", "from": node, "out": "Events", "to": filt, "in": "Events"})
        ask({"cmd": "nodes", "op": "set", "id": filt, "port": "Part", "value": "Melody"})
        r = ask({"cmd": "nodes", "op": "state"})
        check(r.get("ok"), "Music Events linked", str(r)[:400])
        r = ask({"cmd": "nodes", "op": "select", "ids": [node]})
        check(r.get("ok"), "Read Music selected", str(r)[:300])
        r = ask({"cmd": "press", "window": "Node Editor", "target": "Attribute Table"})
        check(r.get("ok"), "Attribute Table pressed", str(r)[:300])
        time.sleep(1.0)
        r = ask({"cmd": "windows"})
        titles = [w.get("title") for w in r.get("windows", [])]
        print("   windows: %s" % titles, flush=True)
        table = next((t for t in titles if t and ("Attribute" in t or "属性" in t)), None)
        if table:
            r = ask({"cmd": "screenshot", "window": table})
            check(r.get("ok"), "the attribute table shot", str(r.get("error")))
            save_png(r.get("png"), "form64a_attribute_table.png")
        r = ask({"cmd": "screenshot", "window": "Node Editor"})
        check(r.get("ok"), "the node editor shot", str(r.get("error")))
        save_png(r.get("png"), "form64a_node_editor.png")
    finally:
        stop_instance()

print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
