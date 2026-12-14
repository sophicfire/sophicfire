#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Build eval tasks in a test instance of DNURBS, only through `DNURBS --mcp`, and judge the result (batch 30B).

  reference.py TASK [TASK ...] | --all [--category C]   for each task: a fresh test instance (empty model), the setup,
                                     the task's reference build, then the checker. Proves the expected answer is real.
  reference.py TASK --wrong          the task's "wrong" build instead: the checker must fail it and say what differs.
                                     Card 35L-D image tasks: a reference run builds, then makes the change step; --wrong
                                     runs the wrong build, and the reference build with the change's wrong change.
  reference.py TASK --plain          the task's "reference_plain" build (card 35D: the change made with plain commands
                                     instead of the architecture intents), judged like the reference.
  reference.py TASK --intent         the task's "reference_intent" build (card 36A: the change made with the intents
                                     that move walls, delete objects and lower a facade's wwr), judged like the reference.
  reference.py TASK --code           the task's "reference_code" build (card 37F: the build written as run_code
                                     scripts), judged like the reference; the calls are told next to the reference's.
  reference.py --prepare TASK --socket S   start a test instance on S with the task's setup done and leave it running
                                     (for a run with a fresh AI client; data/mcp/eval/README.md). --stop --socket S ends it.

Every instance has its own socket, a scratch settings folder and a scratch Claude Desktop config (--scratch), never
the user's. --app defaults to build/Sophicfire.app. The socket is --socket (card 59E-2: also for plain runs), default
/tmp/sfeval-<pid>.sock: never under ~/Library/Application Support/Sophicfire/, where the user's Sophicfire keeps its own.
"""
import argparse
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evallib as ev  # noqa: E402


def play(mcp, inst, steps, log):
    """Steps: a string is run_command; {"tool": name, "args": {...}} any MCP tool, with "answer": "Yes" when DNURBS
    asks the user to allow it (a file command at the Full permission): the runner answers through the control channel,
    as the user would click; {"press": text} a button in a window DNURBS opened; {"sleep": seconds}."""
    for step in steps:
        if isinstance(step, str):
            tool, args = "run_command", {"command": step}
        elif "press" in step:
            time.sleep(0.5)
            r = ev.ask(inst.sock, {"cmd": "press", "target": step["press"]})
            log.append("press %s -> %s" % (step["press"], r.get("ok")))
            continue
        elif "sleep" in step:
            time.sleep(step["sleep"])
            continue
        else:
            tool, args = step["tool"], step.get("args", {})
        answering = None
        if isinstance(step, dict) and step.get("answer"):
            answering = threading.Thread(target=answer_question, args=(inst.sock, step["answer"], log))
            answering.start()
        text, err = mcp.call(tool, args)
        if answering:
            answering.join()
        if "is asking the user to allow" in text:
            # Batch 31C: a file command is answered at once ("waiting for the user"); the run follows the answer.
            end = time.time() + 120
            while time.time() < end:
                st = ev.ask(inst.sock, {"cmd": "state"})
                if not st.get("file_command", "").startswith("waiting") and not st.get("playing"):
                    text += "\n    state after the answer: %s %s" % (st.get("file_command"), json.dumps(st.get("last_run")))
                    break
                time.sleep(0.2)
        log.append("%s %s\n    -> %s" % (tool, json.dumps(args), text.strip().replace("\n", "\n       ")[:8000]))


def answer_question(sock, button, log, seconds=20):
    """Wait for DNURBS's modal question (MCP's "allow this?") and press the button."""
    end = time.time() + seconds
    while time.time() < end:
        wins = ev.ask(sock, {"cmd": "windows"}).get("windows", [])
        if any(w.get("modal") for w in wins):
            r = ev.ask(sock, {"cmd": "press", "target": button})
            log.append("answered %s -> %s" % (button, "ok" if r.get("ok") else r.get("error")))
            return
        time.sleep(0.2)
    log.append("no question came to answer")


def default_socket():
    """Card 59E-2: a test instance's socket, short and in /tmp (a Unix socket path is at most 104 bytes; the user's
    Sophicfire support folder is never used)."""
    return "/tmp/sfeval-%d.sock" % os.getpid()


def run_task(task, app, scratch_root, which, verbose, out_dir, measure=False, change_which=None, sock=None):
    scratch = tempfile.mkdtemp(prefix=task["id"][:20] + "-", dir=scratch_root)
    sock = sock or default_socket()
    out = os.path.join(scratch, "out")
    os.makedirs(out, exist_ok=True)
    task = ev.substitute(task, {"OUT": out, "IMAGES": ev.IMAGES})
    inst = ev.Instance(app, sock, scratch, tier=task.get("permission", "Modeling")).start()
    log = []
    change = None  # card 35L-D: an image task's change step (its model before and after, the change's calls)
    try:
        mcp = ev.Mcp(app, sock, scratch)
        try:
            play(mcp, inst, task.get("setup", []), log)
            # Card 35D: a change task is judged against the building as it reads after the setup.
            before = ev.change_reading(sock) if ev.change_needs(task) else None
            log.append("---- %s" % which)
            play(mcp, inst, task.get(which, []), log)
            snap = ev.record_files(task, ev.snapshot(sock, task=task))
            if change_which and task.get("change", {}).get(change_which):
                log.append("---- change: %s" % change_which)
                play(mcp, inst, task["change"][change_which], log)
                change = ev.snapshot(sock)
        finally:
            mcp.close()
        if before is not None:
            snap["before"] = before
    finally:
        inst.stop()
        try:
            os.remove(sock)
        except OSError:
            pass
    passed, items = ev.judge(task, snap)
    print(ev.format_result(task, passed, items))
    if change is not None:  # card 35L-D: the build must pass; the change is judged against it
        cpassed, citems = ev.image_change_judge(task, snap, change)
        print(ev.format_result(dict(task, id=task["id"] + " (change: %s)" % change_which), cpassed, citems))
        print("  change step: %s" % step_calls(task["change"][change_which]))
        passed = (passed and cpassed) if change_which == "reference" else cpassed
    if task.get("setup") and ev.change_needs(task):
        print("  %s: %s" % (which, step_calls(task.get(which, []))))
    if which == "reference_code":  # card 37F: the calls against the reference's
        print("  calls: reference_code %s; reference %s" % (step_calls(task.get(which, [])), step_calls(task.get("reference", []))))
    if verbose or (not passed and which != "wrong"):
        print("  calls:\n    " + "\n    ".join(log))
    if measure or (not passed and which != "wrong"):
        for o in snap["objects"]:
            print("    obj", json.dumps({k: o.get(k) for k in MEASURED if k in o}))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
        with open(os.path.join(out_dir, task["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump({"task": task["id"], "category": task["category"], "passed": passed, "build": which,
                       "items": [{"name": n, "ok": ok, "diff": d} for n, ok, d in items], "snapshot": snap,
                       "calls": log}, f, indent=1)
    shutil.rmtree(scratch, ignore_errors=True)
    return passed


def step_calls(steps):
    """Card 35D: how many MCP tool calls a build makes, in all and per tool (a string is one run_command)."""
    tools = {}
    for s in steps:
        name = "run_command" if isinstance(s, str) else s.get("tool")
        if name:
            tools[name] = tools.get(name, 0) + 1
    return "%d calls (%s)" % (sum(tools.values()), ", ".join("%s %d" % kv for kv in sorted(tools.items())))


MEASURED = ("id", "kind", "layer", "name", "min", "size", "closed", "valid", "volume", "area", "length", "faces", "edges",
            "vertices", "open_edges", "hidden", "locked", "text", "value")


def prepare(task, app, sock, scratch):
    out = os.path.join(scratch, "out")
    os.makedirs(out, exist_ok=True)
    task = ev.substitute(task, {"OUT": out, "IMAGES": ev.IMAGES})
    inst = ev.Instance(app, sock, scratch, tier=task.get("permission", "Modeling"))
    inst.start()
    mcp = ev.Mcp(app, sock, scratch)
    log = []
    play(mcp, inst, task.get("setup", []), log)
    mcp.close()
    with open(os.path.join(scratch, "instance.pid"), "w") as f:
        f.write(str(inst.proc.pid))
    if ev.change_needs(task):  # card 35D: the building after the setup, for check.py to judge the change against
        print("The building after the setup is in %s (check.py reads it for this socket)." % ev.save_change_before(sock, ev.change_reading(sock)))
    print("Ready: %s on %s (pid %d). {OUT} is %s.\nPrompt for the AI client:\n%s"
          % (task["id"], sock, inst.proc.pid, out, task["prompt"]))


def stop(sock):
    """End the test instance listening on this socket (only a DNURBS started with --control-socket SOCK)."""
    ps = subprocess.run(["ps", "-axo", "pid=,command="], capture_output=True, text=True).stdout
    for line in ps.splitlines():
        pid, _, command = line.strip().partition(" ")
        if "--control-socket " + sock in command and ("Sophicfire" in command or "DNURBS" in command):
            os.kill(int(pid), signal.SIGTERM)
            print("stopped %s (pid %s)" % (sock, pid))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("tasks", nargs="*")
    p.add_argument("--all", action="store_true")
    p.add_argument("--category")
    p.add_argument("--skip", action="append", default=[], help="a category to leave out (repeatable)")
    p.add_argument("--wrong", action="store_true")
    p.add_argument("--plain", action="store_true", help="build the task's reference_plain (card 35D) instead")
    p.add_argument("--intent", action="store_true", help="build the task's reference_intent (card 36A) instead")
    p.add_argument("--code", action="store_true", help="build the task's reference_code (card 37F) instead")
    p.add_argument("--prepare", action="store_true")
    p.add_argument("--stop", action="store_true")
    p.add_argument("--socket", help="the test instance's socket (default /tmp/sfeval-<pid>.sock)")
    p.add_argument("--app", default=ev.default_app())
    p.add_argument("--headless", action="store_true", help="test instances with no window (card 60D)")
    p.add_argument("--scratch", default=None, help="where the instances' settings and configs go (a temp folder)")
    p.add_argument("--save", help="write each result like check.py --save (for check.py --all)")
    p.add_argument("-v", "--verbose", action="store_true")
    p.add_argument("-m", "--measure", action="store_true", help="print every object as read")
    a = p.parse_args()
    if a.headless:
        os.environ["DNURBS_EVAL_HEADLESS"] = "1"
    scratch_root = a.scratch or tempfile.mkdtemp(prefix="dnurbs-eval-")
    if a.stop:
        stop(a.socket)
        return 0
    if a.prepare:
        if not a.socket or len(a.tasks) != 1:
            p.error("--prepare TASK --socket S")
        prepare(ev.load_task(a.tasks[0]), a.app, a.socket, scratch_root)
        return 0
    tasks = ev.load_tasks() if a.all else [ev.load_task(t) for t in a.tasks]
    if a.category:
        tasks = [t for t in tasks if t["category"] == a.category]
    tasks = [t for t in tasks if t["category"] not in a.skip]
    which = ("wrong" if a.wrong else "reference_plain" if a.plain else "reference_intent" if a.intent
             else "reference_code" if a.code else "reference")
    results = []
    for t in tasks:
        # Card 35L-D: an image task's change step runs after the build (reference: the reference change; --wrong: the
        # wrong build alone, and the reference build with the wrong change, each to fail).
        if t.get(which):
            results.append((t, run_task(t, a.app, scratch_root, which, a.verbose, a.save, a.measure,
                                        "reference" if which == "reference" else None, sock=a.socket)))
        if which == "wrong" and t.get("change", {}).get("wrong"):
            results.append((t, run_task(t, a.app, scratch_root, "reference", a.verbose, None, a.measure, "wrong", sock=a.socket)))
        sys.stdout.flush()
    good = sum(1 for _, ok in results if ok == (which != "wrong"))
    print("\n%d of %d %s builds judged as expected (%s)." % (good, len(results), which,
                                                             "pass" if which != "wrong" else "fail"))
    bad = [t["id"] for t, ok in results if ok != (which != "wrong")]
    if bad:
        print("Not as expected: " + ", ".join(bad))
    return 0 if not bad else 1


if __name__ == "__main__":
    signal.signal(signal.SIGINT, signal.SIG_DFL)
    sys.exit(main())
