# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39X2 (docs/commands/batch39_plan.md, "39X2 建模思路面板"): the modeling-strategy storyboard, live in test instances
of Sophicfire of their own (own socket, scratch settings, scratch Claude Desktop config; the user's app is never
touched), one at a time. A watchdog stops an instance above 1.5 GB or when one call takes more than 90 s.

A. the AI drafts, the user adjusts, confirms, it is built: storyboard op=write (the chair: a closed seat, four leg lines,
   two arm lines joined at the back); op=wait answers within its time; the user (the window's own actions, through the
   control socket's storyboard_ui) drags a leg line's point and changes a frame's method, then confirms; op=get lists
   both changes and the state; op=wait says to build; the chair is built frame by frame with op=frame_done after each
   (its shot from the same view); every frame is built, the state is done; the user changes frame 2 again and asks to
   build up to it: only frame 2 is to be built again (frame 3 waits);
B. the AI drafts and the user confirms it without a change: built the same way;
C. the user draws first: adds a frame, draws a line (clicked back to its start: a face), writes a sentence and hands it
   over; op=wait says to complete it; the AI's write keeps the user's frame and line and puts its remark in the note.
   The board is kept with the model: saved and opened again it is still there.
D. card 39X3: a frame card dragged to a new place (real mouse events; an insert marker while dragging), its lines with
   it; Ctrl+Z / Shift+Ctrl+Z in the window (real key events) take the move back and make it again; a typed sentence
   and a model command are taken back in time order by MCP's undo (the main window's). Then three frames built; the user
   changes frame 2 and asks to build up to it again: the model is put back to frame 1's state by Sophicfire itself (one
   undo step), wait says so, and the AI builds frame 2 again on it (the same model as before).
E. card 39X4: three frames built (frame 1 makes a layer and a named view, frame 2 changes them, frame 3 adds a layer);
   undoing frame 3's frame_done takes its checkpoint away, redo puts it back; saved; a new instance opens the file; the
   user changes frame 2 and asks to build from it: the model, the layers and the named views go back to frame 1's by
   themselves (the checkpoints were in the file); the AI builds frame 2 again on it and gets frame 2's model.

    python3 tests/mcp/test_batch39x2_live.py [app] [--image chair.webp] [--shots DIR] [--only abcde]

Without --image a plain 1200 x 1200 picture made here stands in for the photo (no outside images needed).
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

args = [a for a in sys.argv[1:]]
image = shots = None
if "--image" in args:
    i = args.index("--image")
    image = args[i + 1]
    del args[i:i + 2]
if "--shots" in args:
    i = args.index("--shots")
    shots = args[i + 1]
    del args[i:i + 2]
only = "abcde"
if "--only" in args:
    i = args.index("--only")
    only = args[i + 1]
    del args[i:i + 2]
app = args[0] if args else evallib.default_app()
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def plain_png(path, w=1200, h=1200):
    raw = b"".join(b"\x00" + b"\xf0\xf0\xee" * w for _ in range(h))
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


class Watchdog:
    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started, self.stop_flag = inst, 0.0, "", None, False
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
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


