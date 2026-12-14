#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 71G (docs/commands/batch71_blender_unreal.md "71G"): AI scoring of batch 71 through MCP only, the 45G way as 62F
did (tools/eval/live_tasks.py): export to USD after a style, a node graph saved as a tool and run, trees from the asset
library, adjust_last on a fillet, live sync followed by a move, the user's actions read and done again.

Tasks are data/mcp/eval/live71/l71_*.json (id, prompt, setup, permission, time_limit, budget, reference); {OUT} in a
prompt or a reference is the task's own output folder (inside the scratch folder). The checks are here (CHECKS): they
read the model, the files and the AI's calls through their own MCP bridge, not counted as the AI's calls.

The instances are headless (Qt's offscreen platform) and started with --files <scratch>, so a Full task may write files
there and nowhere else (nobody sits at a test instance to answer "allow this?"). --scratch is required: give a folder of
your own (a scratchpad), never the system's temporary folder, since exports and sync folders land in it.

The same commands as comp_tasks.py; one task at a time, one instance at a time. The watchdog stops the instance above
1.5 GB, past the task's time limit, when one call runs longer than 90 s, or after IDLE_S with no call:

  batch71_tasks.py --prepare TASK --socket /tmp/f71g.sock --scratch DIR   fresh instance, the setup; prints the prompt
  batch71_tasks.py --call TOOL '{json}' --socket S                        one MCP call as the AI client makes it (logged)
  batch71_tasks.py --done TASK --socket S --save DIR                      judges quietly, stops the instance
  batch71_tasks.py --check TASK --socket S                                judges and prints the items
  batch71_tasks.py --stop --socket S
  batch71_tasks.py --reference TASK [...] --socket S --scratch DIR        the reference calls in a fresh instance, judged
  batch71_tasks.py --table DIR
"""
import glob
import json
import os
import re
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

ct.TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "live71")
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
    """comp_tasks.prepare with {OUT} put into the prompt and the setup."""
    scratch = tempfile.mkdtemp(prefix=task["id"][:24] + "-", dir=scratch_root)
    out = os.path.join(scratch, "out")
    os.makedirs(out, exist_ok=True)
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
    bad = [line for line in log if "-> error" in line.lower()]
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


def box_close(o, lo, hi, tol):
    return o is not None and all(near(o["min"][k], lo[k], tol) and near(o["max"][k], hi[k], tol) for k in range(3))


def ai_calls(look, tool=None):
    return [c for c in look.calls(tool) if not c.get("error")]


def args_text(c):
    return json.dumps(c.get("args") or {}, ensure_ascii=False)


def answer_of(c):
    return c.get("answer") or c.get("text") or c.get("result") or ""


def command_lines_of(look):
    out = []
    for c in ai_calls(look):
        out += lt.command_lines(c.get("tool", ""), c.get("args") or {})
    return out


# ----------------------------------------------------------------------------------------------------------- checks
def check_mass_usd(look, item):
    objs = lt.objs(look)
    building = [o for o in objs if not o.get("hidden") and "building" in (o.get("layer_path") or o.get("layer") or "").lower()]
    item("a building on the Building layers (ArchStyle on a mass)", len(building) >= 10, "%d pieces" % len(building))
    lo = [min(o["min"][k] for o in building) for k in range(3)] if building else [0, 0, 0]
    hi = [max(o["max"][k] for o in building) for k in range(3)] if building else [0, 0, 0]
    item("about 30 x 18 m from the origin, 24 m tall (to 30 m with the roof)", building and near(lo[0], 0, 1500) and near(lo[1], 0, 1500) and near(hi[0], 30000, 1500)
         and near(hi[1], 18000, 1500) and near(lo[2], 0, 10) and 23000 <= hi[2] <= 30000, json.dumps([lo, hi]))
    styled = any("modernist" in args_text(c).lower() for c in ai_calls(look))
    item("the modernist style asked for", styled, "")
    path = os.path.join(look.out_dir(), "tower.usda")
    head = open(path, encoding="utf-8", errors="replace").read(4000) if os.path.exists(path) else ""
    item("{OUT}/tower.usda written, USD text, Z up, metres", head.startswith("#usda 1.0") and 'upAxis = "Z"' in head and "metersPerUnit = 1" in head,
         path if not head else head[:200])
    exp = [c for c in ai_calls(look, "export") if (c.get("args") or {}).get("op") == "usd"]
    exp += [c for c in ai_calls(look, "run_command") if "ExportUsd" in args_text(c)]
    said = None
    for c in exp:
        m = re.search(r"objects: (\d+)", answer_of(c))
        if m:
            said = int(m.group(1))
    jt = look.text("export", {"op": "usd", "path": os.path.join(look.out_dir(), "judge.usda"), "selection": "all"})
    m = re.search(r"objects: (\d+)", jt)
    want = int(m.group(1)) if m else None
    item("every shown object exported (the AI's export counts as many as the judge's)", said is not None and said == want,
         "AI %s, judge %s" % (said, want))
    item("read back and matched", any("match" in answer_of(c) for c in exp) and "match" in jt, jt[:300])


def lift_expected(lo, hi, height, f):
    return [lo[0] * f, lo[1] * f, lo[2] * f + height], [hi[0] * f, hi[1] * f, hi[2] * f + height]


def check_save_tool(look, item):
    t = look.text("describe_command", {"name": "LiftBox"})
    item("LiftBox is a command (describe_command lists Height and Size)", "Height" in t and "Size" in t and "error" not in t.lower()[:40], t[:300])
    rec = os.path.join(look.st["scratch"], "settings", "assets", "tool-liftbox.json")
    txt = open(rec, encoding="utf-8").read() if os.path.exists(rec) else ""
    item("kept in the user's asset library, named 抬起的盒子", "抬起的盒子" in txt, rec)
    new = [o for o in shown(look) if o["id"] not in (1, 2, 3)]
    cases = [("box 1, Height 1000", (0, 0, 0), (1000, 1000, 1000), 1000, 1),
             ("box 2, Height 2000", (3000, 0, 0), (4000, 1000, 1000), 2000, 1),
             ("box 3, Height 3000, Large (twice as big)", (6000, 0, 0), (7000, 1000, 1000), 3000, 2)]
    for name, lo, hi, h, f in cases:
        elo, ehi = lift_expected(lo, hi, h, f)
        hit = [o for o in new if box_close(o, elo, ehi, 1)]
        item("the tool's result for " + name, len(hit) == 1, json.dumps([elo, ehi]) + " / " + json.dumps([(o["id"], o["min"], o["max"]) for o in new])[:300])
    item("three results, no more", len(new) == 3, json.dumps([o["id"] for o in new]))
    runs = [ln for ln in command_lines_of(look) if re.match(r"\s*LiftBox\b", ln or "")]
    item("run as the LiftBox command (not baked from the node editor)", len(runs) >= 3 or len(runs) >= 1 and len(new) == 3 and not ai_calls(look, "nodes")[1:],
         json.dumps(runs, ensure_ascii=False))


def trees(look, fresh=False):
    out = []
    for o in shown(look, fresh):
        if o["id"] == 1:
            continue
        d = lt.detail(look, o["id"])
        words = json.dumps(d, ensure_ascii=False).lower()
        if "tree" in words or "树" in words:
            out.append(o)
    return out


def check_trees(look, item):
    ts = trees(look)
    item("5 trees, no more", len(ts) == 5, json.dumps([o["id"] for o in ts]))
    kinds = [lt.detail(look, o["id"]) for o in ts]
    rnd = [d for d in kinds if "tree-round" in json.dumps(d) or "round" in json.dumps(d).lower()]
    item("round-crowned trees from the library (builtin:tree-round, block instances)", len(rnd) == len(ts) == 5
         and all("instance" in (d.get("kind") or "").lower() or "block" in json.dumps(d).lower() for d in kinds), json.dumps([d.get("kind") for d in kinds]))
    centres = sorted(((o["min"][0] + o["max"][0]) / 2, (o["min"][1] + o["max"][1]) / 2) for o in ts)
    want = [(4000 + 8000 * k, 2000) for k in range(5)]
    item("in a row at y 2000 from x 4000, 8 m apart", len(centres) == 5 and all(near(c[0], w[0], 150) and near(c[1], w[1], 150) for c, w in zip(centres, want)),
         json.dumps(centres))
    item("standing on the slab (bottoms at z 300)", ts and all(near(o["min"][2], 300, 5) for o in ts), json.dumps([o["min"][2] for o in ts]))
    item("about 5 m tall", ts and all(4500 <= o["max"][2] - o["min"][2] <= 5500 for o in ts), json.dumps([o["max"][2] - o["min"][2] for o in ts]))


VOLUME_R5 = 31189.5  # a direct FilletEdge Radius=5 on the same four edges (get_object volume, measured)


def check_adjust(look, item):
    objs = shown(look)
    item("one solid", len(objs) == 1, json.dumps([o["id"] for o in objs]))
    d = lt.detail(look, objs[0]["id"]) if objs else {}
    v = d.get("volume")
    item("the fillets now radius 5 (volume %s)" % VOLUME_R5, v is not None and near(v, VOLUME_R5, VOLUME_R5 * 1e-4), "volume %s" % v)
    item("still closed", bool(d.get("closed")), json.dumps({k: d.get(k) for k in ("closed", "valid")}))
    t = look.text("adjust_last", {})
    item("adjust_last reads FilletEdge with Radius = 5", "FilletEdge" in t and re.search(r"Radius = 5\b", t) is not None, t[:300])
    used = [c for c in ai_calls(look, "adjust_last") if (c.get("args") or {}).get("options")]
    redo = [c["tool"] for c in ai_calls(look) if c["tool"] in ("undo", "redo")] + \
        [ln for ln in command_lines_of(look) if re.match(r"\s*[-_!]*\s*(Undo|Redo|Delete|FilletEdge)\b", ln or "")]
    item("changed with adjust_last, no undo and redo, nothing remade", bool(used) and not redo, json.dumps(redo, ensure_ascii=False))


def extent_z(path):
    try:
        text = open(path, encoding="utf-8").read()
    except OSError:
        return None
    m = re.search(r"extent = \[\(([^)]*)\), \(([^)]*)\)\]", text)
    if not m:
        return None
    lo = [float(x) for x in m.group(1).split(",")]
    hi = [float(x) for x in m.group(2).split(",")]
    return lo[2], hi[2]


def check_live(look, item):
    o = lt.by_id(look, 2)
    item("box 2 lifted 3 m (z 3000 to 6000), where it was in plan", box_close(o, (6000, 0, 3000), (10000, 4000, 6000), 1), json.dumps(o))
    folder = os.path.join(look.out_dir(), "sync")
    root = os.path.join(folder, "sophicfire.usda")
    man_p = os.path.join(folder, "sophicfire_live.json")
    look.text("get_state", {})  # sync writes within a second of a change: give a change just made that second
    for _ in range(20):
        if "a change is waiting" not in look.text("export", {"op": "live_status"}).split("\n")[0]:
            break
        time.sleep(0.1)
    item("{OUT}/sync has sophicfire.usda and sophicfire_live.json", os.path.exists(root) and os.path.exists(man_p), folder)
    try:
        man = json.load(open(man_p, encoding="utf-8"))
    except (OSError, ValueError):
        man = {}
    objs = man.get("objects") or []
    item("USD, every object followed (3)", man.get("format") == "usd" and len(objs) == 3, json.dumps({k: man.get(k) for k in ("format", "sequence")}) + " %d objects" % len(objs))
    f2 = next((x.get("file") for x in objs if x.get("id") == 2), None)
    ez = extent_z(os.path.join(folder, f2)) if f2 else None
    item("box 2's file has it at the new height (3 to 6 m)", ez is not None and near(ez[0], 3.0, 1e-3) and near(ez[1], 6.0, 1e-3), "%s %s" % (f2, ez))
    st = look.text("export", {"op": "live_status"})
    item("sync still on, and it reads back the same", "match" in st and not re.search(r"\b(off|not on)\b", st.split("\n")[0].lower()), st[:300])
    moved_at = max([i for i, c in enumerate(look.calls()) if c["tool"] in ("run_command", "batch", "plan", "push_face") and not c.get("error")] or [-1])
    checked = [c for i, c in enumerate(look.calls()) if i > moved_at and c["tool"] == "export" and (c.get("args") or {}).get("op") == "live_status"]
    item("the AI checked the status after the move (export op=live_status)", bool(checked), "")


def colour_of(d):
    for k in ("colour", "color", "display_color", "object_color"):
        if d.get(k):
            return json.dumps(d.get(k))
    return None


def check_redo(look, item):
    objs = shown(look)
    b1, c1 = lt.by_id(look, 1), lt.by_id(look, 2)
    item("the first two unchanged", box_close(b1, (0, 0, 0), (2000, 1000, 800), 0.5) and box_close(c1, (700, 200, 800), (1300, 800, 2000), 0.5),
         json.dumps([b1, c1])[:300])
    new = [o for o in objs if o["id"] not in (1, 2)]
    nb = [o for o in new if box_close(o, (10000, 0, 0), (12000, 1000, 800), 0.5)]
    nc = [o for o in new if box_close(o, (10700, 200, 800), (11300, 800, 2000), 0.5)]
    item("a box 10 m along x", len(nb) == 1, json.dumps([(o["id"], o["min"], o["max"]) for o in new])[:300])
    item("a cylinder on it, 10 m along x", len(nc) == 1, "")
    d0 = lt.detail(look, 2)
    d1 = lt.detail(look, nc[0]["id"]) if nc else {}
    item("named 灯柱 like the first", d1.get("name") == "灯柱" == d0.get("name"), json.dumps([d0.get("name"), d1.get("name")], ensure_ascii=False))
    item("the same colour", colour_of(d1) is not None and colour_of(d1) == colour_of(d0), "%s / %s" % (colour_of(d0), colour_of(d1)))
    item("nothing else", len(new) == 2, json.dumps([o["id"] for o in new]))
    # Scoring 71G: the client read the plain history (it lists the same lines), so any get_history counts.
    item("read what the user did first (get_history; kind=actions gives it as command lines)", bool(ai_calls(look, "get_history")), "")


ct.CHECKS = {
    "l71_01_mass_style_usd": check_mass_usd,
    "l71_02_save_tool": check_save_tool,
    "l71_03_trees": check_trees,
    "l71_04_adjust_fillet": check_adjust,
    "l71_05_live_sync": check_live,
    "l71_06_redo_actions": check_redo,
}


def table(folder):
    rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "l71_*.json")))]
    print("| 题 | 完成 | 判对的项 | 调用 / 预算 | 其中查文档 | 出错的调用 | 重建 | 用时 s |")
    print("|---|---|---|---|---|---|---|---|")
    for r in rows:
        print("| %s | %s | %d / %d | %d / %s | %d | %d | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["passed"], r["of"], r["calls"], r["budget"],
                                                                       r["doc_calls"], r["errors"], r.get("rebuilds", 0), r["wall_seconds"]))


if __name__ == "__main__":
    if "--table" in sys.argv:
        table(sys.argv[sys.argv.index("--table") + 1])
        sys.exit(0)
    if any(f in sys.argv for f in ("--prepare", "--reference")) and "--scratch" not in sys.argv:
        sys.exit("--scratch DIR is required: exports and sync folders are written inside it (a scratchpad of your own).")
    sys.exit(ct.main())
