# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39M1 (docs/commands/batch39_plan.md): the command sweep. Every done command is called once through MCP, the way
an AI would call it, and judged on five points:

  1 one_call   done with one run_command line (picks given by part= / object= / click= / select), nothing left waiting
  2 says       the reply says what was made / changed / deleted (ids, kinds, sizes), or why nothing was and how to fix it
  3 one_undo   one undo takes the whole call back (and only it)
  4 no_tail    no command left waiting, no window popping up (a command whose job is a window: the reply says so)
  5 agrees     describe_command's structure (and the guide's example) matches what happened

How a call is made: from describe_command's structure (build/generated/app/command_schema.json, batch 30A) and, when
the command has one, its guide's example (data/mcp/command_guides.json: setup, select, example, then). Commands with a
guide run in the guide's setup; the others in the small model the structure was walked in (a line, a circle, a plane,
a box, a mesh box, a SubD box and a point). Plain inputs (points, numbers, options, Enter) go into the one
run_command line; objects the first step wants are selected before (select); faces, edges, curves and clicks are given
with send_input part= / object= / click=.

One test instance (its own socket, scratch settings, a scratch Claude Desktop config), commands one after another.
Between commands the model is emptied, the windows closed and the undo history cleared; after a command that is not a
modeling one (views, construction planes, display modes, settings), when the viewports changed, or when the command
history nears its 500 lines, the next command gets a fresh instance. A watchdog stops the instance at 1.5 GB or 90 s
for a call; the instance is started again and the command is recorded as crashed / timed out (with the windows that
were waiting for an answer).

Four kinds, judged by what each should do: modeling (its structure's walk changed the model), no_change (reading,
selecting, views, settings), window (carried out by the window itself) and file (Full permission: run at Modeling,
only the refusal is judged). A command whose structure stops before the end gives no complete call: points 1 and 4
are not judged for it, point 5 fails (class structure_not_walked).

