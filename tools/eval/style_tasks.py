#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 49F (docs/commands/batch49_styles.md "49F"): AI scoring of architectural styles through MCP only, the 45G way
(tools/eval/arch_tasks.py, comp_tasks.py): a style applied, a mix with a layer from a third, a representative work, an
architect the library lacks written and used, and a style read back from a facade picture.

Tasks are data/mcp/eval/style49/s49_*.json (id, prompt, setup, permission, time_limit, budget, reference). The prompts
never name the library's ids; the picture task's picture is our own (drawn by --picture from a style the prompt does not
name) and is never committed. The checks are here (CHECKS): they read the model and the document's styles through their
own MCP bridge and the AI's calls, not counted as the AI's.

The same commands as comp_tasks.py (one task at a time, one instance, the watchdog stops it above 1.5 GB, past the
time limit or after 90 s with no call):

  style_tasks.py --prepare TASK --socket /tmp/sf49f1.sock     fresh instance, the setup; prints the prompt
  style_tasks.py --call TOOL '{json}' --socket S               one MCP call as the AI client makes it (logged)
  style_tasks.py --done TASK --socket S --save DIR             judges quietly, stops the instance
  style_tasks.py --check TASK --socket S                       judges and prints the items
  style_tasks.py --stop --socket S
  style_tasks.py --reference TASK [...]                        the reference calls in a fresh instance, then the judge
  style_tasks.py --picture STYLE OUT.png [--socket S]          draws the picture task's facade (our own rendering)
  style_tasks.py --table DIR
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import comp_tasks as ct  # noqa: E402
import evallib as ev  # noqa: E402

ct.TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "style49")
PICTURE = os.environ.get("DN49F_PICTURE", "/tmp/sf49f_facade.png")


def calls_ok(look):
    return [c for c in look.calls() if not c.get("error")]


def arch_style_lines(look):
    """The ArchStyle command lines that built something: (line, answer)."""
    out = []
    for c in calls_ok(look):
        args = c.get("args") or {}
        cmd = args.get("command") or args.get("text") or ""
        if c.get("tool") == "run_command" and re.match(r"\s*-?ArchStyle\b", cmd) and re.search(r"[1-9]\d* buildings? in the style", c.get("answer", "")):
            out.append((cmd, c.get("answer", "")))
    return out


def option(line, name):
    m = re.search(r"\b%s=(\S+)" % name, line, re.I)
    return m.group(1) if m else ""


def style_json(look, name, mix=""):
    args = {"name": name, "format": "json"}
    if mix:
        args["mix"] = mix.replace(":", " ")
    t = look.text("describe_style", args)
    try:
        return json.loads(t)
    except ValueError:
        return {}


def chain(js):
    return js.get("_chain", []) or []


def buildings(look):
    return [o for o in look.scene() if str(o.get("name", "")).startswith("Building ")]


def used(look):
    """The last ArchStyle that built: its line, and the whole style it used (mix and work laid on as the command does)."""
    lines = arch_style_lines(look)
    if not lines:
        return "", {}
    line = lines[-1][0]
    name = option(line, "Style")
    if not name and option(line, "Work"):  # ArchStyle Work=X alone: the style that lists the work (as the command finds it)
        m = re.search(r"listed by (\S+)\)", look.text("find_styles", {"query": option(line, "Work").replace("_", " ")}))
        name = m.group(1) if m else ""
    js = style_json(look, name or "classical", option(line, "Mix"))
    return line, js


def check_apply(look, item):
    line, js = used(look)
    item("a building made with ArchStyle on the mass", bool(line) and len(buildings(look)) > 5, line)
    item("in Louis Kahn's style (the library's louis-kahn)", "louis-kahn" in chain(js), json.dumps(chain(js)))


def check_mix(look, item):
    line, js = used(look)
    item("a building made with ArchStyle", bool(line) and len(buildings(look)) > 5, line)
    mod, cc, hz = style_json(look, "modernist"), style_json(look, "chinese-courtyard"), style_json(look, "huizhou")
    bay = (js.get("proportion") or {}).get("bay")
    want = 0.7 * mod["proportion"]["bay"] + 0.3 * cc["proportion"]["bay"]
    item("70%% modernist, 30%% Chinese courtyard (the bay averaged so: %.2f m)" % want, bay is not None and abs(bay - want) < 0.05, "bay %s" % bay)
    item("the roof Huizhou's whole (%s)" % hz.get("roof"), (js.get("roof") or {}) == (hz.get("roof") or {}), json.dumps(js.get("roof")))


def check_work(look, item):
    line, js = used(look)
    item("a building made with ArchStyle", bool(line) and len(buildings(look)) > 5, line)
    work = option(line, "Work").replace("_", " ").lower()
    own = [i for i in chain(js) if i not in ("frank-lloyd-wright", "frank-lloyd-wright-late", "organic", "neutral")]
    ok = "frank-lloyd-wright" in " ".join(chain(js)) and (work == "fallingwater" or any(
        o.get("op") == "cantilever" for o in (js.get("massing") or {}).get("ops", [])))
    item("Wright's style with Fallingwater's own features (Work=Fallingwater, or its cantilevers written in)", ok,
         "%s work=%s own=%s ops=%s" % (chain(js), work, own, (js.get("massing") or {}).get("ops")))


