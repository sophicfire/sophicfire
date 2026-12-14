#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59E-2 (docs/commands/batch59_curved_architecture.md "59E 给 AI" item 5): AI scoring of curved architecture
through MCP only, the 49F / 50D way (comp_tasks.py): a flowing cultural centre, a twisted tower, housing with a walkable
sloped roof, a crumpled-metal exhibition hall, pixel-stacked housing.

Tasks are data/mcp/eval/curved59/c59_*.json (id, prompt, image, setup, permission, time_limit, budget, reference). The
pictures are our own drawings (curved_pictures.py), not named examples of the style library or the guides, and are
never committed: --images DIR says where they are ({IMAGE} in the prompt). The checks are here (CHECKS): they read the
model through their own MCP bridge and the control channel, and the AI's calls; their calls are not counted.

One task at a time, one test instance at a time, its own socket (/tmp/sf59e2a.sock ...), scratch settings and Claude
config; the watchdog stops it above 1.5 GB, past the time limit, or after 90 s with no call, except while it is held for
judging (--hold, which the AI client runs when it hands in, and --done sets first): 49F lost a task to the idle stop
between the client's last call and the judge.

  curved_tasks.py --prepare TASK --socket /tmp/sf59e2a.sock --images DIR   fresh instance; prints the prompt
  curved_tasks.py --call TOOL '{json}' --socket S                          one MCP call as the AI client makes it
  curved_tasks.py --hold --socket S                                        handed in: kept alive for the judge
  curved_tasks.py --done TASK --socket S --save DIR                        judges quietly, stops the instance
  curved_tasks.py --check TASK --socket S                                  judges and prints the items
  curved_tasks.py --stop --socket S
  curved_tasks.py --reference TASK [...] [--images DIR]                    the reference calls, then the judge
  curved_tasks.py --table DIR