SEAT = [[352, 600], [792, 604], [930, 528], [528, 522]]
BOARD = {
    "kind": "armchair (one-piece cast frame)", "symmetry": "x=0",
    "strategy": {"approach": "SubD box modeling", "why": "legs, seat and arms flow into one another with no seams", "source": "ai"},
    "frames": [
        {"title": "seat", "does": "a 4 x 4 SubD plane for the seat, at seat height 450", "method": "SubD plane", "targets": "the seat patch"},
        {"title": "four legs", "does": "extrude the four corner faces down along the lines, splayed out", "method": "Extrude SubD faces", "targets": "corner faces x4"},
        {"title": "two arms", "does": "extrude the side faces up and back; merge the two arms behind the seat", "method": "Extrude and merge", "targets": "side faces x2"},
    ],
    "lines": [
        {"id": "seat", "frame": 0, "closed": True, "curve": False, "points": SEAT, "kind": "seat"},
        {"id": "leg_fl", "frame": 1, "points": [[352, 606], [268, 790], [214, 930], [168, 1036]], "kind": "leg"},
        {"id": "leg_fr", "frame": 1, "points": [[792, 610], [848, 770], [902, 930], [940, 1098]], "kind": "leg"},
        {"id": "leg_br", "frame": 1, "points": [[928, 536], [972, 700], [1012, 860], [1050, 1012]], "kind": "leg"},
        {"id": "leg_bl", "frame": 1, "points": [[536, 552], [510, 720], [490, 870], [478, 1008]], "kind": "leg (far, by symmetry)"},
        {"id": "arm_l", "frame": 2, "points": [[360, 588], [318, 470], [372, 330], [560, 232], [800, 190], [968, 214]], "kind": "arm"},
        {"id": "arm_r", "frame": 2, "points": [[640, 506], [676, 430], [760, 352], [872, 290], [968, 214]], "kind": "arm"},
    ],
    "joins": [{"a": "arm_l", "a_end": "last", "b": "arm_r", "b_end": "last"}],
}
# The chair of card 39X's run, split by frame (its numbers; seat height 450).
CALLS = [
    [{"tool": "run_command", "command": "SubDPlane XFaces=4 YFaces=4 -260,-230,450 260,230,450"}],
    [{"tool": "select_parts", "id": 1, "faces": [0, 3, 12, 15]}, {"tool": "run_command", "command": "ExtrudeSubD Mode=Individual Inset=0 -430"}]
    + [c for f, m in (([0], (-195, -172.5, -285, -290)), ([3], (195, -172.5, 285, -290)), ([12], (-195, 172.5, -280, 300)), ([15], (195, 172.5, 280, 300)))
       for c in ({"tool": "select_parts", "id": 1, "faces": f},
                 {"tool": "run_command", "command": "Scale %g,%g,20 0.3" % (m[0], m[1])},
                 {"tool": "run_command", "command": "Move %g,%g,20 %g,%g,0" % m})],
    [{"tool": "run_command", "command": "Symmetry Axis=Off Enter"}]
    + [c for s in (1, -1) for c in (
        {"tool": "select_parts", "id": 1, "faces": [7 if s > 0 else 4]},
        {"tool": "run_command", "command": "ExtrudeSubD Mode=Individual Inset=0 150"},
        {"tool": "run_command", "command": "Scale %g,-57.5,600 0.4" % (195 * s)},
        {"tool": "run_command", "command": "Move %g,-57.5,600 %g,-20,620" % (195 * s, 245 * s)},
        {"tool": "run_command", "command": "ExtrudeSubD Mode=Individual Inset=0 150"},
        {"tool": "run_command", "command": "Move %g,-20,770 %g,140,760" % (245 * s, 240 * s)},
        {"tool": "run_command", "command": "ExtrudeSubD Mode=Individual Inset=0 110"},
        {"tool": "run_command", "command": "Move %g,140,870 %g,265,830" % (240 * s, 160 * s)},
        {"tool": "run_command", "command": "Rotate3D %g,265,830 %g,266,830 %g" % (160 * s, 160 * s, -90 * s)},
        {"tool": "run_command", "command": "Move %g,265,830 %g,290,840" % (160 * s, 75 * s)})]
    + [{"tool": "select_parts", "id": 1, "faces": [4, 7]}, {"tool": "run_command", "command": "Bridge 2 Enter"}],
]
CAMERA = {"view": "Perspective", "eye": [2021, -5252, 1015], "target": [45, -230, 455], "lens": 122}


sock_of = [None]


