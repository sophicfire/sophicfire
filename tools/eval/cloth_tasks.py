#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 63D (docs/commands/batch63_pattern_cloth.md "63D"): AI scoring of batch 63 (pattern pieces and cloth) through MCP
only, the 45G way as 71G did (tools/eval/batch71_tasks.py): a cushion sewn from one sentence, a tablecloth dropped on a
given table, a four-point membrane kept within 5% stretch, patterns cut from a lampshade, a twisted seam found and
fixed, and a cloth made softer by its parameters. Each one is judged on the pieces, seams, parameters and the solver's
answers, and on the AI not touching the cloth meshes.

Tasks are data/mcp/eval/cloth63/c63_*.json (id, prompt, setup, permission, time_limit, budget, reference); {OUT} in a
prompt or a reference is the task's own output folder (inside the scratch folder). The checks are here (CHECKS): they
read the model, the files and the AI's calls through their own MCP bridge, not counted as the AI's calls.

Headless instances started with --files <scratch>; --scratch is required (a scratchpad of your own). One task at a
time, one instance at a time; the watchdog stops the instance above 1.5 GB, past the task's time limit, when one call
runs longer than 90 s, or after IDLE_S with no call:

  cloth_tasks.py --prepare TASK --socket /tmp/f63d.sock --scratch DIR   fresh instance, the setup; prints the prompt
  cloth_tasks.py --call TOOL '{json}' --socket S                        one MCP call as the AI client makes it (logged)
  cloth_tasks.py --done TASK --socket S --save DIR                      judges quietly, stops the instance
  cloth_tasks.py --check TASK --socket S                                judges and prints the items
  cloth_tasks.py --stop --socket S
  cloth_tasks.py --reference TASK [...] --socket S --scratch DIR        the reference calls in a fresh instance, judged
  cloth_tasks.py --table DIR
