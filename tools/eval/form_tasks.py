#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 61D (docs/commands/batch61_form_styles.md "61D"): AI scoring of form languages through MCP only, the 45G way
(tools/eval/comp_tasks.py, style_tasks.py): a language applied as said, two mixed, a designer followed, a sculptor
followed (an entrance sculpture), a designer the library lacks written and used, and a language read back from a picture.

Tasks are data/mcp/eval/form61/f61_*.json (id, prompt, setup, permission, time_limit, budget, reference). The prompts
never name the library's ids; the picture task's picture is our own (drawn by --picture from a language the prompt does
not name) and is never committed. The checks are here (CHECKS): they read the model and the document's languages
through their own MCP bridge and the AI's calls, not counted as the AI's.

The same commands as comp_tasks.py (one task at a time, one instance, the watchdog stops it above 1.5 GB, past the
time limit or after 90 s with no call):

  form_tasks.py --prepare TASK --socket /tmp/f61d.sock --app APP   fresh instance, the setup; prints the prompt
  form_tasks.py --call TOOL '{json}' --socket S                     one MCP call as the AI client makes it (logged)
  form_tasks.py --done TASK --socket S --save DIR                   judges quietly, stops the instance
  form_tasks.py --check TASK --socket S                             judges and prints the items
  form_tasks.py --stop --socket S
  form_tasks.py --reference TASK --app APP [...]                    the reference calls in a fresh instance, then the judge
  form_tasks.py --picture OUT.png --socket S                        draws the picture task's picture (our own rendering)
  form_tasks.py --table DIR
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import comp_tasks as ct  # noqa: E402
import evallib as ev  # noqa: E402

ct.TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "form61")
PICTURE = os.environ.get("DN61D_PICTURE", "/tmp/f61d_product.png")


def calls_ok(look):
    return [c for c in look.calls() if not c.get("error")]


def applied(look):
    """The form languages the AI made something in: (style, mix, result id, answer), oldest first."""
    out = []
    for c in calls_ok(look):
        a = c.get("args") or {}
        ans = c.get("answer", "")
        m = re.search(r"the result is object (\d+)", ans)
        if c.get("tool") == "intent" and a.get("op") == "form_style" and not a.get("dry_run") and m:
            style = a.get("style")
            style = json.dumps(style) if isinstance(style, dict) else (style or "")
            out.append((style, a.get("mix", ""), int(m.group(1)), ans))
        elif c.get("tool") == "run_command" and re.match(r"\s*-?FormStyle\b", a.get("command", "")) and m:
            line = a.get("command", "")
            st = re.search(r"\bStyle=(\S+)", line)
            mx = re.search(r"\bMix=(\S+)", line)
            out.append((st.group(1) if st else "", mx.group(1).replace(":", " ") if mx else "", int(m.group(1)), ans))
        elif c.get("tool") == "intent" and a.get("op") == "mass":
            lm = re.search(r"form language (\S+)", ans)
            om = re.search(r"object (\d+)", ans)
            if lm and om:
                out.append((lm.group(1), "", int(om.group(1)), ans))
    return out


def style_json(look, name, mix=""):
    args = {"kind": "form", "name": name, "format": "json"}
    if name.strip().startswith("{"):
        args = {"kind": "form", "style": name, "format": "json"}
    if mix:
        args["mix"] = mix
    t = look.text("describe_style", args)
    try:
        return json.loads(t)
    except ValueError:
        return {}


def chain(js):
    return (js.get("_chain") or []) + (js.get("_mixed") or [])


def fit(look, oid, style):
    """(passed, total) of style_fit for that language on the object."""
    t = look.text("check", {"ids": [oid], "checks": ["style_fit"], "style": style, "kind": "form"})
    m = re.search(r"(\d+) of (\d+) criteria of", t)
    return (int(m.group(1)), int(m.group(2))) if m else (0, 0)


def exists(look, oid):
    return any(o.get("id") == oid for o in look.scene())


