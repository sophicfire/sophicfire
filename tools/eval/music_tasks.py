#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 64E (docs/commands/batch64_music_space.md "64E"): AI scoring of batch 64 (music to space) through MCP only, the
45G way as 71G did (tools/eval/batch71_tasks.py): read a score and use its structure (form, density, metre, motifs) for
a sequence, a facade, a column grid, a pattern.

Tasks are data/mcp/eval/music64/m64_*.json (id, prompt, setup, permission, time_limit, budget, reference). Before the
setup the scores of examples/batch64/ (bwv846, rondo, motif .musicxml) are copied into the task's own folder {OUT}
(inside the scratch folder, the one folder a headless instance may read); {OUT} in a prompt, the setup or a reference is
that folder. The checks are here (CHECKS): they read the model and the AI's calls through their own MCP bridge, not
counted as the AI's calls. Every check judges what was asked (an order, a relation, counts, positions read from the
score), not one way of making it.

The same commands as comp_tasks.py; one task at a time, one instance at a time. The watchdog stops the instance above
1.5 GB, past the task's time limit, when one call runs longer than 90 s, or after IDLE_S with no call:

  music_tasks.py --prepare TASK --socket /tmp/f64e.sock --scratch DIR   fresh instance, the setup; prints the prompt
  music_tasks.py --call TOOL '{json}' --socket S                        one MCP call as the AI client makes it (logged)
  music_tasks.py --done TASK --socket S --save DIR                      judges quietly, stops the instance
  music_tasks.py --check TASK --socket S                                judges and prints the items
  music_tasks.py --stop --socket S
  music_tasks.py --reference TASK [...] --socket S --scratch DIR        the reference calls in a fresh instance, judged
  music_tasks.py --table DIR
