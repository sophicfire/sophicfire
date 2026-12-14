#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 42C (docs/commands/batch42_plan.md): AI scoring of the diagram and analysis features through MCP only.

Tasks are data/mcp/eval/diagram/dg_*.json (the library's task format: id, category, source, prompt, setup,
permission, forbidden_tools, expect, reference, plus `budget`: the calls a good run needs). They live in their own
folder because their checks read diagrams, files and the MCP answers, not only the model (check.py's judge).

A run, one task at a time, one test instance at a time:

  diagram_tasks.py --prepare TASK --socket /tmp/sf42c.sock   fresh instance (scratch settings and a scratch Claude
                                     Desktop config), the task's setup, a watchdog (RSS and wall-time limit); prints the
                                     prompt with {OUT} filled in
  diagram_tasks.py --call TOOL '{json}' --socket S   one MCP tool call as the AI client makes it (a fresh `--mcp` bridge
                                     each time, like a client reconnecting); the answer's text is printed, its images
                                     saved next to {OUT}; every call is logged with its time for the judge
  diagram_tasks.py --tools --socket S          the tool list as the client sees it (names and descriptions)
  diagram_tasks.py --check TASK --socket S [--save DIR] [--taste 0-3] [--note "..."]
                                     judges the run: the model, the written files, the diagram checks (asked again
                                     through MCP), the calls the AI made (count, time, arguments)
  diagram_tasks.py --stop --socket S           ends that instance (by its pid) and its watchdog
  diagram_tasks.py --reference TASK [...]      the task's reference build in a fresh instance, then the judge
  diagram_tasks.py --wrong TASK [...]          the task's wrong build: the judge must fail it
  diagram_tasks.py --table DIR                 the score table (markdown) of saved results

The judge (`expect`):
  files      [{"path", "kind": pdf|svg|png, "min_pages", "min_bytes", "contains"}]
  draw       {"args": {diagram tool arguments, op draw}, "tiles": [lo, hi], "checks_pass": true,
              "titles": ["..."] (each must appear), "view": "plan"}: the diagram is drawn again by the judge
  storyboard {"frames": [lo, hi], "built": [lo, hi]}: read with the storyboard tool
  roles      [{"role": "program:res", "count": [lo, hi]}]: objects' Diagram.Role (get_object)
  calls      [{"tool": "diagram", "args": {key: value | [lo, hi] | "~text"}, "ok": true, "answer": "~regex"}]:
              at least one call of the AI matches (arguments; its answer had no error; its answer matches)
  objects    the library judge's object requirements (evallib.object_fails) on the model
  units      the model's units at the end
Scores per task: done (all items pass), rules (the diagram checks pass), taste (0-3, by eye, --taste), calls
(against `budget`: 2 at or under, 1 up to twice, 0 beyond).
"""
import argparse
import base64
import glob
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evallib as ev  # noqa: E402
import reference as refrun  # noqa: E402

TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "diagram")
RSS_LIMIT_MB = 1536


def load_tasks():
    return [load_task(p) for p in sorted(glob.glob(os.path.join(TASKS, "dg_*.json")))]


def load_task(name):
    path = name if name.endswith(".json") else os.path.join(TASKS, name + ".json")
    with open(path, encoding="utf-8") as f:
        t = json.load(f)
    t["_file"] = path
    return t


def state_path(sock):
    return os.path.join(tempfile.gettempdir(), "sf-diagram-%s.json" % os.path.basename(sock).replace(".", "_"))


def read_state(sock):
    with open(state_path(sock), encoding="utf-8") as f:
        return json.load(f)


def write_state(sock, st):
    with open(state_path(sock), "w", encoding="utf-8") as f:
        json.dump(st, f, indent=1)


# ------------------------------------------------------------------------------------------------ watchdog
WATCHDOG = r"""
import os, signal, subprocess, sys, time
pid, limit_mb, seconds, log = int(sys.argv[1]), int(sys.argv[2]), float(sys.argv[3]), sys.argv[4]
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
    time.sleep(1.0)
"""


def start_watchdog(pid, seconds, log):
    return subprocess.Popen([sys.executable, "-c", WATCHDOG, str(pid), str(RSS_LIMIT_MB), str(seconds), log],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True).pid


# ------------------------------------------------------------------------------------------------ prepare / stop
def prepare(task, app, sock, scratch_root, seconds):
    scratch = tempfile.mkdtemp(prefix=task["id"][:24] + "-", dir=scratch_root)
    out = os.path.join(scratch, "out")
    os.makedirs(out, exist_ok=True)
    task = ev.substitute(task, {"OUT": out})
    inst = ev.Instance(app, sock, scratch, tier=task.get("permission", "Modeling")).start()
    wd = start_watchdog(inst.proc.pid, seconds, os.path.join(scratch, "watchdog.log"))
    log = []
    mcp = ev.Mcp(app, sock, scratch)
    try:
        refrun.play(mcp, inst, task.get("setup", []), log)
    finally:
        mcp.close()
    bad = [line for line in log if "error" in line.lower()[:400] and "-> error" in line.lower()]
    write_state(sock, {"task": task["id"], "scratch": scratch, "out": out, "pid": inst.proc.pid, "watchdog": wd,
                       "app": app, "started": time.time(), "calls": [], "limit_s": seconds})
    if bad:
        print("SETUP PROBLEMS:\n  " + "\n  ".join(bad))
    print("Ready: %s on %s (pid %d, watchdog %d: %d MB, %d s). {OUT} is %s.\nPrompt for the AI client:\n%s"
          % (task["id"], sock, inst.proc.pid, wd, RSS_LIMIT_MB, seconds, out, task["prompt"]))
    return inst


def stop(sock):
    try:
        st = read_state(sock)
    except OSError:
        print("no state for %s" % sock)
        return
    for key in ("pid", "watchdog"):
        pid = st.get(key)
        if not pid:
            continue
        cmd = subprocess.run(["ps", "-o", "command=", "-p", str(pid)], capture_output=True, text=True).stdout
        if cmd.strip() and ("Sophicfire" in cmd or "python" in cmd.lower()):
            os.kill(pid, signal.SIGTERM)
            end = time.time() + 15  # wait for it to go (the next instance takes the same socket)
            while time.time() < end and subprocess.run(["ps", "-p", str(pid)], capture_output=True).returncode == 0:
                time.sleep(0.3)
            if subprocess.run(["ps", "-p", str(pid)], capture_output=True).returncode == 0:
                os.kill(pid, signal.SIGKILL)
            print("stopped %s %d" % (key, pid))


# ------------------------------------------------------------------------------------------------ one AI call
def save_images(res, folder, stem):
    paths = []
    for k, c in enumerate(res.get("content", [])):
        if c.get("type") == "image" and c.get("data"):
            ext = "png" if "png" in c.get("mimeType", "png") else "jpg"
            p = os.path.join(folder, "%s_%d.%s" % (stem, k, ext))
            with open(p, "wb") as f:
                f.write(base64.b64decode(c["data"]))
            paths.append(p)
    return paths


def one_call(sock, tool, args, image_dir=None, record=True):
    st = read_state(sock)
    mcp = ev.Mcp(st["app"], sock, st["scratch"])
    t0 = time.time()
    try:
        r = mcp.rpc("tools/call", {"name": tool, "arguments": args}, timeout=600)
    finally:
        mcp.close()
    dt = time.time() - t0
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    err = bool(res.get("isError")) or "error" in r
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    st = read_state(sock)
    n = len(st["calls"]) + 1
    folder = image_dir or os.path.join(st["scratch"], "images")
    os.makedirs(folder, exist_ok=True)
    imgs = save_images(res, folder, "%s_c%02d_%s" % (st["task"], n, tool))
    if record:
        st["calls"].append({"n": n, "tool": tool, "args": args, "error": err, "seconds": round(dt, 2),
                            "answer": text[:20000], "images": imgs, "at": time.time()})
        write_state(sock, st)
    return text, err, imgs, dt


def list_tools(sock):
    st = read_state(sock)
    mcp = ev.Mcp(st["app"], sock, st["scratch"])
    try:
        r = mcp.rpc("tools/list", {})
    finally:
        mcp.close()
    return r.get("result", {}).get("tools", []), mcp.instructions


# ------------------------------------------------------------------------------------------------ judge
def in_range(v, want):
    if isinstance(want, list):
        lo, hi = want
        return v is not None and (lo is None or v >= lo) and (hi is None or v <= hi)
    return v == want


def arg_matches(got, want):
    if isinstance(want, str) and want.startswith("~"):
        seen = got if isinstance(got, str) else json.dumps(got, ensure_ascii=False)
        return got is not None and re.search(want[1:], seen, re.I) is not None
    if isinstance(want, list) and len(want) == 2 and all(isinstance(x, (int, float)) or x is None for x in want) \
            and isinstance(got, (int, float)):
        return in_range(got, want)
    if isinstance(want, str) and isinstance(got, str):
        return got.lower() == want.lower()
    return got == want


def pdf_pages(path):
    data = open(path, "rb").read()
    return len(re.findall(rb"/Type\s*/Page[^s]", data))


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    if head[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")


def parse_checks(text):
    """The diagram tool's answer: its "checks:" line says "all good" or lists what fails (None: no checks line)."""
    lines = [l for l in text.splitlines() if re.match(r"\s*(checks?|sheet checks)\b", l, re.I)]
    if not lines:
        return None
    return all(re.search(r"all good|all pass", l, re.I) and not re.search(r"\bfail", l, re.I) for l in lines)


def rules_from_log(calls):
    """For tasks the judge does not draw again (analysis sheets): the checks line of the AI's last diagram answer."""
    for c in reversed(calls):
        if c["tool"] == "diagram" and not c["error"]:
            r = parse_checks(c["answer"])
            if r is not None:
                return r
    return None


def tiles_in(text):
    m = re.search(r"(\d+)\s+(tiles?|sheets?|frames?|格|张)", text)
    return int(m.group(1)) if m else None


def judge(task, sock, st, items):
    exp = task.get("expect", {})
    out = st["out"]

    def item(name, ok, diff=""):
        items.append((name, bool(ok), diff))

    for f in exp.get("files", []):
        p = f["path"].replace("{OUT}", out)
        if not os.path.isfile(p):
            # a file written under another name in {OUT} with the right extension still counts, noted
            alts = sorted(glob.glob(os.path.join(os.path.dirname(p), "*." + f.get("kind", "*"))))
            if f.get("any_name") and alts:
                p = alts[0]
            else:
                item("file %s" % os.path.basename(p), False, "missing (in %s: %s)" % (out, ", ".join(os.listdir(out)) or "nothing"))
                continue
        size = os.path.getsize(p)
        ok, diff = size >= f.get("min_bytes", 200), "%d bytes" % size
        if f.get("kind") == "pdf":
            pages = pdf_pages(p)
            diff += ", %d pages" % pages
            ok = ok and open(p, "rb").read(5) == b"%PDF-" and in_range(pages, f.get("pages", [1, None]))
        elif f.get("kind") == "png":
            wh = png_size(p)
            diff += ", %s" % (wh,)
            ok = ok and wh is not None
        elif f.get("kind") == "svg":
            head = open(p, "rb").read(4096)
            ok = ok and b"<svg" in head
        if "contains" in f:
            data = open(p, "rb").read()
            for c in ([f["contains"]] if isinstance(f["contains"], str) else f["contains"]):
                has = c.encode() in data
                ok = ok and has
                if not has:
                    diff += ", no '%s'" % c
        item("file %s" % os.path.basename(p), ok, diff)

    calls = st.get("calls", [])
    for want in exp.get("calls", []):
        hits = []
        for c in calls:
            if c["tool"] != want["tool"]:
                continue
            if not all(arg_matches(c["args"].get(k), v) for k, v in want.get("args", {}).items()):
                continue
            if want.get("ok", True) and c["error"]:
                continue
            if "answer" in want and not re.search(want["answer"], c["answer"], re.I | re.S):
                continue
            hits.append(c["n"])
        item("a %s call with %s" % (want["tool"], json.dumps(want.get("args", {}), ensure_ascii=False)), hits,
             "calls %s" % hits if hits else "none matched")

    mcp = ev.Mcp(st["app"], sock, st["scratch"])
    rules = None
    try:
        if "draw" in exp:
            d = exp["draw"]
            text, err = mcp.call("diagram", dict(d.get("args", {}), image=False))
            item("judge's diagram drawn", not err, text[:300] if err else "")
            if not err:
                n = tiles_in(text)
                if "tiles" in d:
                    item("tiles %s" % (d["tiles"],), in_range(n, d["tiles"]), "%s" % n)
                for t in d.get("titles", []):
                    item("title '%s'" % t, t.lower() in text.lower(), "" if t.lower() in text.lower() else "not in the answer")
                for t in d.get("not_titles", []):
                    item("no title '%s'" % t, t.lower() not in text.lower(), "")
                if d.get("checks_pass", True):
                    rules = parse_checks(text)
                    item("diagram checks pass", rules is True, re.sub(r"\s+", " ", text)[:400] if rules is not True else "")
        if "storyboard" in exp:
            s = exp["storyboard"]
            text, err = mcp.call("storyboard", {"op": "get"})
            rows = re.findall(r"(?m)^frame \d+ \(index \d+, ([^)]*)\)", text)
            frames, built = len(rows), sum(1 for r in rows if re.search(r"(?<!not )(?<!un)\bbuilt\b", r))
            if "frames" in s:
                item("storyboard frames %s" % (s["frames"],), in_range(frames, s["frames"]), "%d" % frames)
            if "built" in s:
                item("storyboard built %s" % (s["built"],), in_range(built, s["built"]), "%d" % built)
        if "roles" in exp:  # read from the judge's drawing: each tile's "[2 context, 1 person ...]"
            text, err = mcp.call("diagram", dict(exp.get("draw", {}).get("args", {"source": "model"}), image=False))
            most = {}
            for tile in re.findall(r"\[([^\]]*)\]\s*$", text, re.M):
                for n, role in re.findall(r"(\d+) ([\w:]+)", tile):
                    most[role.lower()] = max(most.get(role.lower(), 0), int(n))
            for r in exp["roles"]:
                n = most.get(r["role"].lower(), 0)
                item("role %s %s" % (r["role"], r.get("count")), in_range(n, r.get("count", [1, None])), "%d (most in one tile)" % n)
        snap = ev.snapshot(sock) if ("objects" in exp or "units" in exp) else None
        if snap is not None:
            if "units" in exp:
                item("units %s" % exp["units"], (snap.get("units") or "").lower().startswith(exp["units"].lower()[:4]), snap.get("units"))
            for req in exp.get("objects", []):
                n = sum(1 for o in snap["objects"] if not ev.object_fails(o, req))
                item("objects %s" % ev.describe_req(req), in_range(n, ev.count_range(req.get("count", [1, None]))), "%d" % n)
    finally:
        mcp.close()
    return rules


def check(task, sock, save, taste, note):
    st = read_state(sock)
    task = ev.substitute(task, {"OUT": st["out"]})
    items = []
    rules = judge(task, sock, st, items)
    if rules is None:
        rules = rules_from_log(st.get("calls", []))
    done = all(ok for _, ok, _ in items)
    calls = [c for c in st.get("calls", [])]
    n = len(calls)
    budget = task.get("budget", 10)
    call_score = 2 if n <= budget else 1 if n <= 2 * budget else 0
    secs = round(sum(c["seconds"] for c in calls), 1)
    wall = round((calls[-1]["at"] - st["started"]) if calls else 0, 1)
    per_tool = {}
    for c in calls:
        per_tool[c["tool"]] = per_tool.get(c["tool"], 0) + 1
    errs = sum(1 for c in calls if c["error"])
    print("%s: %s" % (task["id"], "DONE" if done else "NOT DONE"))
    for name, ok, diff in items:
        print("  [%s] %s%s" % ("ok" if ok else "XX", name, ("  (" + diff + ")") if diff else ""))
    print("  calls %d (budget %d, errors %d): %s; tool time %.1f s, wall %.1f s" % (
        n, budget, errs, ", ".join("%s %d" % kv for kv in sorted(per_tool.items())), secs, wall))
    images = [p for c in calls for p in c.get("images", [])]
    result = {"task": task["id"], "done": done, "rules": rules, "taste": taste, "calls": n, "budget": budget,
              "call_score": call_score, "errors": errs, "tools": per_tool, "tool_seconds": secs, "wall_seconds": wall,
              "items": [{"name": a, "ok": b, "diff": c} for a, b, c in items], "note": note, "images": images,
              "out_files": sorted(os.listdir(st["out"])), "log": calls}
    if save:
        os.makedirs(save, exist_ok=True)
        with open(os.path.join(save, task["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump(result, f, indent=1, ensure_ascii=False)
        for p in images + [os.path.join(st["out"], x) for x in result["out_files"]]:
            if os.path.isfile(p):
                shutil.copy(p, os.path.join(save, os.path.basename(p) if p.startswith(st["out"]) is False
                                            else task["id"] + "_out_" + os.path.basename(p)))
    return done


def reference_run(task, app, scratch_root, which, seconds, sock):
    prepare(task, app, sock, scratch_root, seconds)
    try:
        st = read_state(sock)
        steps = ev.substitute(task.get(which, []), {"OUT": st["out"]})
        for s in steps:
            tool, args = ("run_command", {"command": s}) if isinstance(s, str) else (s["tool"], s.get("args", {}))
            text, err, _, dt = one_call(sock, tool, args)
            print("  %s %s -> %s%s" % (tool, json.dumps(args, ensure_ascii=False)[:160], "ERROR " if err else "",
                                       re.sub(r"\s+", " ", text)[:200]))
        ok = check(task, sock, None, None, which)
    finally:
        stop(sock)
    return ok


def table(folder):
    rows = []
    for p in sorted(glob.glob(os.path.join(folder, "dg_*.json"))):
        r = json.load(open(p, encoding="utf-8"))
        if r.get("rules") is None:
            r["rules"] = rules_from_log(r.get("log", []))
        rows.append(r)
    print("| 题 | 完成 | 铁律检查 | 好看(0-3) | 调用 / 预算 | 用时 s |")
    print("|---|---|---|---|---|---|")
    for r in rows:
        print("| %s | %s | %s | %s | %d / %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗",
              {True: "✓", False: "✗", None: "—"}[r["rules"]], r["taste"] if r["taste"] is not None else "—",
              r["calls"], r["budget"], r["wall_seconds"]))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("args", nargs="*")
    p.add_argument("--prepare", action="store_true")
    p.add_argument("--call", action="store_true")
    p.add_argument("--tools", action="store_true")
    p.add_argument("--check", action="store_true")
    p.add_argument("--stop", action="store_true")
    p.add_argument("--reference", action="store_true")
    p.add_argument("--wrong", action="store_true")
    p.add_argument("--table")
    p.add_argument("--socket", default="/tmp/sf42c.sock")
    p.add_argument("--app", default=ev.default_app())
    p.add_argument("--scratch", default=None)
    p.add_argument("--seconds", type=float, default=None, help="the watchdog's wall-time limit (default: the task's)")
    p.add_argument("--save")
    p.add_argument("--taste", type=int)
    p.add_argument("--note", default="")
    p.add_argument("--images", help="where --call saves the answer's images")
    p.add_argument("--peek", action="store_true", help="with --call: the judge's look, not counted as the AI's call")
    a = p.parse_args()
    scratch_root = a.scratch or tempfile.mkdtemp(prefix="sf42c-")
    os.makedirs(scratch_root, exist_ok=True)
    if a.table:
        table(a.table)
    elif a.stop:
        stop(a.socket)
    elif a.prepare:
        t = load_task(a.args[0])
        prepare(t, a.app, a.socket, scratch_root, a.seconds or t.get("time_limit", 900))
    elif a.tools:
        tools, instr = list_tools(a.socket)
        for t in tools:
            if not a.args or t["name"] in a.args:
                print("## %s\n%s\n%s\n" % (t["name"], t.get("description", ""), json.dumps(t.get("inputSchema", {}), ensure_ascii=False)))
        if not a.args:
            print("## instructions\n" + instr)
    elif a.call:
        tool = a.args[0]
        args = json.loads(a.args[1]) if len(a.args) > 1 else {}
        text, err, imgs, dt = one_call(a.socket, tool, args, a.images, record=not a.peek)
        print(("ERROR " if err else "") + text)
        for i in imgs:
            print("[image] " + i)
        print("[%.1f s]" % dt)
    elif a.check:
        return 0 if check(load_task(a.args[0]), a.socket, a.save, a.taste, a.note) else 1
    elif a.reference or a.wrong:
        which = "wrong" if a.wrong else "reference"
        bad = []
        for name in a.args:
            t = load_task(name)
            ok = reference_run(t, a.app, scratch_root, which, a.seconds or t.get("time_limit", 900), a.socket)
            if ok != (which == "reference"):
                bad.append(t["id"])
        print("\n%s builds not judged as expected: %s" % (which, ", ".join(bad) or "none"))
        return 1 if bad else 0
    else:
        p.error("one of --prepare, --call, --tools, --check, --stop, --reference, --wrong, --table")
    return 0


if __name__ == "__main__":
    sys.exit(main())
