# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 66A (docs/commands/batch66_jewelry_language.md "66A"): makes the jewelry types' and styles' ready-made preview
pictures, data/jewelry_styles/previews/<id>.png and <id>.json, that the Jewelry window shows instead of making every ticked
entry.

A style is made on the four test pieces (a US 7 ring with a 6.5 mm round centre, a 20 mm pendant, a pair of 12 mm
earrings, a 60 mm bangle) and drawn 2 x 2, a type on its own piece from two sides, no names on them, by
dnurbs_jewelry_previews (built with the app; no window, no socket, nothing of the user's touched). Several of those run
side by side, a share of the entries each. The JSON beside each picture keeps the criteria passed on each piece, the
weight and carats, and the hash of the entry's JSON (its parents laid under it) it was made from; the test
jewelry66a_previews_fresh fails when an entry changed and its picture did not ("re-run make_previews.py").

    python3 tools/jewelry_styles/make_previews.py                 every entry whose picture is missing or out of date
    python3 tools/jewelry_styles/make_previews.py --all           every entry
    python3 tools/jewelry_styles/make_previews.py ID [ID ...]     these
    options: --build DIR (default build), --jobs N (default: the cores, at most 8), --contact OUT.png (pictures on one
    sheet, for looking at them; not committed)

Rebuild the app afterwards (the pictures are built into it).
"""
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "data", "jewelry_styles", "previews")
LIMIT_S = 900  # one worker's share


def main(argv):
    build, jobs, contact, every, ids = os.path.join(ROOT, "build"), min(8, os.cpu_count() or 4), None, False, []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--build":
            build, i = argv[i + 1], i + 1
        elif a == "--jobs":
            jobs, i = max(1, int(argv[i + 1])), i + 1
        elif a == "--contact":
            contact, i = argv[i + 1], i + 1
        elif a == "--all":
            every = True
        else:
            ids.append(a)
        i += 1
    tool = os.path.join(build, "dnurbs_jewelry_previews")
    if not os.path.exists(tool):
        sys.exit("no %s: build it first (cd build && ninja dnurbs_jewelry_previews)" % tool)
    os.makedirs(OUT, exist_ok=True)
    hashes = {}
    for line in subprocess.check_output([tool, "--hashes"], text=True, timeout=120).splitlines():
        parts = line.split()
        if len(parts) == 2:
            hashes[parts[0]] = parts[1]
    # Pictures of styles no longer in the library go.
    for name in sorted(os.listdir(OUT)):
        stem, ext = os.path.splitext(name)
        if ext in (".png", ".json") and stem not in hashes:
            os.remove(os.path.join(OUT, name))
            print("removed %s (no such entry now)" % name)
    if not ids:
        for sid, h in sorted(hashes.items()):
            meta = os.path.join(OUT, sid + ".json")
            fresh = False
            if not every and os.path.exists(meta) and os.path.exists(os.path.join(OUT, sid + ".png")):
                try:
                    with open(meta, encoding="utf-8") as f:
                        fresh = json.load(f).get("hash") == h
                except (OSError, ValueError):
                    fresh = False
            if not fresh:
                ids.append(sid)
    if not ids:
        print("every picture is fresh (%d entries); --all makes them again" % len(hashes))
    else:
        jobs = min(jobs, len(ids))
        shares = [ids[k::jobs] for k in range(jobs)]
        print("making %d pictures with %d workers..." % (len(ids), jobs))
        t0 = time.time()
        procs = [subprocess.Popen([tool, OUT] + share, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) for share in shares]
        bad = 0
        for p in procs:
            try:
                out, _ = p.communicate(timeout=LIMIT_S)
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
        subprocess.check_call([tool, "--contact", contact, OUT], timeout=300)
        print("contact sheet: %s" % contact)
    print("rebuild the app (cd build && ninja) so it has the new pictures")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