"""
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import comp_tasks as ct  # noqa: E402
import diagram_tasks as dt  # noqa: E402
import evallib as ev  # noqa: E402
import live_tasks as lt  # noqa: E402  (its check counts the rebuilds; it points ct.TASKS at live62, set again below)
import reference as refrun  # noqa: E402

ct.TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "music64")
SCORES = os.path.join(ev.REPO, "examples", "batch64")
os.environ.setdefault("DNURBS_EVAL_HEADLESS", "1")
CALL_S = 90
ct.IDLE_S = 240

# comp_tasks' watchdog, and one call running longer than CALL_S also stops the instance.
ct.WATCHDOG = ct.WATCHDOG.replace(
    "        if not st.get(\"busy\") and time.time() - last > idle_s:",
    "        if st.get(\"busy\") and time.time() - st[\"busy\"] > %d:\n"
    "            say(\"one call over %d s: killed %%d\" %% pid); os.kill(pid, signal.SIGKILL); break\n"
    "        if not st.get(\"busy\") and time.time() - last > idle_s:" % (CALL_S, CALL_S))


def prepare(task, app, sock, scratch_root, seconds):
    """comp_tasks.prepare with the scores copied into {OUT} and {OUT} put into the prompt and the setup."""
    scratch = tempfile.mkdtemp(prefix=task["id"][:24] + "-", dir=scratch_root)
    out = os.path.join(scratch, "out")
    os.makedirs(out, exist_ok=True)
    for p in glob.glob(os.path.join(SCORES, "*.musicxml")):
        shutil.copy(p, out)
    task = ev.substitute(task, {"OUT": out})
    inst = ev.Instance(app, sock, scratch, tier=task.get("permission", "Modeling")).start()
    log = []
    mcp = ev.Mcp(app, sock, scratch)
    try:
        refrun.play(mcp, inst, task.get("setup", []), log)
    finally:
        mcp.close()
    dt.write_state(sock, {"task": task["id"], "scratch": scratch, "out": out, "pid": inst.proc.pid, "watchdog": 0, "app": app,
                          "started": time.time(), "calls": [], "limit_s": seconds})
    wd = subprocess.Popen([sys.executable, "-c", ct.WATCHDOG, str(inst.proc.pid), str(dt.RSS_LIMIT_MB), str(seconds), str(ct.IDLE_S),
                           dt.state_path(sock), os.path.join(scratch, "watchdog.log")],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True).pid
    st = dt.read_state(sock)
    st["watchdog"] = wd
    dt.write_state(sock, st)
    bad = [line for line in log if "-> error" in line.lower() or "not read" in line.lower()]
    if bad:
        print("SETUP PROBLEMS:\n  " + "\n  ".join(bad))
    print("Ready: %s on %s (pid %d; it stops after %d s with no call, a call over %d s, or %d s in all).\nPrompt:\n%s"
          % (task["id"], sock, inst.proc.pid, ct.IDLE_S, CALL_S, seconds, task["prompt"]))


def reference_run(task, app, scratch_root, seconds, sock):
    prepare(task, app, sock, scratch_root, seconds)
    try:
        out = dt.read_state(sock)["out"]
        for step in ev.substitute(task.get("reference", []), {"OUT": out}):
            text, err, _, _ = ct.one_call(sock, step["tool"], step.get("args", {}))
            if err and not step.get("may_fail"):
                print("reference call failed: %s %s\n  %s" % (step["tool"], json.dumps(step.get("args"), ensure_ascii=False)[:300], text[:800]))
        return ct.check(task, sock, None)
    finally:
        dt.stop(sock)
        try:
            os.remove(sock)
        except OSError:
            pass


ct.prepare = prepare
ct.reference_run = reference_run


# ------------------------------------------------------------------------------------------------- reading the model
def near(a, b, tol):
    return a is not None and b is not None and abs(a - b) <= tol


def shown(look, fresh=False):
    return [o for o in lt.objs(look, fresh) if not o.get("hidden")]


def ai_calls(look, tool=None):
    return [c for c in look.calls(tool) if not c.get("error")]


def args_text(c):
    return json.dumps(c.get("args") or {}, ensure_ascii=False)


def read_ops(look):
    """The read_music ops the AI used (read, summary, form, motifs, events)."""
    return [(c.get("args") or {}).get("op", "") for c in ai_calls(look, "read_music")]


def solids(look):
    out = []
    for o in shown(look):
        d = lt.detail(look, o["id"])
        if d.get("closed"):
            out.append(dict(o, volume=d.get("volume")))
    return out


def size(o, k):
    return o["max"][k] - o["min"][k]


def centre(o, k):
    return (o["max"][k] + o["min"][k]) / 2


# ----------------------------------------------------------------------------------------------------------- checks
RONDO_SECTIONS = [("A", 0, 16), ("B", 16, 16), ("A", 32, 16), ("C", 48, 16), ("A", 64, 16)]


def check_sequence(look, item):
    """The rondo's five sections as five masses in order along x; C (the densest, the climax) the tallest, the first
    (entrance) and the last (return) lower than it."""
    ops = read_ops(look)
    item("the score read with read_music", "read" in ops, json.dumps(ops))
    item("its structure read (read_music op=summary or op=form)", "summary" in ops or "form" in ops, json.dumps(ops))
    masses = sorted([o for o in solids(look) if size(o, 2) > 1000], key=lambda o: o["min"][0])
    # Masses standing apart along x: group overlapping ones (a building of several pieces counts once).
    groups = []
    for o in masses:
        if groups and o["min"][0] < groups[-1]["max"][0] - 1:
            g = groups[-1]
            g["min"] = [min(g["min"][k], o["min"][k]) for k in range(3)]
            g["max"] = [max(g["max"][k], o["max"][k]) for k in range(3)]
        else:
            groups.append({"min": list(o["min"]), "max": list(o["max"])})
    item("five masses one after another along x, one per section", len(groups) == 5,
         json.dumps([[round(g["min"][0]), round(g["max"][0])] for g in groups]))
    if len(groups) != 5:
        return
    h = [g["max"][2] for g in groups]
    item("the fourth (C, the densest: the climax) the tallest", h[3] == max(h) and h[3] > h[1] and h[3] > h[2], json.dumps([round(x) for x in h]))
    item("the entrance (first) and the return (last) lower than the climax", h[0] < h[3] and h[4] < h[3], json.dumps([round(x) for x in h]))
    lengths = [g["max"][0] - g["min"][0] for g in groups]
    item("the sections equal in length (all 16 beats): lengths within 25% of each other",
         max(lengths) <= 1.25 * min(lengths) or max(lengths) - min(lengths) < 1, json.dumps([round(x) for x in lengths]))
    item("the A sections (1, 3, 5) alike in size, apart from their roles: the middle A a development, not taller than C",
         h[2] < h[3], json.dumps([round(x) for x in h]))


def fins(look):
    """Upright members of the density facade: closed or not, taller than wide."""
    return [o for o in shown(look) if size(o, 2) > 1500 and size(o, 0) < 400]


def check_density(look, item):
    """The rondo's density read as fin spacing on a 80 m facade, 1000 per beat: dense bars (C, x 48-64 m) close, the
    calm B (x 16-32 m) open."""
    ops = read_ops(look)
    item("the score read with read_music", "read" in ops, json.dumps(ops))
    fs = fins(look)
    xs = sorted(centre(o, 0) for o in fs)
    item("upright fins along the facade (at least 60)", len(fs) >= 60, "%d fins" % len(fs))
    lo, hi = (min(o["min"][0] for o in fs), max(o["max"][0] for o in fs)) if fs else (None, None)
    item("the facade 80 m long from x 0 (20 bars of 4 beats, 1000 a beat)", near(lo, 0, 600) and near(hi, 80000, 600), "%s .. %s" % (lo, hi))
    in_b = [x for x in xs if 16000 <= x < 32000]
    in_c = [x for x in xs if 48000 <= x < 64000]
    in_a = [x for x in xs if 0 <= x < 16000]
    item("C (the dense sixteenths) has the most fins, at least twice B's", len(in_c) >= 2 * max(1, len(in_b)) and len(in_c) > len(in_a),
         "A %d, B %d, C %d" % (len(in_a), len(in_b), len(in_c)))
    item("B (calm half notes) has fewer fins than A", len(in_b) < len(in_a), "A %d, B %d" % (len(in_a), len(in_b)))
    item("in the facade's plane (XZ: thin in y, standing on z 0)", fs and all(o["min"][2] > -1 for o in fs) and max(size(o, 1) for o in fs) < 1500,
         json.dumps([o["min"] for o in fs[:3]]))


# The motif piece is 3/4: in each bar a wide downbeat bay (1.5 beats) and two of one beat, 1000 a beat.
GRID_X = [0.0]
for _bar in range(4):
    for w in (1500, 1000, 1000):
        GRID_X.append(GRID_X[-1] + w)


def columns(look):
    return [o for o in shown(look) if 3500 <= size(o, 2) <= 4500 and size(o, 0) < 800]


def check_grid(look, item):
    """A column grid from the motif piece's metre (3/4) for its first four bars: 13 columns, downbeat bays 1.5 wide."""
    ops = read_ops(look)
    item("the score read (read_music) to find its metre", bool(ops), json.dumps(ops))
    cs = sorted(columns(look), key=lambda o: centre(o, 0))
    xs = [round(centre(o, 0)) for o in cs]
    item("13 columns (4 bars of 3 beats: 12 bays)", len(cs) == 13, json.dumps(xs))
    item("at 0 1500 2500 3500 5000 ... 14000 (the downbeat bay 1.5 beats wide)", len(xs) == 13 and all(near(x, w, 60) for x, w in zip(xs, GRID_X)),
         json.dumps(xs) + " want " + json.dumps(GRID_X))
    item("square columns about 400 wide, 4 m tall, standing on z 0", cs and all(300 <= size(o, 0) <= 500 and near(o["min"][2], 0, 5) for o in cs),
         json.dumps([[round(size(o, 0)), round(size(o, 1)), round(size(o, 2))] for o in cs[:3]]))