def session(name, body):
    scratch = tempfile.mkdtemp(prefix="dn39x2-")
    sock = "/tmp/dn39x2%s-%d.sock" % (name, os.getpid())  # short, under /tmp
    sock_of[0] = sock
    inst = evallib.Instance(app, sock, scratch, tier="Full").start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, scratch)
    t0 = time.time()

    def call(tool, **a):
        dog.call_started = time.time()
        try:
            r = m.rpc("tools/call", {"name": tool, "arguments": a}, timeout=LIMIT_S + 10)
        finally:
            dog.call_started = None
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        return text, bool(res.get("isError")) or "error" in r

    def ui(**req):
        req["cmd"] = "storyboard_ui"
        return evallib.ask(sock, req, timeout=20)

    def board():
        return evallib.ask(sock, {"cmd": "storyboard", "op": "get"}, timeout=10).get("board", {})

    def grab(tag):
        if shots:
            os.makedirs(shots, exist_ok=True)
            ui(action="grab", path=os.path.join(shots, "live_%s_%s.png" % (name, tag)))

    try:
        body(call, ui, board, grab, scratch)
    finally:
        print("%s: %.0f s, peak %.0f MB%s" % (name, time.time() - t0, dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
        dog.stop_flag = True
        m.close()
        inst.stop()
        shutil.rmtree(scratch, ignore_errors=True)


def build(call, ui, board, grab, frames):
    """The AI builds the confirmed board frame by frame, a shot after each."""
    t, err = call("storyboard", op="set_state", state="building")
    check(not err and "building" in t, "the AI says it builds", t[:300])
    call("set_camera", **CAMERA)
    for i in frames:
        t, err = call("plan", mode="run", calls=CALLS[i])
        check(not err, "frame %d built" % (i + 1), t[:800])
        t, err = call("storyboard", op="frame_done", frame=i)
        check(not err and "shot" in t, "frame %d's shot beside its plan" % (i + 1), t[:400])


def scenario_a(call, ui, board, grab, scratch):
    t, err = call("storyboard")
    check(not err and t.startswith("storyboard: empty, 0 frames"), "A: an empty model has an empty storyboard", t[:300])
    b = dict(BOARD, images=[image_path])
    t, err = call("storyboard", op="write", board=b)
    check(not err and "written and shown" in t and "storyboard: draft, 3 frames, 7 lines" in t and "join (merge point): arm_l's last end" in t
          and "waiting for the user to confirm" in t, "A: the AI's draft is written, shown and waits for the user", t[:1500])
    grab("1_ai_draft")
    w0 = time.time()
    t, err = call("storyboard", op="wait", seconds=2)
    check(not err and "no answer from the user in 2 s" in t and time.time() - w0 < 8, "A: wait answers within its time", t[:300])
    # the user: drags the front-left leg's foot outward and picks another method for frame 3, then confirms
    r = ui(action="move_point", line="leg_fl", point=3, to=[140, 1060])
    check(r.get("ok"), "A: the user drags a leg line's point", r)
    r = ui(action="set_frame", frame=2, method="Bridge")
    check(r.get("ok"), "A: the user changes frame 3's method", r)
    ui(action="select_frame", frame=1)
    grab("2_user_adjusted")
    r = ui(action="confirm")
    check(r.get("ok") and r["board"]["state"] == "confirmed", "A: the user confirms", r.get("board", {}).get("state"))
    t, err = call("storyboard")
    check("confirmed" in t and "moved a point of leg_fl in frame 2" in t and "changed frame 3's method (Bridge)" in t
          and "[140,1060]" in t and "the user's" in t, "A: get lists the user's changes first, and the moved point", t[:2500])
    # 2026-11-25 (the user: "希望它写完先停住、等我确认再建"): the AI writes how it reads every frame, the user checks it and confirms
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "Before building, write how you read every frame" in t, "A: wait asks for the AI's reading first", t[-700:])
    t, err = call("storyboard", op="methods", methods=[{"frame": 0, "method": "SubDPlane", "targets": "the seat outline"},
                                                       {"frame": 1, "method": "ExtrudeSubD", "targets": "the seat's 4 corner edges"},
                                                       {"frame": 2, "method": "Bridge", "targets": "the arm edges, joined at the back"}])
    check(not err and "storyboard: review" in t, "A: the AI's reading is written and waits for the user", t[:300])
    t, err = call("storyboard", op="frame_done", frame=0)
    check(err and "has not confirmed yet" in t, "A: nothing is built before the user confirms the reading", t[:300])
    r = ui(action="confirm")
    check(r.get("ok") and r["board"]["state"] == "confirmed", "A: the user confirms the reading", r.get("board", {}).get("state"))
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "Build it frame by frame from frame 1" in t, "A: wait says to build", t[-700:])
    build(call, ui, board, grab, [0, 1, 2])
    b = board()
    check(b.get("state") == "done" and all(f.get("built") and f.get("result") for f in b.get("frames", [])),
          "A: every frame built with its shot, the state done", json.dumps(b)[:600])
    ui(action="select_frame", frame=-1)
    grab("3_built")
    # changed again: only frame 2 on is to be built again; up to frame 2 starts at frame 2
    ui(action="move_point", line="leg_fr", point=3, to=[960, 1100])
    b = board()
    check([f.get("stale", False) for f in b["frames"]] == [False, True, True], "A: a change in frame 2 marks frames 2 and 3 to build again",
          [f.get("stale") for f in b["frames"]])
    ui(action="run_to", frame=1)
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "build up to frame 2 again from frame 2" in t and "put the model back as it was after frame 1" in t,
          "A: build up to frame 2: only frame 2, the model already back to frame 1's (card 39X3)", t[-700:])
    # kept with the model
    path = os.path.join(scratch, "x2.3dm")
    def allow():  # SaveAs asks each time: pressed here as the user would
        end = time.time() + 20
        while time.time() < end:
            if any(w.get("modal") for w in evallib.ask(sock_of[0], {"cmd": "windows"}).get("windows", [])):
                evallib.ask(sock_of[0], {"cmd": "press", "target": "Yes"})
                return
            time.sleep(0.2)
    th = threading.Thread(target=allow)
    th.start()
    t, err = call("save_as", path=path)
    th.join()
    check(not err and os.path.exists(path), "A: saved", t[:300])
    call("run_command", command="-New")  # questions about the unsaved model are none: it was just saved
    t, err = call("run_command", command="-Open %s" % path)
    b = board()
    check(not err and len(b.get("frames", [])) == 3 and b.get("state") == "run_to" and any(l["id"] == "leg_fl" and l["points"][3] == [140, 1060] for l in b["lines"]),
          "A: saved and opened again, the storyboard is still there (the user's point too)", (t[:300], json.dumps(b)[:400]))


