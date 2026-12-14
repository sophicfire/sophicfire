# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 65A (docs/commands/batch65_arch_style_quality.md "65A"): the architectural styles judged on the five fixed test
masses, for the blind baseline and the likeness list.

One test instance at a time (its own socket, scratch settings and Claude config, as evallib.Instance starts it; headless),
with a watchdog: more than 1.5 GB, or a call taking more than 90 s, and the instance is stopped by its PID and started
again (the style is recorded as failed). For every style on every mass it asks the control channel's style_sheet for one
tile: built with simple detail on the test mass (mass=house|slab|tower|plot|curved), drawn with no names and in greys
(blind=true), with style_fit and every architecture measure (fit=true) and a 48 x 48 grey thumbnail (thumb=48).

    python3 tools/eval/style_sheet_eval.py --socket /tmp/f65a.sock --out DIR [--styles a,b,...] [--masses slab,...]
                                           [--typology keep|regroup] [--no-materials]
        writes DIR/pictures/<mass>/<style>.png and DIR/results.json (fit, measures, thumbnails, seconds); card 65C:
        --typology regroup lays each mass out by the style's type first (styles with a typology layer)
    python3 tools/eval/style_sheet_eval.py --out DIR --blind-sets
        makes DIR/blind/<group>/<random>.png (the group's styles on every mass, shuffled, renamed) and DIR/blind_key.json
    python3 tools/eval/style_sheet_eval.py --out DIR --score ANSWERS.json
        the hit rate of a blind test's answers ({"<group>": {"<random>.png": "<style id>", ...}, ...})
    python3 tools/eval/style_sheet_eval.py --out DIR --likeness
        the criteria pass rate and the closest pairs of styles (style_fit measures plus picture difference)

The default styles are card 65A's 40, in the groups of close relatives the blind test uses. Never --all of anything else:
only the styles asked for are run. Standard library only.
"""
import argparse
import base64
import json
import math
import os
import random
import shutil
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import evallib  # noqa: E402

GROUPS = {
    "cn_contemporary": ["wang-shu", "li-xiaodong", "dong-gong", "zhang-ke", "zhang-lei"],
    "japan": ["tadao-ando", "kengo-kuma", "sanaa", "toyo-ito", "sou-fujimoto"],
    "modern_masters": ["le-corbusier", "mies-van-der-rohe", "alvar-aalto", "louis-kahn", "frank-lloyd-wright"],
    "decon_parametric": ["frank-gehry", "zaha-hadid", "rem-koolhaas", "daniel-libeskind", "big-bjarke-ingels"],
    "material_light": ["peter-zumthor", "alvaro-siza", "herzog-de-meuron", "carlo-scarpa", "luis-barragan"],
    "cn_traditional": ["huizhou", "beijing-siheyuan", "jiangnan", "lingnan", "hakka-tulou"],
    "modern_movements": ["modernist", "brutalism", "minimalism", "international-style", "high-tech"],
    "classical_historic": ["classical", "neoclassical", "gothic", "art-deco", "baroque"],
}
# Card 65C: the styles defined by their type (not among 65A's 40 but for tulou), for --blind-sets --groups type_styles.
TYPE_GROUPS = {
    "type_styles": ["hakka-tulou", "weiwu", "shoin", "roman-domus", "monastery-cloister"],
}
MASSES = ["house", "slab", "tower", "plot", "curved"]
MEMORY_MB = 1536
CALL_S = 90
RESTART_MB = 700


class Watchdog(threading.Thread):
    """Stops the instance (by its PID) when it uses more than MEMORY_MB."""

    def __init__(self, inst):
        super().__init__(daemon=True)
        self.inst, self.stopped, self.tripped = inst, threading.Event(), None

    def run(self):
        tries = 0
        while not self.stopped.is_set() and tries < 100000:
            tries += 1
            p = self.inst.proc
            if p is None or p.poll() is not None:
                self.stopped.wait(0.5)
                continue
            try:
                rss = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(p.pid)], text=True).strip() or 0) / 1024
            except (subprocess.CalledProcessError, ValueError):
                rss = 0
            if rss > MEMORY_MB:
                self.tripped = "%.0f MB" % rss
                p.kill()  # this run's own instance, by its handle
            self.stopped.wait(0.5)


def start(app, sock, scratch):
    inst = evallib.Instance(app, sock, scratch, headless=True)
    inst.start(timeout=60)
    dog = Watchdog(inst)
    dog.start()
    return inst, dog


def stop(inst, dog):
    dog.stopped.set()
    try:
        inst.quit(timeout=20)
    except Exception:
        pass
    inst.stop()


def run(args):
    styles = [s for g in GROUPS.values() for s in g] if not args.styles else args.styles.split(",")
    masses = MASSES if not args.masses else args.masses.split(",")
    os.makedirs(args.out, exist_ok=True)
    path = os.path.join(args.out, "results.json")
    results = json.load(open(path)) if os.path.exists(path) else {}
    scratch = os.path.join(args.out, "instance")
    os.makedirs(scratch, exist_ok=True)
    inst, dog = start(args.app, args.socket, scratch)
    peak = 0
    try:
        for mass in masses:
            os.makedirs(os.path.join(args.out, "pictures", mass), exist_ok=True)
            for sid in styles:
                key = "%s/%s" % (mass, sid)
                if key in results and results[key].get("ok") and not args.again:
                    continue
                req = {"cmd": "style_sheet", "styles": [sid], "mass": mass, "detail": args.detail, "blind": True, "fit": True,
                       "thumb": 48, "window": False, "image": True, "scale": 1.5, "typology": args.typology,
                       "materials": not args.no_materials}
                t0 = time.time()
                try:
                    r = evallib.ask(args.socket, req, timeout=CALL_S)
                except Exception as e:  # timed out or the instance went: stopped by its PID and started again
                    r = {"ok": False, "error": "%s%s" % (type(e).__name__, (" (watchdog: %s)" % dog.tripped) if dog.tripped else "")}
                    if inst.proc and inst.proc.poll() is None:
                        inst.proc.kill()
                    stop(inst, dog)
                    inst, dog = start(args.app, args.socket, scratch)
                if not r.get("ok") and (inst.proc is None or inst.proc.poll() is not None):  # the instance went (the watchdog)
                    r["error"] = "%s%s" % (r.get("error", ""), (" (watchdog: %s)" % dog.tripped) if dog.tripped else " (the instance stopped)")
                    stop(inst, dog)
                    inst, dog = start(args.app, args.socket, scratch)
                secs = time.time() - t0
                row = {"ok": bool(r.get("ok")), "seconds": round(secs, 2)}
                if not r.get("ok"):
                    row["error"] = r.get("error", "")
                    print("%-8s %-22s FAILED %s" % (mass, sid, row["error"][:120]), flush=True)
                else:
                    png = base64.b64decode(r.get("png", ""))
                    with open(os.path.join(args.out, "pictures", mass, sid + ".png"), "wb") as f:
                        f.write(png)
                    fit = (r.get("fits") or [{}])[0]
                    row["fit"] = fit.get("fit", {})
                    row["measures"] = fit.get("measures", {})
                    row["thumb"] = r.get("thumb", "")
                    ff = row["fit"]
                    print("%-8s %-22s fit %s/%s  %.1f s" % (mass, sid, ff.get("passed", "?"), ff.get("of", "?"), secs), flush=True)
                try:
                    rss = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(inst.proc.pid)], text=True).strip() or 0) / 1024
                    peak = max(peak, rss)
                except Exception:
                    rss = 0
                if rss > RESTART_MB:  # what earlier styles left behind: a fresh instance before the next
                    stop(inst, dog)
                    inst, dog = start(args.app, args.socket, scratch)
                results[key] = row
                with open(path, "w") as f:
                    json.dump(results, f, indent=1)
    finally:
        stop(inst, dog)
    print("peak memory %.0f MB" % peak)


def blind_sets(args):
    """Each group's pictures (its styles on every mass), shuffled and renamed, with the key kept apart."""
    rng = random.Random(65)
    key = {}
    root = os.path.join(args.out, "blind")
    shutil.rmtree(root, ignore_errors=True)
    groups = dict(GROUPS, **TYPE_GROUPS)
    if args.groups:
        groups = {g: groups[g] for g in args.groups.split(",")}
    for g, styles in groups.items():
        os.makedirs(os.path.join(root, g), exist_ok=True)
        items = [(m, s) for s in styles for m in MASSES if os.path.exists(os.path.join(args.out, "pictures", m, s + ".png"))]
        rng.shuffle(items)
        key[g] = {}
        for i, (m, s) in enumerate(items):
            name = "p%02d_%04x.png" % (i + 1, rng.randrange(1 << 16))
            shutil.copy(os.path.join(args.out, "pictures", m, s + ".png"), os.path.join(root, g, name))
            key[g][name] = {"style": s, "mass": m}
    with open(os.path.join(args.out, "blind_key.json"), "w") as f:
        json.dump(key, f, indent=1)
    print("blind sets in %s (%d groups, %d pictures)" % (root, len(key), sum(len(v) for v in key.values())))


def score(args):
    key = json.load(open(os.path.join(args.out, "blind_key.json")))
    answers = json.load(open(args.score))
    hits = total = 0
    by_style, by_mass, confusions = {}, {}, {}
    for g, pics in key.items():
        for name, truth in pics.items():
            got = answers.get(g, {}).get(name)
            ok = got == truth["style"]
            hits += ok
            total += 1
            by_style.setdefault(truth["style"], [0, 0])
            by_style[truth["style"]][0] += ok
            by_style[truth["style"]][1] += 1
            by_mass.setdefault(truth["mass"], [0, 0])
            by_mass[truth["mass"]][0] += ok
            by_mass[truth["mass"]][1] += 1
            if not ok and got:
                confusions[(truth["style"], got)] = confusions.get((truth["style"], got), 0) + 1
    out = {"hits": hits, "total": total, "rate": hits / total if total else 0,
           "by_style": {k: v for k, v in sorted(by_style.items())}, "by_mass": by_mass,
           "confusions": sorted(([a, b, n] for (a, b), n in confusions.items()), key=lambda x: -x[2])}
    with open(os.path.join(args.out, "blind_score.json"), "w") as f:
        json.dump(out, f, indent=1)
    print("blind: %d of %d (%.0f %%)" % (hits, total, 100 * out["rate"]))
    for m, (h, n) in by_mass.items():
        print("  %-8s %d/%d" % (m, h, n))
    for a, b, n in out["confusions"][:15]:
        print("  %s taken for %s x%d" % (a, b, n))


def likeness(args):
    results = json.load(open(os.path.join(args.out, "results.json")))
    styles = [s for g in GROUPS.values() for s in g]
    # The criteria pass rate.
    passed = of = 0
    per_style = {}
    for s in styles:
        p = o = 0
        for m in MASSES:
            r = results.get("%s/%s" % (m, s), {})
            f = r.get("fit") or {}
            p += f.get("passed", 0)
            o += f.get("of", 0)
        per_style[s] = (p, o)
        passed += p
        of += o
    # Measures: each z-scored over every style and mass, a style's vector the means over the masses.
    names = sorted({n for r in results.values() for n in (r.get("measures") or {})})
    stats = {}
    for n in names:
        vals = [r["measures"][n] for r in results.values() if n in (r.get("measures") or {})]
        mu = sum(vals) / len(vals)
        sd = math.sqrt(sum((v - mu) ** 2 for v in vals) / len(vals)) or 1
        stats[n] = (mu, sd)

    def vec(s, m):
        ms = results.get("%s/%s" % (m, s), {}).get("measures") or {}
        return [((ms[n] - stats[n][0]) / stats[n][1]) if n in ms else 0.0 for n in names]

    def thumb(s, m):
        t = results.get("%s/%s" % (m, s), {}).get("thumb")
        return list(base64.b64decode(t)) if t else None

    pairs = []
    for i, a in enumerate(styles):
        for b in styles[i + 1:]:
            dm, dp, nm, npic = 0.0, 0.0, 0, 0
            for m in MASSES:
                va, vb = vec(a, m), vec(b, m)
                if any(va) or any(vb):
                    dm += math.sqrt(sum((x - y) ** 2 for x, y in zip(va, vb)) / max(1, len(names)))
                    nm += 1
                ta, tb = thumb(a, m), thumb(b, m)
                if ta and tb:
                    dp += sum(abs(x - y) for x, y in zip(ta, tb)) / len(ta) / 255
                    npic += 1
            if nm and npic:
                pairs.append([a, b, dm / nm, dp / npic])
    # Each distance over its median, then averaged: likeness 1 / (1 + d).
    med_m = sorted(p[2] for p in pairs)[len(pairs) // 2] or 1
    med_p = sorted(p[3] for p in pairs)[len(pairs) // 2] or 1
    for p in pairs:
        d = 0.5 * p[2] / med_m + 0.5 * p[3] / med_p
        p.append(d)
        p.append(1 / (1 + d))
    pairs.sort(key=lambda p: p[4])
    group_of = {s: g for g, ss in GROUPS.items() for s in ss}
    out = {"criteria": {"passed": passed, "of": of, "rate": passed / of if of else 0, "per_style": per_style},
           "closest": [{"a": a, "b": b, "measures": round(dm, 3), "picture": round(dp, 4), "distance": round(d, 3), "likeness": round(l, 3),
                        "same_group": group_of[a] == group_of[b]} for a, b, dm, dp, d, l in pairs]}
    with open(os.path.join(args.out, "likeness.json"), "w") as f:
        json.dump(out, f, indent=1)
    print("criteria pass rate: %d of %d (%.0f %%)" % (passed, of, 100 * out["criteria"]["rate"]))
    print("closest pairs (distance: measures and picture, each over its median):")
    for p in out["closest"][:args.top]:
        print("  %-20s %-20s %.3f  (measures %.3f, picture %.4f)%s" % (p["a"], p["b"], p["distance"], p["measures"], p["picture"], "  same group" if p["same_group"] else ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--socket", help="the test instance's own socket (/tmp/f65a.sock)")
    ap.add_argument("--app", default=evallib.default_app())
    ap.add_argument("--out", required=True)
    ap.add_argument("--styles")
    ap.add_argument("--masses")
    ap.add_argument("--detail", default="simple")
    ap.add_argument("--typology", default="keep", choices=["keep", "regroup"])
    ap.add_argument("--no-materials", action="store_true", help="card 65D: draw the faces plain (no material hatching)")
    ap.add_argument("--groups", help="--blind-sets: only these groups (comma separated; type_styles is card 65C's)")
    ap.add_argument("--again", action="store_true", help="make the pictures again even when results.json has them")
    ap.add_argument("--blind-sets", action="store_true")
    ap.add_argument("--score")
    ap.add_argument("--likeness", action="store_true")
    ap.add_argument("--top", type=int, default=20)
    args = ap.parse_args()
    if args.blind_sets:
        return blind_sets(args)
    if args.score:
        return score(args)
    if args.likeness:
        return likeness(args)
    if not args.socket or not os.path.isabs(args.socket):
        sys.exit("give --socket, the test instance's own socket path (never the user's control.sock)")
    if os.path.basename(args.socket) == "control.sock":
        sys.exit("that is the app's own socket name: give a socket of the test's own (/tmp/f65a.sock)")
    run(args)


if __name__ == "__main__":
    main()