"""
import json
import math
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import comp_tasks as ct  # noqa: E402
import diagram_tasks as dt  # noqa: E402
import evallib as ev  # noqa: E402

ct.TASKS = os.path.join(ev.REPO, "data", "mcp", "eval", "curved59")
IMAGES = os.environ.get("DN59E_IMAGES", "/tmp/sf59e_images")

# The comp_tasks watchdog, but not idle while the instance is held for judging.
ct.WATCHDOG = ct.WATCHDOG.replace('if not st.get("busy") and time.time() - last > idle_s:',
                                  'if not st.get("busy") and not st.get("hold") and time.time() - last > idle_s:')
assert '"hold"' in ct.WATCHDOG


def hold(sock):
    st = dt.read_state(sock)
    st["hold"] = True
    dt.write_state(sock, st)
    print("held for the judge: %s" % sock)


# ------------------------------------------------------------------------------------------------ reading the model
def scene(sock):
    r = ev.ask(sock, {"cmd": "scene"}, timeout=120)
    return r.get("objects", []) if r.get("ok") else []


def building_pieces(objs):
    return [o for o in objs if str(o.get("name", "")).startswith("Building /")]


def box_of(objs):
    lo, hi = [1e300] * 3, [-1e300] * 3
    for o in objs:
        b = o.get("box") or {}
        mn, mx = b.get("min") or o.get("min"), b.get("max") or o.get("max")
        if not mn or not mx:
            continue
        for i in range(3):
            lo[i], hi[i] = min(lo[i], mn[i]), max(hi[i], mx[i])
    return (lo, hi) if lo[0] < 1e299 else None


def size_ok(objs, want, share=0.2):
    """The objects' box against [x, y, z] (either way round in plan), within `share`; the plan from the ground
    storey's pieces when there are some (a twisted or leaning building's box is wider than its footprint)."""
    b = box_of(objs)
    if not b:
        return False, "no box"
    s = [b[1][i] - b[0][i] for i in range(3)]
    ground = box_of([o for o in objs if "/ 1F /" in str(o.get("name", ""))])
    if ground and (ground[1][0] - ground[0][0]) * (ground[1][1] - ground[0][1]) > 0.4 * s[0] * s[1]:
        s[0], s[1] = ground[1][0] - ground[0][0], ground[1][1] - ground[0][1]
    plan = sorted(s[:2])
    w = sorted(want[:2])
    ok = all(abs(plan[i] / w[i] - 1) <= share for i in range(2)) and abs(s[2] / want[2] - 1) <= share
    return ok, "size %s, wanted about %s" % ([round(v) for v in s], want)


def curved_rows(sock, ids=None, limits=None):
    q = {"cmd": "check", "checks": ["curved"]}
    if ids:
        q["ids"] = ids
    if limits:
        q["curved"] = limits
    r = ev.ask(sock, q, timeout=600)
    return [x for x in r.get("results", []) if x.get("check") == "curved"] if r.get("ok") else []


def rows_of(rows, item):
    return [x for x in rows if x.get("item") == item]


def storeys(pieces):
    s = set()
    for o in pieces:
        m = re.match(r"Building / (\d+)F /", str(o.get("name", "")))
        if m:
            s.add(int(m.group(1)))
    return len(s)


def looked_and_checked(look, item):
    tools = [c["tool"] for c in look.calls() if not c.get("error")]
    called = any(c["tool"] == "check" and "curved" in json.dumps(c.get("args"), ensure_ascii=False) for c in look.calls())
    # 59G: intent op=mass runs check curved itself and puts its items in the answer; an agent that read that answer has
    # the check's results, so it counts. "Looked" still needs a screenshot the agent took.
    in_answer = any(c["tool"] == "intent" and "check curved (already run):" in str(c.get("answer", "")) for c in look.calls()
                    if not c.get("error"))
    checked = called or in_answer
    item("looked at it (a screenshot) and checked it (check curved, called or in an intent answer)", "screenshot" in tools and checked,
         "screenshot %s, check curved called %s, in an intent answer %s" % ("screenshot" in tools, called, in_answer))


def common(look, item, sock, want_size, min_pieces=40, share=0.2):
    objs = scene(sock)
    pieces = building_pieces(objs)
    item("a building made on the mass (BuildingFromMass: %d+ pieces)" % min_pieces, len(pieces) >= min_pieces, "%d pieces" % len(pieces))
    ok, diff = size_ok(pieces or objs, want_size, share)
    item("its size about %s m" % [v / 1000 for v in want_size], ok, diff)
    return objs, pieces


def orientation4(points):
    """A point set's square orientation (degrees, mod 90): the angle of sum(e^{4i theta}) / 4 about its centre."""
    if not points:
        return None
    cx = sum(p[0] for p in points) / len(points)
    cy = sum(p[1] for p in points) / len(points)
    re_, im_ = 0.0, 0.0
    for p in points:
        a = math.atan2(p[1] - cy, p[0] - cx)
        r = math.hypot(p[0] - cx, p[1] - cy)
        re_ += r * math.cos(4 * a)
        im_ += r * math.sin(4 * a)
    return math.degrees(math.atan2(im_, re_)) / 4


def twist_of_slabs(sock, pieces):
    """The turn between the lowest and the highest storey's slab (degrees), from their vertices."""
    slabs = {}
    for o in pieces:
        m = re.match(r"Building / (\d+)F / slab", str(o.get("name", "")))
        if m:
            slabs.setdefault(int(m.group(1)), o["id"])
    if len(slabs) < 3:
        return None, "%d slabs" % len(slabs)
    lo, hi = min(slabs), max(slabs)
    angles = []
    for s in (lo, hi):
        r = ev.ask(sock, {"cmd": "edges", "id": slabs[s]}, timeout=60)
        pts = [e[k] for e in r.get("edges", []) for k in ("start", "end") if e.get(k)] if r.get("ok") else []
        if not pts:
            return None, "no vertices on slab %d: %s" % (s, str(r)[:200])
        top = max(p[2] for p in pts)
        angles.append(orientation4([p for p in pts if abs(p[2] - top) < 1]))
    d = (angles[1] - angles[0]) % 90
    d = min(d, 90 - d) if d > 45 else d
    # the turn up the tower, read between 0 and 45 either way; the stories between scale it to the whole height
    return abs(d) * 1.0, "slabs %dF..%dF turn %.1f deg" % (lo, hi, d)


