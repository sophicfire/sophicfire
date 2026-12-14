# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 66A (docs/commands/batch66_jewelry_language.md "66A"): the jewelry types and styles judged on their test pieces,
for the blind baseline. The jewelry counterpart of style_sheet_eval.py.

No app instance is needed: dnurbs_jewelry_previews (built with the app; no window, no socket, nothing of the user's
touched) makes every tile alone, in greys and with no name (--tiles), with style_fit and every jewelry measure beside it.
It runs as a child of this script with a time limit (killed by its own handle when over).

    python3 tools/eval/jewelry_sheet_eval.py --out DIR [--ids a,b,...]
        writes DIR/tiles/<id>__<piece>[__side].png and .json (fit, measures, grams, carats)
    python3 tools/eval/jewelry_sheet_eval.py --out DIR --blind-sets
        makes DIR/blind/<group>/<random>.png (the group's entries on their pieces, shuffled, renamed),
        DIR/blind/<group>/candidates.txt (the five names, no ids) and DIR/blind_key.json
    python3 tools/eval/jewelry_sheet_eval.py --out DIR --score ANSWERS.json
        the hit rate of a blind test's answers ({"<group>": {"<random>.png": "<name as in candidates.txt>", ...}}), the
        "told apart" share (an entry whose pictures all got one same answer that no other entry's picture got) and the
        confusions
    python3 tools/eval/jewelry_sheet_eval.py --out DIR --criteria
        the criteria pass rate, by entry and piece

Groups are the library's about.group (ring-types, other-types, periods, techniques: five close relatives each; card 66D's
entries in data/jewelry_styles/library/ add modern, designers, china and world).

Card 66B: --types does the same for the piece types JewelryPiece builds (data/jewelry/types; dnurbs_jewelry_pieces makes
each type's three views alone, in greys, no names), in TYPE_GROUPS: 66A's two type groups again (the before/after) and
harder groups of close relatives (three-stone and cluster, solitaire and tension and split shank, hoop and ear cuff ...).

    python3 tools/eval/jewelry_sheet_eval.py --types --out DIR [--ids a,b,...]
    python3 tools/eval/jewelry_sheet_eval.py --types --out DIR --blind-sets | --score ANSWERS.json | --criteria
Card 66D: --hard uses STYLE_GROUPS instead of the library's groups: the style library's hardest sets of close relatives
(periods with periods, the modern styles, wire and grain work across China, India and Europe, the Chinese crafts against
their general relatives, the world's closed settings and sheet and cast gold, each designer with the period it comes
from). A style may sit in more than one set.

    python3 tools/eval/jewelry_sheet_eval.py --hard --out DIR --blind-sets | --score ANSWERS.json | --criteria
Standard library only.
"""
import argparse
import json
import os
import random
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
LIB = os.path.join(ROOT, "data", "jewelry_styles")
TYPES = os.path.join(ROOT, "data", "jewelry", "types")
LIMIT_S = 900
# Card 66B: the blind groups of piece types (each a set of close relatives; a type may sit in more than one group).
TYPE_GROUPS = {
    "ring-types": ["solitaire", "halo", "three-stone", "eternity", "signet"],
    "other-types": ["bezel-pendant", "stud", "hoop", "drop", "bangle"],
    "close-rings": ["three-stone", "cluster", "solitaire", "tension", "split-shank", "crossover"],
    "close-bands": ["plain-band", "eternity", "eternity-half", "signet", "tennis"],
    "close-hoops": ["hoop", "ear-cuff", "open-cuff", "wide-cuff", "bangle", "collar"],
    "close-pendants": ["solitaire-pendant", "halo-pendant", "bezel-pendant", "tag", "enhancer", "brooch"],
}
# Card 66D: the style library's hard blind sets (each a set of close relatives; a style may sit in more than one).
STYLE_GROUPS = {
    "hard-periods": ["georgian", "victorian", "etruscan-revival", "edwardian", "art-deco"],
    "hard-modern": ["mid-century", "studio", "minimal", "brutalist", "organic"],
    "hard-wire-grain": ["cn-filigree-inlay", "cn-fine-filigree", "kundan", "granulation", "etruscan-revival"],
    "hard-china": ["cn-chasing", "repousse", "cn-gold-silver-inlay", "inlay", "cn-kingfisher", "mokume-gane"],
    "hard-world": ["polki", "georgian", "mokume-gane", "andean-sheet-gold", "akan-cast-gold"],
    "hard-designers-a": ["art-nouveau", "lalique", "art-deco", "templier", "retro", "belperron"],
    "hard-designers-b": ["mid-century", "schlumberger", "minimal", "peretti", "brutalist", "grima"],
    "hard-designers-c": ["studio", "art-smith", "calder", "organic", "brutalist"],
}
MODE = {"types": False, "hard": False}


def type_library():
    out = {}
    for name in sorted(os.listdir(TYPES)):
        if not name.endswith(".json") or name == "schema.json":
            continue
        with open(os.path.join(TYPES, name), encoding="utf-8") as f:
            d = json.load(f)
        about = dict(d.get("about", {}))
        if d.get("entry"):
            with open(os.path.join(LIB, d["entry"] + ".json"), encoding="utf-8") as f:
                e = json.load(f)
            about = {**e.get("about", {}), **about}
        d["about"] = about
        out[d["id"]] = d
    return out


def library():
    if MODE["types"]:
        return type_library()
    out = {}
    # Card 66A's entries, then (card 66D) the style library's periods, regions and designers in library/.
    for folder in (LIB, os.path.join(LIB, "library")):
        if not os.path.isdir(folder):
            continue
        for name in sorted(os.listdir(folder)):
            if not name.endswith(".json") or name == "schema.json":
                continue
            with open(os.path.join(folder, name), encoding="utf-8") as f:
                d = json.load(f)
            out[d["id"]] = d
    return out


def groups(lib):
    if MODE["types"]:
        return {k: [i for i in v if i in lib] for k, v in TYPE_GROUPS.items()}
    if MODE["hard"]:
        return {k: [i for i in v if i in lib] for k, v in STYLE_GROUPS.items()}
    g = {}
    for i, d in lib.items():
        g.setdefault(d["about"].get("group", "other"), []).append(i)
    return g


def run(args):
    tool = os.path.join(args.build, "dnurbs_jewelry_pieces" if MODE["types"] else "dnurbs_jewelry_previews")
    if not os.path.exists(tool):
        sys.exit("no %s: build it first (cd build && ninja %s)" % (tool, os.path.basename(tool)))
    ids = args.ids.split(",") if args.ids else sorted(library())
    out = os.path.join(args.out, "tiles")
    os.makedirs(out, exist_ok=True)
    p = subprocess.Popen([tool, "--tiles", out] + ids, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        text, _ = p.communicate(timeout=LIMIT_S)
    except subprocess.TimeoutExpired:
        p.kill()  # its own child, by its handle
        text, _ = p.communicate()
        print("the tiles took longer than %d s: stopped" % LIMIT_S)
    sys.stdout.write("".join(l + "\n" for l in text.splitlines() if not l.startswith(("qt.", "QFont"))))
    return 0 if p.returncode == 0 else 1


def blind_sets(args):
    lib = library()
    rng = random.Random(66)
    key = {}
    root = os.path.join(args.out, "blind")
    shutil.rmtree(root, ignore_errors=True)
    tiles = os.path.join(args.out, "tiles")
    for g, members in groups(lib).items():
        os.makedirs(os.path.join(root, g), exist_ok=True)
        items = []
        for i in members:
            for name in sorted(os.listdir(tiles)):
                if name.startswith(i + "__") and name.endswith(".png"):
                    items.append((i, name))
        rng.shuffle(items)
        key[g] = {}
        for n, (i, name) in enumerate(items):
            new = "p%02d_%04x.png" % (n + 1, rng.randrange(1 << 16))
            shutil.copy(os.path.join(tiles, name), os.path.join(root, g, new))
            piece = name[len(i) + 2:-4]
            key[g][new] = {"id": i, "name": lib[i]["about"]["name"], "piece": piece}
        names = sorted(lib[i]["about"]["name"] for i in members)
        with open(os.path.join(root, g, "candidates.txt"), "w", encoding="utf-8") as f:
            f.write("\n".join(names) + "\n")
    with open(os.path.join(args.out, "blind_key.json"), "w", encoding="utf-8") as f:
        json.dump(key, f, indent=1, ensure_ascii=False)
    print("blind sets in %s (%d groups, %d pictures)" % (root, len(key), sum(len(v) for v in key.values())))


def score(args):
    key = json.load(open(os.path.join(args.out, "blind_key.json"), encoding="utf-8"))
    answers = json.load(open(args.score, encoding="utf-8"))
    hits = total = 0
    out_groups = {}
    confusions = {}
    by_piece = {}
    for g, pics in key.items():
        got_by_entry = {}
        gh = gt = 0
        for name, truth in pics.items():
            got = (answers.get(g, {}) or {}).get(name, "")
            ok = got.strip().lower() == truth["name"].lower()
            gh += ok
            gt += 1
            got_by_entry.setdefault(truth["name"], []).append(got)
            piece = truth["piece"].split("__")[0]
            by_piece.setdefault(piece, [0, 0])
            by_piece[piece][0] += ok
            by_piece[piece][1] += 1
            if not ok and got:
                confusions[(truth["name"], got)] = confusions.get((truth["name"], got), 0) + 1
        # Told apart: all of an entry's pictures got one same answer, and no other entry's picture got that answer.
        apart = 0
        for e, gots in got_by_entry.items():
            same = len(set(gots)) == 1 and gots[0]
            others = {x for e2, g2 in got_by_entry.items() if e2 != e for x in g2}
            apart += bool(same and gots[0] not in others)
        out_groups[g] = {"hits": gh, "total": gt, "told_apart": apart, "entries": len(got_by_entry),
                         "per_entry": {e: [sum(1 for x in gots if x.strip().lower() == e.lower()), len(gots)] for e, gots in got_by_entry.items()}}
        hits += gh
        total += gt
    ta_ = sum(v["told_apart"] for v in out_groups.values())
    te = sum(v["entries"] for v in out_groups.values())
    res = {"hits": hits, "total": total, "rate": hits / total if total else 0, "told_apart": ta_, "entries": te,
           "groups": out_groups, "by_piece": by_piece,
           "confusions": sorted(([a, b, n] for (a, b), n in confusions.items()), key=lambda x: -x[2])}
    with open(os.path.join(args.out, "blind_score.json"), "w", encoding="utf-8") as f:
        json.dump(res, f, indent=1, ensure_ascii=False)
    print("blind: %d of %d (%.0f %%); told apart %d of %d" % (hits, total, 100 * res["rate"], ta_, te))
    for g, v in out_groups.items():
        print("  %-12s %2d/%2d  told apart %d/%d  %s" % (g, v["hits"], v["total"], v["told_apart"], v["entries"],
                                                         ", ".join("%s %d/%d" % (e, a, b) for e, (a, b) in sorted(v["per_entry"].items()))))
    for p, (h, n) in sorted(by_piece.items()):
        print("  %-9s %d/%d" % (p, h, n))
    for a, b, n in res["confusions"][:15]:
        print("  %s taken for %s x%d" % (a, b, n))


def criteria(args):
    lib = library()
    tiles = os.path.join(args.out, "tiles")
    passed = of = 0
    per = {}
    for name in sorted(os.listdir(tiles)):
        if not name.endswith(".json"):
            continue
        d = json.load(open(os.path.join(tiles, name), encoding="utf-8"))
        if d.get("side"):
            continue  # a type's second view is the same piece
        f = d.get("fit", {})
        per.setdefault(d["id"], []).append((d["piece"], f.get("passed", 0), f.get("of", 0)))
        passed += f.get("passed", 0)
        of += f.get("of", 0)
    print("criteria: %d of %d pass (%.0f %%)" % (passed, of, 100.0 * passed / of if of else 0))
    for g, members in groups(lib).items():
        for i in members:
            rows = per.get(i, [])
            print("  %-12s %-14s %s" % (g, i, "  ".join("%s %d/%d" % r for r in rows)))
    with open(os.path.join(args.out, "criteria.json"), "w", encoding="utf-8") as f:
        json.dump({"passed": passed, "of": of, "per": per}, f, indent=1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--build", default=os.path.join(ROOT, "build"))
    ap.add_argument("--ids")
    ap.add_argument("--blind-sets", action="store_true")
    ap.add_argument("--score")
    ap.add_argument("--criteria", action="store_true")
    ap.add_argument("--types", action="store_true", help="card 66B: the piece types JewelryPiece builds")
    ap.add_argument("--hard", action="store_true", help="card 66D: the style library's hard sets of close relatives")
    a = ap.parse_args()
    MODE["types"] = a.types
    MODE["hard"] = a.hard
    if a.blind_sets:
        return blind_sets(a)
    if a.score:
        return score(a)
    if a.criteria:
        return criteria(a)
    return run(a)


if __name__ == "__main__":
    sys.exit(main() or 0)