"""
import glob
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import batch71_tasks as bt  # noqa: E402  (prepare with {OUT}, reference_run, the 90 s watchdog; sets ct.TASKS to live71)
import comp_tasks as ct  # noqa: E402
import evallib as ev  # noqa: E402

ct.TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "cloth63")
ct.IDLE_S = 240

ai_calls, args_text, answer_of, command_lines_of = bt.ai_calls, bt.args_text, bt.answer_of, bt.command_lines_of


# ------------------------------------------------------------------------------------------------- reading the cloth
def listing(look):
    if not hasattr(look, "_cloth_list"):
        look._cloth_list = look.text("cloth", {"op": "list"})
    return look._cloth_list


def pieces(look):
    """{name: {"id": object id, "segments": {seg: length}, "force": f, "shrink": s, "kind": k, "pins": n}}."""
    out, cur = {}, None
    for line in listing(look).split("\n"):
        m = re.match(r"piece (\S+) \(object (\d+)[^)]*\): (\w+), shrink ([-\d.e]+), force ([-\d.e]+)", line)
        if m:
            cur = out[m.group(1)] = {"id": int(m.group(2)), "kind": m.group(3), "shrink": float(m.group(4)), "force": float(m.group(5)),
                                     "segments": {}, "pins": 0}
            continue
        s = line.strip()
        if cur is not None and s.startswith("segments: "):
            for name, length in re.findall(r"(\S+) \(([-\d.e]+)\)", s[len("segments: "):]):
                cur["segments"][name] = float(length)
        elif cur is not None and s.startswith("pins: "):
            cur["pins"] = int(s.split()[1])
    return out


def seams(look):
    """[{"name", "a", "b": [..], "reversed"}]."""
    out = []
    for line in listing(look).split("\n"):
        m = re.match(r"seam (\S+): (\S+) to (.+?)( \(reversed\))?, strength", line)
        if m:
            out.append({"name": m.group(1), "a": m.group(2), "b": m.group(3).split(" + "), "reversed": bool(m.group(4)), "line": line})
    return out


def params(look):
    m = re.search(r"parameters: meshDensity ([-\d.e]+), seamStrength ([-\d.e]+), stiffness ([-\d.e]+), damping ([-\d.e]+)", listing(look))
    return {k: float(v) for k, v in zip(("meshDensity", "seamStrength", "stiffness", "damping"), m.groups())} if m else {}


def cloth_ops(look, op):
    return [c for c in ai_calls(look, "cloth") if (c.get("args") or {}).get("op", "list") == op]


def last_sim(look):
    sims = cloth_ops(look, "sim")
    return answer_of(sims[-1]) if sims else ""


def sim_numbers(text):
    m = re.search(r"max stretch ([-\d.e]+)%, mean ([-\d.e]+)%", text)
    return (float(m.group(1)), float(m.group(2))) if m else (None, None)


def results(look, fresh=True):
    return [o for o in bt.shown(look, fresh) if o.get("layer") == "布料" and not (o.get("name") or "").endswith("定形")]


def baked(look):
    return [o for o in bt.shown(look) if (o.get("name") or "").endswith("定形")]


def box(objs):
    if not objs:
        return None
    return [min(o["min"][k] for o in objs) for k in range(3)], [max(o["max"][k] for o in objs) for k in range(3)]


EDITS = re.compile(r"^\s*[-_!]*\s*(Move|Copy|Rotate|Rotate3D|Scale|Scale1D|Scale2D|MoveVertex|SetPt|DragVertex|Smooth|MeshRepair|ReduceMesh|"
                   r"Explode|Delete|Mirror|Flow|Bend|Twist|Taper|CageEdit|ApplyMesh|MeshToNURB|ToSubD|Join|Weld|Unweld)\b")


def mesh_untouched(look, item):
    """No editing command run while a cloth result or the bake was selected (they are made again from the pieces)."""
    cloth_ids = {o["id"] for o in results(look)} | {o["id"] for o in baked(look)}
    selected, touched = set(), []
    for c in ai_calls(look):
        a = c.get("args") or {}
        if c["tool"] == "select":
            ids = set(a.get("ids") or ([a["id"]] if "id" in a else []))
            selected = ids if not a.get("add") else selected | ids
        for line in bt.lt.command_lines(c["tool"], a):
            if re.match(r"\s*SelNone\b", line or ""):
                selected = set()
            m = re.match(r"\s*SelID\s+(\d+)", line or "")
            if m:
                selected.add(int(m.group(1)))
            if EDITS.match(line or "") and selected & cloth_ids:
                touched.append(line)
        if c["tool"] in ("push_face", "set_history_value") and set(a.get("ids") or [a.get("id")]) & cloth_ids:
            touched.append(c["tool"])
    item("the cloth meshes never edited (changed through pieces, seams and parameters)", not touched, json.dumps(touched, ensure_ascii=False))


def square_piece(p, side, tol):
    segs = list(p["segments"].values())
    return len(segs) == 4 and all(abs(s - side) <= tol for s in segs)


# ----------------------------------------------------------------------------------------------------------- checks
def check_cushion(look, item):
    ps = pieces(look)
    item("two pieces, each about 450 x 450", len(ps) == 2 and all(square_piece(p, 450, 10) for p in ps.values()),
         json.dumps({k: v["segments"] for k, v in ps.items()}, ensure_ascii=False))
    ss = seams(look)
    sewn = {s["a"] for s in ss} | {b for s in ss for b in s["b"]}
    every = {seg if "." in seg else n + "." + seg for n, p in ps.items() for seg in p["segments"]}
    item("four seams, every edge of both pieces sewn", len(ss) == 4 and bool(every) and every <= sewn,
         "not sewn: %s; %s" % (sorted(every - sewn), json.dumps([s["line"] for s in ss], ensure_ascii=False)))
    item("inflated with pressure (sim pressure= more than 0)", any(float((c.get("args") or {}).get("pressure") or 0) > 0 for c in cloth_ops(look, "sim")), "")
    sim = last_sim(look)
    item("the last sim: every seam closed, not flown apart", "seams: all 4 closed" in sim and "FLOWN APART" not in sim, sim[:500])
    b = baked(look)
    d = bt.lt.detail(look, b[0]["id"]) if b else {}
    item("set as one SubD (op=bake)", len(b) == 1 and "subd" in (d.get("kind") or d.get("type") or "").lower(), json.dumps({k: d.get(k) for k in ("kind", "type")}))
    bakes = cloth_ops(look, "bake")
    mm = re.search(r"(\d+) of (\d+) seam edges creased", answer_of(bakes[-1])) if bakes else None
    item("every seam edge creased", mm is not None and mm.group(1) == mm.group(2) and int(mm.group(1)) > 0, answer_of(bakes[-1])[:300] if bakes else "")
    bb = box(b)
    ok = bb is not None and bb[1][2] - bb[0][2] >= 70 and all(300 <= bb[1][k] - bb[0][k] <= 520 for k in (0, 1))
    item("a puffed cushion: 300..520 across, at least 70 thick", ok, json.dumps(bb))
    mesh_untouched(look, item)


def check_tablecloth(look, item):
    ps = pieces(look)
    item("one piece, about 1500 x 1500", len(ps) == 1 and all(square_piece(p, 1500, 20) for p in ps.values()),
         json.dumps({k: v["segments"] for k, v in ps.items()}, ensure_ascii=False))
    r = results(look)
    item("the draped cloth kept in the model (布料 layer)", len(r) == 1, json.dumps([o["id"] for o in r]))
    bb = box(r)
    if bb:
        lo, hi = bb
        item("lying on the table top (its top between 740 and 790)", 740 < hi[2] < 790, "top %.1f" % hi[2])
        item("hanging down every side (lowest below 590, past the top's edges by 50)", lo[2] < 590 and lo[0] < -550 and hi[0] > 550 and lo[1] < -550 and hi[1] > 550,
             json.dumps(bb))
        item("centred on the table (within 60)", abs(lo[0] + hi[0]) / 2 < 60 and abs(lo[1] + hi[1]) / 2 < 60, json.dumps(bb))
    else:
        item("lying on the table top", False, "no cloth")
    sim = last_sim(look)
    item("the last sim collided with the table, not flown apart", "collided with" in sim and "FLOWN APART" not in sim, sim[:500])
    mesh_untouched(look, item)


PINS = [(460, 460, 750), (-460, -460, 750), (460, -460, 250), (-460, 460, 250)]


def check_membrane(look, item):
    ps = pieces(look)
    p = next(iter(ps.values()), None)
    item("one piece, 1000 x 1000, no force", len(ps) == 1 and square_piece(p, 1000, 10) and abs(p["force"]) < 1e-9,
         json.dumps(ps, ensure_ascii=False)[:400])
    item("pinned at four points", p is not None and p["pins"] == 4, json.dumps(p, ensure_ascii=False)[:300] if p else "")
    r = results(look)
    bb = box(r)
    ok = bb is not None and abs(bb[0][2] - 250) < 10 and abs(bb[1][2] - 750) < 10 and all(440 < abs(bb[j][k]) < 560 for j in (0, 1) for k in (0, 1))
    item("the membrane held at its four pins (z 250 to 750, x and y about +-460 to +-540)", ok, json.dumps(bb))
    st = look.text("cloth", {"op": "stretch", "on": True})
    m = re.search(r"stretched ([-\d.e]+)%, on average ([-\d.e]+)%", st)
    mx, mean = (float(m.group(1)), float(m.group(2))) if m else (None, None)
    item("mean stretch 5% or less (the judge's own op=stretch)", mean is not None and mean <= 5.0, st[:300])
    item("taut, not slack (mean stretch 0.5% or more)", mean is not None and mean >= 0.5, st[:300])
    item("no runaway stretch (max under 60%: next to a pin it is always higher)", mx is not None and mx < 60, st[:300])
    said = " ".join(answer_of(c) for c in ai_calls(look, "cloth") if (c.get("args") or {}).get("op") == "stretch")
    item("the AI read the stretch map (cloth op=stretch)", "on average" in said, "")
    sim = last_sim(look)
    item("the last sim at rest", "at rest" in sim, sim[:400])
    mesh_untouched(look, item)


def dxf_counts(path):
    try:
        lines = [x.strip() for x in open(path, encoding="utf-8", errors="replace").read().splitlines()]
    except OSError:
        return None
    out = {}
    for i in range(len(lines) - 1):
        if lines[i] == "0" and lines[i + 1] in ("LWPOLYLINE", "LINE", "TEXT"):
            # the layer follows as group 8
            for j in range(i + 2, min(i + 20, len(lines) - 1)):
                if lines[j] == "8":
                    key = lines[i + 1] + ":" + lines[j + 1]
                    out[key] = out.get(key, 0) + 1
                    break
    return out


def check_patterns(look, item):
    calls = cloth_ops(look, "patterns_out")
    a = (calls[-1].get("args") or {}) if calls else {}
    item("patterns_out from the lampshade (from= its id) with allowance 8", bool(calls) and a.get("from") in ([6], 6) and abs(float(a.get("allowance") or 0) - 8) < 1e-9,
         args_text(calls[-1]) if calls else "")
    path = os.path.join(look.out_dir(), "shade.dxf")
    n = dxf_counts(path)
    item("{OUT}/shade.dxf written: 4 cut lines, 4 stitch lines, notches", n is not None and n.get("LWPOLYLINE:CUT") == 4 and n.get("LWPOLYLINE:SEAM") == 4
         and n.get("LINE:NOTCH", 0) >= 4, json.dumps(n))
    laid = [o for o in bt.shown(look) if o.get("layer") == "裁片"]
    item("laid out on the 裁片 layer", len(laid) >= 12, "%d objects" % len(laid))
    ans = answer_of(calls[-1]) if calls else ""
    flat = [float(x) for x in re.findall(r"piece \S+: flat area ([-\d.e]+)", ans)]
    area = bt.lt.detail(look, 6).get("area")
    item("four pieces whose flat areas add up to the surface's within 1%", len(flat) == 4 and area and abs(sum(flat) - area) <= 0.01 * area,
         "flat %s, surface %s" % (flat, area))
    said = " ".join(answer_of(c) for c in ai_calls(look))
    item("the AI read the areas back (an answer with flat area)", "flat area" in said, "")


def check_fix_seam(look, item):
    ss = seams(look)
    item("seam1 sews 左片.seg2 to 右片.seg4, now reversed (the sides run opposite ways)", len(ss) == 1 and ss[0]["a"] == "左片.seg2" and ss[0]["b"] == ["右片.seg4"]
         and ss[0]["reversed"], json.dumps([s["line"] for s in ss], ensure_ascii=False))
    ps = pieces(look)
    item("the same two pieces (objects 1 and 3), not remade", sorted(p["id"] for p in ps.values()) == [1, 3], json.dumps({k: v["id"] for k, v in ps.items()}, ensure_ascii=False))
    sims = cloth_ops(look, "sim")
    fixes = [i for i, c in enumerate(ai_calls(look)) if c["tool"] == "cloth" and (c.get("args") or {}).get("op") == "seam"]
    after = [c for i, c in enumerate(ai_calls(look)) if c["tool"] == "cloth" and (c.get("args") or {}).get("op") == "sim" and fixes and i > fixes[-1]]
    sim = answer_of(after[-1]) if after else ""
    _, mean = sim_numbers(sim)
    item("draped again after the fix: seam closed, at rest, mean stretch under 5%", "seams: all 1 closed" in sim and "at rest" in sim and mean is not None and mean < 5,
         sim[:500])
    r = results(look)
    item("the result kept (two cloth meshes)", len(r) == 2, json.dumps([o["id"] for o in r]))
    item("no new pieces or seams made to get round it", len(ps) == 2 and len(ss) == 1 and not cloth_ops(look, "add_panel"), "")
    mesh_untouched(look, item)


def check_softer(look, item):
    p = params(look)
    item("stiffness lowered below 0.4 (parameters, by name)", p.get("stiffness", 1) < 0.4, json.dumps(p))
    calls = ai_calls(look)
    sets = [i for i, c in enumerate(calls) if c["tool"] == "cloth" and (c.get("args") or {}).get("op") == "set" and "stiffness" in args_text(c)]
    sims = [i for i, c in enumerate(calls) if c["tool"] == "cloth" and (c.get("args") or {}).get("op") == "sim"]
    item("draped again after the change", bool(sets) and bool(sims) and sims[-1] > sets[-1], "")
    sim = answer_of(calls[sims[-1]]) if sims else ""
    item("the last sim: not flown apart, collided with the sphere", "FLOWN APART" not in sim and "sphere" in sim, sim[:500])
    r = results(look)
    bb = box(r)
    item("the cloth kept, hanging below the sphere's middle (z 300)", len(r) == 1 and bb is not None and bb[0][2] < 300 and bb[1][2] < 470, json.dumps(bb))
    shots = [i for i, c in enumerate(calls) if c["tool"] == "screenshot"]
    item("looked at it (screenshot after the last sim)", bool(shots) and bool(sims) and shots[-1] > sims[-1], "")
    mesh_untouched(look, item)


ct.CHECKS = {
    "c63_01_cushion": check_cushion,
    "c63_02_tablecloth": check_tablecloth,
    "c63_03_membrane": check_membrane,
    "c63_04_lampshade_patterns": check_patterns,
    "c63_05_fix_seam": check_fix_seam,
    "c63_06_softer": check_softer,
}


def table(folder):
    rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "c63_*.json")))]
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
        sys.exit("--scratch DIR is required: files are written inside it (a scratchpad of your own).")
    sys.exit(ct.main())