def scenario_b(call, ui, board, grab, scratch):
    t, err = call("storyboard", op="write", board=dict(BOARD, images=[image_path]))
    check(not err and "draft" in t, "B: the AI's draft", t[:300])
    r = ui(action="confirm")
    check(r.get("ok") and r["board"]["state"] == "confirmed" and not r["board"]["user_changed"], "B: confirmed as it was", r.get("board", {}).get("state"))
    t, err = call("storyboard", op="wait", seconds=5)
    check("the user confirmed" in t and "the user changed" not in t, "B: wait: confirmed, nothing changed", t[:600])
    build(call, ui, board, grab, [0, 1, 2])
    b = board()
    check(b.get("state") == "done" and all(f.get("built") for f in b["frames"]), "B: built", b.get("state"))
    grab("built")
    t, err = call("get_scene")
    check("SubD" in t, "B: the chair is in the model", t[:400])


def scenario_c(call, ui, board, grab, scratch):
    r = ui(action="add_frame")
    check(r.get("ok") and len(r["board"]["frames"]) == 1 and r["board"]["frames"][0]["source"] == "user", "C: the user adds a frame", r)
    r = ui(action="set_frame", frame=0, title="seat", does="a flat seat, a little lower at the front")
    r = ui(action="add_line", frame=0, curve=False, points=SEAT + [[355, 603]])
    lines = r["board"]["lines"]
    check(len(lines) == 1 and lines[0]["closed"] and len(lines[0]["points"]) == 4, "C: a line clicked back to its start is a face", lines)
    r = ui(action="add_line", frame=0, points=[[352, 606], [268, 790], [168, 1036]])
    r = ui(action="add_line", frame=0, points=[[600, 1100], [170, 1030]])
    check(len(r["board"]["joins"]) == 1, "C: a line's end dragged onto another's joins them", r["board"]["joins"])
    ui(action="hand_over")
    grab("1_user_first")
    t, err = call("storyboard", op="wait", seconds=5)
    check("the user drew first and hands it over" in t and "frame 1 (index 0, user" in t, "C: wait says to complete the user's draft", t[-900:])
    b = dict(BOARD, images=[image_path])
    b["frames"] = [dict(BOARD["frames"][0], note="Seat height 450 taken from the photo's proportions.")] + BOARD["frames"][1:]
    t, err = call("storyboard", op="write", board=b)
    got = board()
    f0 = got["frames"][0]
    check(not err and f0["source"] == "user" and f0["does"] == "a flat seat, a little lower at the front" and "Seat height 450" in f0.get("note", "")
          and len(got["frames"]) == 3 and sum(1 for l in got["lines"] if l["source"] == "user") == 3 and "kept the user's" in t,
          "C: the AI completes it: the user's frame and lines kept, its remark in the note", t[:900])
    grab("2_completed")


