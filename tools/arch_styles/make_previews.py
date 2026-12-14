# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 65A (docs/commands/batch65_arch_style_quality.md "65A"): makes the architectural styles' ready-made preview
pictures, data/arch_styles/previews/<id>.png and <id>.json, that the Architectural style window shows instead of building
every ticked style.

Each style is built on the slab test mass (30 x 18 x 12 m) with simple detail and drawn as one tile of the comparison sheet,
no names on it, by dnurbs_arch_previews (built with the app; no window, no socket, nothing of the user's touched). Several
of those run side by side, a share of the styles each. The JSON beside each picture keeps the hash of the style's JSON
(its parents laid under it) it was made from; the test arch65a_previews_fresh fails when a style changed and its picture
did not ("re-run make_previews.py").

    python3 tools/arch_styles/make_previews.py                 every style whose picture is missing or out of date
    python3 tools/arch_styles/make_previews.py --all           every style
    python3 tools/arch_styles/make_previews.py ID [ID ...]     these
    options: --build DIR (default build), --jobs N (default: the cores, at most 8), --contact OUT.png (pictures on one
    sheet, for looking at them; not committed)

A style's parent changed makes its children out of date too (their hash covers the parent). Rebuild the app afterwards
(the pictures are built into it).
"""
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "data", "arch_styles", "previews")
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
    tool = os.path.join(build, "dnurbs_arch_previews")
    if not os.path.exists(tool):
        sys.exit("no %s: build it first (cd build && ninja dnurbs_arch_previews)" % tool)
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
            print("removed %s (no such style now)" % name)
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
        print("every picture is fresh (%d styles); --all makes them again" % len(hashes))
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
