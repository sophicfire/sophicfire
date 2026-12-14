# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39B1 (docs/commands/batch39_plan.md): the image tools, live in a test instance of DNURBS of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops the instance above
1.5 GB or when one call takes more than 90 s. The reference images are the model's own screenshots (no outside images).

- reference_image op=measure: lengths from two pixels of the image in a Front view (the silhouette's box) and in a
  Perspective view on a plane at the part's depth; a known length's scale; errors told;
- view_proportions sections=: the image's width against the model's at heights, before and after the model is made
  narrower (the difference in model units and which edges are off); the model's cut;
- reference_image op=overlay: the model's lines in their own colour, side_by_side by mode= too, a region drawn larger;
- reference_image op=guess: hidden sizes marked as guesses, or worked out.

    python3 tests/mcp/test_batch39b1_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import base64
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39b1-")
sock = os.path.join(tempfile.gettempdir(), "dn39b1-%d.sock" % os.getpid())  # short: a socket path has a length limit
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + detail.replace("\n", "\n     ")))
    failed += 0 if ok else 1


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


def show(what, text):
    print("---- %s\n%s" % (what, "\n".join("   | " + l for l in text.splitlines()[:30])))


def numbers(text):
    i = text.find("numbers: ")
    return json.loads(text[i + 9:].splitlines()[0]) if i >= 0 else {}


def png_size(data):
    return struct.unpack(">II", data[16:24]) if data[:8] == b"\x89PNG\r\n\x1a\n" else (0, 0)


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