# The motif piece's eight statements (beat, relation, scale): read off the score (make_scores.py).
STATEMENTS = [(0, "theme", 1), (6, "transposition +5", 1), (12, "inversion", 1), (18, "retrograde", 1),
              (24, "retrograde inversion", 1), (30, "augmentation x2", 2), (42, "diminution x1/2", 0.5), (45, "repeat", 1)]


def check_pattern(look, item):
    """One copy of the base shape (id 1, 2000 wide) per statement of the motif, at its start beat x 1000, scaled as the
    variation (augmentation twice, diminution half), inverted ones upside down."""
    ops = read_ops(look)
    item("the motifs read (read_music op=motifs or op=summary, or the music.motifs node)",
         "motifs" in ops or "summary" in ops or "music.motifs" in json.dumps([args_text(c) for c in ai_calls(look, "nodes")]), json.dumps(ops))
    base = lt.by_id(look, 1)
    copies = sorted([o for o in shown(look) if o["id"] != 1 and size(o, 2) < 1], key=lambda o: o["min"][0])
    item("eight copies, one per statement", len(copies) == 8, "%d: %s" % (len(copies), json.dumps([round(o["min"][0]) for o in copies])))
    if len(copies) != 8 or not base:
        return
    w0 = size(base, 0)
    starts = [round(o["min"][0]) for o in copies]
    item("each copy's left side at its statement's start beat x 1000", all(near(o["min"][0], b * 1000, 60) for o, (b, _, _) in zip(copies, STATEMENTS)),
         json.dumps(starts))
    widths = [size(o, 0) / w0 for o in copies]
    item("scaled as the variation: augmentation twice as wide, diminution half, the rest as the base",
         all(near(wd, f, 0.08) for wd, (_, _, f) in zip(widths, STATEMENTS)), json.dumps([round(x, 2) for x in widths]))
    # The base shape's heavy end: its area centroid sits left and low in its box (see the setup). Inversion moves it up,
    # retrograde to the right. Read with run_code (the judge's own call): each curve sampled along its length.
    cents = centroids(look, [base["id"]] + [o["id"] for o in copies])
    if cents and len(cents) == 9 and all(cents):
        def rel(o, c):
            return ((c[0] - o["min"][0]) / max(size(o, 0), 1e-9), (c[1] - o["min"][1]) / max(size(o, 1), 1e-9))
        bx, by = rel(base, cents[0])
        leans = [rel(o, c) for o, c in zip(copies, cents[1:])]
        want = [(bx, by), (bx, by), (bx, 1 - by), (1 - bx, by), (1 - bx, 1 - by), (bx, by), (bx, by), (bx, by)]
        ok = all(near(a[0], w[0], 0.08) and near(a[1], w[1], 0.08) for a, w in zip(leans, want))
        item("mirrored as the variation: inversion upside down, retrograde reversed, retrograde inversion both", ok,
             json.dumps([[round(a, 2), round(b, 2)] for a, b in leans]) + " want " + json.dumps([[round(a, 2), round(b, 2)] for a, b in want]))
    else:
        item("mirrored as the variation (the copies' centroids)", False, json.dumps(cents)[:300])