def model_state(sock):
    """The model as the scene lists it: each object's id, kind and box (rounded to 0.1)."""
    objs = evallib.ask(sock, {"cmd": "scene"}).get("objects", [])
    return sorted((o.get("id"), o.get("kind"), tuple(round(v, 1) for v in (o.get("min") or [])), tuple(round(v, 1) for v in (o.get("max") or [])))
                  for o in objs)


def scenario_d(call, ui, board, grab, scratch):
    sock = sock_of[0]
    t, err = call("storyboard", op="write", board=dict(BOARD, images=[image_path]))
    check(not err and "draft" in t, "D: the AI's draft", t[:300])
    titles = lambda b: [f["title"] for f in b["frames"]]
    # 1. a card dragged from the third place to the first: the marker shows where it goes, its lines go with it
    r = ui(action="drag_frame", frame=2, slot=0)
    b = r.get("board", {})
    check(r.get("ok") and titles(b) == ["two arms", "seat", "four legs"] and r.get("marker_x", -1) >= 0,
          "D: frame 3 dragged before frame 1 (insert marker shown while dragging)", (r.get("marker_x"), b and titles(b)))
    frames_of = {l["id"]: l["frame"] for l in b.get("lines", [])}
    check(frames_of.get("arm_l") == 0 and frames_of.get("seat") == 1 and frames_of.get("leg_fl") == 2, "D: its lines moved with it", frames_of)
    check(r.get("undo", "").startswith("Storyboard: moved frame 3 to 1"), "D: the move is one undo step, named", r.get("undo"))
    grab("1_dragged")
    r = ui(action="drag_frame", frame=0, slot=3)  # and dragged back to the end
    check(r.get("ok") and titles(r["board"]) == ["seat", "four legs", "two arms"], "D: dragged back after the last card", titles(r.get("board", {"frames": []})))
    r = ui(action="drag_frame", frame=1, slot=1)  # dropped where it was: nothing changes
    check(r.get("ok") and titles(r["board"]) == ["seat", "four legs", "two arms"] and r.get("marker_x") == -1,
          "D: dropped where it was: no marker, no change", (r.get("marker_x"), r.get("undo")))
    # 2. Ctrl+Z in the window takes the moves back, Shift+Ctrl+Z makes one again
    r = ui(action="key", key="undo")
    check(r.get("ok") and titles(r["board"]) == ["two arms", "seat", "four legs"] and r.get("redo", "").startswith("Storyboard: moved frame 1 to 3"),
          "D: Ctrl+Z in the window takes the last move back", (titles(r.get("board", {"frames": []})), r.get("redo")))
    r = ui(action="key", key="undo")
    check(r.get("ok") and titles(r["board"]) == ["seat", "four legs", "two arms"] and {l["id"]: l["frame"] for l in r["board"]["lines"]}.get("arm_l") == 2,
          "D: and the first one, its lines back too", titles(r.get("board", {"frames": []})))
    r = ui(action="key", key="redo")
    check(r.get("ok") and titles(r["board"]) == ["two arms", "seat", "four legs"], "D: Shift+Ctrl+Z makes it again", titles(r.get("board", {"frames": []})))
    r = ui(action="key", key="undo")
    check(titles(r["board"]) == ["seat", "four legs", "two arms"], "D: undone again", titles(r["board"]))
    # 3. built frame by frame; a checkpoint at each frame_done
    ui(action="confirm")
    t, err = call("storyboard", op="methods", methods=[{"frame": 0, "method": "SubDPlane", "targets": "the seat outline"},
                                                       {"frame": 1, "method": "ExtrudeSubD", "targets": "the seat's 4 corner faces"},
                                                       {"frame": 2, "method": "ExtrudeSubD, Bridge", "targets": "the side faces, joined at the back"}])
    ui(action="confirm")
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "Build it frame by frame from frame 1" in t, "D: wait says to build", t[-400:])
    states = []
    t, err = call("storyboard", op="set_state", state="building")
    call("set_camera", **CAMERA)
    for i in range(3):
        t, err = call("plan", mode="run", calls=CALLS[i])
        check(not err, "D: frame %d built" % (i + 1), t[:600])
        t, err = call("storyboard", op="frame_done", frame=i)
        check(not err and "shot" in t, "D: frame %d's shot (a checkpoint kept)" % (i + 1), t[:300])
        states.append(model_state(sock))
    check(states[0] != states[1] != states[2], "D: each frame changed the model", [s[:2] for s in states])
    grab("2_built")
    # 4. the user changes frame 2 and asks to build up to it again: the model goes back to frame 1's state by itself
    ui(action="move_point", line="leg_fr", point=3, to=[960, 1100])
    r = ui(action="run_to", frame=1)
    after = model_state(sock)
    check(after == states[0], "D: rebuild from frame 2: the model is back to frame 1's state by itself", (after, states[0]))
    check(r.get("undo", "").startswith("Storyboard: build up to frame 2"), "D: putting it back is one undo step with the ask", r.get("undo"))
    check(r["board"].get("rewound_to") == 0, "D: the board says where the model went back to", r["board"].get("rewound_to"))
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "put the model back as it was after frame 1" in t and "do not undo anything yourself" in t and "storyboard op=methods for frames 2 to 2" in t,
          "D: wait says the model is back and frame 2's reading comes first", t[-700:])
    t, err = call("storyboard", op="methods", methods=[{"frame": 1, "method": "ExtrudeSubD", "targets": "the seat's 4 corner faces"}])
    check(not err and "storyboard: review" in t, "D: the AI's reading of frame 2", t[:200])
    ui(action="confirm")
    check(model_state(sock) == states[0], "D: confirming again leaves the model as it is (already back)", "")
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "from frame 2 (index 1)" in t and "put the model back as it was after frame 1" in t, "D: wait: build from frame 2 on the model as it is", t[-700:])
    t, err = call("plan", mode="run", calls=CALLS[1])
    check(not err, "D: the AI builds frame 2 again", t[:600])
    t, err = call("storyboard", op="frame_done", frame=1)
    check(not err and model_state(sock) == states[1], "D: the model after frame 2 is as it was the first time", (model_state(sock), states[1]))
    b = board()
    check([f.get("stale", False) for f in b["frames"]] == [False, False, True] and "rewound_to" not in b, "D: frame 2 current, frame 3 still to build",
          [f.get("stale") for f in b["frames"]])
    grab("3_rebuilt_frame2")
    # 5. the main window's undo (MCP's undo runs it) reaches the board's changes in time order with the model's
    was = board()["frames"][2]["does"]
    r = ui(action="type_frame_text", frame=2, text="the arms, merged at the back")
    check(r.get("ok") and r["board"]["frames"][2]["does"] == "the arms, merged at the back", "D: the user types frame 3's sentence", r.get("board", {}).get("frames", [{}] * 3)[2])
    t, err = call("run_command", command="Line 2000,0,0 2100,0,0")
    n_line = len(model_state(sock))
    t, err = call("undo")
    check(not err and len(model_state(sock)) == n_line - 1 and board()["frames"][2]["does"] == "the arms, merged at the back",
          "D: undo takes back the model's last step first (the line), the sentence stays", t[:300])
    t, err = call("undo")
    check(not err and board()["frames"][2]["does"] == was and model_state(sock) == states[1], "D: the next undo takes back the sentence", (t[:300], board()["frames"][2]["does"]))
    t, err = call("redo")
    check(not err and board()["frames"][2]["does"] == "the arms, merged at the back", "D: redo types it again", t[:300])