def check_apply(look, item):
    a = applied(look)
    item("a solid made in a form language", bool(a), json.dumps([x[:3] for x in a]))
    style, mix, oid, _ = a[-1] if a else ("", "", 0, "")
    js = style_json(look, style, mix) if style else {}
    item("restrained industrial (the library's restrained-industrial, or its child dieter-rams)",
         "restrained-industrial" in chain(js), json.dumps(chain(js)))
    p, n = fit(look, oid, "restrained-industrial") if oid else (0, 0)
    item("style_fit restrained-industrial on the result: at least 4 of 5", n >= 4 and p >= n - 1, "%d of %d" % (p, n))


def check_mix(look, item):
    a = applied(look)
    item("the blob made in a form language", bool(a), json.dumps([x[:3] for x in a]))
    style, mix, oid, ans = a[-1] if a else ("", "", 0, "")
    js = style_json(look, style, mix) if style else {}
    ch = chain(js)
    item("streamline is the base (70%)", bool(ch) and ("streamline" in ch[:2] or style == "streamline"), "%s mix=%s chain=%s" % (style, mix, ch))
    w = re.search(r"biomechanical[ :]+([0-9.]+)", mix or "")
    ok = bool(w) and 0.2 <= float(w.group(1)) <= 0.4
    if not ok and "biomechanical" in ch:  # a language of its own written with the mix
        name = (js.get("about") or {}).get("name", "")
        ok = "30% Biomechanical" in name or "30%" in name
    item("biomechanical mixed in at about 30%", ok, "mix=%s name=%s" % (mix, (js.get("about") or {}).get("name")))
    item("the mechanical part shows: an operation of biomechanical's in the run", "(biomechanical)" in ans or "rib" in ans, ans[:400])


def check_designer(look, item):
    a = applied(look)
    item("a solid made in a form language", bool(a), json.dumps([x[:3] for x in a]))
    style, mix, oid, _ = a[-1] if a else ("", "", 0, "")
    js = style_json(look, style, mix) if style else {}
    item("in Dieter Rams's manner (the library's dieter-rams)", "dieter-rams" in chain(js), json.dumps(chain(js)))
    p, n = fit(look, oid, "dieter-rams") if oid else (0, 0)
    item("style_fit dieter-rams: all but one or better", n >= 3 and p >= n - 1, "%d of %d" % (p, n))


def check_sculptor(look, item):
    a = applied(look)
    item("something made in a form language", bool(a), json.dumps([x[:3] for x in a]))
    style, mix, oid, _ = a[-1] if a else ("", "", 0, "")
    js = style_json(look, style, mix) if style else {}
    item("in Richard Serra's manner (the library's steel-band, or one under it)", "steel-band" in chain(js), json.dumps(chain(js)))
    o = next((x for x in look.scene() if x.get("id") == oid), {})
    box = o.get("box") or o.get("size") or {}
    h = 0
    if isinstance(box, dict) and box.get("min") and box.get("max"):
        h = box["max"][2] - box["min"][2]
    elif isinstance(o.get("size"), list) and len(o["size"]) == 3:
        h = o["size"][2]
    item("an entrance sculpture's height (3 to 6.5 m)", 3000 <= h <= 6500, "height %s (%s)" % (h, json.dumps(o)[:300]))
    p, n = fit(look, oid, "steel-band") if oid else (0, 0)
    item("style_fit steel-band: all but one or better", n >= 3 and p >= n - 1, "%d of %d" % (p, n))


def check_unknown(look, item):
    js = style_json(look, "eva-zeisel")
    a = js.get("about") or {}
    ch = js.get("_chain") or []
    item("a language eva-zeisel in the document", bool(js) and (ch or [""])[0] == "eva-zeisel", json.dumps(js)[:300])
    t = look.text("describe_style", {"kind": "form", "name": "eva-zeisel"})
    item("kept in the document, not the library", "this document's own form language" in t, t[:200])
    item("it inherits a library language", len(ch) >= 3, json.dumps(ch))
    rec = ((js.get("recognition") or {}).get("criteria") or [])
    item("names in both languages, 2+ principles, a work with features, 3+ criteria",
         bool(a.get("name")) and bool(a.get("name_zh")) and len(a.get("principles") or []) >= 2 and
         any((w.get("features") or []) for w in (a.get("works") or [])) and len(rec) >= 3, json.dumps(a)[:500])
    used = [x for x in applied(look) if "eva-zeisel" in x[0]]
    item("solid 1 made in it", bool(used), json.dumps([x[:3] for x in applied(look)]))