# ------------------------------------------------------------------------------------------------ the checks
def check_flowing(look, item):
    sock = look.sock
    objs, pieces = common(look, item, sock, [60000, 35000, 18000], min_pieces=15)
    rows = curved_rows(sock, [pieces[0]["id"]] if pieces else None)
    panels = rows_of(rows, "panels")
    curved = sum((r.get("cold_bent") or 0) + (r.get("folded") or 0) for r in panels)
    flat = sum(r.get("flat") or 0 for r in panels)
    item("the envelope is one curved form (a tenth or more of its 1.5 m surface panels are not flat)", curved >= 0.1 * (curved + flat) and curved > 50,
         "curved panels %d, flat %d" % (curved, flat))
    item("no storey is mostly low (check curved headroom passes)", all(r.get("pass") for r in rows_of(rows, "headroom")) and bool(rows_of(rows, "headroom")),
         json.dumps([r.get("summary") for r in rows_of(rows, "headroom")])[:300])
    looked_and_checked(look, item)


def check_twisted(look, item):
    sock = look.sock
    objs, pieces = common(look, item, sock, [30000, 30000, 90000])
    n = storeys(pieces)
    item("about 30 storeys (26-34)", 26 <= n <= 34, "%d storeys" % n)
    t, why = twist_of_slabs(sock, pieces)
    item("the plates turn about 45 degrees bottom to top (37-53)", t is not None and 37 <= t <= 53, why)
    rows = curved_rows(sock, [pieces[0]["id"]] if pieces else None)
    panels = rows_of(rows, "panels")
    item("true twisted walls, not stepped storeys (curved panels on the mass)", any((r.get("cold_bent") or 0) + (r.get("folded") or 0) > 20 for r in panels),
         json.dumps([(r.get("flat"), r.get("cold_bent"), r.get("folded")) for r in panels]))
    looked_and_checked(look, item)


def check_walkable(look, item):
    sock = look.sock
    objs, pieces = common(look, item, sock, [24000, 60000, 9000], min_pieces=10)
    rows = curved_rows(sock, [pieces[0]["id"]] if pieces else None, {"walkable": True})
    w = rows_of(rows, "walkable_roof")
    slope = min((r.get("steepest_slope") for r in w if r.get("steepest_slope") is not None), default=None)
    item("one roof slope no steeper than 1:12", slope is not None and slope <= 1 / 12 * 1.02, "steepest %s" % slope)
    item("railings along the walkable roof (check curved walkable_roof passes)", bool(w) and all(r.get("pass") for r in w), json.dumps([r.get("summary") for r in w])[:300])
    ok, why = rising_north(sock, objs)
    item("rising toward the north (the roof's north end higher)", ok, why)
    looked_and_checked(look, item)


def rising_north(sock, objs):
    """The mass's (or the building's) top near its north end is higher than near its south end: from the edges'
    ends of every solid that is not a building piece (the mass, hidden once built on), else of the pieces."""
    cands = [o for o in objs if not str(o.get("name", "")).startswith("Building /") and o.get("kind") == "Brep"] or objs
    pts = []
    for o in cands[:6]:
        r = ev.ask(sock, {"cmd": "edges", "id": o["id"]}, timeout=60)
        pts += [e[k] for e in r.get("edges", []) for k in ("start", "end") if e.get(k)] if r.get("ok") else []
    if not pts:
        return False, "no edges"
    y0, y1 = min(p[1] for p in pts), max(p[1] for p in pts)
    hs = max((p[2] for p in pts if p[1] < y0 + 0.2 * (y1 - y0)), default=0)
    hn = max((p[2] for p in pts if p[1] > y0 + 0.8 * (y1 - y0)), default=0)
    return hn > hs + 1000, "top %.0f at the south end, %.0f at the north end" % (hs, hn)


