# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 61F (docs/commands/batch61_form_styles.md "61F"): how far apart the form languages come out, pair by pair.

Every language is run on the four test shapes (box, cylinder, blob, tube) by dnurbs_form_previews --measure (a picture and
every style_fit measure for each), then each pair is compared two ways:
  - geometry: the measures (radii, fillet tiers, slots and holes, recesses, seams, proportions, symmetry, pieces, segment
    counts ...), each brought to one scale (counts and ratios on a log scale, then over the measure's spread across all
    the languages), the mean difference over the measures (one measure counts at most 3), averaged over the shapes;
  - pictures: the drawings (caption cut off) in grey, 48 x 48, the ink that differs over the ink there is (0 the same
    picture, 1 nothing in common), averaged over the shapes.
distinctness = half of each, each over its median across all pairs of the reference run (1: a typical pair). The closest
pairs are listed; a pair under --close (0.6) is too close: rewrite one of the two, or write why it stays in
tools/form_styles/close_pairs.json (read by default; --allow FILE for another).

    python3 tools/form_styles/distinctness.py run OUTDIR [--build DIR] [--jobs N] [--shapes box,cylinder,...] [ids ...]
    python3 tools/form_styles/distinctness.py report OUTDIR [--norm NORM.json] [--save-norm NORM.json] [--top 15]
                                                     [--md OUT.md] [--json OUT.json]
