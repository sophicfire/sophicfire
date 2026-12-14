# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 35D (docs/commands/arch_objects_semantics.md): "build, then change by one sentence" tasks.

The task's setup builds a plan (architecture objects or plain geometry); the AI is given one designer's sentence ("make
the living room 30 m2 and keep the bedroom"). The judge reads the building twice, with DNURBS's own semantics (the
control channel's `building`, as MCP's read_building, include all; plus each architecture object's parameters from
get_object's `arch`):

- `before`: right after the setup, by the harness (reference.py; for a scoring run reference.py --prepare writes it to a
  file and check.py reads it back: before_path());
- `after`: when the model is read for judging (change_measure, hooked into evallib.snapshot).

Both are kept in the snapshot, so check.py --all judges a saved result again without DNURBS. Three checks in `expect`:

- `semantics`: conditions on the reading after the change: [{"path", "range" | "is" | "has", "label"}] ("has": a letter
  or word in a text, e.g. a room's outside sides "NSW" has "S", or an item in a list).
- `unchanged`: what must read the same as after the setup: [{"path", "tol", "rel", "except", "label"}].
- `changed`: what must have moved, against the setup: [{"path", "by" (after - before), "ratio" (after / before),
  "to" (after), "label"}].

A path walks the reading: `summary.rooms`, `rooms[Living].area_m2`, `facades[N].wwr`, `levels[Level 2].z`,
`rooms[*].area_m2` (every room, by name), `objects[kind=roof].params.type`, `circulation.unreached`, `rooms#` (how many).
A selector [X] picks the list's rows whose name / side / room / what is X ("Room X" too: rooms read from solids are named
so); [key=value] the rows whose key (dotted) is value; [*] all rows. A path that ends in '#' counts what it reached.
"""
import hashlib
import json
import os
import re
import tempfile

import evallib as ev

CHANGE_EXPECT_KEYS = {"semantics", "unchanged", "changed"}
ASPECTS = ("space", "circulation", "scale", "solid_void", "order", "composition", "orientation")
NAME_KEYS = ("name", "side", "room", "what")
_TOKEN = re.compile(r"([^.\[\]#]+)?((?:\[[^\]]*\])*)(#?)")


# ------------------------------------------------------------------------------------------------ reading the building
def needs(task):
    exp = task.get("expect", {})
    return any(exp.get(k) for k in CHANGE_EXPECT_KEYS)


def reading(sock):
    """The building as DNURBS reads it (every section), and each architecture object's parameters and measured facts."""
    b = ev.ask(sock, {"cmd": "building", "include": ["all"], "limit": 100000}, timeout=300)
    b = {k: v for k, v in b.items() if k != "ok"} if b.get("ok") else {"error": b.get("error", "no answer")}
    objs = []
    scene = ev.ask(sock, {"cmd": "scene"}).get("objects", [])
    ids = [o["id"] for o in scene]
    for i in range(0, len(ids), 200):
        for d in ev.ask(sock, {"cmd": "object", "ids": ids[i:i + 200]}).get("objects", []):
            a = d.get("arch")
            if isinstance(a, dict):
                objs.append({"id": d.get("id"), "name": d.get("name") or "", "kind": a.get("kind"),
                             "params": a.get("params", {}), "facts": a.get("facts", {})})
    b["objects"] = objs
    return b


def change_measure(sock, snap, task):
    """Hooked into evallib.snapshot: the reading after the AI's change (only for tasks with these checks)."""
    if needs(task):
        snap["after"] = reading(sock)


def before_path(sock):
    """Where reference.py --prepare leaves the reading after the setup for check.py (by the socket's path)."""
    h = hashlib.sha1(os.path.abspath(sock).encode()).hexdigest()[:16]
    return os.path.join(tempfile.gettempdir(), "dnurbs-eval-before", h + ".json")


def save_before(sock, data):
    path = before_path(sock)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(data, f)
    return path


def load_before(sock, path=None):
    path = path or before_path(sock)
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as f:
        return json.load(f)


# -------------------------------------------------------------------------------------------------------- paths
def _parse(path):
    """'rooms[Living].area_m2' -> [("rooms", ["Living"], False), ("area_m2", [], False)]; '#' at the end counts."""
    out = []
    for part in _split(path):
        m = _TOKEN.fullmatch(part)
        if not m:
            raise ValueError("bad path part %r in %r" % (part, path))
        sels = re.findall(r"\[([^\]]*)\]", m.group(2) or "")
        out.append((m.group(1), sels, bool(m.group(3))))
    return out


def _split(path):
    parts, depth, cur = [], 0, ""
    for ch in path:
        if ch == "[":
            depth += 1
        elif ch == "]":
            depth -= 1
        if ch == "." and depth == 0:
            parts.append(cur)
            cur = ""
        else:
            cur += ch
    parts.append(cur)
    return parts


def _dig(v, dotted):
    for k in dotted.split("."):
        if not isinstance(v, dict):
            return None
        v = v.get(k)
    return v


def _row_name(row):
    if isinstance(row, dict):
        for k in NAME_KEYS:
            if isinstance(row.get(k), str) and row[k]:
                return row[k]
        if row.get("id") is not None:  # an architecture object without a name (walls, doors, windows): by its id
            return "id %s" % ev.fmt_num(row["id"])
    return None


def _same_name(got, want):
    if not isinstance(got, str):
        return False
    g, w = got.strip().lower(), want.strip().lower()
    return g == w or g == "room " + w or w == "room " + g


def _same_value(got, text):
    """A selector's value against a row's: numbers as numbers (300 is 300.0), true / false, else text."""
    t = text.strip().lower()
    if isinstance(got, bool):
        return t == ("true" if got else "false")
    if ev._num(got):
        try:
            return abs(got - float(t)) <= 1e-6 * max(1.0, abs(got))
        except ValueError:
            return False
    return str(got).strip().lower() == t


def _select(rows, sel):
    """[(label, row)] of a list's rows a selector picks."""
    if not isinstance(rows, list):
        return []
    out = []
    for i, r in enumerate(rows):
        name = _row_name(r) or str(i)
        if sel == "*":
            out.append((name, r))
        elif "=" in sel:
            k, _, v = sel.partition("=")
            got = _dig(r, k.strip())
            if got is not None and _same_value(got, v):
                out.append((name, r))
        elif _same_name(_row_name(r), sel):
            out.append((name, r))
    return out


def resolve(path, root):
    """[(label, value)] the path reaches (several when a selector picks several rows), and whether it ends in '#'."""
    cur = [("", root)]
    count, picked = False, False
    for key, sels, hashed in _parse(path):
        nxt = []
        for label, v in cur:
            if key is not None:
                v = v.get(key) if isinstance(v, dict) else None
                if v is None:
                    continue
            if sels:
                rows = [(label, v)]
                for s in sels:
                    rows = [((lab + "/" if lab else "") + n, r) for lab, vv in rows for n, r in _select(vv, s)]
                nxt += rows
            else:
                nxt.append((label, v))
        cur = nxt
        count, picked = hashed, bool(sels)
    if count:  # 'rooms#': how many rows; 'objects[kind=door]#': how many the selector picked
        n = len(cur) if picked else sum(len(v) if isinstance(v, (list, dict)) else 1 for _, v in cur)
        return [("", n)], True
    return cur, False


def _show(v):
    if isinstance(v, float):
        return ev.fmt_num(round(v, 4))
    if isinstance(v, (list, dict)):
        s = json.dumps(v)
        return s if len(s) < 60 else s[:57] + "..."
    return str(v)


def _meets(v, spec):
    if "has" in spec:  # a word in a text ("NSW" has "S") or an item in a list
        if isinstance(v, str):
            return str(spec["has"]).lower() in v.lower()
        return isinstance(v, list) and any(_same_name(x, str(spec["has"])) if isinstance(x, str) else x == spec["has"] for x in v)
    if "is" in spec:
        want = spec["is"]
        if isinstance(want, str) and isinstance(v, str):
            return v.strip().lower() == want.strip().lower()
        return v == want
    if "range" in spec:
        return ev._num(v) and ev.in_range(v, spec["range"])
    return v is not None


def _equal(a, b, spec):
    if ev._num(a) and ev._num(b):
        tol = spec.get("tol", 1e-6) + abs(a) * spec.get("rel", 0)
        return abs(a - b) <= tol + 1e-9
    if isinstance(a, str) and isinstance(b, str):
        return a.strip().lower() == b.strip().lower()
    if isinstance(a, list) and isinstance(b, list):  # a box's size, a list of bays: element by element
        return len(a) == len(b) and all(_equal(x, y, spec) for x, y in zip(a, b))
    return a == b


# -------------------------------------------------------------------------------------------------------- judging
def change_judge(exp, snap, item):
    after = snap.get("after")
    before = snap.get("before")
    for spec in exp.get("semantics", []):
        label = spec.get("label") or "%s %s" % (spec["path"], ("is %s" % spec["is"]) if "is" in spec else ("has %s" % spec["has"])
                                                if "has" in spec else ev.show_range(spec.get("range")))
        if after is None:
            item(label, False, "the snapshot has no building reading (taken before card 35D?)")
            continue
        got, _ = resolve(spec["path"], after)
        bad = [(lab, v) for lab, v in got if not _meets(v, spec)]
        item(label, bool(got) and not bad,
             "nothing at %s" % spec["path"] if not got else "; ".join("%s%s" % (lab + " " if lab else "", _show(v)) for lab, v in (bad or got)[:6]))
    for spec in exp.get("unchanged", []):
        label = spec.get("label") or "%s as after the setup" % spec["path"]
        if after is None or before is None:
            item(label, False, "no reading %s" % ("from after the setup (give check.py --before, written by reference.py --prepare)"
                                                 if before is None else "of the model"))
            continue
        skip = {x.lower() for x in spec.get("except", [])}
        b, _ = resolve(spec["path"], before)
        a, _ = resolve(spec["path"], after)
        keep = lambda lab: not any(_same_name(part, x) for part in lab.split("/") for x in skip)  # noqa: E731
        b = [(lab, v) for lab, v in b if keep(lab)]
        a_by = {}
        for lab, v in a:
            if keep(lab):
                a_by.setdefault(lab.lower(), v)
        diffs = []
        for lab, v in b:
            if lab.lower() not in a_by:
                diffs.append("%s gone (was %s)" % (lab or spec["path"], _show(v)))
            elif not _equal(v, a_by[lab.lower()], spec):
                diffs.append("%s %s -> %s" % (lab or spec["path"], _show(v), _show(a_by[lab.lower()])))
        extra = [lab for lab in a_by if lab not in {x.lower() for x, _ in b}]
        if extra and spec.get("same_rows", True):
            diffs.append("new: %s" % ", ".join(extra[:4]))
        item(label, bool(b) and not diffs, "; ".join(diffs[:6]) if diffs else ("nothing at %s after the setup" % spec["path"] if not b else
                                                                                "%d kept" % len(b)))
    for spec in exp.get("changed", []):
        label = spec.get("label") or "%s changed" % spec["path"]
        if after is None or before is None:
            item(label, False, "no reading %s" % ("from after the setup" if before is None else "of the model"))
            continue
        b = dict((lab.lower(), v) for lab, v in resolve(spec["path"], before)[0])
        a = resolve(spec["path"], after)[0]
        diffs, ok, seen = [], bool(a), 0
        for lab, va in a:
            vb = b.get(lab.lower())
            if not (ev._num(va) and ev._num(vb)):
                ok = False
                diffs.append("%s: %s -> %s" % (lab or spec["path"], _show(vb), _show(va)))
                continue
            seen += 1
            good = True
            if "by" in spec and not ev.in_range(va - vb, spec["by"]):
                good = False
            if "ratio" in spec and not (abs(vb) > 1e-12 and ev.in_range(va / vb, spec["ratio"])):
                good = False
            if "to" in spec and not ev.in_range(va, spec["to"]):
                good = False
            ok = ok and good
            diffs.append("%s%s -> %s" % (lab + " " if lab else "", _show(vb), _show(va)))
        item(label, ok and seen > 0, "; ".join(diffs[:6]) or "nothing at %s" % spec["path"])