def check_image(look, item):
    own = [c for c in calls_ok(look) if c.get("tool") in ("reference_image",) and (c.get("args") or {}).get("op") == "form_style"]
    item("the picture read with reference_image op=form_style (or by eye and written)", bool(own) or bool(style_json(look, "from-picture")), "")
    js = style_json(look, "from-picture")
    t = look.text("describe_style", {"kind": "form", "name": "from-picture"})
    item("a language from-picture in the document", "this document's own form language" in t, t[:200])
    p = (js.get("massing") or {}).get("proportion") or []
    ratios = []
    for i in range(len(p)):
        for j in range(len(p)):
            if i != j and p[j]:
                ratios.append(p[i] / p[j])
    item("the picture's long-to-short ratio (3.33) kept within 20%", any(abs(r / 3.333 - 1) < 0.2 for r in ratios), json.dumps(p))
    e = js.get("edges") or {}
    item("rounded edges (as the picture)", e.get("kind") in ("fillet", "mixed") and (e.get("tiers") or 0) >= 1, json.dumps(e))
    ops = [o.get("op") for o in ((js.get("sequence") or {}).get("ops") or [])]
    item("a split line (as the picture)", "groove" in ops or (js.get("seams") or {}).get("density") not in (None, "none"), json.dumps(ops))
    used = [x for x in applied(look) if "from-picture" in x[0]]
    item("solid 1 made in it", bool(used), json.dumps([x[:3] for x in applied(look)]))


ct.CHECKS = {
    "f61_01_apply": check_apply,
    "f61_02_mix": check_mix,
    "f61_03_designer": check_designer,
    "f61_04_sculptor": check_sculptor,
    "f61_05_unknown": check_unknown,
    "f61_06_image": check_image,
}


def picture(out, sock):
    """A front view of a 120 x 40 x 36 box in a language the prompt does not name (our own rendering)."""
    import shutil
    for line in ["SelAll", "Delete", "Box 0,0,0 120,40,0 36"]:
        ct.one_call(sock, "run_command", {"command": line})
    text, err, _, _ = ct.one_call(sock, "intent", {"op": "form_style", "id": 1, "style": "restrained-industrial"})
    print(text[:300])
    for line in ["SelNone", "SetView Front", "MaxViewport", "Rendered", "Grid ShowGrid=No ShowAxes=No", "ZoomExtents"]:
        ct.one_call(sock, "run_command", {"command": line})
        if line.startswith("Grid"):
            ct.one_call(sock, "send_input", {"key": "Enter"})
    text, err, imgs, _ = ct.one_call(sock, "screenshot", {"view": "Front"})
    if imgs:
        shutil.copy(imgs[0], out)
    print("written" if imgs else "no picture: " + text[:300], out)


if __name__ == "__main__":
    if "--picture" in sys.argv:
        i = sys.argv.index("--picture")
        sk = sys.argv[sys.argv.index("--socket") + 1] if "--socket" in sys.argv else "/tmp/f61d.sock"
        picture(sys.argv[i + 1], sk)
        sys.exit(0)
    if "--table" in sys.argv:
        import glob
        folder = sys.argv[sys.argv.index("--table") + 1]
        rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "f61_*.json")))]
        print("| 题 | 完成 | 判对的项 | 调用 / 预算 | 其中查文档 | 出错的调用 | 用时 s |")
        print("|---|---|---|---|---|---|---|")
        for r in rows:
            print("| %s | %s | %d / %d | %d / %s | %d | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["passed"], r["of"], r["calls"], r["budget"],
                                                                 r["doc_calls"], r["errors"], r["wall_seconds"]))
        sys.exit(0)
    sys.exit(ct.main())