def check_unknown(look, item):
    js = style_json(look, "hans-doellgast")
    a = js.get("about") or {}
    item("a style hans-doellgast in the document", bool(js) and "hans-doellgast" == (chain(js) or [""])[0], json.dumps(js)[:300])
    t = look.text("describe_style", {"name": "hans-doellgast"})
    item("kept in the document, not the library", "this document's own style" in t, t[:200])
    item("it inherits a movement of the library", len(chain(js)) >= 3, json.dumps(chain(js)))
    item("names in both languages, 2+ principles, a work with features", bool(a.get("name")) and bool(a.get("name_zh")) and len(a.get("principles") or []) >= 2
         and any((w.get("features") or []) for w in (a.get("works") or []) if "hans-doellgast" == (chain(js) or [""])[0]), json.dumps(a)[:600])
    lines = arch_style_lines(look)
    item("a building made in it", any(option(l, "Style").lower() in ("hans-doellgast",) for l, _ in lines) and len(buildings(look)) > 5,
         json.dumps([l for l, _ in lines]))


def check_image(look, item):
    lines = arch_style_lines(look)
    own = [option(l, "Style") for l, _ in lines]
    item("a building made with ArchStyle", bool(lines) and len(buildings(look)) > 5, json.dumps([l for l, _ in lines]))
    sid = own[-1] if own else ""
    js = style_json(look, sid) if sid else {}
    t = look.text("describe_style", {"name": sid}) if sid else ""
    item("in a style of the document's (written from the picture)", "this document's own style" in t, t[:200])
    truth = json.load(open(os.path.join(ct.TASKS, "s49_05_image.truth.json")))
    p, c = js.get("proportion") or {}, js.get("composition") or {}
    item("storey height within 15%% of the picture's (%.2f m)" % truth["storey"], p.get("typical_height") and abs(p["typical_height"] / truth["storey"] - 1) < 0.15,
         json.dumps(p))
    item("bay within 25%% of the picture's (%.2f m)" % truth["bay"], p.get("bay") and abs(p["bay"] / truth["bay"] - 1) < 0.25, json.dumps(p))
    item("windows punched, on an axis (as the picture)", str(c.get("window", "")).startswith("punched") and c.get("symmetry") is True, json.dumps(c))
    item("window-to-wall within 0.08 of the picture's (%.2f)" % truth["window_ratio"],
         c.get("window_ratio") is not None and abs(c["window_ratio"] - truth["window_ratio"]) < 0.08, json.dumps(c))
    r = (js.get("roof") or {}).get("type", "flat")
    item("a pitched roof (the picture shows one)", r not in ("flat", "flat-top"), r)


ct.CHECKS = {
    "s49_01_apply": check_apply,
    "s49_02_mix": check_mix,
    "s49_03_work": check_work,
    "s49_04_unknown": check_unknown,
    "s49_05_image": check_image,
}


def picture(style, out, sock):
    """A front elevation of a 24 x 10 m, 12.8 m mass in `style` (our own rendering), in an instance --prepare started
    (its watchdog on); the model is cleared first."""
    import shutil
    for line in ["SelAll", "Delete", "Box 0,0,0 24000,10000,0 12800", "SelAll", "ArchStyle Style=%s Masses=Hide" % style, "SelNone",
                 "SetView Front", "MaxViewport", "Rendered", "Grid ShowGrid=No ShowAxes=No", "ZoomExtents"]:
        text, err, _, _ = ct.one_call(sock, "run_command", {"command": line})
        if line.startswith("Grid"):
            ct.one_call(sock, "send_input", {"key": "Enter"})
    text, err, imgs, _ = ct.one_call(sock, "screenshot", {"view": "Front"})
    if imgs:
        shutil.copy(imgs[0], out)
    print("written" if imgs else "no picture: " + text[:300], out)


if __name__ == "__main__":
    if "--picture" in sys.argv:
        i = sys.argv.index("--picture")
        sk = sys.argv[sys.argv.index("--socket") + 1] if "--socket" in sys.argv else "/tmp/sf49f1.sock"
        picture(sys.argv[i + 1], sys.argv[i + 2], sk)
        sys.exit(0)
    if "--table" in sys.argv:
        import glob
        folder = sys.argv[sys.argv.index("--table") + 1]
        rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "s49_*.json")))]
        print("| 题 | 完成 | 判对的项 | 调用 / 预算 | 其中查文档 | 出错的调用 | 用时 s |")
        print("|---|---|---|---|---|---|---|")
        for r in rows:
            print("| %s | %s | %d / %d | %d / %s | %d | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["passed"], r["of"], r["calls"], r["budget"],
                                                                 r["doc_calls"], r["errors"], r["wall_seconds"]))
        sys.exit(0)
    sys.exit(ct.main())