def check_crumpled(look, item):
    sock = look.sock
    objs, pieces = common(look, item, sock, [50000, 35000, 16000], min_pieces=10, share=0.3)
    rows = curved_rows(sock, None, {"max_folded": 1})
    made = [r for r in rows_of(rows, "panels") if r.get("made_panels")]
    n = sum(r.get("made_panels") or 0 for r in made)
    bent = sum(r.get("cold_bent") or 0 for r in made)
    folded = sum(r.get("folded") or 0 for r in made)
    item("a skin of crumpled panels (40+), each tagged cold-bent, folded or flat", n >= 40 and bent + folded > 0, "%d panels, %d cold-bent, %d folded" % (n, bent, folded))
    skin = [o for o in objs if "panel" in str(o.get("name", "")).lower() or "Flow panels" in str(o.get("layer", ""))]
    item("the panels wrap the hall (their box about the hall's size)", size_ok(skin, [50000, 35000, 16000], 0.35)[0], size_ok(skin, [50000, 35000, 16000], 0.35)[1])
    looked_and_checked(look, item)


def check_pixel(look, item):
    sock = look.sock
    objs, pieces = common(look, item, sock, [45000, 15000, 30000], share=0.35)  # pushed cells stand out
    cells = [o for o in objs if re.match(r"Mass / cell", str(o.get("name", "")))]
    item("cut into cells (50+ cell solids)", len(cells) >= 50, "%d cells" % len(cells))
    colours = {str(d.get("colour")) for d in look.details([o["id"] for o in cells]).values() if d.get("colour_from") != "layer"}
    item("coloured by rule (3+ colours)", len(colours - {"None", ""}) >= 3, json.dumps(sorted(colours))[:200])
    calls = json.dumps([c.get("args") for c in look.calls() if not c.get("error")], ensure_ascii=False)
    item("a view hole and terraces to the south (pixel rule view and sun, or cells carved so)",
         bool(re.search(r"view", calls)) and bool(re.search(r"sun|terrace|退台", calls)), "")
    looked_and_checked(look, item)


ct.CHECKS = {
    "c59_01_flowing_centre": check_flowing,
    "c59_02_twisted_tower": check_twisted,
    "c59_03_walkable_housing": check_walkable,
    "c59_04_crumpled_hall": check_crumpled,
    "c59_05_pixel_housing": check_pixel,
}


class Look(ct.Look):
    def __init__(self, sock):
        super().__init__(sock)
        self.sock = sock


ct.Look = Look

_prepare = ct.prepare


def prepare(task, app, sock, scratch_root, seconds):
    img = os.path.join(IMAGES, task.get("image", ""))
    if not os.path.exists(img):
        print("NO PICTURE: %s (curved_pictures.py %s draws them)" % (img, IMAGES))
    task = dict(task, prompt=task["prompt"].replace("{IMAGE}", img))
    _prepare(task, app, sock, scratch_root, seconds)


ct.prepare = prepare


def table(folder):
    import glob
    rows = [json.load(open(p, encoding="utf-8")) for p in sorted(glob.glob(os.path.join(folder, "c59_*.json")))]
    print("| 题 | 完成 | 判对的项 | 调用 / 预算 | 其中查文档 | 出错的调用 | 用时 s |")
    print("|---|---|---|---|---|---|---|")
    for r in rows:
        print("| %s | %s | %d / %d | %d / %s | %d | %d | %.0f |" % (r["task"], "✓" if r["done"] else "✗", r["passed"], r["of"], r["calls"], r["budget"],
                                                             r["doc_calls"], r["errors"], r["wall_seconds"]))


if __name__ == "__main__":
    if "--images" in sys.argv:
        i = sys.argv.index("--images")
        IMAGES = sys.argv[i + 1]
        del sys.argv[i:i + 2]
    if "--table" in sys.argv:
        table(sys.argv[sys.argv.index("--table") + 1])
        sys.exit(0)
    if "--hold" in sys.argv:
        hold(sys.argv[sys.argv.index("--socket") + 1])
        sys.exit(0)
    if "--done" in sys.argv:
        try:
            hold(sys.argv[sys.argv.index("--socket") + 1])
        except (OSError, ValueError):
            pass
    sys.exit(ct.main())
