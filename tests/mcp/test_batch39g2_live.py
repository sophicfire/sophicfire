# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39G2 (docs/commands/batch39_plan.md): reference_image's measuring and overlay, live in a test instance of
DNURBS of its own (own socket, scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A
watchdog stops the instance above 1.5 GB or when one call takes more than 90 s. The reference images are the model's
own screenshots from perspective cameras set here (no outside images); every size is known.

- op=measure on plates 6 and 20 thick, from three oblique cameras each: the thickness edge's two ends (where the
  camera draws them, rounded to whole pixels as a client reads them) measured at= the plate's corner (the plane facing
  the camera: short by the slant, and the answer says so and gives the length along z), with along="z" (within 5%),
  on the side face's plane (plane="y=0"), and in segments= with a width on the top face;
- op=overlay of a box with filleted edges: the seams of the fillets with their neighbours drawn in their own colour
  (seams=false: not), none on a plain box;
- errors told (a bad along).

    python3 tests/mcp/test_batch39g2_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39g2-")
sock = os.path.join(tempfile.gettempdir(), "dn39g2-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
measured = []  # (what, got, want) for the card


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
    failed += 0 if ok else 1


def rel(got, want):
    return abs(got - want) / abs(want)


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started = inst, 0.0, "", None
        self.stop_flag = False
        threading.Thread(target=self.loop, daemon=True).start()

    def rss(self):
        try:
            return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
        except (subprocess.CalledProcessError, ValueError):
            return 0.0

    def loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


def png_pixels(data):
    """(width, height, rows of (r, g, b)) of an 8-bit RGB or RGBA PNG, not interlaced."""
    pos, idat, w, h, ctype = 8, b"", 0, 0, 0
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        kind, body = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, _depth, ctype = struct.unpack(">IIBB", body[:10])
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    bpp = 4 if ctype == 6 else 3
    raw_data = zlib.decompress(idat)
    stride = w * bpp
    rows, prev = [], bytearray(stride)
    for y in range(h):
        f = raw_data[y * (stride + 1)]
        line = bytearray(raw_data[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append([(line[x * bpp], line[x * bpp + 1], line[x * bpp + 2]) for x in range(w)])
        prev = line
    return w, h, rows


def share(data, test):
    w, h, rows = png_pixels(data)
    hits = sum(1 for row in rows[::2] for px in row[::2] if test(*px))
    return hits / max(1, (w // 2) * (h // 2))


def is_seam(r, g, b):  # #0a7de0 and its lighter blends over white (not the view's blue axis icon: green below red there)
    return b >= 200 and g - r > 25 and b - g > 30


def is_magenta(r, g, b):
    return r > 170 and g < 110 and b > 70 and r - g > 90


inst = evallib.Instance(app, sock, scratch).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def raw(tool, args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    pngs = [base64.b64decode(c["data"]) for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")) or "error" in r, pngs


def call(tool, **args):
    t, err, _ = raw(tool, args)
    return t, err


def numbers(text):
    i = text.find("numbers: ")
    return json.loads(text[i + 9:].splitlines()[0]) if i >= 0 else {}


def ids_now():
    t, _ = call("get_scene")
    return [o["id"] for o in (json.loads(l) for l in t.splitlines() if l.startswith("{"))]


def clear():
    ids = ids_now()
    if ids:
        call("select", ids=ids)
        call("run_command", command="Delete")


def shoot(name):
    t, err, pngs = raw("screenshot", {"view": "Perspective"})
    path = os.path.join(scratch, name)
    with open(path, "wb") as f:
        f.write(pngs[0])
    if os.environ.get("DN39G2_KEEP"):  # to look at the pictures after a failure
        shutil.copy(path, os.path.join(os.environ["DN39G2_KEEP"], name))
    return path


def pixels_of(points, path):
    """Where the view draws model points, in pixels of the image `path` (a screenshot of the view): a tiny sphere at each,
    its box from view_proportions, carried into the image as reference_image fits it. Rounded, as a client reads them."""
    t, _ = call("reference_image", op="measure", view="Perspective", path=path, points=[[0, 0], [1, 0]], known={"points": [[0, 0], [1, 0]], "length": 1})
    x0, y0, k = numbers(t)["fit"]
    out = []
    for p in points:
        before = set(ids_now())
        call("run_command", command="Sphere %g,%g,%g 0.02" % tuple(p))
        sid = [i for i in ids_now() if i not in before][0]
        t, _ = call("view_proportions", view="Perspective", ids=[sid])
        b = numbers(t)["parts"][0]["box_px"]
        call("select", ids=[sid])
        call("run_command", command="Delete")
        out.append([round(((b[0] + b[2]) / 2 - x0) / k), round(((b[1] + b[3]) / 2 - y0) / k)])
    return out


try:
    t, err = call("describe_tool", name="reference_image")
    check(not err and "along" in t and "seams" in t, "describe_tool reference_image: along and seams described", t[:300])

    # ---- 1. plates 60 x 40, 6 and 20 thick, from three oblique cameras: the thickness at the near corner (60, 0)
    cams = [([160, -120, 150], 50), ([210, -60, 90], 50), ([100, -170, 110], 35)]
    for T in (6, 20):
        clear()
        call("run_command", command="Box 0,0,0 60,40,0 %d" % T)
        call("run_command", command="SelNone")
        for i, (eye, lens) in enumerate(cams):
            call("set_camera", view="Perspective", eye=eye, target=[30, 20, T / 2], lens=lens)
            p = shoot("plate%d_%d.png" % (T, i))
            top, bottom, left_top = pixels_of([[60, 0, T], [60, 0, 0], [0, 0, T]], p)
            pts = [top, bottom]
            # As before: at the corner, on the plane facing the camera: the length across the view, short; told so.
            t, err = call("reference_image", op="measure", view="Perspective", path=p, points=pts, at=[60, 0, T])
            seg = numbers(t).get("segments", [{}])[0]
            across = seg.get("length", 0)
            hint = seg.get("hint", "")
            check(not err and across < 0.97 * T and 'along="z"' in hint,
                  "plate %d, camera %d: at= (facing the camera) reads %.2f, short; the answer gives along z" % (T, i, across), t)
            # along="z": the thickness.
            t, err = call("reference_image", op="measure", view="Perspective", path=p, points=pts, at=[60, 0, T], along="z")
            seg = numbers(t).get("segments", [{}])[0]
            got = seg.get("length", 0)
            measured.append(("plate %d cam%d" % (T, i), "across %.2f -> along z %.2f (off %.1f deg)" % (across, got, seg.get("off_deg", 99)), "%d" % T))
            check(not err and rel(got, T) <= 0.05 and "along z" in t and "across the view it would read" in t,
                  "plate %d, camera %d: along=z reads %.2f (within 5%%)" % (T, i, got), t)
            # On the side face's plane (y=0): the same without along.
            t, err = call("reference_image", op="measure", view="Perspective", path=p, points=pts, plane="y=0")
            side = numbers(t).get("segments", [{}])[0].get("length", 0)
            measured.append(("plate %d cam%d plane y=0" % (T, i), "%.2f" % side, "%d" % T))
            check(not err and rel(side, T) <= 0.05, "plate %d, camera %d: on the side face's plane y=0 reads %.2f (within 5%%)" % (T, i, side), t)
            # segments: per segment along and plane; a width on the top face.
            t, err = call("reference_image", op="measure", view="Perspective", path=p,
                          segments=[{"label": "thickness", "points": pts, "at": [60, 0, T], "along": "z"},
                                    {"label": "width", "points": [left_top, top], "plane": "z=%d" % T}])
            segs = numbers(t).get("segments", [])
            ok = not err and len(segs) == 2 and rel(segs[0]["length"], T) <= 0.05 and rel(segs[1]["length"], 60) <= 0.03
            check(ok, "plate %d, camera %d: segments= thickness along z and width on the top face" % (T, i), t)
    # A segment that does not run along the axis given: told.
    t, err = call("reference_image", op="measure", view="Perspective", path=p, points=[left_top, top], at=[60, 0, 20], along="z")
    check(not err and "is it really along z" in t, "along=z given for a segment running along x: told", t)
    t, err = call("reference_image", op="measure", view="Perspective", path=p, points=pts, at=[60, 0, 20], along="w")
    check(err and "along is" in t, "a bad along: told", t)

    # ---- 2. the overlay: a box, then the same with filleted edges
    clear()
    call("run_command", command="Box 0,0,0 100,60,0 40")
    call("run_command", command="SelNone")
    call("set_camera", view="Perspective", eye=[260, -200, 220], target=[50, 30, 20], lens=50)
    p = shoot("box.png")
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p})
    check(not err and pngs and share(pngs[0], is_seam) < 0.0003 and "No seams where faces join smoothly" in t,
          "overlay of a plain box: no seams drawn, said so", t)
    call("run_command", command="FilletEdge Radius=8 Variable=No")
    for click in ([50, 0, 40], [100, 30, 40], [100, 0, 20]):
        call("send_input", click=click)
    call("send_input", key="Enter")
    call("run_command", command="SelNone")
    t, _ = call("list_faces", id=ids_now()[0])
    check("fillet" in t.lower(), "the box filleted (list_faces names fillets)", t[:600])
    p = shoot("filleted.png")
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p})
    if os.environ.get("DN39G2_KEEP") and pngs:
        open(os.path.join(os.environ["DN39G2_KEEP"], "overlay_filleted.png"), "wb").write(pngs[0])
    seam_share = share(pngs[0], is_seam) if pngs else 0
    measured.append(("overlay filleted box", "seam pixels %.3f%%" % (100 * seam_share), "> 0"))
    check(not err and seam_share > 0.0008 and share(pngs[0], is_magenta) > 0.002 and "#0a7de0" in t,
          "overlay of the filleted box: the fillets' seams drawn in their colour (%.3f%% of the picture)" % (100 * seam_share), t)
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p, "seams": False})
    check(not err and pngs and share(pngs[0], is_seam) < 0.0003 and "seams=false" in t, "overlay seams=false: no seams", t)
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": p, "seam_colour": "#00a000", "side": "side_by_side"})
    green = share(pngs[0], lambda r, g, b: g > 120 and r < 90 and b < 90) if pngs else 0
    check(not err and green > 0.0004, "overlay side_by_side seam_colour=#00a000: the seams in green", t)
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    print("measured (for the card):")
    for what, got, want in measured:
        print("  %-32s %-48s want %s" % (what, got, want))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
