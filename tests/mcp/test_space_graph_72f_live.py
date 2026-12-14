# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 72F (docs/commands/batch72_node_ecosystem.md "72F"): relations kind=spaces live through MCP, in a test instance of
its own (socket /tmp/f72f.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched).
A watchdog stops it above 1.5 GB or when one call takes more than 90 s. One instance at a time, headless.
  - an office floor (card 35B's layout: a corridor and ten offices, windows): every office beside and joined to the
    corridor, the corridor without a window, the walk to an office, the ground's circulation;
  - a two-storey house (a stair from the hall to the landing): the bedroom reached up the stair;
  - BuildingFromMass on a box (homes): its flats, corridors and cores made again in memory, the top flat reached;
  - masses (three boxes, no doors): open plan said.
With --shots DIR: the graphs drawn over their plans (form72f_*.png) from relations kind=spaces geometry=true, in the
house diagram grammar (white ground, black lines, function greys, circulation magenta, the walk red), SVG made PNG by
headless Chrome (a scratch profile; qlmanage when there is no Chrome).
    python3 tests/mcp/test_space_graph_72f_live.py [app] [scratch folder] [--shots DIR]
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
shots = None
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn72f-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/f72f.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


class Watchdog:
    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                print("WATCHDOG: killing the instance (%.0f MB, call running %s)" % (mb, over), flush=True)
                self.inst.proc.kill()
            time.sleep(0.25)


inst = dog = m = None


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def run(line):
    return call("run_command", command=line)[0]


def spaces(**args):
    """relations kind=spaces: (its summary lines, its JSON, error, seconds)."""
    t0 = time.time()
    t, err = call("relations", kind="spaces", **args)
    took = time.time() - t0
    head, _, js = t.partition("\n{")
    try:
        a = json.loads("{" + js) if js else {}
    except ValueError:
        a = {}
    return head, a, err, took, t


def clear():
    run("SelAll")
    run("Delete")
    run("ClearUndo Yes")


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


# ---- the drawing (SVG in the diagram grammar, then PNG)
GREYS = {"": "#e6e6e6", "room": "#e6e6e6", "office": "#dcdcdc", "residential": "#e4e4e4", "core": "#bdbdbd", "retail": "#cfcfcf"}
MAGENTA = "#e5007e"


def draw(answer, title, path, route=None, level_names=None):
    g = answer.get("geometry", {})
    cells = g.get("cells", [])
    if not cells:
        return False
    levels = sorted({c["level"] for c in cells})
    # Each level's box, levels side by side.
    boxes = {}
    for lv in levels:
        xs, ys = [], []
        for c in cells:
            if c["level"] != lv:
                continue
            for r in c["plan"]:
                for p in r["outer"]:
                    xs.append(p[0]), ys.append(p[1])
        boxes[lv] = (min(xs), min(ys), max(xs), max(ys))
    span = max(b[2] - b[0] for b in boxes.values())
    gapx = 0.25 * span
    W = sum(b[2] - b[0] for b in boxes.values()) + gapx * (len(levels) - 1)
    H = max(b[3] - b[1] for b in boxes.values())
    px = 1500.0 / W if W > 0 else 1
    margin, top, foot = 60, 150, 120
    width = int(W * px + 2 * margin)
    height = int(H * px + top + foot)
    offs, x = {}, 0.0
    for lv in levels:
        offs[lv] = x - boxes[lv][0]
        x += boxes[lv][2] - boxes[lv][0] + gapx
    def P(lv, p):
        return (margin + (p[0] + offs[lv]) * px, top + (H - (p[1] - min(b[1] for b in boxes.values()))) * px)
    out = ['<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" font-family="Helvetica, PingFang SC">' % (width, height),
           '<rect width="%d" height="%d" fill="white"/>' % (width, height)]
    out.append('<text x="%d" y="52" font-size="30" font-weight="bold" letter-spacing="2">%s</text>' % (margin, title))
    lvl_of = {i: c["level"] for i, c in enumerate(cells)}
    no_window = set(answer.get("no_window_rooms", [])) | set(answer.get("no_window_circulation", []))
    # Cells: function greys, circulation magenta (light).
    for c in cells:
        fill = "#f7c6df" if c.get("circulation") else GREYS.get(c.get("function", ""), "#e6e6e6")
        for r in c["plan"]:
            pts = " ".join("%.1f,%.1f" % P(c["level"], p) for p in r["outer"])
            out.append('<polygon points="%s" fill="%s" stroke="#9a9a9a" stroke-width="0.8"/>' % (pts, fill))
    # Walls: between cells thin, to the outside thick.
    for w in g.get("walls", []):
        a, b = w["line"]
        lv = lvl_of.get(w["a"], 0)
        (x0, y0), (x1, y1) = P(lv, a), P(lv, b)
        out.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="black" stroke-width="%s"/>' % (x0, y0, x1, y1, "4" if w["b"] < 0 else "1.6"))
    # Beside but not joined: dashed; joined: black through the opening; windows: short blue ticks.
    centre = {i: P(c["level"], c["centre"]) for i, c in enumerate(cells)}
    ARC_Y = top - 30  # between levels drawn side by side: a stair arcs over the plans, its top at this height

    def arc(p0, p1):
        c = (ARC_Y - 0.125 * (p0[1] + p1[1])) / 0.75  # a cubic's middle is 1/8 (p0 + p1) + 3/8 (c0 + c1)
        return "M%.1f,%.1f C%.1f,%.1f %.1f,%.1f %.1f,%.1f" % (p0[0], p0[1], p0[0], c, p1[0], c, p1[0], p1[1])
    joined = set()
    for o in g.get("openings", []):
        if o["kind"] == "window":
            lv = lvl_of.get(o["a"], 0)
            x0, y0 = P(lv, o["at"])
            out.append('<circle cx="%.1f" cy="%.1f" r="3.2" fill="#2f8fd8"/>' % (x0, y0))
            continue
        a, b = o["a"], o["b"]
        lv = lvl_of.get(a, 0)
        if b < 0:
            x0, y0 = P(lv, o["at"])
            out.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="black" stroke-width="2.2"/>' % (centre[a][0], centre[a][1], x0, y0))
            out.append('<polygon points="%.1f,%.1f %.1f,%.1f %.1f,%.1f" fill="black"/>' % (x0 - 9, y0 + 16, x0 + 9, y0 + 16, x0, y0 + 2))
            continue
        joined.add((min(a, b), max(a, b)))
        if o["kind"] == "stair":
            p0, p1 = P(lvl_of[a], o["at"]), P(lvl_of[b], o.get("to", o["at"]))
            out.append('<path d="M%.1f,%.1f L%.1f,%.1f M%.1f,%.1f L%.1f,%.1f" stroke="black" stroke-width="2.2" fill="none"/>' % (centre[a] + p0 + p1 + centre[b]))
            out.append('<path d="%s" stroke="black" stroke-width="1.6" stroke-dasharray="7 5" fill="none"/>' % arc(p0, p1))
            out.append('<text x="%.1f" y="%.1f" font-size="15" text-anchor="middle">stair 楼梯</text>' % ((p0[0] + p1[0]) / 2, ARC_Y - 10))
        else:
            d = P(lv, o["at"])
            out.append('<polyline points="%.1f,%.1f %.1f,%.1f %.1f,%.1f" stroke="black" stroke-width="2.2" fill="none"/>' % (centre[a] + d + centre[b]))
            out.append('<rect x="%.1f" y="%.1f" width="7" height="7" fill="white" stroke="black" stroke-width="1.5"/>' % (d[0] - 3.5, d[1] - 3.5))
    # The walk: red.
    if route and route.get("path"):
        pts = []
        for p in route["path"]:
            # A point belongs to the level whose floor it is on.
            best = min(levels, key=lambda L: min(abs(c["z0"] - p[2]) for c in cells if c["level"] == L))
            pts.append((P(best, p), best))
        segs = []
        for (a, la), (b, lb) in zip(pts, pts[1:]):
            # Up or down a stair (another level drawn beside): over the plans, not through the cells between.
            segs.append(arc(a, b) if la != lb else "M%.1f,%.1f L%.1f,%.1f" % (a + b))
        out.append('<path d="%s" stroke="#e30613" stroke-width="5" fill="none" stroke-linecap="round"/>' % " ".join(segs))
        ex, ey = pts[-1][0]
        out.append('<circle cx="%.1f" cy="%.1f" r="9" fill="#e30613"/>' % (ex, ey))
    # Nodes and names.
    for i, c in enumerate(cells):
        x0, y0 = centre[i]
        out.append('<circle cx="%.1f" cy="%.1f" r="6" fill="black"/>' % (x0, y0))
        label = c["name"]
        out.append('<text x="%.1f" y="%.1f" font-size="15" text-anchor="middle">%s</text>' % (x0, y0 - 12, label))
        if c["name"] in no_window and not c.get("circulation"):
            out.append('<text x="%.1f" y="%.1f" font-size="13" fill="#e30613" text-anchor="middle">no window 无外窗</text>' % (x0, y0 + 24))
    for lv in levels:
        b = boxes[lv]
        x0, y0 = P(lv, (b[0], b[1]))
        name = (level_names or {}).get(lv, "%dF  %d 层" % (lv + 1, lv + 1))
        out.append('<text x="%.1f" y="%.1f" font-size="20" font-weight="bold">%s</text>' % (x0, y0 + 36, name))
    # Legend.
    ly = height - 40
    items = [("black", "line", "connected 相通（门 / 楼梯）"), ("#e30613", "line", "walk from the entrance 入口来的路线"), ("#2f8fd8", "dot", "window 外窗"),
             ("#f7c6df", "box", "circulation 交通"), ("#e4e4e4", "box", "rooms 房间")]
    lx = margin
    for col, kind, text in items:
        if kind == "line":
            out.append('<line x1="%d" y1="%d" x2="%d" y2="%d" stroke="%s" stroke-width="4"/>' % (lx, ly - 6, lx + 34, ly - 6, col))
        elif kind == "dot":
            out.append('<circle cx="%d" cy="%d" r="5" fill="%s"/>' % (lx + 17, ly - 6, col))
        else:
            out.append('<rect x="%d" y="%d" width="34" height="18" fill="%s" stroke="#9a9a9a"/>' % (lx, ly - 15, col))
        out.append('<text x="%d" y="%d" font-size="16">%s</text>' % (lx + 44, ly, text))
        lx += 60 + 10 * len(text)
    out.append("</svg>")
    svg = path[:-4] + ".svg"
    open(svg, "w").write("\n".join(out))
    folder = os.path.dirname(path)
    chrome = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
    if os.path.exists(path):
        os.remove(path)
    if os.path.exists(chrome):
        # Headless Chrome with a scratch profile of its own draws the SVG at its size (qlmanage's thumbnail does not).
        try:
            subprocess.run([chrome, "--headless=new", "--disable-gpu", "--no-first-run", "--hide-scrollbars",
                            "--user-data-dir=" + os.path.join(scratch, "chrome"), "--force-device-scale-factor=1",
                            "--window-size=%d,%d" % (width, height), "--screenshot=" + path, "file://" + svg],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
        except subprocess.TimeoutExpired:
            pass
    if not os.path.exists(path):
        subprocess.run(["qlmanage", "-t", "-s", str(width), "-o", folder, svg], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
        made = svg + ".png"
        if not os.path.exists(made):
            return False
        os.replace(made, path)
        subprocess.run(["sips", "-c", str(height), str(width), "--cropOffset", "0", "0", path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
    os.remove(svg)
    print("   picture: " + path, flush=True)
    return True


try:
    folder = os.path.join(scratch, "h")
    inst = evallib.Instance(app, sock, folder, tier="Modeling", headless=True).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, folder)

    # ---- an office floor: a corridor and ten offices
    rooms = [{"name": "Corridor", "corridor": True, "width": 2000}] + [{"name": "Office %d" % i, "area": 12, "connect": ["Corridor"]} for i in range(1, 11)]
    t, err = call("intent", op="layout", size=[30000, 14000], rooms=rooms, exits=2, windows=True)
    check(not err, "layout: an office floor", t[:600])
    head, a, err, took, raw = spaces()
    check(not err and a.get("source") == "rooms" and len(a.get("cells", [])) == 11, "kind=spaces: 11 cells from rooms (%.2f s)" % took, raw[:1500])
    print("   " + head.replace("\n", "\n   "))
    cells = {c["name"]: c for c in a.get("cells", [])}
    offices = [c for n, c in cells.items() if n.startswith("Office")]
    check(len(offices) == 10 and all(c.get("connected") == ["Corridor"] and "Corridor" in c.get("beside", []) and c.get("windows_out", 0) >= 1 for c in offices),
          "every office beside the corridor, joined to it only, with a window", json.dumps(offices)[:1200])
    check(a.get("no_window_circulation") == ["Corridor"] and a.get("no_window_rooms") == [], "the corridor alone has no window", raw[:800])
    circ = a.get("circulation", [{}])[0]
    check(25 < circ.get("length_m", 0) < 31, "the ground's circulation: %.1f m" % circ.get("length_m", 0), json.dumps(circ))
    head, r, err, took, raw = spaces(query="route", room="Office 5")
    route = r.get("route", {})
    check(not err and route.get("reached") and route.get("rooms") == ["Corridor", "Office 5"], "route to Office 5: %s m through %s (%.2f s)"
          % (route.get("length_m"), route.get("rooms"), took), raw[:800])
    head, r2, err, took, raw = spaces(query="adjacent", room="Office 3")
    check(not err and "Corridor" in r2.get("beside", []) and len(r2.get("beside", [])) >= 2, "adjacent to Office 3: %s" % r2.get("beside"), raw[:600])
    head, r3, err, took, raw = spaces(query="route", room="Office")
    check(err and "10 cells" in raw, "an ambiguous room name is refused and the matches said", raw[:300])
    if shots:
        os.makedirs(shots, exist_ok=True)
        head, g, err, took, raw = spaces(query="all", room="Office 10", geometry=True)
        check(draw(g, "SPACE GRAPH  空间关系图 · OFFICE FLOOR 办公层", os.path.join(shots, "form72f_office.png"), g.get("route"), {0: "GROUND 首层"}),
              "picture: the office floor's graph")
    clear()

    # ---- a two-storey house: the stair from the hall to the landing
    t, err = call("intent", op="layout", size=[12000, 8000], windows=True, storeys=[
        {"rooms": [{"name": "Hall", "area": 12, "stair": True, "connect": ["outside"]}, {"name": "Living", "area": 30}, {"name": "Kitchen", "area": 14}]},
        {"rooms": [{"name": "Landing", "area": 10, "stair": True}, {"name": "Bed 1", "area": 16}, {"name": "Bed 2", "area": 14}, {"name": "Bath", "area": 6}]}])
    check(not err, "layout: a two-storey house", t[:600])
    head, r, err, took, raw = spaces(query="route", room="Bed 1")
    route = r.get("route", {})
    check(not err and route.get("reached") and route.get("rooms", [None])[0] == "Hall" and "Landing" in route.get("rooms", []) and "stair" in route.get("through", []),
          "route to Bed 1 up the stair: %s m through %s" % (route.get("length_m"), route.get("rooms")), raw[:900])
    head, r, err, took, raw = spaces(query="circulation", level=1)
    check(not err and r.get("circulation", [{}])[0].get("cells") == ["Landing"], "the upper level's circulation is the landing", raw[:600])
    if shots:
        head, g, err, took, raw = spaces(query="all", room="Bed 1", geometry=True)
        check(draw(g, "SPACE GRAPH  空间关系图 · HOUSE 住宅", os.path.join(shots, "form72f_house.png"), g.get("route"), {0: "GROUND 首层", 1: "UPPER 二层"}),
              "picture: the house's graph")
    clear()

    # ---- BuildingFromMass on a box of homes
    run("Rectangle 0,0,0 40000,15000,0")
    fp = objects()[-1]["id"]
    call("select", ids=[fp])
    run("ExtrudeCrv Solid=Yes DeleteInput=Yes 16200")
    mass = objects()[-1]["id"]
    call("select", ids=[mass])
    t0 = time.time()
    t = run("BuildingFromMass Function=residential Structure=None")
    check("BuildingFromMass" in t, "BuildingFromMass on a box (%.1f s)" % (time.time() - t0), t[:600])
    head, a, err, took, raw = spaces()
    units = [c for c in a.get("cells", []) if c.get("kind") == "unit"]
    corridors = [c for c in a.get("cells", []) if c.get("kind") == "corridor"]
    check(not err and a.get("source") == "rules" and len(units) > 8 and len(corridors) >= 3,
          "kind=spaces from the building: %d flats, %d corridors (%.2f s)" % (len(units), len(corridors), took), raw[:1500])
    print("   " + head.replace("\n", "\n   "))
    top = max(units, key=lambda c: (c.get("level", 0), c["name"])) if units else {"name": "?"}
    head, r, err, took, raw = spaces(query="route", room=top["name"])
    route = r.get("route", {})
    check(not err and route.get("reached") and route.get("through", []).count("stair") >= 3, "route to %s: %s m, %d stairs" % (top["name"], route.get("length_m"), route.get("through", []).count("stair")),
          raw[:900])
    unreached = r.get("not_reached", ["?"])
    check(unreached == [], "every cell reached from the entrance", unreached)
    if shots:
        head, g, err, took, raw = spaces(query="all", room=top["name"], geometry=True)
        # Only two levels drawn: the ground and the top (the walk goes up the core between them).
        lv = top.get("level", 1)
        keep = {0, lv}
        geo = g.get("geometry", {})
        old = geo.get("cells", [])
        index = {i: k for k, i in enumerate([i for i, c in enumerate(old) if c["level"] in keep])}
        geo["cells"] = [c for c in old if c["level"] in keep]
        geo["walls"] = [dict(w, a=index[w["a"]], b=index.get(w["b"], -1)) for w in geo.get("walls", []) if w["a"] in index and (w["b"] < 0 or w["b"] in index)]
        geo["openings"] = [dict(o, a=index[o["a"]], b=index.get(o["b"], -1)) for o in geo.get("openings", []) if o["a"] in index and (o["b"] < 0 or o["b"] in index)]
        rt = g.get("route", {})
        if rt.get("path"):
            zs = {c["z0"] for c in geo["cells"]}
            rt["path"] = [p for p in rt["path"] if min(abs(p[2] - z) for z in zs) < 400]
        check(draw(g, "SPACE GRAPH  空间关系图 · HOMES BY RULE 规则生成的住宅", os.path.join(shots, "form72f_homes.png"), rt,
                   {0: "GROUND 首层", lv: "%dF  %d 层（顶层）" % (lv + 1, lv + 1)}), "picture: the homes' graph")
    clear()

    # ---- masses without doors: open plan said
    for x0 in (0, 6000, 12000):
        run("Rectangle %d,0,0 %d,5000,0" % (x0, x0 + 6000))
        call("select", ids=[objects()[-1]["id"]])
        run("ExtrudeCrv Solid=Yes DeleteInput=Yes 3000")
    head, a, err, took, raw = spaces(query="connected")
    check(not err and a.get("source") == "masses" and len(a.get("connected", [])) == 2 and "open" in raw, "three masses: open plan, %s" % a.get("connected"), raw[:800])
    head, a, err, took, raw = spaces(query="connected", open_plan="no")
    check(not err and a.get("connected") == [], "open_plan=no: nothing joined", raw[:500])
    m.close()
    dog.stop_flag = True
    print("   peak memory %.0f MB" % dog.peak, flush=True)
    inst.quit()
    inst.stop()
finally:
    if inst and inst.proc and inst.proc.poll() is None:
        inst.stop()

print("FAILED %d" % failed if failed else "all passed", flush=True)
sys.exit(1 if failed else 0)
