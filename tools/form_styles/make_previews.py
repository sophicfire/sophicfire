# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 61E (docs/commands/batch61_form_styles.md "61E"): makes the form languages' ready-made preview pictures,
data/form_styles/previews/<id>.png and <id>.json, the Form language window shows instead of making every ticked language.

Each language is run on the long test box (120 x 40 x 24 mm) and drawn as one tile of the comparison sheet by
dnurbs_form_previews (built with the app; OCCT's fillets linked in as the app has them; no window, no socket, nothing of
the user's touched). Several of those run side by side, a share of the languages each, so all of them take about as long
as the slowest few. The JSON beside each picture keeps the hash of the language's JSON it was made from; the test
form61e_previews_fresh fails when a language changed and its picture did not ("re-run make_previews.py").

    python3 tools/form_styles/make_previews.py                 every language whose picture is missing or out of date
    python3 tools/form_styles/make_previews.py --all           every language
    python3 tools/form_styles/make_previews.py ID [ID ...]     these
    options: --build DIR (default build), --jobs N (default: the cores, at most 8), --contact OUT.png (all pictures on one
    sheet, for looking at them; not committed), --slow F (card 61F: a machine busy with other work: each language's time
    limits stretched F times, 1 to 6, so slow steps are not dropped from the pictures)

    --set (card FORMUSE): the preview set instead, each language on the other bases (a tube, a blob, a SectionCage shell
    base): <id>@<shape>.png and .json, missing or out of date ones (with --all every one)

Rebuild the app afterwards (the pictures are built into it).
"""
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "data", "form_styles", "previews")
LIMIT_S = 600  # one worker's share; a language gives up after 25 s itself
SET_SHAPES = ("tube", "blob", "shell")  # card FORMUSE: core/FormPreviews.h kSetShapes


def main(argv):
    build, jobs, contact, every, ids, set_mode = os.path.join(ROOT, "build"), min(8, os.cpu_count() or 4), None, False, [], False
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--build":
            build, i = argv[i + 1], i + 1
        elif a == "--jobs":
            jobs, i = max(1, int(argv[i + 1])), i + 1
        elif a == "--contact":
            contact, i = argv[i + 1], i + 1
        elif a == "--slow":
            os.environ["DNURBS_PREVIEW_TIME_FACTOR"], i = argv[i + 1], i + 1
        elif a == "--all":
            every = True
        elif a == "--set":
            set_mode = True
        else:
            ids.append(a)
        i += 1
    tool = os.path.join(build, "dnurbs_form_previews")
    if not os.path.exists(tool):
        sys.exit("no %s: build it first (cd build && ninja dnurbs_form_previews)" % tool)
    os.makedirs(OUT, exist_ok=True)
    hashes = {}
    for line in subprocess.check_output([tool, "--hashes"], text=True, timeout=120).splitlines():
        parts = line.split()
        if len(parts) == 2:
            hashes[parts[0]] = parts[1]
    # Pictures of languages no longer in the library go.
    for name in sorted(os.listdir(OUT)):
        stem, ext = os.path.splitext(name)
        lid, _, shape = stem.partition("@")
        if ext in (".png", ".json") and (lid not in hashes or (shape and shape not in SET_SHAPES)):
            os.remove(os.path.join(OUT, name))
            print("removed %s (no such language now)" % name)
    if set_mode:
        return make_set(tool, hashes, ids, every, jobs)
    if not ids:
        for lid, h in sorted(hashes.items()):
            meta = os.path.join(OUT, lid + ".json")
            fresh = False
            if not every and os.path.exists(meta) and os.path.exists(os.path.join(OUT, lid + ".png")):
                try:
                    with open(meta, encoding="utf-8") as f:
                        fresh = json.load(f).get("hash") == h
                except (OSError, ValueError):
                    fresh = False
            if not fresh:
                ids.append(lid)
    if not ids:
        print("every picture is fresh (%d languages); --all makes them again" % len(hashes))
    else:
        jobs = min(jobs, len(ids))
        shares = [ids[k::jobs] for k in range(jobs)]
        print("making %d pictures with %d workers..." % (len(ids), jobs))
        t0 = time.time()
        procs = [subprocess.Popen([tool, OUT] + share, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) for share in shares]
        bad = 0
        for p in procs:
            try:
                out, _ = p.communicate(timeout=LIMIT_S * float(os.environ.get("DNURBS_PREVIEW_TIME_FACTOR", "1")))
            except subprocess.TimeoutExpired:
                p.kill()  # this run's own worker, by its handle
                out, _ = p.communicate()
                bad += 1
            sys.stdout.write(out)
            bad += p.returncode != 0
        print("done in %.1f s%s" % (time.time() - t0, "" if not bad else " (%d workers had problems: see above)" % bad))
        if bad:
            return 1
    if contact:
        subprocess.check_call([tool, "--contact", contact, OUT], timeout=120)
        print("contact sheet: %s" % contact)
    print("rebuild the app (cd build && ninja) so it has the new pictures")
    return 0


def make_set(tool, hashes, given, every, jobs):
    """Card FORMUSE: the preview set, each (language, shape) whose picture is missing or out of date."""
    work = []  # (shape, id)
    for shape in SET_SHAPES:
        for lid, h in sorted(hashes.items()):
            if given and lid not in given:
                continue
            meta = os.path.join(OUT, "%s@%s.json" % (lid, shape))
            fresh = False
            if not every and os.path.exists(meta) and os.path.exists(meta[:-5] + ".png"):
                try:
                    with open(meta, encoding="utf-8") as f:
                        fresh = json.load(f).get("hash") == h
                except (OSError, ValueError):
                    fresh = False
            if not fresh:
                work.append((shape, lid))
    if not work:
        print("every picture of the set is fresh; --all makes them again")
        return 0
    # One worker a share of one shape's languages (the tool makes a shape once and runs each language on it).
    shares = []
    for shape in SET_SHAPES:
        lids = [lid for sh, lid in work if sh == shape]
        if not lids:
            continue
        k = max(1, min(len(lids), jobs // len(SET_SHAPES) or 1))
        shares += [(shape, lids[i::k]) for i in range(k)]
    print("making %d pictures of the set with %d workers..." % (len(work), len(shares)))
    t0 = time.time()
    bad = 0
    running = []
    pending = list(shares)
    while pending or running:
        while pending and len(running) < jobs:
            shape, lids = pending.pop(0)
            running.append(subprocess.Popen([tool, "--set", OUT, shape] + lids, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True))
        p = running.pop(0)
        try:
            out, _ = p.communicate(timeout=LIMIT_S * float(os.environ.get("DNURBS_PREVIEW_TIME_FACTOR", "1")))
        except subprocess.TimeoutExpired:
            p.kill()  # this run's own worker, by its handle
            out, _ = p.communicate()
            bad += 1
        sys.stdout.write(out)
        bad += p.returncode != 0
    print("done in %.1f s%s" % (time.time() - t0, "" if not bad else " (%d workers had problems: see above)" % bad))
    print("rebuild the app (cd build && ninja) so it has the new pictures")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