def save_as(call, path):
    """MCP's save_as, the save question answered Yes as the user would."""
    def allow():
        end = time.time() + 20
        while time.time() < end:
            if any(w.get("modal") for w in evallib.ask(sock_of[0], {"cmd": "windows"}).get("windows", [])):
                evallib.ask(sock_of[0], {"cmd": "press", "target": "Yes"})
                return
            time.sleep(0.2)
    th = threading.Thread(target=allow)
    th.start()
    t, err = call("save_as", path=path)
    th.join(timeout=25)
    return t, err


def model_of(ui):
    """The model as the checkpoints keep it: objects (type, layer, box; no ids, they change when a file is read), the layer
    table, the current layer and the named views."""
    r = ui(action="model")
    objs = sorted((o["type"], o["layer"], tuple(o["min"]), tuple(o["max"])) for o in r.get("objects", []))
    return {"objects": objs, "layers": r.get("layers"), "current": r.get("current_layer"), "views": r.get("named_views")}, r


def with_id(calls, sid):
    return [dict(c, id=sid) if "id" in c else c for c in calls]


E_FILE = [None]
E_STATES = []
# Frame 2's own changes to the layers and the named views (made again the same way when it is built again).
FRAME2_EXTRA = [{"tool": "run_command", "command": "-Layer Color Seat #3366cc Lock Seat Enter"},
                {"tool": "run_command", "command": "NamedView Delete Chair34"},
                {"tool": "run_command", "command": "NamedView Save Legs"}]