CENTROID_JS = """
const ids = %s;
return ids.map(function (id) {
  const L = dn.curveLength(id);
  const n = 600;
  let a = 0, cx = 0, cy = 0, prev = dn.pointAtLength(id, 0).point;
  for (let i = 1; i <= n; ++i) {
    const p = dn.pointAtLength(id, Math.min(L, L * i / n)).point;
    const c = prev[0] * p[1] - p[0] * prev[1];
    a += c; cx += (prev[0] + p[0]) * c; cy += (prev[1] + p[1]) * c;
    prev = p;
  }
  if (Math.abs(a) < 1e-9) return null;
  return [cx / (3 * a), cy / (3 * a)];
});
"""


def centroids(look, ids):
    """Area centroids of closed curves in the XY plane, by id (null for one that encloses nothing)."""
    t = look.text("run_code", {"code": CENTROID_JS % json.dumps(ids)})
    for line in reversed(t.strip().splitlines()):
        k = min([i for i in (line.find("[["), line.find("[null")) if i >= 0] or [-1])
        if k >= 0:
            try:
                return json.loads(line[k:])
            except ValueError:
                continue
    print("  run_code answered: " + t[:400])
    return None


def check_rests(look, item):
    """BWV 846 bars 1-8 as a facade: every rest an opening in one wall (8 bars: 32 rests)."""
    ops = read_ops(look)
    item("the score's events or summary read", bool(ops) or bool(ai_calls(look, "nodes")), json.dumps(ops))
    walls = [o for o in solids(look) if size(o, 0) > 10000 and size(o, 2) > 2000]
    item("one wall, a closed solid at least 16 m long (8 bars, 500 a beat)", len(walls) == 1 and size(walls[0], 0) >= 15900,
         json.dumps([[o["id"], o["min"], o["max"]] for o in walls])[:300])
    if len(walls) != 1:
        return
    n = lt.detail(look, walls[0]["id"]).get("faces") or 0
    # A slab with k rectangular holes right through: 6 faces and 4 more for each hole.
    holes = (n - 6) / 4.0 if n >= 6 else -1
    item("32 openings right through it (one per rest of bars 1-8)", near(holes, 32, 0.01), "%d faces: %.1f holes" % (n, holes))
    wall = walls[0]
    item("in the XZ plane from x 0 (a margin allowed), thin in y", wall["min"][0] <= 1 and size(wall, 1) <= 600, json.dumps([wall["min"], wall["max"]]))


ct.CHECKS = {
    "m64_01_rondo_sequence": check_sequence,
    "m64_02_density_fins": check_density,
    "m64_03_metre_grid": check_grid,
    "m64_04_motif_pattern": check_pattern,
    "m64_05_rest_facade": check_rests,
}


def table(folder):
    rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "m64_*.json")))]
    print("| 题 | 完成 | 判对的项 | 调用 / 预算 | 其中查文档 | 出错的调用 | 用时 s |")
    print("|---|---|---|---|---|---|---|")
    for r in rows:
        print("| %s | %s | %d / %d | %d / %s | %d | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["passed"], r["of"], r["calls"], r["budget"],
                                                             r["doc_calls"], r["errors"], r["wall_seconds"]))


if __name__ == "__main__":
    if "--table" in sys.argv:
        table(sys.argv[sys.argv.index("--table") + 1])
        sys.exit(0)
    if any(f in sys.argv for f in ("--prepare", "--reference")) and "--scratch" not in sys.argv:
        sys.exit("--scratch DIR is required: the scores are copied inside it (a scratchpad of your own).")
    sys.exit(ct.main())