def magenta_share(data):
    w, h, rows = png_pixels(data)
    hits = sum(1 for row in rows[::2] for (r, g, b) in row[::2] if r > 170 and g < 110 and b > 70 and r - g > 90)
    return hits / max(1, (w // 2) * (h // 2))


def shoot(view, path):
    t, err, pngs = raw("screenshot", {"view": view})
    with open(path, "wb") as f:
        f.write(pngs[0])
    return png_size(pngs[0])


def model_box_in_image(view, path):
    """The model's box in the view (view_proportions), in pixels of the image fitted into it, grown by 5%."""
    t, _ = call("view_proportions", view=view)
    b = numbers(t)["whole"]["box_px"]
    t, _ = call("reference_image", op="measure", view=view, path=path, points=[[0, 0], [1, 0]], known={"points": [[0, 0], [1, 0]], "length": 1})
    x0, y0, s = numbers(t)["fit"]
    l, tp, r, bt = (b[0] - x0) / s, (b[1] - y0) / s, (b[2] - x0) / s, (b[3] - y0) / s
    gx, gy = (r - l) * 0.05, (bt - tp) * 0.05
    return [l - gx, tp - gy, r + gx, bt + gy]


try:
    # ---- a cylinder 2000 across, 4000 high, standing at the origin; its Front view's picture as the reference image
    t, err = call("run_command", command="Cylinder 0,0,500 1000 4000")  # above the ground: the grid's line apart from it
    check(not err, "a cylinder", t)
    call("run_command", command="SelNone")  # no gumball in the pictures
    call("set_camera", view="Front", fit=True)
    front_png = os.path.join(scratch, "front.png")
    size = shoot("Front", front_png)
    check(size[0] > 100, "the Front view's own screenshot as the reference image", str(size))

    # The silhouette's box in the image, and its size in the model (Front: parallel, exact), inside a box round the
    # model's (as a client reads it round the object on the image).
    clip_f = model_box_in_image("Front", front_png)
    t, err = call("reference_image", op="measure", view="Front", path=front_png, silhouette=True, box=clip_f)
    show("measure silhouette (Front)", t)
    n = numbers(t)
    box = n.get("silhouette_px")
    wh = n.get("silhouette_model", [0, 0])
    check(not err and box and abs(wh[0] - 2000) < 60, "op=measure silhouette: the cylinder 2000 across in the Front view", t)
    # Two points of the image: its width at mid-height and its height.
    if box:
        cy = (box[1] + box[3]) / 2
        t, err = call("reference_image", op="measure", view="Front", path=front_png,
                      segments=[{"label": "width", "points": [[box[0], cy], [box[2], cy]]},
                                {"label": "height", "points": [[(box[0] + box[2]) / 2, box[1]], [(box[0] + box[2]) / 2, box[3]]]}])
        show("measure points (Front)", t)
        segs = {s["label"]: s for s in numbers(t).get("segments", [])}
        check(not err and abs(segs.get("width", {}).get("length", 0) - 2000) < 60 and abs(segs.get("height", {}).get("length", 0) - 4000) < 100,
              "op=measure: the width 2000 and the height 4000 from two pixels each", t)
        # A known length: the height told as 8000: the camera's scale is off by x2.
        t, err = call("reference_image", op="measure", view="Front", path=front_png, plane="y=0",
                      points=[[box[0], cy], [box[2], cy]],
                      known={"points": [[(box[0] + box[2]) / 2, box[1]], [(box[0] + box[2]) / 2, box[3]]], "length": 8000})
        show("measure with a known length", t)
        segs = numbers(t).get("segments", [])
        check(not err and re.search(r"off by x(1\.9|2\.0)", t) and segs and abs(segs[0]["length"] - 4000) < 120,
              "op=measure known=: the camera's scale against a known length, the lengths scaled", t)
        # Known only (no camera): units per pixel.
        t, err = call("reference_image", op="measure", view="Perspective", path=front_png, points=[[0, 0], [100, 0]],
                      known={"points": [[0, 0], [50, 0]], "length": 1000})
        check(not err and abs(numbers(t)["segments"][0]["length"] - 2000) < 1e-6 and "by the known length" in t,
              "op=measure known= alone: lengths by units per pixel", t)

    # ---- sections: the image (the Front screenshot) against the model, before and after the cylinder is made narrower
    t, err = call("view_proportions", view="Front", path=front_png, sections=[1500, 3500])
    show("sections, the same model", t)
    secs = numbers(t).get("sections", [])
    check(not err and len(secs) == 2 and all(abs(s.get("off", 1)) < 0.03 for s in secs) and "within 2%" in t,
          "view_proportions sections=: the image and the model agree at both heights", t)
    check("the model's cut at z=1500: 2000 across the view x 2000 deep" in t, "sections: the model's own cut (across x deep)", t)
    call("undo")
    t, err = call("run_command", command="Cylinder 0,0,500 800 4000")
    call("run_command", command="SelNone")  # no gumball in the pictures
    t, err = call("view_proportions", view="Front", path=front_png, sections=[2500])
    show("sections, the model narrower", t)
    secs = numbers(t).get("sections", [])
    ok = secs and abs(secs[0].get("image", 0) - 2000) < 60 and abs(secs[0].get("model", 0) - 1600) < 50 and abs(secs[0].get("diff", 0) + 400) < 60
    check(not err and ok and re.search(r"the model is \d+ narrower", t) and "left edge" in t and "inside" in t,
          "sections: at z=2500 the image is 2000 wide, the model 1600: 400 narrower, both edges inside", t)
    # Edges given by hand and along x.
    if box:
        t, err = call("view_proportions", view="Front", path=front_png, sections=[{"at": 2500, "image": [box[0], box[2]]}])
        secs = numbers(t).get("sections", [])
        check(not err and secs and abs(secs[0].get("image", 0) - 2000) < 60, "sections: the image's edges given by hand", t)
    t, err = call("view_proportions", view="Front", sections=[2000], axis="x")
    check(not err and "x=2000" in t, "sections axis=x: across the other way (no image: the model only)", t)
    t, err = call("view_proportions", view="Front", sections="no")
    check(err, "sections not a list: told", t)

    # ---- perspective: measure on a plane at the part's depth
    call("set_camera", view="Perspective", fit=True)
    persp_png = os.path.join(scratch, "persp.png")
    shoot("Perspective", persp_png)
    if os.environ.get("DN39B1_KEEP"):  # to look at the picture after a failure
        shutil.copy(persp_png, os.environ["DN39B1_KEEP"])
    t, err = call("reference_image", op="measure", view="Perspective", path=persp_png, silhouette=True, at=[0, 0, 2500],
                  box=model_box_in_image("Perspective", persp_png))
    show("measure silhouette (Perspective, at the axis)", t)
    wh = numbers(t).get("silhouette_model", [0, 0])
    # The silhouette's widest extent (the nearer rim looks wider) on the plane through the axis: a little over 1600.
    check(not err and 1600 <= wh[0] < 1600 * 1.3, "op=measure silhouette at=[0, 0, 2500]: a little over 1600 across in Perspective", t)
    t, err = call("view_proportions", view="Perspective", path=persp_png, sections=[1500, 2500, 3500])
    show("sections in Perspective, the same model", t)
    secs = numbers(t).get("sections", [])
    check(not err and len(secs) == 3 and all(abs(s.get("off", 1)) < 0.03 for s in secs),
          "sections in Perspective: the image (the same model) and the model agree within 3%", t)
    t, err = call("reference_image", op="measure", view="Perspective", path=persp_png, points=[[10, 10], [60, 10]])
    check(not err and "Perspective: a length is right only at the depth" in t, "perspective without a plane: told it is at the target's depth", t)
    t, err = call("reference_image", op="measure", view="Perspective", path=persp_png, points=[[10, 10]])
    check(err and "points is [[x1, y1], [x2, y2]]" in t, "a bad point list: told", t)
    t, err = call("reference_image", op="measure", view="Perspective", path=persp_png, points=[[10, 10], [60, 10]], plane="w=3")
    check(err and "plane is" in t, "a bad plane: told", t)

    # ---- overlay (the Front image of the 2000 cylinder over the 1600 one): the model's lines in their own colour; side
    # by side by mode=; a region larger
    def keep(name, data):
        if os.environ.get("DN39B1_KEEP") and data:
            with open(os.path.join(os.path.dirname(os.environ["DN39B1_KEEP"]), "39b1_" + name + ".png"), "wb") as f:
                f.write(data[0])
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Front", "path": front_png})
    keep("overlay_lines", pngs)
    check(not err and pngs and magenta_share(pngs[0]) > 0.002 and "in #e0147a on top" in t and "1: fully, 0: not at all" in t,
          "overlay: the model's lines in magenta over the image, opacity's direction told", t)
    w0, h0 = png_size(pngs[0]) if pngs else (0, 0)
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Front", "path": front_png, "style": "blend"})
    keep("overlay_blend", pngs)
    check(not err and pngs and magenta_share(pngs[0]) < 0.0005, "overlay style=blend: the old screenshot blend (no magenta)", t)
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Front", "path": front_png, "mode": "side_by_side"})
    keep("overlay_side", pngs)
    w1, h1 = png_size(pngs[0]) if pngs else (0, 0)
    check(not err and "Left:" in t and abs(w1 - 2 * w0) <= 2 and h1 == h0, "overlay mode=side_by_side: two pictures side by side", "%s %s %s" % (t, (w0, h0), (w1, h1)))
    reg = [clip_f[0], clip_f[1], clip_f[2], clip_f[1] + (clip_f[2] - clip_f[0]) * 0.8]
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Front", "path": front_png, "region": reg})
    keep("overlay_region", pngs)
    w2, h2 = png_size(pngs[0]) if pngs else (0, 0)
    check(not err and "drawn" in t and "times larger" in t and w2 > 0 and abs(w2 / h2 - 1 / 0.8) < 0.1 and magenta_share(pngs[0]) > 0.002,
          "overlay region=: a part of the image drawn larger", "%s %s" % (t, (w2, h2)))
    t, err, pngs = raw("reference_image", {"op": "overlay", "view": "Perspective", "path": front_png, "region": [5000, 5000, 6000, 6000]})
    check(err and "outside the image" in t, "overlay region outside the image: told", t)

    # ---- guess
    t, err = call("reference_image", op="guess", sizes=["wall_height", "roof_pitch", "overhang"], known={"span": 7000, "ridge_height": 5870})
    show("guess", t)
    check(not err and t.count("GUESS (") == 3 and "roof_pitch: 39" in t, "op=guess: three sizes, each marked GUESS", t)
    t, err = call("reference_image", op="guess", sizes=["roof_pitch"], known={"span": 7000, "ridge_height": 5870, "wall_height": 3000})
    check(not err and "not a guess" in t and "GUESS (" not in t, "op=guess with the sizes known: worked out, not a guess", t)
    t, err = call("reference_image", op="guess")
    check(err and "wall_height" in t, "op=guess without sizes lists them", t)
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
