#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Judge a DNURBS model against an eval task's expected result (batch 30B, data/mcp/eval/README.md).

  check.py TASK --socket S [--save RESULTS]   read the test instance's model through the control channel and judge it;
                                             TASK is a task file or a task id. --save writes RESULTS/<id>.json (the
                                             model as read, and the verdict) for --all later.
  check.py --all RESULTS [--tasks DIR] [--markdown] [--compare OLD_RESULTS] [--focus]
                                             judge every saved model again and print a table per category, then
                                             one per batch 34 aspect (fluid, hard, organic, parametric: earlier
                                             and new tasks apart), and one for card 35D's change tasks (a_chg_*,
                                             by aspect); --focus judges only the batch 34 aspects' tasks
  check.py --list                           the tasks: id, category, prompt
  check.py TASK --socket S --change [--save RESULTS]   card 35L-D image tasks: after the build was judged (which keeps
                                             the model as built and prints the change's sentence), judge the change
                                             step against it; --save adds it to RESULTS/<id>.json ("change"), with
                                             --calls / --tools the change step's calls

The scoring AI's tool calls (batch 33): give them when saving, --calls N --tools run_command=5,send_input=3 (and
--first-try yes|no, --stuck TEXT); --ai-only writes only those into an already saved RESULTS/<id>.json. The summary
averages the calls per category; a result without them takes the count from RESULTS/notes/<id>.txt ("calls: ~9").

