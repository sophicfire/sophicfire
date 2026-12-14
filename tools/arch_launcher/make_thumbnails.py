# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 45H (docs/commands/procedural_architecture.md, "45H 建筑程序化入口"): draws the Architecture window's thumbnails
(data/arch_launcher/<card>.png) from our own examples, in a test instance of its own (socket /tmp/sfarch.sock, scratch
settings and Claude Desktop config; the user's Sophicfire is never touched; a watchdog stops it above 1.5 GB or when
one call takes more than 90 s).

Each node card: its example opened (nodes op=example), its result's box found (baked, measured, the baked objects
deleted again), and the Perspective view shot from a fixed direction (south-east, from above) in the Arctic display (white
ground, soft shade, the node previews' own colours), grid and axes off. ImportOSM: its example (a map block). ScatterBrush:
a site painted and scattered. ExplodedAssembly: a small pavilion of three parts drawn by the command itself (the diagram
grammar). Each picture is cropped round what was drawn (the view's name and the axes icon left out), padded with white to 16:10
and made 480 x 300 with sips. (The diagram engine's axonometric was tried first: at this size the detailed buildings went black
and the membranes and terrain, drawn as white faces, nearly vanished.)

    python3 tools/arch_launcher/make_thumbnails.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [only]
"""
import base64
import json
import math
import os
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="sfarch-")
ONLY = sys.argv[3] if len(sys.argv) > 3 else ""
OUT = os.path.join(ROOT, "data", "arch_launcher")
W, H = 480, 300
os.makedirs(scratch, exist_ok=True)
os.makedirs(OUT, exist_ok=True)
sock = os.environ.get("SFARCH_SOCK", "/tmp/sfarch.sock")  # another card's own short socket when it runs this
LIMIT_MB, LIMIT_S = 1500, 90

# card key -> node example drawn for it
EXAMPLES = {
    "roofs": "arch_roofs_l",
    "tower": "arch_building_tower",
    "office": "arch_building_office",
    "perimeter_block": "arch_building_block",
    "components": "arch_components_50e",  # card 50E
    "streets_lots": "urban_blocks_lots",
    "hillside": "terrain_hillside_pad",
    "terrain_presets": "recipe_terrain_presets",
    "import_map": "arch_osm_context",
    "tensile_canopy": "recipe_tensile_canopy",
    "inflatable": "recipe_inflatable_pavilion",
    "kinetic_facade": "recipe_kinetic_facade",
    "facade_tiles": "recipe_tiles_facade",
    "paving_tiles": "recipe_tiles_paving",
}


class Watchdog:
    """Kills this run's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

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
                self.inst.proc.kill()
            time.sleep(0.25)


def png_rgb_rows(path):
    """The rows of a non-interlaced 8-bit RGB / RGBA PNG as bytes per row (pixels as 3 or 4 bytes)."""
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos, idat, w, h, ctype = 8, b"", 0, 0, 0
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            assert depth == 8 and ctype in (2, 6), "8-bit RGB(A) only"
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    bpp = 4 if ctype == 6 else 3
    raw = zlib.decompress(idat)
    stride = w * bpp
    rows, prev, i = [], bytearray(stride), 0
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        if f == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride):
                left = line[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + ((left + prev[x]) >> 1)) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line))
        prev = line
    return w, h, bpp, rows


def whiten_background(path):
    """Card 46C: a Shaded shot's grey background (a gradient, the same across a row) made white: every pixel joined to
    the picture's edge through pixels within a few levels of their row's background (its right edge) turns white."""
    w, h, bpp, rows = png_rgb_rows(path)
    px = [bytearray(r) for r in rows]
    bg = [bytes(r[(w - 1) * bpp:(w - 1) * bpp + 3]) for r in rows]

    def near(x, y):
        p = x * bpp
        return all(abs(px[y][p + c] - bg[y][c]) <= 6 for c in range(3))

    seen = bytearray(w * h)
    stack = [(x, y) for x in range(w) for y in (0, h - 1)] + [(x, y) for y in range(h) for x in (0, w - 1)]
    while stack:
        x, y = stack.pop()
        if x < 0 or y < 0 or x >= w or y >= h or seen[y * w + x] or not near(x, y):
            continue
        seen[y * w + x] = 1
        stack.extend(((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)))
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            p = x * bpp
            raw.extend(b"\xff\xff\xff" if seen[y * w + x] else px[y][p:p + 3])

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def drawn_box(path):
    """The box (x0, y0, x1, y1) of what is drawn: rows and columns with ink, the text band at the bottom left out (the
    lowest run of inked rows below the tallest gap)."""
    small = path + ".small.png"
    subprocess.run(["sips", "-Z", "700", path, "--out", small], check=True, capture_output=True)
    w, h, bpp, rows = png_rgb_rows(small)
    full_w = int(re.search(r"pixelWidth: (\d+)", subprocess.check_output(["sips", "-g", "pixelWidth", path], text=True)).group(1))
    k = full_w / float(w)
    ink_rows, cols = [], [0] * w
    def ignored(x, y):  # a viewport's name (top left) and its axes icon (bottom left)
        return (y < 0.09 * h and x < 0.25 * w) or (y > 0.78 * h and x < 0.17 * w)

    for y, r in enumerate(rows):
        n = 0
        for x in range(w):
            p = x * bpp
            if ignored(x, y):
                continue
            if r[p] < 235 or r[p + 1] < 235 or r[p + 2] < 235:
                n += 1
                cols[x] += 1
        ink_rows.append(n)
    # runs of inked rows
    runs, y = [], 0
    while y < h:
        if ink_rows[y] > 0:
            y0 = y
            while y < h and ink_rows[y] > 0:
                y += 1
            runs.append([y0, y])
        y += 1
    # merge runs separated by small gaps (a drawing has thin gaps), keep the tallest block
    merged = []
    for r in runs:
        if merged and r[0] - merged[-1][1] < 14:
            merged[-1][1] = r[1]
        else:
            merged.append(r)
    best = max(merged, key=lambda r: r[1] - r[0])
    y0, y1 = best
    xs = [x for x in range(w) if any(
        not ignored(x, yy) and min(rows[yy][x * bpp:x * bpp + 3]) < 235 for yy in range(y0, y1, 2))]
    x0, x1 = min(xs), max(xs) + 1
    return int(x0 * k), int(y0 * k), int(x1 * k), int(y1 * k)