Results go to <out>/runs.jsonl (one line a command, appended: a run can stop and go on later) and --summary judges the
records again (the judging can change without running the commands) and writes <out>/results.json (the latest record
per command) and <out>/summary.json (totals, problem classes, and which of the modeling guide's commands are in which).

  python3 tools/eval/command_sweep.py --app <DNURBS> [--only A,B] [--category curve,solid] [--redo] [--limit N]
  python3 tools/eval/command_sweep.py --summary

Standard library only. Does not touch the user's DNURBS: it never uses the default control socket.
"""
import argparse
import collections
import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import evallib as ev  # noqa: E402

REPO = ev.REPO
OUT = os.path.join(REPO, "data", "mcp", "eval", "results", "command_sweep")
SCHEMA = os.path.join(REPO, "build", "generated", "app", "command_schema.json")
GUIDES = os.path.join(REPO, "data", "mcp", "command_guides.json")

CALL_SECONDS = 90           # watchdog: one call
RSS_LIMIT = 1536 * 1024     # watchdog: KB (1.5 GB)
RESTART_EVERY = 150         # a fresh instance now and then, so settings one command leaves do not pile up
# The command history keeps 500 lines; once it is full, run_command's answers lose the command's own lines (found by
# this sweep's first run, docs/commands/command_sweep_report.md). Started again before that, so each command is judged
# on its own answer.
HISTORY_LIMIT = 400

# The structure's small model (src/core/CommandSchema.cpp, kFixture), in the same order.
FIXTURE = ["Line 0,0,0 10,0,0", "Circle 20,5,0 5", "Plane 0,20,0 10,30,0", "Box 20,20,0 30,30,0 10",
           "MeshBox 40,0,0 50,10,0 10", "SubDBox 40,20,0 50,30,0 10", "Point 0,-10,0"]
FIX_KIND = ["curve", "curve", "surface", "polysurface", "mesh", "SubD", "point"]
BOX, MESH, SUBD, LINE = 3, 4, 5, 0
FACE_POINT = "25,25,10"  # a point on the box's top face

# Object detail keys that are not the object's state (help text, selection).
SKIP_KEYS = {"made_by", "faces_and_edges", "selected", "hint", "next", "parts"}


# ------------------------------------------------------------------------------------------------ the test instance
class Watch(threading.Thread):
    """Reads the instance's memory every half second; stops it above the limit."""

    def __init__(self, pid):
        super().__init__(daemon=True)
        self.pid, self.peak, self.killed, self.stop_ = pid, 0, False, False

    def run(self):
        while not self.stop_:
            try:
                out = subprocess.run(["ps", "-o", "rss=", "-p", str(self.pid)], capture_output=True, text=True, timeout=5).stdout.strip()
                rss = int(out) if out else 0
            except Exception:
                rss = 0
            if not rss:
                return
            self.peak = max(self.peak, rss)
            if rss > RSS_LIMIT:
                self.killed = True
                try:
                    os.kill(self.pid, signal.SIGKILL)
                except OSError:
                    pass
                return
            time.sleep(0.5)


class Session:
    def __init__(self, app, sock, scratch):
        self.app, self.sock, self.scratch = app, sock, scratch
        self.inst = self.mcp = self.watch = None
        self.used = 0
        self.dirty = False
        self.views0 = None

    def start(self):
        self.inst = ev.Instance(self.app, self.sock, self.scratch).start(timeout=60)
        self.mcp = ev.Mcp(self.app, self.sock, self.scratch)
        self.watch = Watch(self.inst.proc.pid)
        self.watch.start()
        self.used = 0
        self.views0 = views(self)

    def alive(self):
        return self.inst is not None and self.inst.proc is not None and self.inst.proc.poll() is None

    def stop(self):
        if self.watch:
            self.watch.stop_ = True
        if self.mcp:
            try:
                self.mcp.p.kill()
            except Exception:
                pass
            self.mcp = None
        if self.inst:
            if self.inst.proc and self.inst.proc.poll() is None:
                self.inst.proc.kill()
                try:
                    self.inst.proc.wait(10)
                except Exception:
                    pass
            self.inst = None
        if os.path.exists(self.sock):
            try:
                os.unlink(self.sock)
            except OSError:
                pass

    def call(self, tool, args):
        """One MCP tool call: (text, is_error, seconds, timed_out)."""
        t0 = time.time()
        r = self.mcp.rpc("tools/call", {"name": tool, "arguments": args}, timeout=CALL_SECONDS)
        dt = time.time() - t0
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        timed_out = "error" in r and "no answer in" in r["error"].get("message", "")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        return text, bool(res.get("isError")) or "error" in r, dt, timed_out

    def ctl(self, req, timeout=None):
        if timeout is None:  # card 77F: measuring a heavy result (a chain of 259 links) takes a minute on a busy machine
            timeout = 120 if req.get("cmd") in ("object", "check") else 30
        return ev.ask(self.sock, req, timeout=timeout)


def history_total(s):
    try:
        return int(s.ctl({"cmd": "history", "lines": 1}, timeout=10).get("total") or 0)
    except Exception:
        return 0


def views(s):
    """The viewports shown (names and places): a command that changes them is followed by a fresh instance."""
    try:
        return json.dumps(s.ctl({"cmd": "ui"}, timeout=10).get("viewports", []), sort_keys=True)
    except Exception:
        return None


# --------------------------------------------------------------------------------------------- reading the model
def norm_kind(d):
    """An object's kind in the words of the structure's made_in_walk (CommandGuides.cpp guideKindOf)."""
    k = (d.get("kind") or "").lower()
    closed = bool(d.get("closed")) or bool(d.get("solid"))
    if k in ("point",):
        return "point"
    if "pointcloud" in k:
        return "point cloud"
    if "curve" in k:
        return "closed curve" if closed else "curve"
    if k in ("brep", "extrusion"):
        one = d.get("faces") == 1
        return ("closed " if closed else "") + ("surface" if one else "polysurface")
    if "surface" in k:
        return "surface"
    if k == "mesh":
        return "closed mesh" if closed else "mesh"
    if k == "subd":
        return "closed subd" if closed else "subd"
    if k == "textdot":
        return "dot"
    if k == "text":
        return "text"
    if k.startswith("dim") or "dimension" in k or k == "centermark":  # a centre mark is a dimension (ON_Centermark)
        return "dimension"
    if k == "hatch":
        return "hatch"
    if k in ("instanceref", "instancereference", "block instance"):
        return "block instance"
    if "morph" in k or "cage" in k:
        return "cage"
    if k == "sdf":  # an SDF object's geometry is its mesh: the structure's walk calls it a closed mesh
        return "closed mesh"
    return k


def model(s):
    """{id: signature dict} for every object (scene rows and details), read only."""
    rows = s.ctl({"cmd": "scene"}).get("objects", [])
    ids = [o["id"] for o in rows]
    det = {}
    for i in range(0, len(ids), 200):
        for d in s.ctl({"cmd": "object", "ids": ids[i:i + 200]}).get("objects", []):
            det[d.get("id")] = d
    out = {}
    for o in rows:
        d = dict(det.get(o["id"], {}))
        d.update(o)
        out[o["id"]] = {k: v for k, v in d.items() if k not in SKIP_KEYS}
    return out


def diff(a, b):
    added = [i for i in b if i not in a]
    removed = [i for i in a if i not in b]
    changed = [i for i in b if i in a and json.dumps(a[i], sort_keys=True) != json.dumps(b[i], sort_keys=True)]
    return added, removed, changed


def made_text(after, added, removed, changed):
    c = collections.Counter(norm_kind(after[i]) for i in added)
    parts = ["%d %s" % (n, k) for k, n in sorted(c.items())]
    if removed:
        parts.append("removed %d" % len(removed))
    if changed:
        parts.append("changed %d" % len(changed))
    return ", ".join(parts) or "nothing"


def parse_made(text):
    """'1 closed polysurface, removed 2, changed 1' -> ({kind: n}, removed, changed)."""
    kinds, removed, changed = {}, 0, 0
    if not text or text == "nothing":
        return kinds, 0, 0
    for p in text.split(", "):
        m = re.match(r"(\d+) (.+)$", p.strip())
        if p.startswith("removed "):
            removed = int(p.split()[1])
        elif p.startswith("changed "):
            changed = int(p.split()[1])
        elif m:
            kinds[m.group(2)] = int(m.group(1))
    return kinds, removed, changed


# ------------------------------------------------------------------------------------------------- making the call
def ids_in(text, word):
    m = re.search(word + r" object ids: \[([^\]]*)\]", text)
    return [int(x) for x in re.findall(r"\d+", m.group(1))] if m else []


def reported_ids(replies):
    """Ids the replies name as new, changed or removed (the bridge's lines and lists)."""
    out = set(int(x) for r in replies for x in re.findall(r"(?:new|changed|removed): id (\d+)", r))
    for r in replies:
        out |= set(ids_in(r, "new")) | set(ids_in(r, "removed"))
    return out


def is_plain(given):
    return not re.match(r"(click at|face \d|edge \d|mesh |SubD |a curve|a point on|the \d+ object|objects selected|Enter \()", given)


def plan_from_schema(sc):
    """Calls from the structure's steps in the small model: [('pre_select', kinds) | ('word', w) | ('input', args)].
    Plain inputs become words of the line until the first pick; after a pick they are sent with send_input."""
    out, notes = [], []
    first = True
    for st in sc.get("steps", []):
        given = st.get("given", "")
        if not given:
            continue
        for g in [x.strip() for x in given.split(";")]:
            if not g:
                continue
            m = re.match(r"the (\d+) objects? of its kinds selected, then Enter", g)
            if m or g.startswith("objects selected"):
                if first and sc.get("selection") in ("selection or asks", "selection first"):
                    out.append(("pre_select", st.get("kinds", [])))
                else:
                    out.append(("pick_objects", st.get("kinds", [])))
                    out.append(("input", {"key": "Enter"}))
            elif g.startswith("click at "):
                out.append(("input", {"click": [float(x) for x in g[9:].split(",")]}))
            elif re.match(r"(face|edge) \d+ of a solid", g):
                w, n = g.split()[:2]
                out.append(("input", {"part": {"id": ("fix", BOX), w: int(n)}}))
            elif re.match(r"mesh (face|edge|vertex) \d+", g):
                w, n = g.split()[1:3]
                out.append(("input", {"part": {"id": ("fix", MESH), w: int(n)}}))
            elif re.match(r"SubD (face|edge|vertex) \d+", g):
                w, n = g.split()[1:3]
                out.append(("input", {"part": {"id": ("fix", SUBD), w: int(n)}}))
                if "then Enter" in g:
                    out.append(("input", {"key": "Enter"}))
            elif g.startswith("a curve"):
                # The line first, the circle next (a second curve is another one).
                n = sum(1 for k, v in out if k == "input" and "object" in v)
                out.append(("input", {"object": {"id": ("fix", [LINE, 1][n % 2])}}))
            elif g.startswith("a point on the face"):
                out.append(("input", {"click": [float(x) for x in FACE_POINT.split(",")]}))
            elif g.startswith("Enter ("):
                notes.append(g[6:].strip("()"))
                out.append(("word", "Enter"))
            elif g == "<none>":
                continue
            else:
                w = g
                for pre in ("point ", "its option ", "text "):
                    if w.startswith(pre):
                        w = w[len(pre):]
                out.append(("word", w))
            first = False
    return out, notes


def plan_from_guide(gd):
    out = []
    for t in gd.get("then", []) or []:
        if isinstance(t, str):
            if t.lower() == "enter":
                out.append(("word", "Enter"))
            elif t.lower() == "escape":
                out.append(("input", {"key": "Escape"}))
            else:  # card 77F: one input with spaces in it (a line of a step graph) is quoted on one command line
                out.append(("word", '"%s"' % t if " " in t and '"' not in t else t))
        elif "click" in t:
            out.append(("input", {"click": t["click"]}))
        elif "select" in t:
            out.append(("select", t["select"]))
        elif "part" in t:
            p = dict(t["part"])
            p["id"] = ("made", p.pop("object", 0))
            out.append(("input", {"part": p}))
    return out


# ------------------------------------------------------------------------------------------------------ the sweep
def reset(s):
    """Nothing waiting, no window, an empty model, no undo history. False when it could not be done."""
    for _ in range(3):
        st = s.ctl({"cmd": "state"})
        if not st.get("running") and not st.get("playing"):
            break
        s.ctl({"cmd": "key", "key": "Escape"})
        time.sleep(0.2)
    for _ in range(5):
        wins = s.ctl({"cmd": "windows", "controls": False}).get("windows", [])
        if not wins:
            break
        w = wins[0]
        for target in ("Close", "Cancel", "OK", "Done"):
            if s.ctl({"cmd": "press", "window": w.get("title", ""), "target": target}).get("ok"):
                break
        else:
            s.ctl({"cmd": "key", "key": "Escape"})
        time.sleep(0.2)
    if s.ctl({"cmd": "windows", "controls": False}).get("windows"):
        return False
    # Card 39M2d: Purge too, so block definitions (and layers) one command made do not stay for the next: a guide
    # setup making block "Chair" again would stop at "There is a block named Chair already".
    s.call("run_command", {"command": "Show\nUnlock\nSelAll\nDelete\nPurge Enter\nClearUndo Yes\nSelNone"})
    st = s.ctl({"cmd": "state"})
    if st.get("running"):
        s.ctl({"cmd": "key", "key": "Escape"})
    return s.ctl({"cmd": "state"}).get("objects") == 0 and not s.ctl({"cmd": "state"}).get("running")


def kinds_match(kinds, k):
    if not kinds:
        return True
    return k in set(kinds)


def waiting(s):
    st = s.ctl({"cmd": "state"})
    return st.get("running") or "", st.get("prompt") or ""


def history_words(replies):
    """The command's own lines in the replies (not the bridge's object lists)."""
    out = []
    for r in replies:
        if "history:" in r:
            for line in r.split("history:", 1)[1].splitlines():
                line = line.strip()
                if line and not line.startswith("Command: ") and not line.startswith("[AI]") and not line.startswith("ReadCommandFile"):
                    out.append(line)
    return out


# Card 39M2a: the lines MCP's bridge adds when a call changed something on screen but no object (src/McpLook.cpp).
LOOK_LINE = re.compile(r"^(view [^:]+: |display [^:]+: |viewports shown: |active viewport: |selection: |panel: |window opened: |"
                       r"window closed: |nothing changed: )")


def look_lines(replies):
    out = []
    for r in replies:
        for line in r.split("history:", 1)[0].splitlines():
            if LOOK_LINE.match(line.strip()):
                out.append(line.strip())
    return out


# Card 77F: commands whose work is the undo history itself: the setup's steps are what they act on, so the history is
# not cleared before them, and the sweep's own undo after them would judge nothing (criterion 3 is left out).
UNDOERS = {"Undo", "Redo", "UndoMultiple", "RedoMultiple", "UndoSelected", "ClearUndo"}


def stamp(s):
    """(document revision, undo steps): what the program itself counts as a change of the document."""
    st = s.ctl({"cmd": "state"})
    return int(st.get("revision") or 0), int((st.get("undo") or {}).get("steps") or 0)


def revisions_after(s, rev):
    """The document's own record of the changes after `rev`: [{"revision", "what", "objects"}]. It sees what the sweep's
    reading of the objects cannot: attributes, groups, details, normals, masks, a different structure in the same box."""
    try:
        rows = s.ctl({"cmd": "history", "kind": "revisions", "lines": 20}).get("rows", [])
    except Exception:  # noqa: BLE001
        return []
    return [{k: r.get(k) for k in ("revision", "what", "objects")} for r in rows if int(r.get("revision") or 0) > rev]


def screen_lines(replies):
    """The bridge's lines for a change on screen (a view, a display mode, a panel, a window): not the selection, which a
    command that did nothing also clears, and not 'nothing changed'."""
    return [x for x in look_lines(replies) if not x.startswith(("selection: ", "nothing changed: "))]


def real_change(rec):
    """Card 77F: did the command change something, by evidence of its own? The objects read before and after differ; or
    the document recorded a change that touched objects; or it recorded one that touched none (a layer, a page, a
    setting) and the command said so; or the screen changed. Returns the evidence in a few words, or ''."""
    if rec.get("added") or rec.get("removed") or rec.get("changed"):
        return "objects differ"
    rows = rec.get("revisions") or []
    for r in rows:
        if (r.get("objects") or 0) > 0:
            return "document revision: %s, %d object(s)" % (r.get("what"), r["objects"])
    if rows and [x for x in rec.get("said", []) if not re.match(r"^\S+: cancelled\.?$", x)]:
        return "document revision: %s" % rows[-1].get("what")
    if rec.get("screen"):
        return "screen: " + rec["screen"][0][:100]
    return ""


def step_of(sc, prompt):
    for i, st in enumerate(sc.get("steps", [])):
        p = st.get("prompt", "")
        if p and (prompt.startswith(p) or p.startswith(prompt.split(" (")[0].strip())):
            return i
    return -1


def category(sc, reg):
    """file (Full permission), window (carried out by the window), no_change (its walk changed nothing: reading,
    selecting, views, settings ...), modeling (the rest)."""
    if sc.get("permission") == "full":
        return "file"
    if sc.get("runs") == "window":
        return "window"
    if sc.get("walked_to_end") and sc.get("made_in_walk") == "nothing":
        return "no_change"
    if not sc.get("walked_to_end") and sc.get("id", "").split(".")[0] in ("analyze", "help", "view", "display", "window", "select", "cplane"):
        return "no_change"
    return "modeling"


def own_paths(line):
    """Card 77F: the guides name the source's sample files as /full/path/examples/... (a whole path is wanted) or
    examples/...: the file in this source tree."""
    return re.sub(r"(^|\s)(?:/full/path/)?(examples/\S+)", lambda m: m.group(1) + os.path.join(REPO, m.group(2)), line)


def sweep_one(s, name, sc, gd):
    rec = {"name": name, "id": sc.get("id"), "runs": sc.get("runs"), "selection": sc.get("selection"),
           "schema_walked_to_end": sc.get("walked_to_end"), "schema_made": sc.get("made_in_walk", ""),
           "guide": bool(gd), "calls": [], "notes": []}
    rec["category"] = category(sc, None)
    if not reset(s):
        rec["error"] = "could not empty the model / close the windows before it"
        return rec, True
    # The model.
    setup = [own_paths(x) for x in gd.get("setup") or []] if gd else FIXTURE
    made = []
    if setup:
        text, err, dt, to = s.call("run_command", {"command": "\n".join(setup)})
        made = ids_in(text, "new")
        if "it needs Full" in text:
            rec["setup_needs_full"] = True  # card 77F: what the example works on cannot be made at Modeling
        if s.ctl({"cmd": "state"}).get("running"):
            s.ctl({"cmd": "key", "key": "Escape"})
            rec["notes"].append("setup left a command waiting")
    # A guide's setup may end by picking (SelSubDEdges ...): kept, as the structure's walk keeps it.
    keep = bool(gd) and any(l.split(" ")[0].lower().startswith("sel") for l in setup)
    undoer = name in UNDOERS
    tidy = [] if undoer else ["ClearUndo Yes"]
    if not keep:
        tidy.append("SelNone")
    if tidy:
        s.call("run_command", {"command": "\n".join(tidy)})
    fix = {i: (made[i] if i < len(made) else None) for i in range(len(FIXTURE))}

    def ident(v):
        if isinstance(v, tuple):
            src, i = v
            return made[i] if i < len(made) else -1
        return v

    def fix_kind(i):
        o = s_before.get(made[i]) if i < len(made) else None
        return norm_kind(o) if o else ""

    s_before = model(s)
    rev0, steps0 = stamp(s)

    # The calls.
    calls = []  # (tool, args)
    if gd:
        words = own_paths(gd.get("example", name)).split()
        line_words = list(words)
        rest = plan_from_guide(gd)
        sel = gd.get("select", "")
        if sel:
            calls.append(("select", {"ids": "all"} if sel == "all" else {"ids": [made[int(i)] for i in sel.split() if int(i) < len(made)]}))
        # Typed inputs before the first pick go into the one line.
        while rest and rest[0][0] == "word":
            line_words.append(rest.pop(0)[1])
        calls.append(("run_command", {"command": " ".join(line_words)}))
        for kind, v in rest:
            if kind == "word":
                calls.append(("send_input", {"key": "Enter"} if v.lower() == "enter" else {"text": v}))
            elif kind == "select":
                calls.append(("select", {"ids": "all"} if v == "all" else {"ids": [made[int(i)] for i in str(v).split() if int(i) < len(made)]}))
            else:
                if "part" in v:
                    v = {"part": dict(v["part"], id=ident(v["part"]["id"]))}
                calls.append(("send_input", v))
        rec["from"] = "guide example"
    else:
        plan, notes = plan_from_schema(sc)
        rec["notes"] += notes
        line_words = [name]
        pre = None
        i = 0
        while i < len(plan) and plan[i][0] in ("pre_select", "word"):
            if plan[i][0] == "pre_select":
                pre = plan[i][1]
            else:
                line_words.append(plan[i][1])
            i += 1
        if pre is None and sc.get("selection") == "selection first":
            pre = []
        if pre is not None:
            ids = [made[j] for j in range(len(made)) if j < len(FIX_KIND) and kinds_match(pre, FIX_KIND[j])]
            calls.append(("select", {"ids": ids}))
        calls.append(("run_command", {"command": " ".join(line_words)}))
        for kind, v in plan[i:]:
            if kind == "word":
                calls.append(("send_input", {"key": "Enter"} if v.lower() == "enter" else {"text": v}))
            elif kind == "pick_objects":
                ids = [made[j] for j in range(len(made)) if j < len(FIX_KIND) and kinds_match(v, FIX_KIND[j])]
                calls.append(("send_input", {"objects": ids}))
            elif kind == "pre_select":
                ids = [made[j] for j in range(len(made)) if j < len(FIX_KIND) and kinds_match(v, FIX_KIND[j])]
                calls.append(("select", {"ids": ids}))
            else:
                if "part" in v:
                    v = {"part": dict(v["part"], id=ident(v["part"]["id"]))}
                if "object" in v:
                    v = {"object": dict(v["object"], id=ident(v["object"]["id"]))}
                calls.append(("send_input", v))
        rec["from"] = "structure" if sc.get("walked_to_end") else "structure (not walked to the end)"

    # Run them; stop giving inputs once the command has ended.
    replies, t_all, crashed, timed_out = [], 0.0, False, False
    started = False
    windows_seen = []
    for tool, args in calls:
        if started and tool == "send_input":
            if not waiting(s)[0]:
                rec["notes"].append("ended before all planned inputs (%d left)" % (len(calls) - len(rec["calls"])))
                break
        text, err, dt, to = s.call(tool, args)
        t_all += dt
        rec["calls"].append({"tool": tool, "args": args, "reply": text[:2500], "error": err, "seconds": round(dt, 2)})
        if tool == "run_command":
            started = True
            replies.append(text)
            w = s.ctl({"cmd": "windows", "controls": False}).get("windows", []) if s.alive() else []
            windows_seen += [x.get("title") for x in w]
        elif tool == "send_input":
            replies.append(text)
        if to or not s.alive():
            crashed, timed_out = not s.alive(), to
            if to and s.alive():  # what kept the call: a window waiting for an answer?
                try:
                    rec["windows_at_timeout"] = [{"title": w.get("title"), "modal": w.get("modal")}
                                                 for w in s.ctl({"cmd": "windows", "controls": False}, timeout=5).get("windows", [])]
                    rec["prompt_at_timeout"] = s.ctl({"cmd": "state"}, timeout=5).get("prompt")
                except Exception:
                    pass
            break
    rec["seconds"] = round(t_all, 2)
    rec["peak_rss_mb"] = round(s.watch.peak / 1024, 1) if s.watch else None
    if crashed or timed_out or not s.alive():
        rec["crashed"] = not s.alive() or crashed
        rec["timed_out"] = timed_out
        rec["killed_for_memory"] = bool(s.watch and s.watch.killed)
        return rec, True

    # After: waiting? windows? the model.
    run_name, prompt = waiting(s)
    wins = s.ctl({"cmd": "windows", "controls": False}).get("windows", [])
    rec["left_waiting"] = bool(run_name)
    rec["prompt"] = prompt if run_name else ""
    rec["waiting_step"] = step_of(sc, prompt) if run_name else None
    rec["windows"] = [{"title": w.get("title"), "modal": w.get("modal")} for w in wins]
    if run_name:
        s.ctl({"cmd": "key", "key": "Escape"})
        time.sleep(0.1)
        if waiting(s)[0]:
            s.ctl({"cmd": "key", "key": "Escape"})
    s_after = model(s)
    added, removed, changed = diff(s_before, s_after)
    rec["revisions"] = revisions_after(s, rev0)
    rec["undo_depth"] = [steps0, stamp(s)[1]]
    rec["screen"] = screen_lines(replies)
    rec["made"] = made_text(s_after, added, removed, changed)
    rec["added"], rec["removed"], rec["changed"] = added, removed, changed

    # Undo.
    rec["reported"] = sorted(reported_ids(replies))
    if undoer:
        rec["undo_steps"] = None
    elif added or removed or changed or rec["reported"] or rec["revisions"]:
        text, err, dt, to = s.call("undo", {})
        rec["undo_reply"] = text[:800]
        s1 = model(s)
        if not any(diff(s_before, s1)):
            rec["undo_steps"] = 1
        elif not any(diff(s_after, s1)):
            rec["undo_steps"] = 0
        else:
            text, err, dt, to = s.call("undo", {})
            s2 = model(s)
            rec["undo_steps"] = 2 if not any(diff(s_before, s2)) else -1  # -1: two undos do not bring it back
    else:
        rec["undo_steps"] = None
    rec["windows_during"] = sorted(set(t for t in windows_seen if t))
    judge(rec, sc, gd, replies)
    return rec, False


# ----------------------------------------------------------------------------------------------------------- judging
def judge(rec, sc, gd, replies):
    cat = rec["category"]
    text = "\n".join(replies)
    said = history_words(replies)
    rec["said"] = said[-8:]
    seen = bool(rec["added"] or rec["removed"] or rec["changed"])
    reported = rec.get("reported")
    if reported is None:
        reported = sorted(reported_ids(replies))
    rec["evidence"] = real_change(rec)
    changed_model = seen or bool(reported)
    rec["reported_unseen"] = bool(reported) and not seen
    errors = [c for c in rec["calls"] if c["error"] and c["tool"] in ("run_command", "send_input")]
    refused = any(("permission" in c["reply"].lower() or "needs full" in c["reply"].lower() or "full permission" in c["reply"].lower())
                  for c in errors)
    window_now = [w["title"] for w in rec["windows"]]
    window_any = window_now or rec.get("windows_during")
    rec["refused"] = refused
    c = {}
    why = {}

    # 1 one call
    picks_only = all(x["tool"] != "send_input" or any(k in x["args"] for k in ("part", "object", "objects", "click", "feature"))
                     or x["args"].get("key") == "Enter" for x in rec["calls"])
    typed_after = [x["args"].get("text") for x in rec["calls"] if x["tool"] == "send_input" and "text" in x["args"]]
    # The structure stops before the end (and the command has no guide): it gives no complete call to make, so
    # whether one call would do, and whether it would end cleanly, is not known; criterion 5 and the class
    # structure_not_walked say so.
    incomplete = not sc.get("walked_to_end") and sc.get("runs") != "window" and cat != "file"
    if cat == "file":
        c[1] = None
    elif incomplete and (rec["left_waiting"] or not changed_model):
        c[1] = None
        why[1] = "not judged: the structure gives no complete call" + (" (it waits at: %s)" % rec["prompt"][:100] if rec["left_waiting"] else "")
    elif rec["left_waiting"]:
        c[1] = False
        why[1] = "stops at prompt %s: %s" % (rec["waiting_step"] if rec["waiting_step"] is not None else "?", rec["prompt"][:120])
    elif cat == "modeling" and not changed_model and not rec["evidence"]:
        c[1] = False
        why[1] = "ended without changing the model"
    else:
        c[1] = True
        if typed_after and not picks_only:
            why[1] = "typed inputs after a pick (send_input text): %s" % ", ".join(typed_after)

    # 2 the reply says
    if cat == "file":
        c[2] = refused or bool(said)
        if not c[2]:
            why[2] = "no reason given"
    elif rec["left_waiting"] and not changed_model:
        # Still waiting: the answer shows the prompt and says it waits (criteria 1 and 4 count the stop).
        c[2] = "waiting for input" in text
        if not c[2]:
            why[2] = "left waiting and the reply does not say so"
    elif changed_model:
        mentioned = set(reported)
        missing = [i for i in rec["added"] + rec["removed"] + rec["changed"] if i not in mentioned]
        c[2] = not missing
        if missing:
            why[2] = "the reply does not name %d of the %d objects it changed (ids %s)" % (
                len(missing), len(rec["added"] + rec["removed"] + rec["changed"]), missing[:6])
    elif window_any:
        titles = window_any if isinstance(window_any, list) else []
        named = any(t and t.lower() in text.lower() for t in titles) or re.search(r"\b(open|opened|shows|showing|window|dialog|panel)\b", " ".join(said), re.I)
        c[2] = bool(named)
        if not named:
            why[2] = "a window opened (%s); the reply does not say so" % ", ".join(t for t in titles if t)
    else:
        # A reason: any line of the command's own besides "X: cancelled". Card 39M2a: or the bridge's lines saying what
        # changed on screen (a view, a display mode, the selection, the side panel) or that nothing did.
        reasons = [x for x in said if not re.match(r"^\S+: cancelled\.?$", x)] + look_lines(replies)
        if reasons:
            c[2] = True
        elif said:
            c[2] = cat != "modeling"
            if cat == "modeling":
                why[2] = "nothing changed and the reply only says it was cancelled, not why"
        else:
            c[2] = False
            why[2] = "the reply has no words of the command (nothing made, nothing said)"

    # 3 one undo step
    u = rec.get("undo_steps")
    if u is None:
        c[3] = None
    elif not seen:
        # A change the sweep cannot see (groups, normals ...). Card 77F: judged by the undo history instead: one step
        # more than before, and the undo said which; nothing recorded is not judged.
        before, now = rec.get("undo_depth") or [0, 0]
        c[3] = None if now == before or not rec.get("revisions") else now - before == 1
        if c[3] is False:
            why[3] = "two undo steps" if now - before == 2 else "%d undo steps" % (now - before)
    else:
        c[3] = u == 1
        if u != 1:
            why[3] = {0: "undo does not take it back", 2: "two undo steps", -1: "two undos do not bring the model back"}[u]

    # 4 no tail
    if incomplete and rec["left_waiting"]:
        c[4] = None
    elif rec["left_waiting"]:
        c[4] = False
        why[4] = "left waiting at: " + rec["prompt"][:100]
    elif window_now:
        modal = any(w["modal"] for w in rec["windows"])
        if cat == "window" and c.get(2):
            c[4] = True
        else:
            c[4] = False
            why[4] = ("a modal window stays open: " if modal else "a window pops up: ") + ", ".join(window_now)
    else:
        c[4] = True

    # 5 describe_command agrees
    if cat == "file":
        c[5] = None
    elif sc.get("runs") == "window":
        bad = [e for e in errors if "unknown" in e["reply"].lower() or "no such" in e["reply"].lower()]
        c[5] = not bad
        if bad:
            why[5] = "the structure says run_command runs it; it was not run: " + bad[0]["reply"][:100]
    elif not sc.get("walked_to_end"):
        c[5] = False
        why[5] = "the structure stops before the end: " + (sc.get("stopped") or "")[:140]
    elif rec["left_waiting"]:
        c[5] = False
        why[5] = ("the guide's example" if gd else "the structure's inputs") + " leave it waiting through MCP"
    else:
        want = parse_made(sc.get("made_in_walk", ""))
        got = parse_made(rec["made"])
        if rec.get("reported_unseen"):
            got = (got[0], got[1], len(reported))
        # Counts must agree unless a step repeats (the walk may have given it more or fewer times).
        repeats = any(st.get("repeats") for st in sc.get("steps", []))
        if repeats:
            same = set(want[0]) == set(got[0]) and bool(want[1]) == bool(got[1]) and bool(want[2]) == bool(got[2])
        else:
            same = want[0] == got[0] and want[1] == got[1] and bool(want[2]) == bool(got[2])
        # Card 77F: a change of attributes or of a mesh's structure in place reads as nothing on one side (the walk
        # compares geometry, this one boxes and counts) and as a changed object on the other: the same, when there is
        # evidence of the change here.
        if not same and real_change(rec) and not want[0] and not got[0] and not want[1] and not got[1]:
            same = True
        c[5] = same
        if not same:
            why[5] = "the structure says it makes '%s'; through MCP: '%s'" % (sc.get("made_in_walk"), rec["made"])
    # Inputs written as the structure or the example gives them, but not taken (spot check, 39M1).
    if c.get(5) and cat != "file":
        m = re.search(r"(note: \S+ had finished before \"[^\"]*\" \(not used\)|Unknown option[^|\n]*|Unknown input[^|\n]*)", text)
        if m:
            c[5] = False
            why[5] = "the structure's / example's inputs were not taken: " + m.group(1)[:120]
    rec["pass"] = {str(k): v for k, v in c.items()}
    rec["why"] = {str(k): v for k, v in why.items()}
    rec["classes"] = classes(rec)


def classes(rec):
    out = []
    w = rec.get("why", {})
    p = rec.get("pass", {})
    if rec.get("crashed"):
        out.append("crash")
    if rec.get("timed_out"):
        out.append("timeout")
    if p.get("1") is False:
        out.append("stops_at_prompt" if rec.get("left_waiting") else "ends_without_change")
    if p.get("2") is False:
        if "window" in w.get("2", ""):
            out.append("window_not_said")
        elif "does not name" in w.get("2", ""):
            out.append("reply_misses_objects")
        elif "only says it was cancelled" in w.get("2", ""):
            out.append("cancelled_without_reason")
        else:
            out.append("reply_says_nothing")
    if rec.get("reported_unseen"):
        out.append("reply_says_changed_nothing_differs")
    if p.get("3") is False:
        out.append({"two undo steps": "two_undo_steps", "undo does not take it back": "undo_does_nothing"}.get(w.get("3"), "undo_not_back"))
    if p.get("4") is False and not rec.get("left_waiting"):
        out.append("modal_window" if "modal" in w.get("4", "") else "window_pops_up")
    if p.get("5") is False:
        if "stops before the end" in w.get("5", ""):
            out.append("structure_not_walked")
        elif "leave it waiting" in w.get("5", ""):
            out.append("example_does_not_run" if rec.get("guide") else "structure_inputs_do_not_finish")
        elif "says it makes" in w.get("5", ""):
            out.append("makes_differs")
        elif "were not taken" in w.get("5", ""):
            out.append("inputs_not_taken")
        else:
            out.append("structure_other")
    return out


# --------------------------------------------------------------------------------------------------------- summary
def load_runs(out):
    path = os.path.join(out, "runs.jsonl")
    recs = {}
    if os.path.exists(path):
        for line in open(path, encoding="utf-8"):
            line = line.strip()
            if line:
                r = json.loads(line)
                recs[r["name"]] = r
    return recs


def rejudge(recs, schema, guides):
    """Judge the recorded calls again (the judging can change without running the commands again)."""
    for r in recs.values():
        if r.get("timed_out") or r.get("crashed"):
            # A call that never answered (a window waiting for an answer, or the instance ended): not done, nothing
            # said, a tail left; undo and the structure could not be tried.
            if r["name"] in schema:
                r["category"] = category(schema[r["name"]], None)
            shown = r.get("windows_at_timeout") or []
            wins = ", ".join(w.get("title") or "(no title)" for w in shown)
            r["pass"] = {"1": False, "2": False, "3": None, "4": False, "5": None}
            r["why"] = {"1": "the call did not answer in %d s" % CALL_SECONDS if r.get("timed_out") else "the instance ended",
                        "4": ("a window waits for an answer: " + wins) if wins else "no answer"}
            r["classes"] = ["modal_window_blocks_call" if shown else ("timeout" if r.get("timed_out") else "crash")]
            continue
        if "calls" in r and "added" in r and r["name"] in schema:
            replies = [c["reply"] for c in r["calls"] if c["tool"] in ("run_command", "send_input")]
            r["category"] = category(schema[r["name"]], None)
            # Recorded before norm_kind knew SDF objects and centre marks.
            r["made"] = re.sub(r"(\d+) centermark\b", r"\1 dimension", re.sub(r"(\d+) sdf\b", r"\1 closed mesh", r.get("made", "")))
            judge(r, schema[r["name"]], guides.get(r["name"]), replies)


def summary(out, names_all, common, schema=None, guides=None):
    recs = load_runs(out)
    if schema:
        rejudge(recs, schema, guides or {})
    res = [recs[n] for n in names_all if n in recs]
    tot = {"commands": len(names_all), "recorded": len(res)}
    by_cat = collections.Counter(r.get("category") for r in res)
    crit = {}
    for k in "12345":
        vals = [r.get("pass", {}).get(k) for r in res if "pass" in r]
        crit[k] = {"pass": sum(1 for v in vals if v is True), "fail": sum(1 for v in vals if v is False),
                   "not_judged": sum(1 for v in vals if v is None)}
    crit_cat = {}
    for cat in by_cat:
        crit_cat[cat] = {}
        for k in "12345":
            vals = [r.get("pass", {}).get(k) for r in res if r.get("category") == cat and "pass" in r]
            crit_cat[cat][k] = {"pass": sum(1 for v in vals if v is True), "fail": sum(1 for v in vals if v is False)}
    all_pass = sum(1 for r in res if "pass" in r and all(v is not False for v in r["pass"].values()))
    cls = collections.defaultdict(list)
    for r in res:
        for c in r.get("classes", []):
            cls[c].append(r["name"])
        if r.get("error"):
            cls["not_run"].append(r["name"])
    common_in = {c: sorted(set(v) & set(common)) for c, v in cls.items()}
    s = {"totals": tot, "all_five_pass": all_pass, "by_category": dict(by_cat), "criteria": crit, "criteria_by_category": crit_cat,
         "classes": {c: sorted(v) for c, v in sorted(cls.items(), key=lambda kv: -len(kv[1]))},
         "common_commands": sorted(common), "common_in_classes": common_in,
         "seconds_total": round(sum(r.get("seconds", 0) for r in res), 1),
         "peak_rss_mb": max([r.get("peak_rss_mb") or 0 for r in res] or [0]),
         "crashes": [r["name"] for r in res if r.get("crashed")], "timeouts": [r["name"] for r in res if r.get("timed_out")]}
    with open(os.path.join(out, "results.json"), "w", encoding="utf-8") as f:
        json.dump({"about": "Card 39M1 command sweep: one record per command (tools/eval/command_sweep.py).",
                   "results": res}, f, ensure_ascii=False, indent=0)
    with open(os.path.join(out, "summary.json"), "w", encoding="utf-8") as f:
        json.dump(s, f, ensure_ascii=False, indent=1)
    return s


def common_commands(names):
    """Commands the modeling guide's examples (data/mcp/modeling_guide.json, the calls AI clients copy) run, and the
    names its text mentions in its steps. The scoring tasks' answers and checkers are not read."""
    found = collections.Counter()
    lower = {n.lower(): n for n in names}
    guide = json.load(open(os.path.join(REPO, "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    for t in guide.get("topics", []):
        for ex in t.get("examples", []):
            for c in ex.get("calls", []):
                if isinstance(c, dict) and isinstance(c.get("run_command"), str):
                    for line in c["run_command"].splitlines():
                        w = line.strip().split(" ")[0].lstrip("-_") if line.strip() else ""
                        if w.lower() in lower:
                            found[lower[w.lower()]] += 1
    return sorted(found)


# ------------------------------------------------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--app", default=ev.default_app())
    ap.add_argument("--schema", default=SCHEMA)
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--scratch", default=None, help="the test instance's settings folder (default: a new temporary one)")
    ap.add_argument("--socket", default=None, help="the test instance's socket (default: in --scratch)")
    ap.add_argument("--only", default="", help="command names, comma separated")
    ap.add_argument("--category", default="", help="registry id prefixes (curve,solid,...)")
    ap.add_argument("--redo", action="store_true", help="run commands already recorded again")
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--minutes", type=float, default=0, help="stop starting new commands after this long")
    ap.add_argument("--summary", action="store_true", help="only write results.json and summary.json from runs.jsonl")
    a = ap.parse_args()

    schema = {c["name"]: c for c in json.load(open(a.schema, encoding="utf-8"))["commands"]}
    guides = {g["name"]: g for g in json.load(open(GUIDES, encoding="utf-8"))["guides"]}
    names = list(schema)
    os.makedirs(a.out, exist_ok=True)
    common = common_commands(names)
    if a.summary:
        s = summary(a.out, names, common, schema, guides)
        print(json.dumps({k: s[k] for k in ("totals", "all_five_pass", "criteria")}, indent=1))
        for c, v in s["classes"].items():
            print("%-34s %4d  %s" % (c, len(v), ", ".join(v[:8])))
        return
    todo = names
    if a.only:
        want = set(a.only.split(","))
        todo = [n for n in names if n in want]
    if a.category:
        pre = tuple(p + "." for p in a.category.split(","))
        todo = [n for n in todo if schema[n].get("id", "").startswith(pre)]
    done = load_runs(a.out)
    if not a.redo:
        todo = [n for n in todo if n not in done]
    if a.limit:
        todo = todo[:a.limit]
    scratch = a.scratch or tempfile.mkdtemp(prefix="m_sweep_")
    sock = a.socket or os.path.join(scratch, "c.sock")
    s = Session(a.app, sock, scratch)
    t_start = time.time()
    path = os.path.join(a.out, "runs.jsonl")
    print("%d commands to run; results to %s" % (len(todo), path), flush=True)
    try:
        for k, name in enumerate(todo):
            if a.minutes and time.time() - t_start > a.minutes * 60:
                print("time is up; %d left" % (len(todo) - k), flush=True)
                break
            if not s.alive() or s.used >= RESTART_EVERY or s.dirty:
                s.stop()
                s.start()
                s.dirty = False
            s.used += 1
            t0 = time.time()
            try:
                rec, restart = sweep_one(s, name, schema[name], guides.get(name))
                if rec.get("error", "").startswith("could not empty"):
                    # What the command before left could not be cleared: a fresh instance, and once more.
                    s.stop()
                    s.start()
                    s.used = 1
                    rec, restart = sweep_one(s, name, schema[name], guides.get(name))
                    rec.setdefault("notes", []).append("the instance was started again first: the command before left a window that would not close")
            except Exception as e:  # the tool's own trouble, or the instance ended under it
                rec, restart = {"name": name, "id": schema[name].get("id"), "category": category(schema[name], None),
                                "error": "%s: %s" % (type(e).__name__, e), "crashed": not s.alive()}, True
            rec["wall_seconds"] = round(time.time() - t0, 2)
            rec["at"] = time.strftime("%Y-%m-%d %H:%M:%S")
            with open(path, "a", encoding="utf-8") as f:
                f.write(json.dumps(rec, ensure_ascii=False) + "\n")
            flag = "".join("-" if v is None else ("y" if v else "n") for v in [rec.get("pass", {}).get(x) for x in "12345"])
            print("%4d/%d %-28s %-16s %s %s %s" % (k + 1, len(todo), name, rec.get("category"), flag or "?????",
                                                  "CRASH" if rec.get("crashed") else ("TIMEOUT" if rec.get("timed_out") else ""),
                                                  ",".join(rec.get("classes", [])) or rec.get("error", "")), flush=True)
            if restart:
                s.stop()
            elif rec.get("category") != "modeling" or (s.alive() and (views(s) != s.views0 or history_total(s) >= HISTORY_LIMIT)):
                # Views, construction planes, display modes and settings such a command may change would make the
                # next commands' clicks and typed points mean something else: a fresh instance for the next one.
                s.dirty = True
    finally:
        s.stop()
    summary(a.out, names, common, schema, guides)


if __name__ == "__main__":
    main()