def scenario_e1(call, ui, board, grab, scratch):
    """Card 39X4, first half: three frames built (frame 1 also makes a layer and a named view, frame 2 changes the layer and
    the view, frame 3 adds a layer), each with its checkpoint; saved; the app is closed."""
    t, err = call("storyboard", op="write", board=dict(BOARD, images=[image_path]))
    check(not err and "draft" in t, "E: the AI's draft", t[:300])
    ui(action="confirm")
    call("storyboard", op="methods", methods=[{"frame": 0, "method": "SubDPlane", "targets": "the seat outline"},
                                              {"frame": 1, "method": "ExtrudeSubD", "targets": "the seat's 4 corner faces"},
                                              {"frame": 2, "method": "ExtrudeSubD, Bridge", "targets": "the side faces, joined at the back"}])
    ui(action="confirm")
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "Build it frame by frame from frame 1" in t, "E: wait says to build", t[-300:])
    call("storyboard", op="set_state", state="building")
    call("set_camera", **CAMERA)
    extra = [
        [{"tool": "run_command", "command": "-Layer New Seat #cc3333 Enter"},
         {"tool": "run_command", "command": "NamedView Save Chair34"}],
        FRAME2_EXTRA,
        [{"tool": "run_command", "command": "-Layer New Arms #33aa55 Enter"}],
    ]
    sizes = []
    for i in range(3):
        t, err = call("plan", mode="run", calls=CALLS[i] + extra[i])
        check(not err, "E: frame %d built (with its layer and view changes)" % (i + 1), t[:600])
        call("set_camera", **CAMERA)
        t, err = call("storyboard", op="frame_done", frame=i)
        check(not err and "shot" in t, "E: frame %d done, its checkpoint kept" % (i + 1), t[:300])
        st, raw = model_of(ui)
        E_STATES.append(st)
        sizes.append(raw.get("checkpoints"))
    check(sizes[-1] == [-1, 0, 1, 2], "E: checkpoints before frame 1 and after frames 1 to 3", sizes)
    s1, s2 = E_STATES[0], E_STATES[1]
    check(any(l["name"] == "Seat" and l["color"] == "#cc3333" and not l["locked"] for l in s1["layers"]) and
          any(l["name"] == "Seat" and l["color"] == "#3366cc" and l["locked"] for l in s2["layers"]) and
          [v["name"] for v in s1["views"]] == ["Chair34"] and [v["name"] for v in s2["views"]] == ["Legs"], "E: frame 2 changed the layer and the named views", (s1["layers"], s2["layers"], s1["views"], s2["views"]))
    # undoing "frame 3 built" takes its checkpoint away; redo puts it back (item 3)
    t, err = call("undo")
    r = ui(action="model")
    check(not err and r.get("checkpoints") == [-1, 0, 1] and not board()["frames"][2].get("built"), "E: undo of frame 3's frame_done takes its checkpoint away", (t[:200], r.get("checkpoints")))
    t, err = call("redo")
    r = ui(action="model")
    check(not err and r.get("checkpoints") == [-1, 0, 1, 2] and board()["frames"][2].get("built"), "E: redo puts it back", (t[:200], r.get("checkpoints")))
    # saved: and once more without the checkpoints, to see what they cost
    path = os.path.join(E_DIR, "e.3dm")
    t, err = save_as(call, path)
    check(not err and os.path.exists(path), "E: saved", t[:300])
    E_FILE[0] = path
    if os.environ.get("DN39X4_KEEP"):  # a copy of the file to look at
        shutil.copy(path, os.environ["DN39X4_KEEP"])
    print("     file with checkpoints: %d bytes" % os.path.getsize(path))