def thumbnail(src, key):
    """src cropped to its drawing (only what was drawn: never the view's name or axes icon), padded with white to the
    thumbnail's shape with room above for the card's tag, then made W x H."""
    x0, y0, x1, y1 = drawn_box(src)
    bw, bh = x1 - x0, y1 - y0
    sz = subprocess.check_output(["sips", "-g", "pixelWidth", "-g", "pixelHeight", src], text=True)
    sw = int(re.search(r"pixelWidth: (\d+)", sz).group(1))
    sh = int(re.search(r"pixelHeight: (\d+)", sz).group(1))
    m = 3  # a few pixels round the drawing
    x0, y0, x1, y1 = max(0, x0 - m), max(0, y0 - m), min(sw, x1 + m), min(sh, y1 + m)
    tmp = os.path.join(scratch, key + ".crop.png")
    subprocess.run(["sips", "-c", str(y1 - y0), str(x1 - x0), "--cropOffset", str(y0), str(x0), src, "--out", tmp],
                   check=True, capture_output=True)
    # white round it: 7% each side, 15% above and below (the tag sits top left), then to W:H
    pw, ph = (x1 - x0) * 1.14, (y1 - y0) * 1.30
    if pw / ph < W / float(H):
        pw = ph * W / float(H)
    else:
        ph = pw * H / float(W)
    padded = os.path.join(scratch, key + ".pad.png")
    subprocess.run(["sips", "-p", str(int(ph)), str(int(pw)), "--padColor", "FFFFFF", tmp, "--out", padded],
                   check=True, capture_output=True)
    out = os.path.join(OUT, key + ".png")
    subprocess.run(["sips", "-z", str(H), str(W), padded, "--out", out], check=True, capture_output=True)
    print("     %-18s %6d bytes  (drawing %dx%d)" % (key, os.path.getsize(out), bw, bh))


inst = evallib.Instance(app, sock, scratch, tier="Full").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10).get("result", {})
    finally:
        dog.call_started = None
    return "\n".join(c.get("text", "") for c in r.get("content", []) if c.get("type") == "text") or json.dumps(r)


def new_ids(text):
    mm = re.search(r"new object ids: \[\s*([\d ,]*)\]", text)
    return [int(x) for x in re.findall(r"\d+", mm.group(1))] if mm else []


def clear():
    """The model emptied (Delete with nothing selected would wait for a pick, and a bake waits behind it)."""
    if evallib.ask(sock, {"cmd": "scene"}, timeout=30).get("objects"):
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
    if evallib.ask(sock, {"cmd": "state"}, timeout=30).get("running"):
        call("send_input", key="Escape")


def shoot(key, lo, hi, display="arctic"):
    """The Perspective view aimed at the box lo-hi from the south-east and above, shot in Arctic (or `display`), made the
    thumbnail."""
    c = [(a + b) / 2.0 for a, b in zip(lo, hi)]
    r = max(0.5 * math.dist(lo, hi), 1e-6)
    v = [1.0, -1.15, 0.95]
    n = math.sqrt(sum(x * x for x in v))
    eye = [c[i] + v[i] / n * r / math.sin(math.radians(12)) for i in range(3)]
    call("set_camera", view="Perspective", eye=eye, target=c, lens=50)
    time.sleep(1.0)
    rr = evallib.ask(sock, {"cmd": "screenshot", "view": "Perspective", "display": display}, timeout=60)
    if not rr.get("png"):
        return False
    path = os.path.join(scratch, key + ".png")
    with open(path, "wb") as f:
        f.write(base64.b64decode(rr["png"]))
    if display != "arctic":
        whiten_background(path)
    thumbnail(path, key)
    return True