`run` makes OUTDIR/<id>_<shape>.png|json (one process a language and shape, each killed by its own handle after 240 s,
times DNURBS_PREVIEW_TIME_FACTOR when that is set for a busy machine);
`report` reads them. --norm takes the scales and medians from an earlier run (so before and after compare on one ruler).
Nothing here is committed output: OUTDIR is a scratch folder.
"""
import json
import math
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
SHAPES = ["box", "cylinder", "blob", "tube"]
LIMIT_S = 240
# Measures read on a log scale (counts and ratios that grow without bound).
LOG = {"elongation", "flatness", "upright", "face_count", "pits", "bosses", "pieces", "repeat", "slab_levels", "creases", "seam_lines",
       "through_holes", "recesses", "chamfers", "bands", "dips", "fillet_tiers", "symmetry_planes", "feature_lines"}
CAP = 3.0


def ids_of(build):
    out = subprocess.check_output([os.path.join(build, "dnurbs_form_previews"), "--hashes"], text=True, timeout=120)
    return [line.split()[0] for line in out.splitlines() if line.strip()]


def run(argv):
    out, build, jobs, shapes, ids = None, os.path.join(ROOT, "build"), 6, list(SHAPES), []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--build":
            build, i = argv[i + 1], i + 1
        elif a == "--jobs":
            jobs, i = int(argv[i + 1]), i + 1
        elif a == "--shapes":
            shapes, i = argv[i + 1].split(","), i + 1
        elif out is None:
            out = a
        else:
            ids.append(a)
        i += 1
    os.makedirs(out, exist_ok=True)
    tool = os.path.join(build, "dnurbs_form_previews")
    ids = ids or ids_of(build)
    todo = [(lid, sh) for sh in shapes for lid in ids]
    running = []
    t0 = time.time()
    slow = float(os.environ.get("DNURBS_PREVIEW_TIME_FACTOR", "1"))
    while todo or running:
        while todo and len(running) < jobs:
            lid, sh = todo.pop(0)
            p = subprocess.Popen([tool, "--measure", out, sh, lid], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            running.append((p, lid, sh, time.time()))
        still = []
        for p, lid, sh, st in running:
            if p.poll() is not None:
                sys.stdout.write(p.stdout.read())
            elif time.time() - st > LIMIT_S * slow:
                p.kill()  # this run's own worker, by its handle
                p.wait()
                print("%s %s: killed after %d s" % (lid, sh, LIMIT_S * slow))
            else:
                still.append((p, lid, sh, st))
        running = still
        sys.stdout.flush()
        time.sleep(0.3)
    print("done in %.0f s" % (time.time() - t0))


def thumbs(outdir, build):
    tool = os.path.join(build, "dnurbs_form_previews")
    res = {}
    for line in subprocess.check_output([tool, "--thumbs", outdir], text=True, timeout=300).splitlines():
        parts = line.split()
        if len(parts) > 10:
            res[parts[0][:-4]] = [int(x) for x in parts[1:]]
    return res


def picdiff(a, b):
    sa, sb = sum(a), sum(b)
    if sa + sb == 0:
        return 0.0
    return sum(abs(x - y) for x, y in zip(a, b)) / float(sa + sb)


def load(outdir):
    data = {}
    for name in os.listdir(outdir):
        if not name.endswith(".json"):
            continue
        stem = name[:-5]
        lid, _, sh = stem.rpartition("_")
        if sh not in SHAPES:
            continue
        try:
            with open(os.path.join(outdir, name), encoding="utf-8") as f:
                j = json.load(f)
        except (OSError, ValueError):
            continue
        data.setdefault(lid, {})[sh] = j.get("measures") if j.get("made") else None
    return data


def tr(m, v):
    return math.log(1 + max(v, 0)) if m in LOG else v


def report(argv):
    outdir, build, norm_in, norm_out, top, md, js, allow = None, os.path.join(ROOT, "build"), None, None, 15, None, None, {}
    close = 0.6
    # The pairs that stay close, each with why (tools/form_styles/close_pairs.json); --allow FILE reads another.
    if os.path.exists(os.path.join(HERE, "close_pairs.json")):
        with open(os.path.join(HERE, "close_pairs.json"), encoding="utf-8") as f:
            allow = json.load(f)
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ("--norm", "--save-norm", "--top", "--md", "--json", "--build", "--close", "--allow"):
            v = argv[i + 1]
            i += 1
            if a == "--norm":
                norm_in = v
            elif a == "--save-norm":
                norm_out = v
            elif a == "--top":
                top = int(v)
            elif a == "--md":
                md = v
            elif a == "--json":
                js = v
            elif a == "--build":
                build = v
            elif a == "--close":
                close = float(v)
            elif a == "--allow":
                with open(v, encoding="utf-8") as f:
                    allow = json.load(f)
        else:
            outdir = a
        i += 1
    data = load(outdir)
    pics = thumbs(outdir, build)
    ids = sorted(data)
    names = sorted({m for lid in ids for sh in data[lid] for m in (data[lid][sh] or {})})
    if norm_in:
        with open(norm_in, encoding="utf-8") as f:
            norm = json.load(f)
    else:
        norm = {"spread": {}}
        for m in names:
            vals = [tr(m, data[lid][sh][m]) for lid in ids for sh in data[lid] if data[lid][sh] and m in data[lid][sh]]
            if len(vals) < 2:
                continue
            mu = sum(vals) / len(vals)
            sd = math.sqrt(sum((x - mu) ** 2 for x in vals) / len(vals))
            norm["spread"][m] = max(sd, 1e-3)
    spread = norm["spread"]
    rows = []
    for x in range(len(ids)):
        for y in range(x + 1, len(ids)):
            a, b = ids[x], ids[y]
            gs, ps, shown = [], [], []
            for sh in SHAPES:
                ma, mb = data[a].get(sh), data[b].get(sh)
                if ma is None and mb is None:
                    continue
                if ma is None or mb is None:
                    gs.append(1.0)
                else:
                    ds = []
                    for m, sd in spread.items():
                        if m in ma and m in mb:
                            ds.append(min(abs(tr(m, ma[m]) - tr(m, mb[m])) / sd, CAP))
                        elif (m in ma) != (m in mb):
                            ds.append(1.0)
                    gs.append(sum(ds) / len(ds) if ds else 0)
                pa, pb = pics.get("%s_%s" % (a, sh)), pics.get("%s_%s" % (b, sh))
                if pa and pb:
                    ps.append(picdiff(pa, pb))
                    shown.append(sh)
            if not gs:
                continue
            rows.append({"a": a, "b": b, "geometry": sum(gs) / len(gs), "picture": sum(ps) / len(ps) if ps else 1.0,
                         "picture_box": picdiff(pics["%s_box" % a], pics["%s_box" % b]) if ("%s_box" % a) in pics and ("%s_box" % b) in pics else None})
    if "gmed" not in norm:
        gm = sorted(r["geometry"] for r in rows)
        pm = sorted(r["picture"] for r in rows)
        norm["gmed"], norm["pmed"] = gm[len(gm) // 2], pm[len(pm) // 2]
    for r in rows:
        r["distinctness"] = 0.5 * r["geometry"] / norm["gmed"] + 0.5 * r["picture"] / norm["pmed"]
    rows.sort(key=lambda r: r["distinctness"])
    if norm_out:
        with open(norm_out, "w", encoding="utf-8") as f:
            json.dump(norm, f, indent=1)
    lines = ["| # | pair | distinctness | geometry | picture | |", "|---|---|---|---|---|---|"]
    for k, r in enumerate(rows[:top]):
        key = "%s|%s" % (r["a"], r["b"])
        flag = "too close" if r["distinctness"] < close else ""
        if flag and key in allow:
            flag = "stays close: " + allow[key]
        lines.append("| %d | %s / %s | %.2f | %.2f | %.2f | %s |" % (k + 1, r["a"], r["b"], r["distinctness"], r["geometry"], r["picture"], flag))
    text = "\n".join(lines)
    print(text)
    under = [r for r in rows if r["distinctness"] < close and "%s|%s" % (r["a"], r["b"]) not in allow]
    print("\n%d languages, %d pairs; median geometry %.3f, picture %.3f; %d pairs under %.2f" % (len(ids), len(rows), norm["gmed"], norm["pmed"], len(under), close))
    missing = [(lid, sh) for lid in ids for sh in SHAPES if data[lid].get(sh, 0) is None]
    if missing:
        print("not made: " + ", ".join("%s on %s" % m for m in missing))
    if md:
        with open(md, "w", encoding="utf-8") as f:
            f.write(text + "\n")
    if js:
        with open(js, "w", encoding="utf-8") as f:
            json.dump(rows, f, indent=1)
    return 0


def main(argv):
    if not argv or argv[0] not in ("run", "report"):
        print(__doc__)
        return 2
    return run(argv[1:]) if argv[0] == "run" else report(argv[1:])


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]) or 0)
