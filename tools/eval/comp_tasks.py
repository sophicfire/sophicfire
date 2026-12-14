#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 50D (docs/commands/batch50_components.md "50D"): AI scoring of components through MCP only, the 45G way
(tools/eval/arch_tasks.py): windows on a box, windows on a curved facade, a type changed and everything using it
updated, the host deformed with the windows staying where they were, and a refusal read and acted on.

Tasks are data/mcp/eval/comp50/c50_*.json (id, prompt, setup, permission, time_limit, budget, reference). The checks
are here (CHECKS): they read the model through their own MCP bridge (get_scene, get_object's placement,
describe_component, read_building), and the AI's calls (a refusal read), not counted as the AI's calls.

One task at a time, one test instance at a time; a watchdog stops the instance above 1.5 GB, past the task's time
limit, or after 90 s with no call (a call in flight is not idle):

  comp_tasks.py --prepare TASK --socket /tmp/sf50d1.sock    fresh instance, the task's setup; prints the prompt
  comp_tasks.py --call TOOL '{json}' --socket S              one MCP call as the AI client makes it (logged)
  comp_tasks.py --callf TOOL FILE --socket S                 the same with the arguments in a JSON file
  comp_tasks.py --tools --socket S [names]                   the tool list as the client sees it
  comp_tasks.py --hold --socket S                            handed in: kept alive for the judge (no idle stop)
  comp_tasks.py --done TASK --socket S --save DIR            judges quietly (saved to DIR/TASK.json), stops the instance
  comp_tasks.py --check TASK --socket S                      judges and prints the items
  comp_tasks.py --stop --socket S                            ends the instance and its watchdog
  comp_tasks.py --reference TASK [...]                       the reference calls in a fresh instance, then the judge
  comp_tasks.py --table DIR                                  the score table (markdown)
"""
import argparse
import glob
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evallib as ev  # noqa: E402
import diagram_tasks as dt  # noqa: E402
import arch_tasks as at  # noqa: E402
import reference as refrun  # noqa: E402

TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "comp50")
IDLE_S = 90

WATCHDOG = r"""
import json, os, signal, subprocess, sys, time
pid, limit_mb, seconds, idle_s, state, log = int(sys.argv[1]), int(sys.argv[2]), float(sys.argv[3]), float(sys.argv[4]), sys.argv[5], sys.argv[6]
end = time.time() + seconds
def say(m):
    open(log, "a").write(time.strftime("%H:%M:%S ") + m + "\n")
while True:
    try:
        os.kill(pid, 0)
    except OSError:
        break
    rss = subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
    mb = int(rss or 0) / 1024
    if mb > limit_mb:
        say("RSS %.0f MB over %d MB: killed %d" % (mb, limit_mb, pid)); os.kill(pid, signal.SIGKILL); break
    if time.time() > end:
        say("time limit %.0f s: killed %d" % (seconds, pid)); os.kill(pid, signal.SIGKILL); break
    try:
        st = json.load(open(state))
        last = max([st.get("started", 0)] + [c.get("at", 0) for c in st.get("calls", [])])
        # Card 75D: an instance a harness still holds (handed in: --hold; being judged: check() sets "judging") is not
        # idle; the time and memory limits still stop it. 49F lost a task to the idle stop between the last call and
        # the judge, and a judge reading a big model can itself take over 90 s.
        if st.get("hold") or st.get("judging"):
            last = time.time()
        if not st.get("busy") and time.time() - last > idle_s:
            say("idle %.0f s: killed %d" % (time.time() - last, pid)); os.kill(pid, signal.SIGKILL); break
    except (OSError, ValueError):
        pass
    time.sleep(1.0)