def scene_box():
    objs = evallib.ask(sock, {"cmd": "scene"}, timeout=30).get("objects", [])
    if not objs:
        return None, None
    return [min(o["min"][i] for o in objs) for i in range(3)], [max(o["max"][i] for o in objs) for i in range(3)]


failed = 0
try:
    call("run_command", command="Grid ShowGrid=No ShowAxes=No")
    if evallib.ask(sock, {"cmd": "state"}, timeout=30).get("running"):
        call("send_input", key="Enter")
    units = call("get_state")
    scale = 1000.0 if "millimet" in units.lower() else 1.0
    for key, ex in EXAMPLES.items():
        if ONLY and ONLY != key:
            continue
        clear()
        t = call("nodes", op="example", name=ex, show=False)
        if t.startswith("error"):
            print("FAIL", key, t[:300])
            failed += 1
            continue
        end = time.time() + 60  # until the graph is computed (at most a minute)
        time.sleep(1.0)
        while time.time() < end and evallib.ask(sock, {"cmd": "nodes", "op": "state", "wait": False}, timeout=30).get("computing"):
            time.sleep(0.5)
        time.sleep(1.0)
        # Card 50E: the nodes the example itself hides (inputs, uncut hosts) stay hidden: only those the bake hid come back.
        hidden = {n["id"] for n in evallib.ask(sock, {"cmd": "nodes", "op": "state", "wait": False}, timeout=30).get("nodes", []) if not n.get("preview", True)}
        call("nodes", op="bake")
        lo, hi = scene_box()
        clear()  # the baked copies gone: the previews are shot, in their own colours
        # Card 46C: a bake turns the baked nodes' previews off; on again for the picture.
        ids = [n["id"] for n in evallib.ask(sock, {"cmd": "nodes", "op": "state", "wait": False}, timeout=30).get("nodes", [])
               if not n.get("preview", True) and n["id"] not in hidden]
        if ids:
            call("nodes", op="preview", ids=ids, on=True)
            time.sleep(0.5)
        if lo is None or not shoot(key, lo, hi):
            print("FAIL", key, "nothing to shoot")
            failed += 1

    if not ONLY or ONLY == "density_brush":
        clear()
        t = call("run_command", command="MeshPlane XFaces=60 YFaces=40 0,0,0 %g,%g,0" % (60 * scale, 40 * scale))
        site = new_ids(t)
        call("select", ids=site)
        call("run_command", command="ScatterBrush Size=%g Strength=0.9 Seed=2" % (7 * scale))
        for x, y in [(12, 30), (18, 27), (24, 25), (30, 24), (36, 22), (42, 18), (47, 13), (40, 9), (33, 8), (14, 12), (17, 9)]:
            call("send_input", text="%g,%g,0" % (x * scale, y * scale))
        call("send_input", key="Enter")
        call("run_command", command="SelNone")
        lo, hi = scene_box()
        # Card 46C: in Shaded, so the painted density (the site's point colours, pale to green) shows under the trees.
        if lo is None or not shoot("density_brush", lo, hi, display="shaded"):
            print("FAIL density_brush")
            failed += 1

    if not ONLY or ONLY == "exploded_assembly":
        clear()
        s = scale  # metres in the model's units
        parts = []
        for cmd, name in [
            ("Box 0,0,0 %g,%g,0 %g" % (12 * s, 8 * s, 0.6 * s), "Plinth"),
            ("Box %g,%g,%g %g,%g,%g %g" % (1.5 * s, 1.5 * s, 0.6 * s, 10.5 * s, 6.5 * s, 0.6 * s, 3.2 * s), "Hall"),
            ("Box %g,%g,%g %g,%g,%g %g" % (-0.5 * s, -0.5 * s, 3.8 * s, 12.5 * s, 8.5 * s, 3.8 * s, 0.4 * s), "Roof"),
        ]:
            t = call("run_command", command=cmd)
            if "waiting for input" in t:
                t = call("send_input", key="Enter")
            ids = new_ids(t)
            if ids:
                call("name_object", id=ids[0], name=name)
                parts += ids
        call("select", ids=parts)
        path = os.path.join(scratch, "exploded_assembly.png")
        t = call("run_command", command="ExplodedAssembly Gap=6 Export=%s" % path)
        if os.path.exists(path):
            thumbnail(path, "exploded_assembly")
        else:
            print("FAIL exploded_assembly", t[:300])
            failed += 1
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

total = sum(os.path.getsize(os.path.join(OUT, f)) for f in os.listdir(OUT) if f.endswith(".png"))
print("thumbnails: %d files, %.0f KB" % (len([f for f in os.listdir(OUT) if f.endswith('.png')]), total / 1024.0))
print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
