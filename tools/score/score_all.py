#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58C (docs/commands/batch58_plan.md): the automatic pass of the overall score. Everything an AI client can reach
through MCP is tried once, the way an AI would, in one test instance at a time:

  commands  every command in the registry (build/generated/app/command_schema.json) that MCP does not refuse as paused
            (data/mcp/paused_domains.json): describe_command (structure? a guide with an example?), find_commands with the
            guide's own 'what' (is it among the first five?), then the guide's example (or, without a guide, the
            structure's walk) run through MCP by tools/eval/command_sweep.py's sweep_one, in a millimetre model and again
            in a metre model; the seconds it took; the model checked (check valid) before the sweep's undo.
  nodes     every node kind (the control channel's nodes_kinds, empty query) less the paused ones: describe_node
            (inputs and outputs? an example?), and the example built with nodes add / set / connect and its stated
            output compared (count and first values), in millimetres and in metres. A kind without an example is added
            alone, to see that it computes or says what it needs. Command nodes (cmd:...) share one guide: described only.
  topics    every get_guide topic MCP lists: the topic is read, and each of its examples (data/mcp/modeling_guide.json,
            what get_guide serves) is played through MCP (run_command, select, send_input, select_parts, nodes and the
            other tools as written; "#n" and select [n] are the example's n-th object), the objects counted against
            'makes' and their box against 'size', the model checked, in millimetres and in metres.

Each item gets an automatic score of 0 to 5 (see score_* below) and a list of what went wrong. Results go to
<out>/<part>_<units>.jsonl (one line an item, appended, so a run can stop and go on), then --report judges them into
<out>/scores.json and <out>/scores.md (the per-area table and the worst items).

  python3 tools/score/score_all.py --part commands --units mm [--only A,B] [--limit N] [--minutes M]
  python3 tools/score/score_all.py --part nodes --units m
  python3 tools/score/score_all.py --report

Standard library only. The test instance has its own socket in /tmp, a scratch settings folder and a scratch Claude
Desktop config (evallib.Instance); it is stopped by its own process (never by name). The user's Sophicfire is never
touched: MCP's --mcp is always pointed at the test instance's socket.
"""
import argparse
import base64
import collections
import json
import os
import re
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib as ev  # noqa: E402
import command_sweep as cs  # noqa: E402

OUT = os.path.join(REPO, "data", "mcp", "eval", "results", "score77")
GUIDE = os.path.join(REPO, "data", "mcp", "modeling_guide.json")
PAUSED = os.path.join(REPO, "data", "mcp", "paused_domains.json")
SLOW_SECONDS = 10.0
UNITS_LINE = {"mm": "Units Scale=No Millimeters", "m": "Units Scale=No Meters"}


# ------------------------------------------------------------------------------------------------------- the instance
class Session(cs.Session):
    """command_sweep's session, in the units asked for, and the model checked just before the sweep's undo."""

    units = "mm"

    def start(self):
        super().start()
        self.check_pending = False
        self.last_check = None
        text, err, dt, to = super().call("run_command", {"command": UNITS_LINE[self.units] + "\nClearUndo Yes"})
        st = self.ctl({"cmd": "state"})
        t, _, _, _ = super().call("get_state", {})
        m = re.search(r'"build":\s*"([^"]*)"', t)
        self.build = m.group(1) if m else ""
        got = (st.get("units") or "").lower()
        want = "meters" if self.units == "m" else "millimeters"
        if got != want:
            raise SystemExit("could not set the test instance's units to %s (it says %s): %s" % (want, got, text[:300]))

    def call(self, tool, args):
        if tool == "undo" and self.check_pending:
            self.check_pending = False
            self.last_check = check_model(self)
        return super().call(tool, args)


def check_model(s, ids=None):
    """check valid on the model (or ids): {"pass": bool, "failed": [...]} or None when there is nothing to check."""
    req = {"cmd": "check", "checks": ["valid"]}
    if ids:
        req["ids"] = ids
    try:
        r = s.ctl(req, timeout=120)
    except Exception as e:  # noqa: BLE001
        return {"pass": False, "failed": ["check did not answer: %s" % e]}
    if not r.get("ok"):
        if "nothing to check" in (r.get("error") or "").lower():
            return None
        return {"pass": False, "failed": [r.get("error", "check failed")[:200]]}
    failed = [("%s: %s" % (x.get("id"), x.get("summary") or x.get("why") or ""))[:200]
              for x in r.get("results", []) if x.get("pass") is False]
    return {"pass": not failed and r.get("pass", True) is not False, "failed": failed[:5]}


def paused_lists():
    p = json.load(open(PAUSED, encoding="utf-8"))
    cmds, kinds, topics, ids = set(), [], set(), set()
    for d in p.get("domains", []):
        cmds |= {c["name"] for c in d.get("commands", [])}
        ids |= {c["id"] for c in d.get("commands", [])}
        kinds += [k["name"] for k in d.get("node_kinds", [])]
        topics |= {t["name"] for t in d.get("guide_topics", [])}
    return cmds, ids, kinds, topics


def kind_paused(key, paused_kinds, paused_ids):
    for k in paused_kinds:
        if (k.endswith(".*") and key.startswith(k[:-1])) or key == k:
            return True
    return key.startswith("cmd:") and key[4:] in paused_ids


def append(path, rec):
    with open(path, "a", encoding="utf-8") as f:
        f.write(json.dumps(rec, ensure_ascii=False) + "\n")


def load(path):
    out = {}
    if os.path.exists(path):
        for line in open(path, encoding="utf-8"):
            if line.strip():
                r = json.loads(line)
                out[r["name"]] = r
    return out


def area_of_command(cid):
    return cid.split(".")[0] if cid else "?"


# --------------------------------------------------------------------------------------------------------- commands
def describe_command(s, name, gd):
    text, err, dt, to = s.call("describe_command", {"name": name})
    d = {"seconds": round(dt, 2), "error": err}
    if err and "paused for AI clients" in text:
        d["paused"] = True
        return d
    d["structure"] = text.startswith("Structure") and '"steps"' in text
    d["guide"] = "Guide (" in text
    d["example"] = d["guide"] and '"example"' in text
    d["chars"] = len(text)
    # Found by its own words: find_commands with the guide's 'what' (first 8 words), is it in the first five?
    what = (gd or {}).get("what") or ""
    if what:
        q = " ".join(re.sub(r"[^\w\s-]", " ", what).split()[:8])
        t2, e2, _, _ = s.call("find_commands", {"query": q, "limit": 10})
        names = re.findall(r'"name"\s*:\s*"([^"]+)"', t2) or re.findall(r"^\s*-?\s*([A-Za-z_][\w-]*)\b", t2, re.M)
        d["find_rank"] = (names.index(name) + 1) if name in names else None
    return d


def sweep_command(s, name, sc, gd):
    """One command swept, its result checked: (the slim record, the sweep's own, whether the session must start again)."""
    s.check_pending, s.last_check = True, None
    rec, restart = cs.sweep_one(s, name, sc, gd)
    if rec.get("error", "").startswith("could not empty"):
        s.stop()
        s.start()
        s.used = 1
        s.check_pending, s.last_check = True, None
        rec, restart = cs.sweep_one(s, name, sc, gd)
    if s.check_pending and s.alive() and not restart and (rec.get("added") or rec.get("changed")):
        s.last_check = check_model(s)
    s.check_pending = False
    return slim_command(rec, sc, gd), rec, restart


def run_commands(a):
    schema = {c["name"]: c for c in json.load(open(cs.SCHEMA, encoding="utf-8"))["commands"]}
    guides = {g["name"]: g for g in json.load(open(cs.GUIDES, encoding="utf-8"))["guides"]}
    pc, pids, _, _ = paused_lists()
    names = [n for n in schema if n not in pc]
    if a.only:
        want = set(a.only.split(","))
        names = [n for n in names if n in want]
    path = os.path.join(a.out, "commands_%s.jsonl" % a.units)
    done = load(path)
    todo = [n for n in names if a.redo or n not in done]
    if a.limit:
        todo = todo[:a.limit]
    s = new_session(a)
    t_start = time.time()
    print("%d commands to run in %s; results to %s" % (len(todo), a.units, path), flush=True)
    try:
        for k, name in enumerate(todo):
            if a.minutes and time.time() - t_start > a.minutes * 60:
                print("time is up; %d left" % (len(todo) - k), flush=True)
                break
            if not s.alive() or s.used >= cs.RESTART_EVERY or s.dirty:
                s.stop()
                s.start()
                s.dirty = False
            s.used += 1
            sc, gd = schema[name], guides.get(name)
            t0 = time.time()
            desc = None
            try:
                if a.units == "mm":
                    desc = describe_command(s, name, gd)
                    if desc.get("paused"):
                        append(path, {"name": name, "id": sc.get("id"), "paused": True})
                        continue
                out, rec, restart = sweep_command(s, name, sc, gd)
                if not out["ran"] and s.used > 1:
                    # Card 77F: emptying the model between commands also purges what a new model has (annotation
                    # styles) and cannot take away everything the last one left; a failure counts only in a new model.
                    first = out["problems"]
                    s.stop()
                    s.start()
                    s.used = 1
                    out, rec, restart = sweep_command(s, name, sc, gd)
                    out["first_try"] = first
            except Exception as e:  # noqa: BLE001
                rec, restart = {"name": name, "id": sc.get("id"), "category": cs.category(sc, None),
                                "error": "%s: %s" % (type(e).__name__, e), "crashed": not s.alive()}, True
                out = slim_command(rec, sc, gd)
            out["units"] = a.units
            out["build"] = getattr(s, "build", "")
            out["describe"] = desc
            out["check"] = s.last_check
            out["wall_seconds"] = round(time.time() - t0, 2)
            append(path, out)
            print("%4d/%d %-26s %-9s %s %s" % (k + 1, len(todo), name, out.get("category"), "ok " if out["ran"] else "BAD",
                                             ",".join(out.get("problems", []))[:110]), flush=True)
            if restart:
                s.stop()
            elif gd and any(re.search(r"layout|^units ", x, re.I) for x in (gd.get("setup") or []) + [gd.get("example", "")]):
                s.dirty = True  # card 77F: emptying the model leaves the pages and the units; the next example gets a new one
            elif rec.get("category") != "modeling" or (s.alive() and (cs.views(s) != s.views0 or cs.history_total(s) >= cs.HISTORY_LIMIT)):
                s.dirty = True
    finally:
        s.stop()


def slim_command(rec, sc, gd):
    """What the score needs from a sweep record (its replies cut short)."""
    calls = rec.get("calls", [])
    errs = [c for c in calls if c.get("error") and c.get("tool") in ("run_command", "send_input")]
    problems = []
    if rec.get("crashed"):
        problems.append("crash")
    if rec.get("timed_out"):
        problems.append("timeout")
    if rec.get("error"):
        problems.append("not_run")
    if rec.get("refused") or rec.get("setup_needs_full"):
        problems.append("needs_full")  # card 77F: the right answer at the Modeling permission, not an error
    elif errs:
        problems.append("error_reply")
    if rec.get("left_waiting"):
        problems.append("left_waiting")
    modeling = rec.get("category") == "modeling"
    # Card 77F: a change the before/after reading cannot show counts when the document or the screen has it (never only
    # because the reply says so): command_sweep.real_change.
    changed = bool(cs.real_change(rec))
    if modeling and not changed and not rec.get("crashed") and not rec.get("timed_out") and not errs and not rec.get("refused"):
        problems.append("made_nothing")
    if rec.get("windows"):
        problems.append("window_left_open")
    ran = not (set(problems) & {"crash", "timeout", "not_run", "error_reply", "left_waiting", "made_nothing"})
    if rec.get("setup_needs_full") and not rec.get("refused"):
        ran = False  # not refused itself, and not shown to work either
    if rec.get("refused"):
        ran = True  # Full-permission commands: the refusal is the right answer at Modeling
    secs = rec.get("seconds") or 0
    if secs > SLOW_SECONDS:
        problems.append("slow")
    first_err = (errs[0]["reply"].splitlines()[0][:200] if errs and errs[0].get("reply") else "") or rec.get("error", "")[:200]
    return {"name": rec.get("name"), "id": sc.get("id"), "category": rec.get("category"), "from": rec.get("from"),
            "guide": bool(gd), "ran": ran, "problems": problems, "seconds": secs, "first_error": first_err,
            "made": rec.get("made", ""), "evidence": rec.get("evidence", ""), "undo_depth": rec.get("undo_depth"), "pass5": rec.get("pass"), "classes": rec.get("classes", []),
            "prompt_left": rec.get("prompt", ""), "refused": rec.get("refused", False),
            "calls": [{"tool": c["tool"], "args": c["args"], "reply": (c.get("reply") or "")[:300], "error": c.get("error")}
                      for c in calls[:6]]}


def new_session(a):
    scratch = a.scratch or tempfile.mkdtemp(prefix="sf58c_", dir=a.scratch_root)
    sock = a.socket or "/tmp/sf58c_%d.sock" % os.getpid()
    if a.headless:
        os.environ["DNURBS_EVAL_HEADLESS"] = "1"
    s = Session(a.app, sock, scratch)
    s.units = a.units
    return s


# ------------------------------------------------------------------------------------------------------------ nodes
ADD = re.compile(r"^add kind=(\S+)\s+\(call it (.+)\)$")
# Card 58H: describe_node gives metre values in the model's units, followed by "  (60 m, in the model's units)".
SET = re.compile(r"^set id=(\S+) port=(.+?) value=(.*?)(\s\s\((?:metres|[-+0-9.eE,; ]+ m,).*)?$", re.S)
CONNECT = re.compile(r"^connect from=(\S+) out=(.+?) to=(\S+) in=(.+?)( add=true)?$")
# Card 77F: the steps an example takes before its graph, and a graph given as one build request.
NEEDS = re.compile(r"^needs the (\w+) permission$")
RUN = re.compile(r"^run_command (.+)$")
SAVE = re.compile(r"^save that model as (/tmp/dnurbs_guide_\S+) \(")
WRITE = re.compile(r"^write the text file (/tmp/dnurbs_guide_[^\n]+):\n(.*)$", re.S)
WRITE64 = re.compile(r"^write the file (/tmp/dnurbs_guide_\S+) from this base64: (\S+)$")
BUILD = re.compile(r"^build (\{.*\})$", re.S)
NODE_LINE = re.compile(r"^\{\"id\":\d+.*\}$")


def graph_nodes(s):
    text, err, dt, to = s.call("nodes", {"op": "state"})
    out = []
    for line in text.splitlines():
        line = line.strip()
        if NODE_LINE.match(line):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


def clear_graph(s):
    ids = [n["id"] for n in graph_nodes(s)]
    if ids:
        s.call("nodes", {"op": "remove", "ids": ids})


def outputs_of(node):
    """{port: (count, first values text)} from a state line's 'out' ("Points:Point x11: 0,0,0; 1,0,0 ...")."""
    res = {}
    for o in node.get("out", []):
        m = re.match(r"^([^:]+):(\w+)(?: x(\d+))?(?::\s*(.*))?$", o, re.S)
        if m:
            res[m.group(1)] = (int(m.group(3)) if m.group(3) else None, (m.group(4) or "").strip())
    return res


def norm_vals(t):
    out = []
    for v in re.split(r";\s*", t.replace(" ...", "")):
        v = v.strip()
        if not v:
            continue
        try:
            out.append(",".join("%.4g" % float(x) for x in v.split(",")))
        except ValueError:
            out.append(v.lower())
    return out


def run_node_example(s, d):
    """Builds describe_node's example with nodes calls; (ok, why, seconds)."""
    clear_graph(s)
    steps = d["example"].get("steps", [])
    if any(NEEDS.match(x) for x in steps):
        return None, "skipped: needs the %s permission (the score runs at Modeling)" % NEEDS.match([x for x in steps if NEEDS.match(x)][0]).group(1), 0.0
    if any(RUN.match(x) for x in steps):
        s.objects_left = True  # its own objects; the next example gets a new instance
    ids, t0 = {}, time.time()
    for step in steps:
        m = RUN.match(step)
        if m:
            text, err, dt, to = s.call("run_command", {"command": m.group(1)})
            if err:
                return False, "%s: %s" % (m.group(1)[:60], text.splitlines()[0][:160]), time.time() - t0
            continue
        m = SAVE.match(step)
        if m:  # saving is the Full permission's: the score writes the file through the control channel, then reads it as an AI would
            s.ctl({"cmd": "run", "text": "SaveACopy " + m.group(1)}, timeout=60)
            wait_settled(s, 60)
            if not os.path.exists(m.group(1)):
                return False, "could not save " + m.group(1), time.time() - t0
            continue
        m = WRITE.match(step) or WRITE64.match(step)
        if m:
            with open(m.group(1), "wb") as f:
                f.write(m.group(2).encode() if m.re is WRITE else base64.b64decode(m.group(2)))
            continue
        m = BUILD.match(step)
        if m:
            text, err, dt, to = s.call("nodes", dict(json.loads(m.group(1)), op="build", clear=True))
            got = re.search(r"names: (\{.*\})", text)
            if err or not got:
                return False, "build: %s" % (text.splitlines()[0][:160] if text else "no answer"), time.time() - t0
            ids = json.loads(got.group(1))
            continue
        m = ADD.match(step)
        if m:
            text, err, dt, to = s.call("nodes", {"op": "add", "kind": m.group(1)})
            got = re.search(r"added node (\d+)", text)
            if err or not got:
                return False, "add %s: %s" % (m.group(1), text.splitlines()[0][:160] if text else "no answer"), time.time() - t0
            ids[m.group(2)] = int(got.group(1))
            continue
        m = SET.match(step)
        if m:
            text, err, dt, to = s.call("nodes", {"op": "set", "id": ids.get(m.group(1), m.group(1)), "port": m.group(2), "value": m.group(3)})
            if err:
                return False, "set %s.%s: %s" % (m.group(1), m.group(2), text.splitlines()[0][:160]), time.time() - t0
            continue
        m = CONNECT.match(step)
        if m:
            text, err, dt, to = s.call("nodes", {"op": "connect", "from": ids.get(m.group(1), m.group(1)), "out": m.group(2),
                                                 "to": ids.get(m.group(3), m.group(3)), "in": m.group(4), **({"add": True} if m.group(5) else {})})
            if err:
                return False, "connect %s: %s" % (step[8:60], text.splitlines()[0][:160]), time.time() - t0
            continue
        return False, "step not read: " + step[:120], time.time() - t0
    secs = time.time() - t0
    gives = d["example"].get("gives", "")
    m = re.match(r"^([^.]+)\.([^:]+)(?::\s*(.*))?$", gives)
    if not m:
        return True, "", secs
    node, port, rest = m.group(1), m.group(2).split(" (")[0], m.group(3) or ""
    nodes_ = {n["id"]: n for n in graph_nodes(s)}
    n = nodes_.get(ids.get(node))
    if not n:
        return False, "the example's node %s is not in the graph" % node, secs
    if n.get("error"):
        return False, "node error: " + str(n["error"])[:200], secs
    outs = outputs_of(n)
    if port not in outs:
        return False, "no output %s (has %s)" % (port, ", ".join(outs)), secs
    count, first = outs[port]
    cm = re.match(r"^(\d+) items?", rest)
    if cm and count is not None and int(cm.group(1)) != count:
        return False, "gives %d items, the guide says %s" % (count, cm.group(1)), secs
    want = rest.split("starting ", 1)[1] if "starting " in rest else (rest if not cm else "")
    want = want.split(" (")[0]
    if want and first and "branches" not in first:
        w, g = norm_vals(want), norm_vals(first)
        k = min(len(w), len(g))
        if k and w[:k] != g[:k]:
            return False, "first values %s, the guide says %s" % ("; ".join(g[:k])[:80], "; ".join(w[:k])[:80]), secs
    return True, "", secs


def run_node_alone(s, key):
    clear_graph(s)
    t0 = time.time()
    text, err, dt, to = s.call("nodes", {"op": "add", "kind": key})
    secs = time.time() - t0
    if err:
        return False, text.splitlines()[0][:200] if text else "no answer", secs
    m = re.search(r"(\{\"id\".*\})", text)
    n = json.loads(m.group(1)) if m else {}
    if n.get("error"):
        e = str(n["error"])
        # a node that says what it lacks is a fair answer
        return ("empty" in e.lower() or "needs" in e.lower() or "give" in e.lower()), "alone: " + e[:200], secs
    return True, "", secs


def all_node_kinds(s):
    """Every kind: nodes_kinds answers at most 300 a call, so the words of the keys found are asked in turn until no
    new kind turns up (an empty query lists the first 300)."""
    first = ev.ask(s.sock, {"cmd": "nodes_kinds", "query": "", "limit": 300})
    total = first.get("found", 0)
    found = {k["key"]: k for k in first.get("kinds", [])}
    asked, todo = set(), set()
    while True:
        for k in list(found.values()):
            for w in re.split(r"[.:_\s-]+", k["key"] + " " + (k.get("category") or "")):
                if len(w) > 2 and w.lower() not in asked:
                    todo.add(w.lower())
        todo -= asked
        if not todo or len(found) >= total or len(asked) > 3000:
            break
        w = todo.pop()
        asked.add(w)
        for k in ev.ask(s.sock, {"cmd": "nodes_kinds", "query": w, "limit": 300}).get("kinds", []):
            found.setdefault(k["key"], k)
    print("node kinds: %d of %d found with %d queries" % (len(found), total, len(asked)), flush=True)
    return list(found.values())


def run_nodes(a):
    pc, pids, pkinds, _ = paused_lists()
    path = os.path.join(a.out, "nodes_%s.jsonl" % a.units)
    done = load(path)
    s = new_session(a)
    s.start()
    try:
        kinds = all_node_kinds(s)
        kinds = [k for k in kinds if not kind_paused(k["key"], pkinds, pids)]
        if a.only:
            want = set(a.only.split(","))
            kinds = [k for k in kinds if k["key"] in want]
        todo = [k for k in kinds if a.redo or k["key"] not in done]
        if a.limit:
            todo = todo[:a.limit]
        print("%d node kinds to run in %s; results to %s" % (len(todo), a.units, path), flush=True)
        t_start = time.time()
        for i, k in enumerate(todo):
            if a.minutes and time.time() - t_start > a.minutes * 60:
                print("time is up; %d left" % (len(todo) - i), flush=True)
                break
            if not s.alive() or getattr(s, "objects_left", False):
                # Card 77F: also when the example before put objects in the model or changed its units: a new instance
                # (emptying the model would purge the layers a new one has), before describe_node reads the units.
                s.stop()
                s.start()
                s.objects_left = False
            key = k["key"]
            rec = {"name": key, "label": k.get("name"), "category": k.get("category"), "units": a.units, "build": s.build,
                   "command_node": key.startswith("cmd:"), "listed_guide": bool(k.get("guide")), "problems": []}
            try:
                text, err, dt, to = s.call("describe_node", {"kind": key})
                d = None
                try:
                    d = json.loads(text)
                except ValueError:
                    pass
                rec["describe_seconds"] = round(dt, 2)
                rec["described"] = bool(d) and "inputs" in d and "outputs" in d
                rec["has_what"] = bool(d and d.get("what"))
                if not d and text.startswith("No guide yet") and "inputs:" in text:
                    rec["ports_only"] = True  # what it does and its ports, no guide: half the description
                    rec["has_what"] = "What it does:" in text
                rec["example"] = bool(d and d.get("example", {}).get("steps"))
                if not rec["described"]:
                    rec["problems"].append("describe_no_structure")
                    rec["describe_said"] = text[:200]
                if rec["command_node"]:
                    rec["ran"] = None
                elif rec["example"] and not (d.get("example", {}).get("steps", [""])[0].startswith("add kind=cmd:")):
                    ok, why, secs = run_node_example(s, d)
                    rec.update(ran=ok, why=why, seconds=round(secs, 2), ran_what="example")
                    if ok is None:
                        rec["problems"].append("needs_full")
                    elif not ok:
                        rec["problems"].append("example_fails")
                else:
                    ok, why, secs = run_node_alone(s, key)
                    rec.update(ran=ok, why=why, seconds=round(secs, 2), ran_what="alone")
                    if not ok:
                        rec["problems"].append("alone_fails")
                    if not rec["example"]:
                        rec["problems"].append("no_example")
                if (rec.get("seconds") or 0) > SLOW_SECONDS:
                    rec["problems"].append("slow")
            except Exception as e:  # noqa: BLE001
                rec.update(ran=False, why="%s: %s" % (type(e).__name__, e), crashed=not s.alive())
                rec["problems"].append("crash" if not s.alive() else "not_run")
            append(path, rec)
            if (i + 1) % 25 == 0 or not rec.get("ran", True):
                print("%4d/%d %-34s %s %s" % (i + 1, len(todo), key, rec.get("ran"), rec.get("why", "")[:100]), flush=True)
        clear_graph(s)
    finally:
        s.stop()


# ----------------------------------------------------------------------------------------------------------- topics
def map_objects(v, made, nodes_added):
    """'#n' -> the example's n-th object id."""
    if isinstance(v, str) and re.fullmatch(r"#\d+", v):
        n = int(v[1:])
        return made[n - 1] if 0 < n <= len(made) else v
    if isinstance(v, list):
        return [map_objects(x, made, nodes_added) for x in v]
    if isinstance(v, dict):
        return {k: map_objects(x, made, nodes_added) for k, x in v.items()}
    return v


def nth(made, n):
    return made[n - 1] if isinstance(n, int) and 0 < n <= len(made) else n


def play_example(s, ex):
    """Plays one example's calls; (problems, notes, seconds, made ids)."""
    made, nodes_added, problems, t_all = [], [], [], 0.0
    before = set(cs.model(s))
    for i, call in enumerate(ex.get("calls", [])):
        if "run_command" in call:
            tool, args = "run_command", {"command": call["run_command"]}
        elif "select" in call:
            v = call["select"]
            tool, args = "select", {"ids": v if v in ("all", "none") else [nth(made, n) for n in v]}
        elif "send_input" in call:
            v = dict(call["send_input"])
            if "object" in v:
                o = v["object"]
                v["object"] = dict(o, id=nth(made, o.get("id"))) if isinstance(o, dict) else {"id": nth(made, o)}
            if "part" in v:
                v["part"] = dict(v["part"], id=nth(made, v["part"].get("id")))
            tool, args = "send_input", v
        elif "select_parts" in call:
            v = dict(call["select_parts"])
            v["id"] = nth(made, v.get("id"))
            tool, args = "select_parts", v
        elif "nodes" in call:
            v = dict(call["nodes"])
            for key in ("id", "from", "to"):
                if isinstance(v.get(key), int):
                    v[key] = nth(nodes_added, v[key])
            if isinstance(v.get("ids"), list):
                v["ids"] = [nth(nodes_added, x) for x in v["ids"]]
            tool, args = "nodes", map_objects(v, made, nodes_added)
        elif "tool" in call:
            tool, args = call["tool"], map_objects(call.get("arguments", {}), made, nodes_added)
        else:
            k = [x for x in call if x not in ("why",)][0]
            tool, args = k, map_objects(call[k], made, nodes_added)
        text, err, dt, to = s.call(tool, args)
        t_all += dt
        if tool == "nodes" and args.get("op") == "add":
            m = re.search(r"added node (\d+)", text)
            if m:
                nodes_added.append(int(m.group(1)))
        if to or not s.alive():
            problems.append(("timeout" if to else "crash") + " at call %d (%s)" % (i + 1, tool))
            return problems, t_all, made
        if err:
            problems.append("call %d %s: %s" % (i + 1, tool, (text.splitlines() or [""])[0][:200]))
            return problems, t_all, made
        wait_settled(s)
        now = cs.model(s)
        for oid in sorted(now):
            if oid not in before and oid not in made:
                made.append(oid)
    st = s.ctl({"cmd": "state"})
    if st.get("running"):
        problems.append("left waiting at '%s'" % (st.get("prompt") or "")[:100])
    return problems, t_all, made


def wait_settled(s, seconds=120):
    """Until no lines are playing, or a command waits for input (evallib.wait_idle would wait out a waiting prompt)."""
    end = time.time() + seconds
    while time.time() < end:
        st = s.ctl({"cmd": "state"})
        if not st.get("playing") or st.get("running"):
            return st
        time.sleep(0.1)
    return st


def makes_count(makes):
    """'2 closed curves' / '1 closed polysurface and 3 curves' -> 6 (None when the text names no number)."""
    text = (makes or "").split(". ")[0]
    while re.search(r"\([^()]*\)", text):  # what is in brackets explains, it does not count again
        text = re.sub(r"\([^()]*\)", "", text)
    nums = [int(x) for x in re.findall(r"\b(\d+)\s+(?:closed |open |planar )*[a-z]", text)]
    return sum(nums) if nums else None


def makes_allows(makes, n, units=None):
    """Whether the model's n objects are what the text says. Card 77F: '70 objects (69 in a millimetre model ...' gives
    each units' own count (a building's can differ by one); without the units either is allowed."""
    want = makes_count(makes)
    m = re.match(r"^(\d+) objects \((\d+) in a (millimetre|metre) model\b", makes or "")
    if m:
        own = {"millimetre": "mm", "metre": "m"}[m.group(3)]
        return n in ((int(m.group(1)), int(m.group(2))) if units is None else ((int(m.group(2)),) if units == own else (int(m.group(1)),)))
    return want is None or want == n


def makes_wrongly_read(problem):
    """A 'makes ... but the model has N' recorded before makes_count left out what is in brackets: judged again."""
    m = re.match(r"^makes '(.*)' but the model has (\d+) objects$", problem)
    return bool(m) and makes_count(m.group(1)) is not None and makes_allows(m.group(1), int(m.group(2)))


def run_topics(a):
    _, _, _, ptopics = paused_lists()
    guide = json.load(open(GUIDE, encoding="utf-8"))
    path = os.path.join(a.out, "topics_%s.jsonl" % a.units)
    done = load(path)
    s = new_session(a)
    s.start()
    try:
        text, err, dt, to = s.call("get_guide", {})
        listed = re.findall(r"^- ([a-z_]+):", text, re.M)
        topics = [t for t in guide["topics"] if t["name"] not in ptopics]
        if a.only:
            want = set(a.only.split(","))
            topics = [t for t in topics if t["name"] in want]
        for t in topics:
            name = t["name"]
            if not a.redo and name in done:
                continue
            rec = {"name": name, "units": a.units, "build": s.build, "listed": name in listed, "examples": [], "problems": []}
            text, err, dt, to = s.call("get_guide", {"topic": name})
            rec["read_seconds"], rec["chars"], rec["read_error"] = round(dt, 2), len(text), err
            if err:
                rec["problems"].append("topic_does_not_read")
            if not t.get("examples"):
                rec["problems"].append("no_examples")
            for j, ex in enumerate(t.get("examples", [])):
                if not s.alive():
                    s.stop()
                    s.start()
                # A fresh instance for each example, as an AI starting on an empty model meets it (the examples count
                # objects from id 1, and what one leaves, a layer, a block, a style, must not reach the next).
                if ex.get("needs") == "Full":
                    # Card 77G: it reads a file, so it needs the Full permission; the score's instance runs at Modeling
                    # (the core's modeling guide test runs it). Noted, not counted against the topic.
                    rec["examples"].append({"what": ex.get("what", "")[:120], "needs": "Full", "seconds": 0, "problems": [],
                                            "skipped": "needs the Full permission (the score runs at Modeling)"})
                    print("  %s #%d skipped (needs Full)" % (name, j + 1), flush=True)
                    continue
                s.stop()
                s.start()
                probs, secs, made = play_example(s, ex)
                er = {"what": ex.get("what", "")[:120], "needs": ex.get("needs"), "seconds": round(secs, 2), "problems": probs}
                if s.alive() and not probs:
                    scene = cs.model(s)
                    objs = [scene[i] for i in scene if not scene[i].get("hidden")]
                    er["objects"] = len(scene)
                    if not makes_allows(ex.get("makes"), len(scene), a.units):
                        er["problems"].append("makes '%s' but the model has %d objects" % (ex.get("makes"), len(scene)))
                    if ex.get("size") and objs:
                        box = ev.union_box(objs)
                        if box:
                            size = box["size"]
                            if sum((size[k] - ex["size"][k]) ** 2 for k in range(3)) ** 0.5 > 1e-3 * max(1.0, sum(x * x for x in ex["size"]) ** 0.5) + 1e-6:
                                er["problems"].append("size %s, the guide says %s" % ([round(x, 3) for x in size], ex["size"]))
                    c = check_model(s)
                    er["check"] = c
                    if c and not c["pass"]:
                        er["problems"].append("check valid fails: " + "; ".join(c["failed"])[:160])
                if secs > SLOW_SECONDS * 3:
                    er["problems"].append("slow")
                rec["examples"].append(er)
                print("  %s #%d %s %s" % (name, j + 1, "ok" if not er["problems"] else "BAD", "; ".join(er["problems"])[:140]), flush=True)
            append(path, rec)
        cs.reset(s)
    finally:
        s.stop()


# ----------------------------------------------------------------------------------------------------------- report
def score_command(mm, m):
    """0-5: described (structure and an example) / runs in mm / runs in m / the result is valid / the sweep's five points."""
    d = mm.get("describe") or {}
    pts = {"described": bool(d.get("structure") and (d.get("example") or not mm.get("guide"))) and bool(mm.get("guide")),
           "runs_mm": bool(mm.get("ran")), "runs_m": bool(m.get("ran")) if m else None,
           "valid": (mm.get("check") or {"pass": True}).get("pass", True) and ((m or {}).get("check") or {"pass": True}).get("pass", True),
           "five": all(v is not False for v in (mm.get("pass5") or {}).values()) and bool(mm.get("pass5"))}
    return sum(1 for v in pts.values() if v), pts


def score_node(mm, m):
    said = mm.get("described") or (mm.get("describe_said") or "").startswith("No guide yet")
    # A kind tried alone that answers with what it lacks ("There are no curves.") is a fair answer, not a failure.
    alone_ok = mm.get("ran_what") == "alone" and "crash" not in mm.get("problems", [])
    pts = {"described": bool(said), "example": bool(mm.get("example")),
           "runs_mm": mm.get("ran") is not False or alone_ok,
           "runs_m": (m or {}).get("ran") is not False or ((m or {}).get("ran_what") == "alone" and "crash" not in (m or {}).get("problems", [])),
           "fast": "slow" not in mm.get("problems", [])}
    if m is None:
        pts["runs_m"] = None  # card 77F: not tried in metres is not passed
    if "needs_full" in mm.get("problems", []):  # card 77F: not run is not passed: no marks, left out of the percentages
        pts["runs_mm"] = pts["runs_m"] = None
    return sum(1 for v in pts.values() if v), pts


def score_topic(mm, m):
    def ex_ok(r):
        ex = r.get("examples", []) if r else []
        return (sum(1 for e in ex if not e["problems"]) / len(ex)) if ex else 0.0
    pts = {"listed": bool(mm.get("listed")), "reads": not mm.get("read_error"), "examples": bool(mm.get("examples")),
           "runs_mm": ex_ok(mm), "runs_m": ex_ok(m)}
    return round(sum(float(v) for v in pts.values()), 2), pts


NODE_AREA = {"cmd": "command nodes"}


def report(a):
    out = {"commands": [], "nodes": [], "topics": []}
    cm, cmm = load(os.path.join(a.out, "commands_mm.jsonl")), load(os.path.join(a.out, "commands_m.jsonl"))
    for name, r in cm.items():
        if r.get("paused"):
            continue
        sc, pts = score_command(r, cmm.get(name))
        probs = list(r.get("problems", []))
        if cmm.get(name):
            probs += ["m:" + p for p in cmm[name].get("problems", []) if p not in r.get("problems", [])]
        if r.get("describe") and not r["describe"].get("find_rank") and r.get("guide"):
            probs.append("not_found_by_own_words")
        out["commands"].append({"name": name, "id": r.get("id"), "area": area_of_command(r.get("id")), "score": sc, "points": pts,
                                "problems": probs, "seconds": r.get("seconds"), "first_error": r.get("first_error") or (cmm.get(name) or {}).get("first_error", ""),
                                "classes": r.get("classes", []), "find_rank": (r.get("describe") or {}).get("find_rank")})
    nm, nmm = load(os.path.join(a.out, "nodes_mm.jsonl")), load(os.path.join(a.out, "nodes_m.jsonl"))
    for name, r in nm.items():
        sc, pts = score_node(r, nmm.get(name))
        probs = [p for p in r.get("problems", []) if p not in ("alone_fails", "describe_no_structure")]
        probs = ["no_guide" if p == "no_example" else p for p in probs]
        if nmm.get(name) and nmm[name].get("ran") is False and r.get("ran") is not False:
            probs.append("m:fails")
        area = "command nodes" if r.get("command_node") else (r.get("category") or "?")
        out["nodes"].append({"name": name, "label": r.get("label"), "area": area, "score": sc, "points": pts, "problems": probs,
                             "why": r.get("why", "") or (nmm.get(name) or {}).get("why", ""), "seconds": r.get("seconds")})
    tm, tmm = load(os.path.join(a.out, "topics_mm.jsonl")), load(os.path.join(a.out, "topics_m.jsonl"))
    for name, r in tm.items():
        for rr in (r, tmm.get(name) or {}):
            for e in rr.get("examples", []):
                e["problems"] = [p for p in e["problems"] if not makes_wrongly_read(p)]
        sc, pts = score_topic(r, tmm.get(name))
        bad = ["mm #%d: %s" % (i + 1, "; ".join(e["problems"])) for i, e in enumerate(r.get("examples", [])) if e["problems"]]
        bad += ["m #%d: %s" % (i + 1, "; ".join(e["problems"])) for i, e in enumerate((tmm.get(name) or {}).get("examples", [])) if e["problems"]]
        out["topics"].append({"name": name, "area": "guide topics", "score": sc, "points": pts, "problems": r.get("problems", []) + bad,
                              "examples": len(r.get("examples", []))})
    with open(os.path.join(a.out, "scores.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=False, indent=0)
    write_md(a, out)


def write_md(a, out):
    L = ["# Automatic pass (tools/score/score_all.py)", "",
         "Written by `python3 tools/score/score_all.py --report` from the runs in this folder. Scores are 0–5.", ""]

    def table(kind, rows, cols):
        L.append("## %s" % kind)
        L.append("")
        L.append("| area | items | mean score | full marks | " + " | ".join(cols) + " | most common problems |")
        L.append("|---|---|---|---|" + "---|" * len(cols) + "---|")
        by = collections.defaultdict(list)
        for r in rows:
            by[r["area"]].append(r)
        for area in sorted(by, key=lambda x: -len(by[x])):
            rs = by[area]
            mean = sum(r["score"] for r in rs) / len(rs)
            full = sum(1 for r in rs if r["score"] >= 5)
            cells = []
            for c in cols:
                vals = [r["points"].get(c) for r in rs if r["points"].get(c) is not None]
                cells.append("%d%%" % round(100 * sum(float(v) for v in vals) / len(vals)) if vals else "–")
            pc = collections.Counter(p.split(":")[0] if not p.startswith("m:") else p.split(" ")[0] for r in rs for p in r["problems"])
            L.append("| %s | %d | %.2f | %d | %s | %s |" % (area, len(rs), mean, full, " | ".join(cells),
                                                       ", ".join("%s %d" % kv for kv in pc.most_common(4))))
        allr = rows
        if allr:
            L.append("| **all** | %d | %.2f | %d | %s | |" % (len(allr), sum(r["score"] for r in allr) / len(allr),
                                                             sum(1 for r in allr if r["score"] >= 5),
                                                             " | ".join("%d%%" % round(100 * sum(float(r["points"].get(c) or 0) for r in allr if r["points"].get(c) is not None) /
                                                                                       max(1, sum(1 for r in allr if r["points"].get(c) is not None))) for c in cols)))
        L.append("")

    # Card 77F: what was counted as run, and what was not run (never counted as passed).
    refused = [r["name"] for r in out["commands"] if "needs_full" in r["problems"] and r["points"]["runs_mm"]]
    if refused:
        L += ["%d commands need the Full permission and the score runs at Modeling: they were refused, which is the right "
              "answer and counts as run in the tables, but what they do was not tried: %s." % (len(refused), ", ".join(sorted(refused))), ""]
    for kind in ("commands", "nodes", "topics"):
        skipped = [r["name"] for r in out[kind] if not (kind == "commands" and r["points"]["runs_mm"]) and any("needs_full" in p or "needs Full" in p for p in r["problems"])]
        if skipped:
            L += ["Not run in %s (they need the Full permission, the score runs at Modeling): %s." % (kind, ", ".join(skipped)), ""]
    table("Commands", out["commands"], ["described", "runs_mm", "runs_m", "valid", "five"])
    table("Node kinds", out["nodes"], ["described", "example", "runs_mm", "runs_m", "fast"])
    table("Guide topics", out["topics"], ["listed", "reads", "examples", "runs_mm", "runs_m"])
    L.append("## Lowest-scoring items")
    L.append("")
    L.append("| kind | item | area | score | problems | first error |")
    L.append("|---|---|---|---|---|---|")
    worst = sorted([("command", r) for r in out["commands"]] + [("node", r) for r in out["nodes"] if r["area"] != "command nodes"] +
                   [("topic", r) for r in out["topics"]], key=lambda kr: (kr[1]["score"], kr[1]["name"]))
    for kind, r in worst[:150]:
        if r["score"] >= 5:
            break
        L.append("| %s | %s | %s | %s | %s | %s |" % (kind, r["name"], r["area"], r["score"], ", ".join(r["problems"])[:160].replace("|", "/"),
                                               (r.get("first_error") or r.get("why") or "")[:140].replace("|", "/").replace("\n", " ")))
    with open(os.path.join(a.out, "scores.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    print("wrote %s" % os.path.join(a.out, "scores.md"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--app", default=ev.default_app())
    ap.add_argument("--part", choices=["commands", "nodes", "topics"])
    ap.add_argument("--schema", default=cs.SCHEMA, help="the commands' structures (default: this build's)")
    ap.add_argument("--units", choices=["mm", "m"], default="mm")
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--scratch", default=None, help="the test instance's settings folder (default: a new one under --scratch-root)")
    ap.add_argument("--scratch-root", default=None, help="where new scratch folders go (default: the system's temporary folder)")
    ap.add_argument("--socket", default=None, help="the test instance's socket (default: /tmp/sf58c_<pid>.sock)")
    ap.add_argument("--headless", action="store_true", help="no window on screen (card 60D)")
    ap.add_argument("--only", default="")
    ap.add_argument("--redo", action="store_true")
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--minutes", type=float, default=0)
    ap.add_argument("--report", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    cs.SCHEMA = a.schema
    if a.report:
        report(a)
        return
    if a.socket and not os.path.isabs(a.socket):
        raise SystemExit("--socket must be an absolute path")
    {"commands": run_commands, "nodes": run_nodes, "topics": run_topics}[a.part](a)


if __name__ == "__main__":
    main()