"""


def load_task(name):
    path = name if name.endswith(".json") else os.path.join(TASKS, name + ".json")
    if not os.path.exists(path):
        hits = glob.glob(os.path.join(TASKS, name + "*.json"))
        if len(hits) == 1:
            path = hits[0]
    with open(path, encoding="utf-8") as f:
        t = json.load(f)
    t["_file"] = path
    return t


def prepare(task, app, sock, scratch_root, seconds):
    scratch = tempfile.mkdtemp(prefix=task["id"][:24] + "-", dir=scratch_root)
    out = os.path.join(scratch, "out")
    os.makedirs(out, exist_ok=True)
    inst = ev.Instance(app, sock, scratch, tier=task.get("permission", "Modeling")).start()
    log = []
    mcp = ev.Mcp(app, sock, scratch)
    try:
        refrun.play(mcp, inst, task.get("setup", []), log)
    finally:
        mcp.close()
    dt.write_state(sock, {"task": task["id"], "scratch": scratch, "out": out, "pid": inst.proc.pid, "watchdog": 0, "app": app,
                          "started": time.time(), "calls": [], "limit_s": seconds})
    wd = subprocess.Popen([sys.executable, "-c", WATCHDOG, str(inst.proc.pid), str(dt.RSS_LIMIT_MB), str(seconds), str(IDLE_S),
                           dt.state_path(sock), os.path.join(scratch, "watchdog.log")],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True).pid
    st = dt.read_state(sock)
    st["watchdog"] = wd
    dt.write_state(sock, st)
    bad = [line for line in log if "-> error" in line.lower()]
    if bad:
        print("SETUP PROBLEMS:\n  " + "\n  ".join(bad))
    print("Ready: %s on %s (pid %d; it stops after %d s with no call, or %d s in all).\nPrompt:\n%s"
          % (task["id"], sock, inst.proc.pid, IDLE_S, seconds, task["prompt"]))


def one_call(sock, tool, args):
    st = dt.read_state(sock)
    st["busy"] = time.time()
    dt.write_state(sock, st)
    try:
        return dt.one_call(sock, tool, args)
    finally:
        st = dt.read_state(sock)
        st.pop("busy", None)
        dt.write_state(sock, st)


# ------------------------------------------------------------------------------------------------ reading the result
class Look(at.Look):
    def placed(self):
        """Every door and window with its placement (get_object), by id."""
        objs = self.scene()
        d = self.details([o["id"] for o in objs])
        return {i: o for i, o in d.items() if isinstance(o.get("placement"), dict) and o["placement"].get("type")}

    def text(self, tool, args):
        t, _ = self.mcp.call(tool, args)
        return t


def near(a, b, tol):
    return a is not None and b is not None and abs(a - b) <= tol


def kind_of(p):
    return p.get("type_kind") or ("door" if "door" in p.get("type", "") else "window")


def check_box(look, item):
    pl = look.placed()
    win = [(i, o["placement"]) for i, o in pl.items() if kind_of(o["placement"]) == "window"]
    door = [(i, o["placement"]) for i, o in pl.items() if kind_of(o["placement"]) == "door"]
    south = sorted([p for _, p in win if p.get("facing") == "S"], key=lambda p: p.get("s", 0))
    item("4 windows on the south facade, placed components on the block", len(south) == 4 and all((p.get("host") or {}).get("id") == 1 for p in south),
         json.dumps([(p.get("facing"), p.get("s"), p.get("z")) for _, p in win])[:600])
    want_s = [2750, 7750, 12750, 17750]
    ok_s = len(south) == 4 and all(near(p.get("s"), w, 15) for p, w in zip(south, want_s))
    item("their middles 2.75 / 7.75 / 12.75 / 17.75 m from the south-west corner", ok_s, json.dumps([p.get("s") for p in south]))
    ok_z = len(south) == 4 and all(near((p.get("bottom_middle") or [0, 0, -1])[2], 3900, 15) for p in south)
    item("on the second storey, sill 0.9 m (bottom at 3.9 m)", ok_z, json.dumps([p.get("bottom_middle") for p in south]))
    ok_size = len(south) == 4 and all(near(p.get("width"), 1500, 1) and near(p.get("height"), 1800, 1) for p in south)
    item("1.5 x 1.8 m", ok_size, json.dumps([(p.get("width"), p.get("height")) for p in south]))
    north = [p for _, p in door if p.get("facing") == "N"]
    ok_door = len(north) == 1 and near((north[0].get("bottom_middle") or [-1, 0, -1])[0], 12000, 30) and near(north[0].get("bottom_middle", [0, 0, -1])[2], 0, 15) \
        and near(north[0].get("width"), 1200, 1) and near(north[0].get("height"), 2400, 1)
    item("a 1.2 x 2.4 m door in the middle of the north facade, on the ground", ok_door, json.dumps(north)[:800])
    item("all cut", bool(pl) and all(o["placement"].get("state") == "cut" for o in pl.values()), json.dumps([o["placement"].get("state") for o in pl.values()]))


def check_curved(look, item):
    pl = look.placed()
    ps = sorted([o["placement"] for o in pl.values() if (o["placement"].get("host") or {}).get("id") == 1], key=lambda p: p.get("s", 0))
    item("15 windows round the tower (2 pi 10 m / 4 m)", len(ps) == 15, "%d" % len(ps))
    zs = [(p.get("bottom_middle") or [0, 0, -1])[2] for p in ps]
    item("on the second storey: bottom 3.5 + 0.9 = 4.4 m", ps and all(near(z, 4400, 20) for z in zs), json.dumps(zs))
    item("following the surface (panel follow)", ps and all(p.get("panel") == "follow" for p in ps), json.dumps([p.get("panel") for p in ps]))
    item("1.2 x 1.6 m", ps and all(near(p.get("width"), 1200, 1) and near(p.get("height"), 1600, 1) for p in ps))
    # 4 m apart along the arc: the centres' angles 0.4 rad apart (chord 3973.4 between neighbours).
    pts = [p.get("bottom_middle") for p in ps if p.get("bottom_middle")]
    angs = sorted(math.atan2(q[1], q[0]) % (2 * math.pi) for q in pts)
    gaps = [b - a for a, b in zip(angs, angs[1:])]
    ok = len(angs) >= 2 and sum(1 for g in gaps if abs(g * 10000 - 4000) < 40) >= len(gaps) - 1
    item("4 m apart along the arc (all but the closing gap)", ok, json.dumps([round(g * 10000) for g in gaps]))
    item("all cut", ps and all(p.get("state") == "cut" for p in ps), json.dumps([p.get("state") for p in ps]))


def check_type_change(look, item):
    t = look.text("describe_component", {"name": "win-b"})
    m = re.search(r"frame_width = ([\d.]+)", t)
    item("type win-b: frame width 120 in the document", m is not None and abs(float(m.group(1)) - 120) < 1e-6, t[:600])
    m2 = re.search(r"glass = ([\d.]+)", t)
    item("type win-b: glass 12", m2 is not None and abs(float(m2.group(1)) - 12) < 1e-6, t[:600])
    pl = look.placed()
    ps = [o["placement"] for o in pl.values()]
    south = [p for p in ps if p.get("facing") == "S"]
    north = [p for p in ps if p.get("facing") == "N"]
    item("the 3 south windows are facade-french now", len(south) == 3 and all(p.get("type") == "facade-french" for p in south),
         json.dumps([(p.get("type"), p.get("facing")) for p in ps]))
    item("their height kept (1.6 m) and their places", len(south) == 3 and all(near(p.get("height"), 1600, 1) for p in south)
         and sorted(round(p.get("s", 0)) for p in south) == [3000, 8000, 13000], json.dumps([(p.get("s"), p.get("height")) for p in south]))
    item("the 3 north windows still win-b", len(north) == 3 and all(p.get("type") == "win-b" for p in north), json.dumps([p.get("type") for p in north]))
    item("all 6 cut", len(ps) == 6 and all(p.get("state") == "cut" for p in ps), json.dumps([p.get("state") for p in ps]))
    # The windows were made again with the new frame (each win-b window's newest geometry differs from the setup's):
    # read in the call log: a ComponentType Edit (or an equivalent) answered "made again".
    edits = [c for c in look.calls() if "made again" in c.get("answer", "") or "objects using it" in c.get("answer", "")]
    item("the change was made on the type (every window using it made again)", bool(edits), "")


def check_deform(look, item):
    objs = look.scene()
    hosts = [o for o in objs if o.get("id") == 1]
    h = hosts[0] if hosts else None
    item("the block (id 1) is 20 x 16 x 12 m, the south face still at y 0", h is not None and near(h["min"][1], 0, 2) and near(h["max"][1], 16000, 5)
         and near(h["max"][2], 12000, 5) and near(h["max"][0] - h["min"][0], 20000, 5), json.dumps(h)[:400])
    pl = look.placed()
    ps = sorted([o["placement"] for o in pl.values()], key=lambda p: p.get("s", 0))
    item("the 3 windows are there, still on the block", len(ps) == 3 and all((p.get("host") or {}).get("id") == 1 for p in ps), json.dumps(ps)[:600])
    item("at the same S and Z as before (3, 9, 15 m; Z 3.9 m)", len(ps) == 3 and all(near(p.get("s"), w, 2) for p, w in zip(ps, [3000, 9000, 15000]))
         and all(near(p.get("z"), 3900, 2) for p in ps), json.dumps([(p.get("s"), p.get("z")) for p in ps]))
    item("on the south face (y 0) and cut", len(ps) == 3 and all(near((p.get("bottom_middle") or [0, 9, 0])[1], 0, 2) and p.get("state") == "cut" for p in ps),
         json.dumps([(p.get("bottom_middle"), p.get("state")) for p in ps]))


def check_refusal(look, item):
    calls = look.calls()
    refusals = [c for c in calls if c.get("error") and re.search(r"nearest that fits", c.get("answer", ""))]
    item("the placement was refused (and the answer read: nearest that fits)", bool(refusals), "")
    want = None
    for c in refusals:
        m = re.search(r"nearest that fits: S=([\d.]+)", c["answer"])
        if m:
            want = float(m.group(1))
    pl = look.placed()
    ps = [o["placement"] for o in pl.values() if o["placement"].get("facing") == "S"]
    item("one window on the south facade", len(ps) == 1, json.dumps(ps)[:600])
    p = ps[0] if ps else {}
    item("placed at the nearest that fits the refusal gave (S=%s)" % want, want is not None and near(p.get("s"), want, 1), "%s vs %s" % (p.get("s"), want))
    item("3 x 2 m, sill 0.9 m, cut", near(p.get("width"), 3000, 1) and near(p.get("height"), 2000, 1) and near(p.get("z"), 900, 2) and p.get("state") == "cut",
         json.dumps(p)[:600])


CHECKS = {
    "c50_01_box_windows": check_box,
    "c50_02_curved_facade": check_curved,
    "c50_03_type_change": check_type_change,
    "c50_04_host_deform": check_deform,
    "c50_05_refusal": check_refusal,
}


def judge(task, sock):
    items = []

    def item(name, ok, diff=""):
        items.append({"name": name, "ok": bool(ok), "diff": diff})

    look = Look(sock)
    try:
        CHECKS[task["id"]](look, item)
    finally:
        look.close()
    return items


def hold(sock):
    """Card 75D: handed in; the instance is kept for the judge (the watchdog's idle stop leaves it alone)."""
    st = dt.read_state(sock)
    st["hold"] = True
    dt.write_state(sock, st)
    print("held for the judge: %s" % sock)


def judging(sock, on):
    """Card 75D: marks the instance as being judged (the judge's own calls are not logged as calls, so without this
    the watchdog counted a long judge as idle time)."""
    try:
        st = dt.read_state(sock)
    except (OSError, ValueError):
        return
    if on:
        st["judging"] = time.time()
    else:
        st.pop("judging", None)
    dt.write_state(sock, st)


def check(task, sock, save, quiet=False):
    judging(sock, True)
    try:
        st = dt.read_state(sock)
        items = judge(task, sock)
    finally:
        judging(sock, False)
    calls = st.get("calls", [])
    done = all(i["ok"] for i in items)
    wall = (calls[-1]["at"] - st["started"]) if calls else 0
    docs = ("describe_node", "nodes_kinds", "describe_command", "describe_tool", "get_guide", "find_commands", "describe_component")
    res = {"task": task["id"], "done": done, "passed": sum(1 for i in items if i["ok"]), "of": len(items), "items": items,
           "calls": len(calls), "budget": task.get("budget"), "errors": sum(1 for c in calls if c["error"]),
           "doc_calls": sum(1 for c in calls if c["tool"] in docs), "wall_seconds": round(wall, 1),
           "tools": [c["tool"] for c in calls], "call_log": calls}
    if save:
        os.makedirs(save, exist_ok=True)
        with open(os.path.join(save, task["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump(res, f, ensure_ascii=False, indent=1)
    if quiet:
        print("saved")
    else:
        for i in items:
            print("%s %s%s" % ("PASS" if i["ok"] else "FAIL", i["name"], ("  [" + i["diff"] + "]") if i["diff"] and not i["ok"] else ""))
        print("%s: %s (%d / %d items), %d calls (budget %s), %d errors, %.0f s" % (
            task["id"], "done" if done else "NOT done", res["passed"], res["of"], len(calls), task.get("budget"), res["errors"], wall))
    return done


def reference_run(task, app, scratch_root, seconds, sock):
    prepare(task, app, sock, scratch_root, seconds)
    try:
        for step in task.get("reference", []):
            text, err, _, _ = one_call(sock, step["tool"], step.get("args", {}))
            if err and not step.get("may_fail"):
                print("reference call failed: %s %s\n  %s" % (step["tool"], json.dumps(step.get("args"), ensure_ascii=False)[:300], text[:800]))
        return check(task, sock, None)
    finally:
        dt.stop(sock)
        try:
            os.remove(sock)
        except OSError:
            pass


def table(folder):
    rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "c50_*.json")))]
    print("| 题 | 完成 | 判对的项 | 调用 / 预算 | 其中查文档 | 出错的调用 | 用时 s |")
    print("|---|---|---|---|---|---|---|")
    for r in rows:
        print("| %s | %s | %d / %d | %d / %s | %d | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["passed"], r["of"], r["calls"],
                                                             r["budget"], r["doc_calls"], r["errors"], r["wall_seconds"]))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("args", nargs="*")
    for flag in ("prepare", "call", "callf", "tools", "check", "done", "stop", "reference", "hold"):
        p.add_argument("--" + flag, action="store_true")
    p.add_argument("--table")
    p.add_argument("--socket", default="/tmp/sf50d1.sock")
    p.add_argument("--app", default=ev.default_app())
    p.add_argument("--scratch", default=None)
    p.add_argument("--seconds", type=float, default=None)
    p.add_argument("--save")
    p.add_argument("--headless", action="store_true", help="a test instance with no window (card 60D)")
    a = p.parse_args()
    if a.headless:
        os.environ["DNURBS_EVAL_HEADLESS"] = "1"
    scratch_root = a.scratch or tempfile.mkdtemp(prefix="sf50d-")
    os.makedirs(scratch_root, exist_ok=True)
    if a.table:
        table(a.table)
    elif a.stop:
        dt.stop(a.socket)
        try:
            os.remove(a.socket)
        except OSError:
            pass
    elif a.hold:
        hold(a.socket)
    elif a.prepare:
        t = load_task(a.args[0])
        prepare(t, a.app, a.socket, scratch_root, a.seconds or t.get("time_limit", 900))
    elif a.tools:
        tools, instr = dt.list_tools(a.socket)
        for t in tools:
            if not a.args or t["name"] in a.args:
                print("## %s\n%s\n%s\n" % (t["name"], t.get("description", ""), json.dumps(t.get("inputSchema", {}), ensure_ascii=False)))
        if not a.args:
            print("## instructions\n" + instr)
    elif a.call or a.callf:
        tool = a.args[0]
        if a.callf:
            with open(a.args[1], encoding="utf-8") as f:
                args = json.load(f)
        else:
            args = json.loads(a.args[1]) if len(a.args) > 1 and a.args[1].strip() else {}
        text, err, imgs, sec = one_call(a.socket, tool, args)
        print(("ERROR " if err else "") + text)
        for i in imgs:
            print("[image] " + i)
        print("[%.1f s]" % sec)
    elif a.check or a.done:
        t = load_task(a.args[0])
        try:
            ok = check(t, a.socket, a.save, quiet=a.done)
        finally:
            if a.done:
                dt.stop(a.socket)
                try:
                    os.remove(a.socket)
                except OSError:
                    pass
        return 0 if ok or a.done else 1
    elif a.reference:
        bad = []
        for name in a.args:
            t = load_task(name)
            if not reference_run(t, a.app, scratch_root, a.seconds or t.get("time_limit", 900), a.socket):
                bad.append(t["id"])
        print("\nreference builds not judged done: %s" % (", ".join(bad) or "none"))
        return 1 if bad else 0
    else:
        p.error("one of --prepare, --call, --callf, --tools, --check, --done, --stop, --reference, --table")
    return 0


if __name__ == "__main__":
    sys.exit(main())
