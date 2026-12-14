# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 74F (docs/commands/batch74_design_moves_library.md "74F"): the scores of the 20 vague briefs, from what
tools/eval/design_74f.py wrote.

    python3 tools/eval/score_design_74f.py --out DIR [--judge JUDGE_DIR] [--key judge74i_key.json] [--markdown]

- signature checks: of every move intent op=design chose, every check on the final building, the share that passes
  (target >= 80 %); the same for the guide's step-by-step runs, apart;
- style_fit: each run against its own style (base: the style find_styles gave; lib: the style the flow took), and lib
  against base's style;
- time: lib's seconds against base's, in all and per brief (target: at most +50 %); calls and errors of each;
- blind judging: when JUDGE_DIR/answers.json is there ({"b01": {"pick": "L" | "R" | "tie", "why": ...}}), with the key
  beside JUDGE_DIR (judge74f_key.json), the share of briefs where the library's picture won (ties count half).

Standard library only.
"""
import argparse
import json
import os

CLIENT_TURN_S = 3.0  # a modest guess at one AI client turn per call (seconds); the tools' own time is reported apart


def fit_share(f):
    if not f or not f.get("total"):
        return None
    return f["passed"] / f["total"]


def pct(x):
    return "-" if x is None else "%.0f %%" % (100 * x)


def score(out, judge="", key_file="judge74f_key.json"):
    results = json.load(open(os.path.join(out, "results.json"), encoding="utf-8"))
    rows, tot = [], {"checks": 0, "passed": 0, "steps_checks": 0, "steps_passed": 0, "base_s": 0.0, "lib_s": 0.0,
                     "base_calls": 0, "lib_calls": 0, "base_errors": 0, "lib_errors": 0, "fit_base": [], "fit_lib": [],
                     "fit_lib_on_base": []}
    answers, key = {}, {}
    if judge:
        a = os.path.join(judge, "answers.json")
        k = os.path.join(os.path.dirname(os.path.abspath(judge)), key_file)
        if os.path.exists(a) and os.path.exists(k):
            answers, key = json.load(open(a, encoding="utf-8")), json.load(open(k, encoding="utf-8"))
    wins = []
    for bid in sorted(results):
        r = results[bid]
        base, lib, steps = r.get("base", {}), r.get("lib", {}), r.get("steps")
        checks = lib.get("checks", [])
        passed = sum(1 for c in checks if c["pass"])
        tot["checks"] += len(checks)
        tot["passed"] += passed
        if steps:
            tot["steps_checks"] += len(steps.get("checks", []))
            tot["steps_passed"] += sum(1 for c in steps.get("checks", []) if c["pass"])
        for run, name in ((base, "base"), (lib, "lib")):
            tot[name + "_s"] += run.get("seconds", 0)
            tot[name + "_calls"] += run.get("calls", 0)
            tot[name + "_errors"] += len(run.get("errors", []))
        fb, fl, flb = fit_share(base.get("style_fit")), fit_share(lib.get("style_fit")), fit_share(lib.get("style_fit_base"))
        for v, k_ in ((fb, "fit_base"), (fl, "fit_lib"), (flb, "fit_lib_on_base")):
            if v is not None:
                tot[k_].append(v)
        win = None
        if bid in answers and bid in key:
            pick = str(answers[bid].get("pick", "")).strip().upper()
            win = 0.5 if pick == "TIE" else 1.0 if key[bid].get(pick) == "lib" else 0.0 if pick in ("L", "R") else None
            if win is not None:
                wins.append(win)
        rows.append({
            "id": bid, "say": r["brief"]["say"], "read": r.get("read", ""),
            "base_style": base.get("style", ""), "lib_style": lib.get("style", ""), "moves": lib.get("moves", []), "note": lib.get("note", ""),
            "checks": "%d/%d" % (passed, len(checks)), "failed": ["%s.%s %s" % (c["move"], c["check"], c["value"]) for c in checks if not c["pass"]],
            "fit_base": fb, "fit_lib": fl, "fit_lib_on_base": flb,
            "base_s": base.get("seconds"), "lib_s": lib.get("seconds"),
            "base_calls": base.get("calls"), "lib_calls": lib.get("calls"),
            "errors": "%d/%d" % (len(base.get("errors", [])), len(lib.get("errors", []))),
            "crashed": [n for n, x in (("base", base), ("lib", lib), ("steps", steps or {})) if x.get("crashed")],
            "steps": steps and {"moves": steps.get("moves"), "checks": "%d/%d" % (sum(1 for c in steps.get("checks", []) if c["pass"]), len(steps.get("checks", []))),
                                "seconds": steps.get("seconds"), "calls": steps.get("calls")},
            "win": win,
        })
    mean = lambda xs: sum(xs) / len(xs) if xs else None  # noqa: E731
    summary = {
        "briefs": len(rows),
        "signature_pass": tot["passed"] / tot["checks"] if tot["checks"] else None, "signature_checks": tot["checks"],
        "steps_pass": tot["steps_passed"] / tot["steps_checks"] if tot["steps_checks"] else None,
        "style_fit_base": mean(tot["fit_base"]), "style_fit_lib": mean(tot["fit_lib"]), "style_fit_lib_on_base": mean(tot["fit_lib_on_base"]),
        "seconds_base": round(tot["base_s"], 1), "seconds_lib": round(tot["lib_s"], 1),
        "time_increase": (tot["lib_s"] / tot["base_s"] - 1) if tot["base_s"] else None,
        # the tools' own seconds leave out the client: every call is also a turn of the AI client (reading the answer,
        # writing the next call), a few seconds each; with CLIENT_TURN_S a call, the time a user waits
        "client_turn_s": CLIENT_TURN_S,
        "time_increase_with_turns": ((tot["lib_s"] + CLIENT_TURN_S * tot["lib_calls"]) / (tot["base_s"] + CLIENT_TURN_S * tot["base_calls"]) - 1)
        if tot["base_s"] + tot["base_calls"] else None,
        "calls_base": tot["base_calls"], "calls_lib": tot["lib_calls"], "errors_base": tot["base_errors"], "errors_lib": tot["lib_errors"],
        "judged": len(wins), "win_rate": mean(wins),
        "targets": {"signature_pass >= 0.8": None, "time_increase <= 0.5": None},
    }
    summary["targets"] = {"signature_pass >= 80 %": summary["signature_pass"] is not None and summary["signature_pass"] >= 0.8,
                          "time_increase <= +50 % (tools' seconds)": summary["time_increase"] is not None and summary["time_increase"] <= 0.5,
                          "time_increase <= +50 % (with a client turn a call)": summary["time_increase_with_turns"] is not None and summary["time_increase_with_turns"] <= 0.5,
                          "library wins the blind judging": (summary["win_rate"] > 0.5) if wins else None}
    return summary, rows


def markdown(summary, rows):
    out = ["| 题 | 描述 | 风格（无库） | 风格（有库） | 手法（有库） | check | style_fit 无库 / 有库 | 秒 无库 / 有库 | 调用 | 错 | 盲评 |",
           "|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in rows:
        win = "-" if r["win"] is None else {1.0: "库胜", 0.0: "无库胜", 0.5: "平"}[r["win"]]
        out.append("| %s | %s | %s | %s | %s | %s | %s / %s | %s / %s | %s / %s | %s | %s |" % (
            r["id"], r["say"], r["base_style"], r["lib_style"], ", ".join(r["moves"]) or "-", r["checks"], pct(r["fit_base"]), pct(r["fit_lib"]),
            r["base_s"], r["lib_s"], r["base_calls"], r["lib_calls"], r["errors"], win))
    s = summary
    out.append("")
    out.append("招牌 check 通过率 %s（%d 项）；逐步走指南的 %s；style_fit 无库 %s、有库 %s（有库对无库的风格 %s）；工具用时 %s s → %s s（%+.0f %%），"
               "每次调用加 %g s 客户端回合 %+.0f %%；调用 %d → %d；错误 %d / %d；盲评 %s" % (
                   pct(s["signature_pass"]), s["signature_checks"], pct(s["steps_pass"]), pct(s["style_fit_base"]), pct(s["style_fit_lib"]),
                   pct(s["style_fit_lib_on_base"]), s["seconds_base"], s["seconds_lib"], 100 * (s["time_increase"] or 0), s["client_turn_s"],
                   100 * (s["time_increase_with_turns"] or 0), s["calls_base"], s["calls_lib"], s["errors_base"], s["errors_lib"],
                   ("%d 题，库胜率 %s" % (s["judged"], pct(s["win_rate"]))) if s["judged"] else "未评"))
    return "\n".join(out)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", required=True)
    p.add_argument("--judge", default="")
    p.add_argument("--markdown", action="store_true")
    p.add_argument("--key", default="judge74f_key.json", help="the key's name beside the judge folder (card 74I: judge74i_key.json)")
    a = p.parse_args()
    summary, rows = score(a.out, a.judge, a.key)
    with open(os.path.join(a.out, "scores.json"), "w", encoding="utf-8") as f:
        json.dump({"summary": summary, "rows": rows}, f, ensure_ascii=False, indent=1)
    if a.markdown:
        print(markdown(summary, rows))
    else:
        print(json.dumps(summary, ensure_ascii=False, indent=1))
        for r in rows:
            print("%s %-28s checks %-5s fit %s/%s  %5ss/%5ss  %s %s" % (r["id"], r["say"][:28], r["checks"], pct(r["fit_base"]), pct(r["fit_lib"]),
                                                                    r["base_s"], r["lib_s"], r["failed"] or "", r["crashed"] or ""))


if __name__ == "__main__":
    main()
