# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 66G (docs/commands/batch66_jewelry_language.md "66G"): working back from pictures of a piece to the call that
makes it. A set of pieces (a type in a style, with its stone and metal) is drawn from three views side by side, in greys,
with nothing written (dnurbs_jewelry_pieces --views; no app instance, nothing of the user's touched), shuffled and renamed.
A judge (a fresh AI client given only the pictures, the guide's method and the names to choose from) answers each with
the JewelryPiece call it would make; --score says how often the type and the style came back right.

    python3 tools/eval/jewelry_from_pictures.py --out DIR [--build BUILD]
        DIR/pictures/<random>.png, DIR/names.txt (the 26 types and 35 styles, names only), DIR/key.json
    python3 tools/eval/jewelry_from_pictures.py --out DIR --score ANSWERS.json
        ANSWERS.json: {"<random>.png": {"type": "<type id>", "style": "<style id or none>"}, ...}

The pictures are our own renders of our own builders (never photographs, never committed). Standard library only.
"""
import argparse
import json
import os
import random
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
LIMIT_S = 300  # one piece

# Twenty pieces: each of the common types once or twice, in styles across the library (some plain).
PIECES = [
    ("solitaire", "", "Centre=6.5"),
    ("three-stone", "art-deco", "Centre=6.4 Metal=Pt950"),
    ("halo", "victorian", "Centre=6"),
    ("eternity", "", ""),
    ("signet", "mokume-gane", ""),
    ("stud", "filigree", ""),
    ("drop", "georgian", ""),
    ("hoop", "granulation", ""),
    ("bangle", "cn-gold-silver-inlay", ""),
    ("bezel-pendant", "lalique", ""),
    ("solitaire", "edwardian", "Centre=6"),
    ("cluster", "", ""),
    ("bezel-pendant", "art-nouveau", ""),
    ("stud", "", ""),
    ("three-stone", "retro", ""),
    ("bangle", "pierced", ""),
    ("halo-pendant", "", ""),
    ("signet", "cn-chasing", ""),
    ("solitaire", "templier", ""),
    ("bezel-pendant", "akan-cast-gold", ""),
]


def tool(build):
    for name in ("dnurbs_jewelry_pieces",):
        p = os.path.join(build, name)
        if os.path.exists(p):
            return p
    sys.exit("no dnurbs_jewelry_pieces in " + build)


def names():
    types, styles = [], []
    for d, out in ((os.path.join(ROOT, "data", "jewelry", "types"), types),):
        for f in sorted(os.listdir(d)):
            if f.endswith(".json") and f != "schema.json":
                j = json.load(open(os.path.join(d, f)))
                a = j.get("about", {})
                out.append((j["id"], a.get("name", j["id"])))
    for d in (os.path.join(ROOT, "data", "jewelry_styles"), os.path.join(ROOT, "data", "jewelry_styles", "library")):
        for f in sorted(os.listdir(d)):
            if f.endswith(".json") and f != "schema.json":
                j = json.load(open(os.path.join(d, f)))
                a = j.get("about", {})
                if a.get("kind") == "style":
                    styles.append((j["id"], a.get("name", j["id"])))
    return types, styles


def make(out, build):
    exe = tool(build)
    pics = os.path.join(out, "pictures")
    os.makedirs(pics, exist_ok=True)
    rng = random.Random(66)
    key = {}
    tags = rng.sample(range(1000, 9999), len(PIECES))
    for (t, s, extra), tag in zip(PIECES, tags):
        name = "p%d.png" % tag
        args = [exe, "--views", os.path.join(pics, name), t] + (["Style=" + s] if s else []) + extra.split()
        proc = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        try:
            text, _ = proc.communicate(timeout=LIMIT_S)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.communicate()
            print("  %s / %s: over %d s, skipped" % (t, s or "plain", LIMIT_S))
            continue
        print("  " + text.strip().splitlines()[-1] if text.strip() else "  (no output)")
        key[name] = {"type": t, "style": s or "none"}
    types, styles = names()
    with open(os.path.join(out, "names.txt"), "w") as f:
        f.write("TYPES (id: name)\n")
        for i, n in types:
            f.write("%s: %s\n" % (i, n))
        f.write("\nSTYLES (id: name; or none for a plain piece)\n")
        for i, n in styles:
            f.write("%s: %s\n" % (i, n))
    json.dump(key, open(os.path.join(out, "key.json"), "w"), indent=1)
    print("%d pictures in %s" % (len(key), pics))


def score(out, answers):
    key = json.load(open(os.path.join(out, "key.json")))
    ans = json.load(open(answers))
    t = s = both = 0
    rows = []
    for name, k in sorted(key.items()):
        a = ans.get(name, {})
        tok = a.get("type") == k["type"]
        sok = (a.get("style") or "none") == k["style"]
        t += tok
        s += sok
        both += tok and sok
        rows.append("  %s  %-14s %-22s -> %-14s %-22s %s%s" % (name, k["type"], k["style"], a.get("type"), a.get("style"), "T" if tok else "-", "S" if sok else "-"))
    n = len(key)
    print("\n".join(rows))
    print("type %d/%d (%.0f %%), style %d/%d (%.0f %%), both %d/%d (%.0f %%)" % (t, n, 100.0 * t / n, s, n, 100.0 * s / n, both, n, 100.0 * both / n))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--build", default=os.path.join(ROOT, "build"))
    ap.add_argument("--score")
    a = ap.parse_args()
    if a.score:
        score(a.out, a.score)
    else:
        make(a.out, a.build)


if __name__ == "__main__":
    main()
