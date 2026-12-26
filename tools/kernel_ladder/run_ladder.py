#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 60B (docs/commands/batch60_ai_reliability.md): run the kernel ladder, compare it with its baseline and write the
page docs/内核分层题.md.

  run_ladder.py --exe build/dnurbs_kernel_ladder                 the whole ladder (before scoring, or on request)
  run_ladder.py --exe ... --levels 02,05                          only these levels
  run_ladder.py --exe ... --since main                            only the levels the kernel changes since `main` touch
  run_ladder.py --exe ... --fast                                  the fast subset (ctest's default)
  options: --check (exit 1 on a failure, a crash or pass -> fail), --doc (rewrite docs/内核分层题.md; whole runs only),
           --repeat 3 (each task's fastest of three: use it for baselines on a loaded machine),
           --update-golden (this run becomes the baseline; take it alone on a quiet machine), --ratio 3 --min-ms 30

Each level runs in its own process (a crash or a hang loses that level only). A task's status: pass, fail, known (fails,
and is in KNOWN_FAILING with the reason), fixed (in KNOWN_FAILING but passes now: take it off), skip, crash. Against
golden.json it flags pass -> fail, slower than --ratio times the baseline (and by more than --min-ms), and a result
that changed. The first task of each level that does not pass is that level's frontier: where the kernel should be
fixed next.
"""
import argparse
import datetime
import json
import os
import platform
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GOLDEN = os.path.join(ROOT, "tests", "kernel_ladder", "golden.json")
DOC = os.path.join(ROOT, "docs", "内核分层题.md")
LEVELS = {
    "01": "基本体", "02": "布尔", "03": "挤出和旋转", "04": "样条、扫掠、放样", "05": "圆角", "06": "倒角",
    "07": "抽壳和偏移", "08": "阵列和镜像", "09": "曲面建筑", "10": "综合件",
    # Card HARD (docs/commands/hard_cases.md): the hard cases of the four core commands.
    "11": "圆角难例", "12": "布尔难例", "13": "修剪难例", "14": "混接难例",
}
HARD = ("11", "12", "13", "14")
# Which levels a change touches: source paths (substrings) -> levels; then the levels built on them.
TOUCHES = [
    ("src/core/Measure", "all"), ("src/occt/OcctConvert", "all"), ("tests/kernel_ladder/Ladder", "all"),
    ("tests/kernel_ladder/shapes.h", "all"), ("tests/kernel_ladder/main.cpp", "all"),
    ("src/core/RoundSolids", "01 11"), ("src/core/SurfaceTools", "01 03"),
    ("src/core/Boolean", "02 12"), ("src/core/SurfaceIntersect", "02 12 13"), ("src/core/Intersect", "02 12 13"),
    ("src/occt/OcctStretch", "02 12"), ("src/core/SplitBrep", "02 12 13"), ("src/core/Cutting", "13"),
    ("src/core/Loft", "04"), ("src/core/Sweep", "04"), ("src/core/Pipe", "04"),
    ("src/core/FilletEdge", "05 06 11"), ("src/core/SolidKernel", "05 06 11"), ("src/occt/OcctFillet", "05 06 11"),
    ("src/core/Blend", "14"),
    ("src/core/ShellCurved", "07"), ("src/core/OffsetSrf", "07"), ("src/core/FaceOps", "07"), ("src/occt/OcctFaceOps", "07"),
    ("src/core/FlowForms", "09"), ("src/core/arch/Mass", "09"), ("src/core/arch/Building", "09"),
]
BUILT_ON = {"01": "02 03 04 05 06 07 08 09 10 11 12 13 14", "02": "05 06 07 08 10 11 12", "03": "05 10 11",
            "04": "07 08 11 12 13 14", "05": "06 07 08 10 11 12", "09": "10", "13": "14"}


def affected(since):
    out = subprocess.run(["git", "-C", ROOT, "diff", "--name-only", since], capture_output=True, text=True, check=True).stdout
    levels = set()
    for path in out.split():
        if path.startswith("tests/kernel_ladder/level"):
            levels.add(path[len("tests/kernel_ladder/level"):][:2])
        for part, ls in TOUCHES:
            if part in path:
                levels |= set(LEVELS) if ls == "all" else set(ls.split())
    for l in sorted(levels):
        levels |= set(BUILT_ON.get(l, "").split())
    return sorted(levels)


def task_ids(exe, level, fast):
    args = [exe, "--list", "--levels", level] + (["--fast"] if fast else [])
    out = subprocess.run(args, capture_output=True, text=True, check=True).stdout
    return [line.split()[0] for line in out.splitlines() if line.strip()]


def run_level(exe, level, fast, only, timeout):
    ids = task_ids(exe, level, fast)
    if only:
        ids = [i for i in ids if only in i]
    if not ids:
        return []
    args = [exe, "--levels", level] + (["--fast"] if fast else []) + (["--only", only] if only else [])
    got, note = {}, ""
    try:
        p = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
        if p.returncode < 0:
            note = "crashed (signal %d)" % -p.returncode
        out = p.stdout
    except subprocess.TimeoutExpired as e:
        note = "no answer within %d s" % timeout
        out = e.stdout.decode() if isinstance(e.stdout, bytes) else (e.stdout or "")
    for line in out.splitlines():
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if not r.get("meta"):
            got[r["id"]] = r
    rows = []
    for i in ids:
        if i in got:
            rows.append(got[i])
        else:  # the task the process died in, and every one after it
            rows.append({"id": i, "level": level, "status": "crash", "ms": 0, "failures": [note or "no result"], "what": "",
                         "known": "", "why": note})
            note = note or "no result"
    return rows


def compare(rows, golden, ratio, min_ms):
    flags = []
    g = golden.get("tasks", {})
    for r in rows:
        b = g.get(r["id"])
        if not b:
            flags.append((r["id"], "new task (no baseline)"))
            continue
        if b["status"] in ("pass", "fixed") and r["status"] not in ("pass", "fixed", "skip"):
            flags.append((r["id"], "REGRESSION: %s -> %s" % (b["status"], r["status"])))
        if b["status"] in ("fail", "known", "crash") and r["status"] in ("pass", "fixed"):
            flags.append((r["id"], "now passes (was %s)" % b["status"]))
        if r["status"] != "crash" and b.get("ms") and r["ms"] > ratio * b["ms"] and r["ms"] - b["ms"] > min_ms:
            flags.append((r["id"], "SLOWER: %.0f ms, baseline %.0f ms (x%.1f)" % (r["ms"], b["ms"], r["ms"] / b["ms"])))
        if r["status"] in ("pass", "fixed") and b["status"] in ("pass", "fixed"):
            for k in ("volume", "area"):
                bv, rv = b.get(k, 0), r.get(k, 0)
                if abs(rv - bv) > 1e-6 * max(abs(bv), 1e-9) + 1e-9:
                    flags.append((r["id"], "%s changed: %.9g -> %.9g" % (k, bv, rv)))
            for k in ("faces", "edges", "pieces"):
                if b.get(k) != r.get(k):
                    flags.append((r["id"], "%s changed: %s -> %s" % (k, b.get(k), r.get(k))))
    return flags


def summary(rows):
    by = {}
    for r in rows:
        by.setdefault(r["level"], []).append(r)
    table = []
    for level in sorted(by):
        rs = by[level]
        passed = sum(r["status"] in ("pass", "fixed") for r in rs)
        known = sum(r["status"] == "known" for r in rs)
        frontier = next((r for r in rs if r["status"] not in ("pass", "fixed", "skip")), None)
        table.append((level, len(rs), passed, known, frontier, sum(r["ms"] for r in rs)))
    return table


def load():
    try:
        return "%.2f %.2f %.2f" % os.getloadavg()
    except OSError:
        return "?"


def write_doc(rows, golden, known_list):
    t = summary(rows)
    total = len(rows)
    passed = sum(r["status"] in ("pass", "fixed") for r in rows)
    L = []
    L.append("# 内核分层题")
    L.append("")
    L.append("> 这一页由 `tools/kernel_ladder/run_ladder.py --doc` 生成，每次全量跑完重写，不要手改。")
    L.append("> 题在 `tests/kernel_ladder/`，基线在 `tests/kernel_ladder/golden.json`，规矩见 docs/commands/batch60_ai_reliability.md 的 60B。")
    L.append("")
    L.append("生成于 %s，本机负载 %s；基线取于 %s（负载 %s）。共 %d 题，过了 %d 题。" % (
        datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), load(), golden.get("taken", {}).get("date", "—"),
        golden.get("taken", {}).get("load", "—"), total, passed))
    for level, when in sorted(golden.get("taken_levels", {}).items()):
        L.append("%s 层的基线另取于 %s（负载 %s）。" % (level, when.get("date", "—"), when.get("load", "—")))
    L.append("")
    L.append("“前沿”是每层第一个不过的题：内核下一步该修的地方。")
    L.append("")
    L.append("| 层 | 内容 | 题数 | 过了 | 已知不过 | 前沿 | 耗时 (ms) |")
    L.append("|---|---|---|---|---|---|---|")
    for level, n, p, k, f, ms in t:
        front = "—" if not f else "`%s`（%s）" % (f["id"], "已知" if f["status"] == "known" else f["status"])
        L.append("| %s | %s | %d | %d | %d | %s | %.0f |" % (level, LEVELS.get(level, ""), n, p, k, front, ms))
    hard = [x for x in t if x[0] in HARD]
    if hard:
        L.append("")
        L.append("## 难例基准（11–14 层）")
        L.append("")
        L.append("倒角、布尔、修剪、混接各一套固定难例（docs/commands/hard_cases.md）。成功率 = 过了的题 / 题数；耗时只算被测操作本身，"
                 "不算造输入和 OCCT 对照。")
        L.append("")
        L.append("| 一套 | 题数 | 过了 | 成功率 | 耗时合计 (ms) | 最慢的一题 |")
        L.append("|---|---|---|---|---|---|")
        for level, n, p, k, f, ms in hard:
            slow = max((r for r in rows if r["level"] == level), key=lambda r: r["ms"])
            L.append("| %s %s | %d | %d | %.0f%% | %.0f | `%s`（%.0f） |" % (level, LEVELS[level], n, p, 100.0 * p / n, ms, slow["id"], slow["ms"]))
        n = sum(x[1] for x in hard)
        p = sum(x[2] for x in hard)
        L.append("| 合计 | %d | %d | %.0f%% | %.0f | |" % (n, p, 100.0 * p / n, sum(x[5] for x in hard)))
    L.append("")
    L.append("## 已知不过（KNOWN_FAILING）")
    L.append("")
    if known_list:
        for r in known_list:
            L.append("- `%s`：%s" % (r["id"], r["known"]))
    else:
        L.append("（没有）")
    L.append("")
    L.append("## 每一题")
    L.append("")
    L.append("| 题 | 做什么 | 结果 | 耗时 (ms) | 基线 (ms) | 不对的地方 |")
    L.append("|---|---|---|---|---|---|")
    g = golden.get("tasks", {})
    for r in rows:
        b = g.get(r["id"], {})
        fails = "；".join(r.get("failures", []))[:160].replace("|", "/")
        L.append("| `%s` | %s | %s | %.1f | %s | %s |" % (r["id"], r.get("what", ""), r["status"], r["ms"],
                                                    "%.1f" % b["ms"] if b.get("ms") else "—", fails))
    L.append("")
    with open(DOC, "w", encoding="utf-8") as f:
        f.write("\n".join(L))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--levels", default="")
    ap.add_argument("--since", default="")
    ap.add_argument("--only", default="")
    ap.add_argument("--fast", action="store_true")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--doc", action="store_true")
    ap.add_argument("--update-golden", action="store_true")
    ap.add_argument("--ratio", type=float, default=3.0)
    ap.add_argument("--min-ms", type=float, default=30.0)
    ap.add_argument("--timeout", type=int, default=600)
    ap.add_argument("--repeat", type=int, default=1, help="run each level this many times; a task's time is its fastest")
    ap.add_argument("--json", default="", help="also write every row to this file")
    a = ap.parse_args()

    levels = sorted(LEVELS)
    if a.levels:
        levels = sorted({(l if len(l) == 2 else "0" + l) for l in a.levels.split(",") if l})
    if a.since:
        levels = affected(a.since)
        print("levels touched since %s: %s" % (a.since, " ".join(levels) or "none"))
    whole = not a.levels and not a.since and not a.only and not a.fast

    rows = []
    for level in levels:
        got = run_level(a.exe, level, a.fast, a.only, a.timeout)
        for _ in range(a.repeat - 1):
            again = {r["id"]: r for r in run_level(a.exe, level, a.fast, a.only, a.timeout)}
            for r in got:
                if r["id"] in again and again[r["id"]]["status"] == r["status"] and r["status"] != "crash":
                    r["ms"] = min(r["ms"], again[r["id"]]["ms"])
        rows += got
    golden = {}
    if os.path.exists(GOLDEN):
        with open(GOLDEN, encoding="utf-8") as f:
            golden = json.load(f)
    flags = compare(rows, golden, a.ratio, a.min_ms)

    print("%-6s %-18s %6s %6s %6s  %s" % ("level", "", "tasks", "passed", "known", "frontier"))
    for level, n, p, k, f, ms in summary(rows):
        print("%-6s %-18s %6d %6d %6d  %s" % (level, "", n, p, k, f["id"] + " (" + f["status"] + ")" if f else "-"))
    for r in rows:
        if r["status"] not in ("pass", "skip"):
            print("  %-34s %-6s %s" % (r["id"], r["status"], "; ".join(r.get("failures", [])) or r.get("why", "")))
            if r["status"] == "known":
                print("  %-34s        KNOWN_FAILING: %s" % ("", r["known"]))
    for i, s in flags:
        print("  flag %-29s %s" % (i, s))
    total_ms = sum(r["ms"] for r in rows)
    print("%d tasks, %d passed, %.0f ms in all; load %s" % (len(rows), sum(r["status"] in ("pass", "fixed") for r in rows), total_ms, load()))

    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(rows, f, indent=1)
    if a.update_golden:
        tasks = dict(golden.get("tasks", {})) if not whole else {}
        for r in rows:
            tasks[r["id"]] = {k: r.get(k) for k in ("level", "status", "ms", "volume", "area", "centroid", "box", "closed",
                                                   "faces", "edges", "pieces", "occt_volume", "occt_area")}
            tasks[r["id"]]["ms"] = round(r["ms"], 2)
        out = {"note": "Card 60B: the kernel ladder's baseline (tools/kernel_ladder/run_ladder.py --update-golden). Times "
                       "taken alone; the load is the 1/5/15-minute load average when they were taken.",
               "taken": {"date": datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), "load": load(), "repeat": a.repeat,
                         "machine": "%s %s, %d cores" % (platform.system(), platform.machine(), os.cpu_count() or 0)},
               "tasks": dict(sorted(tasks.items()))}
        # Levels whose baseline was taken apart from the rest: the rest keeps its own date and load.
        if not whole and golden.get("taken"):
            apart = dict(golden.get("taken_levels", {}))
            for level in sorted({r["level"] for r in rows}):
                apart[level] = {k: out["taken"][k] for k in ("date", "load", "repeat")}
            out["taken"] = golden["taken"]
            out["taken_levels"] = apart
        with open(GOLDEN, "w", encoding="utf-8") as f:
            json.dump(out, f, indent=1, ensure_ascii=False)
            f.write("\n")
        golden = out
        print("golden.json written (%d tasks)" % len(tasks))
    if a.doc:
        if not whole:
            print("--doc wants the whole ladder (no --levels / --since / --only / --fast): page not written")
        else:
            write_doc(rows, golden, [r for r in rows if r["status"] == "known"])
            print("written:", os.path.relpath(DOC, ROOT))
    if a.check:
        bad = [r for r in rows if r["status"] in ("fail", "crash")] + [f for f in flags if f[1].startswith("REGRESSION")]
        return 1 if bad else 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