def scenario_e2(call, ui, board, grab, scratch):
    """Card 39X4, second half: a new instance opens the file; the user changes frame 2 and asks to build from it; the model,
    its layers and named views go back to frame 1's by themselves; the AI builds frame 2 on it."""
    t, err = call("run_command", command="-Open %s" % E_FILE[0])
    b = board()
    st, raw = model_of(ui)
    check(not err and b.get("state") == "done" and raw.get("checkpoints") == [-1, 0, 1, 2], "E: opened again: the storyboard and its 4 checkpoints are there",
          (t[:300], b.get("state"), raw.get("checkpoints")))
    check(st["objects"] == E_STATES[2]["objects"] and st["layers"] == E_STATES[2]["layers"], "E: the model as it was saved (after frame 3)", "")
    ui(action="move_point", line="leg_fr", point=3, to=[960, 1100])
    r = ui(action="run_to", frame=1)
    st, raw = model_of(ui)
    check(st["objects"] == E_STATES[0]["objects"], "E: from frame 2: the model is back to frame 1's by itself", (st["objects"], E_STATES[0]["objects"]))
    check(st["layers"] == E_STATES[0]["layers"] and st["current"] == E_STATES[0]["current"], "E: the layers too (Seat red, not locked, no Arms)",
          (st["layers"], E_STATES[0]["layers"]))
    check(st["views"] == E_STATES[0]["views"], "E: and the named views (Chair34 again, not Legs)", (st["views"], E_STATES[0]["views"]))
    check(r.get("undo", "").startswith("Storyboard: build up to frame 2") and r["board"].get("rewound_to") == 0 and r["board"].get("rewound_layers")
          and r["board"].get("rewound_views"), "E: one undo step; the board says where it went back to, with layers and views",
          (r.get("undo"), r.get("board", {}).get("rewound_to")))
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "put the model back as it was after frame 1" in t and "layers and named views too" in t and "do not undo anything yourself" in t,
          "E: wait says the model, layers and views are back", t[-700:])
    call("storyboard", op="methods", methods=[{"frame": 1, "method": "ExtrudeSubD", "targets": "the seat's 4 corner faces"}])
    ui(action="confirm")
    t, err = call("storyboard", op="wait", seconds=5)
    check(not err and "from frame 2 (index 1)" in t, "E: wait: build from frame 2", t[-500:])
    subd = [o for o in evallib.ask(sock_of[0], {"cmd": "scene"}).get("objects", []) if o.get("kind") == "SubD"]
    check(len(subd) == 1, "E: one SubD (the seat) to build on", subd)
    sid = subd[0]["id"] if subd else 1
    t, err = call("plan", mode="run", calls=with_id(CALLS[1], sid) + FRAME2_EXTRA)
    check(not err, "E: the AI builds frame 2 from the reopened file", t[:600])
    call("set_camera", **CAMERA)
    t, err = call("storyboard", op="frame_done", frame=1)
    st, raw = model_of(ui)
    check(not err and st["objects"] == E_STATES[1]["objects"] and st["layers"] == E_STATES[1]["layers"] and st["views"] == E_STATES[1]["views"],
          "E: the model after frame 2 is as it was the first time", (st["objects"], E_STATES[1]["objects"]))
    b = board()
    check([f.get("stale", False) for f in b["frames"]] == [False, False, True], "E: frame 3 still to build", [f.get("stale") for f in b["frames"]])
    # undo frame 2's frame_done: its new checkpoint goes, the one read from the file comes back
    t, err = call("undo")
    check(ui(action="model").get("checkpoints") == [-1, 0, 1, 2] and board()["frames"][1].get("stale"), "E: undo frame 2's frame_done: the checkpoint read from the file is back, frame 2 waits again", t[:200])


E_DIR = tempfile.mkdtemp(prefix="dn39x4-")
image_dir = tempfile.mkdtemp(prefix="dn39x2img-")
image_path = image or os.path.join(image_dir, "plain.png")
if not image:
    plain_png(image_path)
try:
    for key, fn in (("a", scenario_a), ("b", scenario_b), ("c", scenario_c), ("d", scenario_d)):
        if key in only:
            session(key, fn)
    if "e" in only:
        session("e1", scenario_e1)
        if E_FILE[0]:
            session("e2", scenario_e2)
finally:
    shutil.rmtree(image_dir, ignore_errors=True)
    shutil.rmtree(E_DIR, ignore_errors=True)
sys.exit(1 if failed else 0)