Card 39F, practice runs only: --practice ends the verdict with one line meant to be passed to the AI ("PRACTICE
FEEDBACK FOR THE AI: ..."): which judged items did not pass and by how much, to tune the guide with. Off by default:
in scoring the AI is told nothing but what the prompt says. It changes no verdict and no exit code; a saved result
gets "practice": true so it is never mistaken for a scoring run.

Only the model decides (not what the AI said). Exit code 0 when every judged task passed.
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evallib as ev  # noqa: E402


def practice_line(task_id, passed, items):
    """Card 39F: the one line given to the AI in a practice run (never in scoring): the items that did not pass and by
    how much. Built from the verdict only; it changes nothing in it."""
    if passed:
        return "PRACTICE FEEDBACK FOR THE AI: %s passed." % task_id
    bad = ["%s (%s)" % (name, diff) if diff else name for name, ok, diff in items if not ok]
    return "PRACTICE FEEDBACK FOR THE AI: %s did not pass: %s." % (task_id, "; ".join(bad))


def judge_change_live(task, sock, save, ai=None, practice=False):
    """Card 35L-D: an image task's change step, judged against the model as built (the saved result's snapshot, else
    what the build's judging left for this socket)."""
    before = None
    path = os.path.join(save, task["id"] + ".json") if save else None
    if path and os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            saved = json.load(f)
        before = saved.get("snapshot")
    elif os.path.exists(ev.image_before_path(sock)):
        with open(ev.image_before_path(sock), encoding="utf-8") as f:
            before = json.load(f)
    if before is None:
        print("No model as built for %s: judge the build first (check.py %s --socket ...)." % (task["id"], task["id"]))
    snap = ev.snapshot(sock)
    passed, items = ev.image_change_judge(task, before, snap)
    print(ev.format_result(dict(task, id=task["id"] + " (change)"), passed, items))
    if practice:
        print(practice_line(task["id"] + " (change)", passed, items))
    if path:
        saved = {}
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                saved = json.load(f)
        saved.setdefault("task", task["id"])
        saved.setdefault("category", task["category"])
        saved["change"] = {"passed": passed, "items": [{"name": n, "ok": ok, "diff": d} for n, ok, d in items], "snapshot": snap}
        if ai:
            saved["change"]["ai"] = ai
        if practice:
            saved["change"]["practice"] = True
        with open(path, "w", encoding="utf-8") as f:
            json.dump(saved, f, indent=1)
    return passed


def judge_live(task, sock, save, ai=None, before=None, practice=False):
    snap = ev.record_files(task, ev.snapshot(sock, task=task))
    if ev.image_needs(task):  # card 35L-D: the model as built, for the change step's judge
        os.makedirs(os.path.dirname(ev.image_before_path(sock)), exist_ok=True)
        with open(ev.image_before_path(sock), "w", encoding="utf-8") as f:
            json.dump(snap, f)
    if ev.change_needs(task):  # card 35D: the building as it read after the setup (reference.py --prepare wrote it)
        b = ev.load_change_before(sock, before)
        if b is not None:
            snap["before"] = b
        else:
            print("No reading from after the setup for %s (run reference.py --prepare on this socket, or give --before)." % sock)
    passed, items = ev.judge(task, snap)
    print(ev.format_result(task, passed, items))
    if practice:
        print(practice_line(task["id"], passed, items))
    if save:
        os.makedirs(save, exist_ok=True)
        out = {"task": task["id"], "category": task["category"], "passed": passed,
               "items": [{"name": n, "ok": ok, "diff": d} for n, ok, d in items], "snapshot": snap}
        if ai:
            out["ai"] = ai
        if practice:
            out["practice"] = True
        path = os.path.join(save, task["id"] + ".json")
        if os.path.exists(path):  # card 35L-D: a change step judged before stays
            with open(path, encoding="utf-8") as f:
                old = json.load(f)
            if "change" in old:
                out["change"] = old["change"]
        with open(path, "w", encoding="utf-8") as f:
            json.dump(out, f, indent=1)
    if task.get("change"):
        print("\nNext (card 35L-D), give the AI the change: %s\nthen: check.py %s --socket ... --change --save RESULTS --calls N"
              % (task["change"]["prompt"], task["id"]))
    return passed


def ai_record(a):
    """What the runner says about the scoring AI's run (batch 33): calls in all, per tool, first try, sticking points."""
    ai = {}
    tools = {}
    for part in (a.tools or "").split(","):
        if part.strip():
            name, _, n = part.partition("=")
            tools[name.strip()] = int(n or 1)
    if tools:
        ai["tools"] = tools
    if a.calls is not None:
        ai["calls"] = a.calls
    elif tools:
        ai["calls"] = sum(tools.values())
    if a.first_try:
        ai["first_try"] = a.first_try.lower() in ("yes", "true", "1")
    if a.stuck:
        ai["stuck"] = a.stuck
    return ai


NOTE_CALLS = re.compile(r"calls?\s*:?\s*~?(\d+)|~?(\d+)\s+(?:tool\s+|mcp\s+)?calls", re.I)


def ai_calls(saved, folder):
    """The scoring AI's tool calls for one result: its `ai` field, else the first count in notes/<id>.txt."""
    ai = saved.get("ai") or {}
    if isinstance(ai.get("calls"), int):
        return ai["calls"], ai.get("tools") or {}
    note = os.path.join(folder, "notes", saved.get("task", "") + ".txt")
    if os.path.exists(note):
        with open(note, encoding="utf-8") as f:
            m = NOTE_CALLS.search(f.read())
        if m:
            return int(m.group(1) or m.group(2)), {}
    return None, {}


def judge_folder(folder, tasks_dir, markdown, compare, focus=False):
    tasks = {t["id"]: t for t in ev.load_tasks(tasks_dir) if not focus or focus_of(t)}  # --focus: the batch 34 aspects only
    rows, missing = [], []
    for tid, task in tasks.items():
        path = os.path.join(folder, tid + ".json")
        if not os.path.exists(path):
            missing.append(tid)
            continue
        with open(path, encoding="utf-8") as f:
            saved = json.load(f)
        extra = dict(saved.get("ai", {}))  # what the runner adds: first_try, calls, tools, stuck (not judged)
        extra["calls"], extra["tools"] = ai_calls(saved, folder)
        passed, items = ev.judge(task, saved["snapshot"])
        if task.get("change") and isinstance(saved.get("change"), dict) and saved["change"].get("snapshot"):
            # Card 35L-D: the change step judged again against the build's snapshot.
            cp, citems = ev.image_change_judge(task, saved["snapshot"], saved["change"]["snapshot"])
            extra["change"] = {"passed": cp, "ai": saved["change"].get("ai", {})}
            print(ev.format_result(dict(task, id=task["id"] + " (change)"), cp, citems))
        rows.append((task, passed, items, extra))
        print(ev.format_result(task, passed, items))
    old, old_calls = {}, {}
    if compare:
        for name in os.listdir(compare):
            if name.endswith(".json"):
                with open(os.path.join(compare, name), encoding="utf-8") as f:
                    s = json.load(f)
                if s.get("task") in tasks:
                    old[s["task"]] = ev.judge(tasks[s["task"]], s["snapshot"])[0]
                    old_calls[s["task"]] = ai_calls(s, compare)[0]
    print()
    print_summary(rows, missing, markdown, old, old_calls)
    return all(p for _, p, _, _ in rows)


def _avg(values):
    values = [v for v in values if v is not None]
    return "%.1f" % (sum(values) / len(values)) if values else "-"


# Batch 34F (docs/commands/ai_freeform.md): the four batch 34 aspects, scored on their own (all their tasks are in the
# architecture category). An id prefix (or a whole id) names the aspect; tasks whose source says batch 34 are the new ones.
FOCUS = [("fluid", ("a_fluid_",)), ("hard", ("a_hard_", "a_facade_04_panels")), ("organic", ("a_org_",)), ("parametric", ("a_param_",))]


def focus_of(task):
    for name, prefixes in FOCUS:
        if any(task["id"].startswith(p) for p in prefixes):
            return name
    return None


def is_new34(task):
    return "batch 34F" in (task.get("source") or "")


def print_focus(rows, markdown, old, old_calls):
    """The four aspects of batch 34 (curved architecture, hard surface, organic, parametric): passed and the scoring AI's
    average calls, for all their tasks, the earlier ones (33E, the baseline's tasks) and the new ones (batch 34), and with
    --compare the old results' on the same tasks."""
    groups = {}
    for task, passed, _, extra in rows:
        f = focus_of(task)
        if not f:
            continue
        g = groups.setdefault(f, {"all": [], "old": [], "new": [], "before": [], "before_calls": []})
        rec = (passed, extra.get("calls"))
        g["all"].append(rec)
        g["new" if is_new34(task) else "old"].append(rec)
        if task["id"] in old:
            g["before"].append(old[task["id"]])
            g["before_calls"].append(old_calls.get(task["id"]))
    if not groups:
        return
    def frac(recs):
        return "%d/%d" % (sum(p for p, _ in recs), len(recs)) if recs else "-"
    head = ["aspect", "passed", "score", "calls", "earlier tasks", "calls", "new tasks", "calls"] + (["before", "calls before"] if old else [])
    lines = []
    for name, _ in FOCUS:
        if name not in groups:
            continue
        g = groups[name]
        n = len(g["all"])
        row = [name, frac(g["all"]), "%d%%" % round(100 * sum(p for p, _ in g["all"]) / n), _avg([c for _, c in g["all"]]),
               frac(g["old"]), _avg([c for _, c in g["old"]]), frac(g["new"]), _avg([c for _, c in g["new"]])]
        if old:
            row += ["%d/%d" % (sum(g["before"]), len(g["before"])) if g["before"] else "-", _avg(g["before_calls"])]
        lines.append(row)
    print("\nBatch 34 aspects (architecture tasks a_fluid / a_hard + a_facade_04 / a_org / a_param; earlier = before 34F (33E, 34B), new = batch 34F):")
    if markdown:
        print("| " + " | ".join(head) + " |")
        print("|" + "---|" * len(head))
        for r in lines:
            print("| " + " | ".join(r) + " |")
    else:
        w = [max(len(h), *(len(r[i]) for r in lines)) for i, h in enumerate(head)]
        print("  ".join(h.ljust(w[i]) for i, h in enumerate(head)))
        for r in lines:
            print("  ".join(x.ljust(w[i]) for i, x in enumerate(r)))


# Card 35D (docs/commands/arch_objects_semantics.md): the "build, then change by one sentence" tasks, by the aspect of
# architecture the change is about. The setup is the harness's, so the scoring AI's calls are the change step's.
def change_aspect(task):
    return task.get("aspect") if task["id"].startswith("a_chg_") else None


def _ref_calls(steps):
    return len(steps) if steps else None


def print_change(rows, markdown, old, old_calls):
    groups = {}
    for task, passed, _, extra in rows:
        asp = change_aspect(task)
        if not asp:
            continue
        g = groups.setdefault(asp, {"recs": [], "ref": [], "plain": [], "intent": [], "before": [], "before_calls": []})
        g["recs"].append((passed, extra.get("calls")))
        g["ref"].append(_ref_calls(task.get("reference")))
        g["plain"].append(_ref_calls(task.get("reference_plain")))
        g["intent"].append(_ref_calls(task.get("reference_intent")))  # card 36A
        if task["id"] in old:
            g["before"].append(old[task["id"]])
            g["before_calls"].append(old_calls.get(task["id"]))
    if not groups:
        return
    head = ["aspect", "passed", "score", "change calls", "reference calls", "plain calls", "36A intent calls"] + (["before", "calls before"] if old else [])
    lines = []
    order = [a for a in ev.CHANGE_ASPECTS if a in groups] + sorted(a for a in groups if a not in ev.CHANGE_ASPECTS)
    every = {"recs": [], "ref": [], "plain": [], "intent": [], "before": [], "before_calls": []}
    for name in order + ["total"]:
        g = every if name == "total" else groups[name]
        if name != "total":
            for k in every:
                every[k] += g[k]
        n = len(g["recs"])
        row = [name, "%d/%d" % (sum(p for p, _ in g["recs"]), n), "%d%%" % round(100 * sum(p for p, _ in g["recs"]) / n),
               _avg([c for _, c in g["recs"]]), _avg(g["ref"]), _avg(g["plain"]), _avg(g["intent"])]
        if old:
            row += ["%d/%d" % (sum(g["before"]), len(g["before"])) if g["before"] else "-", _avg(g["before_calls"])]
        lines.append(row)
    print("\nCard 35D change tasks (a_chg_*: build, then change by one sentence; change calls = the scoring AI's, the setup is "
          "the harness's; reference / plain calls = the tasks' own builds with the architecture intents / plain commands):")
    if markdown:
        print("| " + " | ".join(head) + " |")
        print("|" + "---|" * len(head))
        for r in lines:
            print("| " + " | ".join(("**%s**" % x if r[0] == "total" else x) for x in r) + " |")
    else:
        w = [max(len(h), *(len(r[i]) for r in lines)) for i, h in enumerate(head)]
        print("  ".join(h.ljust(w[i]) for i, h in enumerate(head)))
        for r in lines:
            print("  ".join(x.ljust(w[i]) for i, x in enumerate(r)))


# Card 35L-D (docs/commands/ai_modeling_logic.md): image tasks (category image), the build and the change step apart: a
# well-chosen method makes the change cheap, so the change step's calls are what to watch.
def image_row(task, passed, extra, change):
    """One task's row: build passed, build calls, change passed, change calls, the reference build's and change's calls."""
    if task.get("category") != "image":
        return None
    ch = task.get("change") or {}
    cp = "-" if not ch else ("yes" if change and change.get("passed") else "no" if change else "?")
    ccalls = (change or {}).get("ai", {}).get("calls") if change else None
    return [task["id"], "yes" if passed else "no", "%s" % (extra.get("calls") if extra.get("calls") is not None else "-"), cp,
            "%s" % (ccalls if ccalls is not None else "-"), "%s" % (_ref_calls(task.get("reference")) or "-"),
            "%s" % (_ref_calls(ch.get("reference")) or "-")]


def print_image(rows, markdown):
    lines = [r for r in (image_row(t, p, e, e.get("change")) for t, p, _, e in rows) if r]
    if not lines:
        return
    head = ["task", "built", "calls", "changed", "change calls", "reference calls", "reference change calls"]
    built = sum(1 for r in lines if r[1] == "yes")
    with_change = [r for r in lines if r[3] != "-"]
    changed = sum(1 for r in with_change if r[3] == "yes")

    def avg(col, rs):
        vals = [float(r[col]) for r in rs if r[col] not in ("-", "")]
        return "%.1f" % (sum(vals) / len(vals)) if vals else "-"
    lines.append(["total", "%d/%d" % (built, len(lines)), avg(2, lines), "%d/%d" % (changed, len(with_change)) if with_change else "-",
                  avg(4, with_change), avg(5, lines), avg(6, with_change)])
    print("\n35L-D image tasks (build from a reference image after a layered plan, then change by one sentence; calls = "
          "the scoring AI's, change calls = its change step's; reference = the tasks' own builds):")
    if markdown:
        print("| " + " | ".join(head) + " |")
        print("|" + "---|" * len(head))
        for r in lines:
            print("| " + " | ".join(("**%s**" % x if r[0] == "total" else x) for x in r) + " |")
    else:
        w = [max(len(h), *(len(r[i]) for r in lines)) for i, h in enumerate(head)]
        print("  ".join(h.ljust(w[i]) for i, h in enumerate(head)))
        for r in lines:
            print("  ".join(x.ljust(w[i]) for i, x in enumerate(r)))


def print_summary(rows, missing, markdown, old, old_calls=None):
    """Passed per category, with the scoring AI's average tool calls (batch 33: how many steps the tools save) and,
    with --compare, the old results' score and calls on the same tasks."""
    old_calls = old_calls or {}
    cats = {}
    for task, passed, _, extra in rows:
        c = cats.setdefault(task["category"], {"n": 0, "p": 0, "on": 0, "op": 0, "calls": [], "old_calls": []})
        c["n"] += 1
        c["p"] += passed
        c["calls"].append(extra.get("calls"))
        if task["id"] in old:
            c["on"] += 1
            c["op"] += old[task["id"]]
            c["old_calls"].append(old_calls.get(task["id"]))
    total = {"n": 0, "p": 0, "on": 0, "op": 0, "calls": [], "old_calls": []}
    for c in cats.values():
        for k in total:
            total[k] += c[k]
    order = [c for c in ev.CATEGORIES if c in cats] + sorted(c for c in cats if c not in ev.CATEGORIES)
    has_calls = any(v is not None for v in total["calls"])
    has_old_calls = any(v is not None for v in total["old_calls"])
    head = ["category", "passed", "tasks", "score"] + (["calls"] if has_calls else []) + (["before"] if old else []) \
        + (["calls before"] if has_old_calls else [])
    lines = []
    for name in order + ["total"]:
        c = total if name == "total" else cats[name]
        row = [name, str(c["p"]), str(c["n"]), "%d%%" % round(100 * c["p"] / c["n"]) if c["n"] else "-"]
        if has_calls:
            row.append(_avg(c["calls"]))
        if old:
            row.append("%d/%d" % (c["op"], c["on"]) if c["on"] else "-")
        if has_old_calls:
            row.append(_avg(c["old_calls"]))
        lines.append(row)
    if markdown:
        print("| " + " | ".join(head) + " |")
        print("|" + "---|" * len(head))
        for r in lines:
            print("| " + " | ".join(("**%s**" % x if r[0] == "total" else x) for x in r) + " |")
    else:
        w = [max(len(h), *(len(r[i]) for r in lines)) for i, h in enumerate(head)]
        print("  ".join(h.ljust(w[i]) for i, h in enumerate(head)))
        for r in lines:
            print("  ".join(x.ljust(w[i]) for i, x in enumerate(r)))
    if has_calls:
        counted = sum(1 for v in total["calls"] if v is not None)
        print("\ncalls: the scoring AI's average MCP tool calls per task (%d of %d tasks counted)." % (counted, total["n"]))
        tools = {}
        for _, _, _, extra in rows:
            for name, n in (extra.get("tools") or {}).items():
                tools[name] = tools.get(name, 0) + n
        if tools:
            print("Tool calls in all: " + ", ".join("%s %d" % kv for kv in sorted(tools.items(), key=lambda kv: -kv[1])))
    print_focus(rows, markdown, old, old_calls)  # batch 34F
    print_change(rows, markdown, old, old_calls)  # card 35D
    print_image(rows, markdown)  # card 35L-D
    if missing:
        print("\nNo result for %d task(s): %s" % (len(missing), ", ".join(missing)))
    failed = [t["id"] for t, p, _, _ in rows if not p]
    if failed:
        print("Failed: " + ", ".join(failed))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("task", nargs="?")
    p.add_argument("--socket", default=os.environ.get("DNURBS_CONTROL_SOCKET"))
    p.add_argument("--save")
    p.add_argument("--all", metavar="RESULTS")
    p.add_argument("--tasks", default=ev.TASKS)
    p.add_argument("--markdown", action="store_true")
    p.add_argument("--compare", metavar="OLD_RESULTS")
    p.add_argument("--focus", action="store_true", help="--all: only the batch 34 aspects (a_fluid, a_hard, a_org, a_param tasks)")
    p.add_argument("--list", action="store_true")
    p.add_argument("--out", default="", help="the folder {OUT} stands for in a task (files tasks)")
    p.add_argument("--calls", type=int, help="the scoring AI's MCP tool calls on this task, in all (batch 33)")
    p.add_argument("--tools", help="its calls per tool: run_command=5,send_input=3,intent=1")
    p.add_argument("--first-try", help="yes / no: passed on the first try")
    p.add_argument("--stuck", help="where it got stuck (guide gap, program problem, missing feature)")
    p.add_argument("--before", help="card 35D: the building read after the setup (default: what reference.py --prepare left for this socket)")
    p.add_argument("--ai-only", action="store_true", help="only write --calls/--tools/... into RESULTS/<id>.json (--save)")
    p.add_argument("--change", action="store_true", help="card 35L-D: judge an image task's change step (with --ai-only: its calls)")
    p.add_argument("--practice", action="store_true",
                   help="card 39F, practice runs only (default off): one line for the AI naming the items that did not pass and by how much")
    a = p.parse_args()
    if a.list:
        for t in ev.load_tasks(a.tasks):
            print("%-28s %-16s %s" % (t["id"], t["category"], t["prompt"][:90]))
        return 0
    if a.all:
        return 0 if judge_folder(a.all, a.tasks, a.markdown, a.compare, a.focus) else 1
    if not a.task:
        p.error("give a TASK, --all RESULTS or --list")
    if a.ai_only:
        if not a.save:
            p.error("--ai-only needs --save RESULTS (the folder with the saved result)")
        path = os.path.join(a.save, ev.load_task(a.task)["id"] + ".json")
        with open(path, encoding="utf-8") as f:
            saved = json.load(f)
        where = saved.setdefault("change", {}) if a.change else saved
        where["ai"] = dict(where.get("ai", {}), **ai_record(a))
        with open(path, "w", encoding="utf-8") as f:
            json.dump(saved, f, indent=1)
        print("%s: ai %s" % (path, json.dumps(where["ai"])))
        return 0
    if not a.socket:
        p.error("give --socket (the test instance's control socket) or set DNURBS_CONTROL_SOCKET")
    task = ev.substitute(ev.load_task(a.task), {"OUT": a.out, "IMAGES": ev.IMAGES})
    if a.change:
        return 0 if judge_change_live(task, a.socket, a.save, ai_record(a), a.practice) else 1
    return 0 if judge_live(task, a.socket, a.save, ai_record(a), a.before, a.practice) else 1


if __name__ == "__main__":
    sys.exit(main())
