# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card I3D (docs/commands/image_to_3d_launcher.md) live, in a test instance of its own (socket /tmp/fi3d.sock, scratch
settings, scratch Claude Desktop config; the user's Sophicfire is never touched). DNURBS_OPEN_URL_LOG is set, so the
platforms' Open buttons write their addresses to a file instead of opening a browser. A watchdog stops the instance
above 1.5 GB or when one call takes more than 90 s.

1. the AI row: Image to 3D right after Asset Library (before Capture), named toolRowImageTo3D, its own icon, its tip;
2. Tools > Image to 3D... right after Form Language...;
3. the button opens the Image to 3D window; each platform's Open writes the right address (Rodin, Hunyuan3D, Tripo,
   Meshy);
5. Import generated result... through the window's own file window: a chair-like GLB made here (+Y up, metres, turned
   30 degrees, off the origin), known height 800: on the ground, +Z up, 800 tall, on x = 0, a reference, on the layer
   "Image to 3D", the window's line shown; one Undo takes it all back;
6. the same chair as an OBJ, through ImageTo3D Import=... Height=800;
7. ImageTo3D typed opens the same window, never a second;
pictures: the AI row, the window, the view after the import (FI3D_LANG=zh_CN: the same in Chinese).

    python3 tests/mcp/test_image_to_3d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import math
import os
import struct
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="fi3d-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/fi3d.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
URLS = ["https://hyper3d.ai", "https://3d.hunyuan.tencent.com", "https://www.tripo3d.ai", "https://www.meshy.ai"]


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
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
                self.inst.proc.kill()
            time.sleep(0.25)


# ---- the chair (mm, +Z up): a seat, four legs, a back; mirror plane x = 0; turned 30 degrees, moved off the origin
def chair():
    verts, quads = [], []

    def box(x0, y0, z0, x1, y1, z1):
        b = len(verts)
        for k in range(8):
            verts.append((x1 if k & 1 else x0, y1 if k & 2 else y0, z1 if k & 4 else z0))
        for q in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
            quads.append(tuple(b + i for i in q))

    box(-200, -200, 430, 200, 200, 470)
    for sx in (-1, 1):
        for sy in (-1, 1):
            box(sx * 185 - 15, sy * 185 - 15, 0, sx * 185 + 15, sy * 185 + 15, 430)
    box(-200, 170, 470, 200, 200, 870)
    c, s = math.cos(math.radians(30)), math.sin(math.radians(30))
    verts = [(x * c - y * s + 500, x * s + y * c + 300, z + 200) for x, y, z in verts]
    return verts, quads


def y_up(p):
    return (p[0], p[2], -p[1])


def write_glb(path):
    verts, quads = chair()
    pos = [tuple(v / 1000.0 for v in y_up(p)) for p in verts]
    idx = [i for q in quads for i in (q[0], q[1], q[2], q[0], q[2], q[3])]
    bin_ = b"".join(struct.pack("<3f", *p) for p in pos)
    pos_len = len(bin_)
    bin_ += struct.pack("<%dI" % len(idx), *idx)
    lo = [min(p[k] for p in pos) for k in range(3)]
    hi = [max(p[k] for p in pos) for k in range(3)]
    gl = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"name": "chair", "mesh": 0}],
          "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
          "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(pos), "type": "VEC3", "min": lo, "max": hi},
                        {"bufferView": 1, "componentType": 5125, "count": len(idx), "type": "SCALAR"}],
          "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": pos_len},
                          {"buffer": 0, "byteOffset": pos_len, "byteLength": len(idx) * 4}],
          "buffers": [{"byteLength": len(bin_)}]}
    js = json.dumps(gl).encode()
    js += b" " * (-len(js) % 4)
    bin_ += b"\0" * (-len(bin_) % 4)
    out = b"glTF" + struct.pack("<II", 2, 12 + 8 + len(js) + 8 + len(bin_))
    out += struct.pack("<I", len(js)) + b"JSON" + js + struct.pack("<I", len(bin_)) + b"BIN\0" + bin_
    with open(path, "wb") as f:
        f.write(out)


def write_obj(path):
    verts, quads = chair()
    with open(path, "w") as f:
        f.write("# generated, +Y up\no chair\n")
        for p in verts:
            f.write("v %g %g %g\n" % y_up(p))
        for q in quads:
            f.write("f %d %d %d %d\n" % tuple(i + 1 for i in q))


LANG = os.environ.get("FI3D_LANG", "")
if LANG:
    ini = os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini")
    os.makedirs(os.path.dirname(ini), exist_ok=True)
    with open(ini, "w", encoding="utf-8") as f:
        f.write("[%%General]\nLanguage=%s\n" % LANG)
SUFFIX = "_" + LANG if LANG else ""
url_log = os.path.join(scratch, "opened.txt")
if os.path.exists(url_log):
    os.remove(url_log)
os.environ["DNURBS_OPEN_URL_LOG"] = url_log  # the instance inherits it: no browser opened
glb, obj = os.path.join(scratch, "chair generated.glb"), os.path.join(scratch, "chair generated.obj")
write_glb(glb)
write_obj(obj)
inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)


def ctl(req, timeout=60):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def shot(name, **where):
    r = ctl(dict({"cmd": "screenshot"}, **where))
    if r.get("png"):
        with open(os.path.join(shots, "i3d_%s%s.png" % (name, SUFFIX)), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    print("     no picture:", json.dumps(r)[:300])
    return False


def windows(name):
    return [w for w in ctl({"cmd": "windows", "controls": True}).get("windows", []) if w.get("name") == name]


def result_text():
    for w in windows("ImageTo3DDialog"):
        for c in w.get("controls", []):
            if c.get("kind") == "label" and ("Image to 3D" in c.get("text", "") or "图层" in c.get("text", "")) and \
                    ("faces" in c.get("text", "") or "个面" in c.get("text", "")):
                return c.get("text", "")
    return ""


def wait_for(pred, seconds=10):
    end = time.time() + seconds
    while time.time() < end:
        v = pred()
        if v:
            return v
        time.sleep(0.3)
    return pred()


def references():
    return [o for o in ctl({"cmd": "scene"}).get("objects", []) if o.get("reference")]


def check_chair(objs, what):
    check(len(objs) == 1, "%s: one object came in" % what, objs)
    if not objs:
        return
    o = objs[0]
    lo, hi = o.get("min") or o.get("box", {}).get("min"), o.get("max") or o.get("box", {}).get("max")
    check(o.get("layer") == "Image to 3D", "%s: on the layer Image to 3D" % what, o)
    check(o.get("reference") is True, "%s: marked a reference" % what, o)
    if lo and hi:
        check(abs(lo[2]) < 0.5 and abs(hi[2] - 800) < 1, "%s: on the ground, +Z up, 800 tall" % what, (lo, hi))
        check(abs(lo[0] + hi[0]) < 2, "%s: its mirror plane on x = 0" % what, (lo, hi))
    else:
        check(False, "%s: the box is listed" % what, o)


try:
    ui = ctl({"cmd": "ui", "menus": True})
    row = ui.get("toolRow", [])
    ids = [b.get("id") for b in row]
    a = ids.index("window.asset_library") if "window.asset_library" in ids else -9
    check(ids[a + 1:a + 3] == ["tools.image_to_3d", "view.view_capture_to_file"], "1: Image to 3D right after Asset Library, before Capture", ids)
    me = [b for b in row if b.get("id") == "tools.image_to_3d"]
    check(me and me[0].get("name") == "toolRowImageTo3D" and me[0].get("artwork") is True, "1: named toolRowImageTo3D, drawn from its own icon", me)
    tip = me[0].get("tip") or me[0].get("toolTip") or "" if me else ""
    check("ImageTo3D" in json.dumps(me, ensure_ascii=False), "1: its tip names ImageTo3D", me)

    def menu_items(menus, path):
        items = menus
        for name in path:
            nxt = None
            for it in items:
                if it.get("text", "").replace("...", "").strip() == name.replace("...", "").strip():
                    nxt = it.get("items", [])
            if nxt is None:
                return None
            items = nxt
        return [it.get("text") for it in items]

    tools = menu_items(ui.get("menus", []), ["Tools"]) or menu_items(ui.get("menus", []), ["工具"]) or []
    want = ("Form Language...", "Image to 3D...") if not LANG else ("造型语言...", "图生3D...")
    fl = tools.index(want[0]) if want[0] in tools else -9
    check(tools[fl + 1:fl + 2] == [want[1]], "2: Tools > %s right after %s" % (want[1], want[0]), tools)

    # ---- 3: the window and its platforms
    r = ctl({"cmd": "press", "window": "main", "target": "toolRowImageTo3D"})
    check(r.get("ok") and wait_for(lambda: windows("ImageTo3DDialog"), 5), "3: the button opens the Image to 3D window", r)
    for key in ("rodin", "hunyuan3d", "tripo", "meshy"):
        r = ctl({"cmd": "press", "window": "ImageTo3DDialog", "target": "imageTo3DOpen_" + key})
        check(r.get("ok"), "3: pressed Open for %s" % key, r)
    opened = open(url_log).read().split() if os.path.exists(url_log) else []
    check(opened == URLS, "3: the four addresses, in order, and no browser", opened)
    shot("window", window="ImageTo3DDialog")

    # ---- 7: typed, the same window
    ctl({"cmd": "run", "text": "ImageTo3D"})
    time.sleep(0.6)
    ctl({"cmd": "run", "text": "ImageTo3D"})
    time.sleep(0.6)
    check(len(windows("ImageTo3DDialog")) == 1, "7: ImageTo3D typed twice: still one window", [w.get("name") for w in ctl({"cmd": "windows", "controls": False}).get("windows", [])])

    # ImageTo3D List typed on the command line names the four addresses.
    ctl({"cmd": "type", "text": "ImageTo3D List"})
    ctl({"cmd": "key", "key": "Enter"})
    hist = wait_for(lambda: (lambda t: t if "meshy.ai" in t else "")("\n".join(ctl({"cmd": "history", "lines": 8}).get("lines", []))), 5)
    check(all(u in hist for u in URLS), "ImageTo3D List typed names the four platforms", hist)

    # ---- 5: the GLB through the window's file window
    undo0 = ctl({"cmd": "state"}).get("undo", {}).get("steps")
    r = ctl({"cmd": "set", "window": "ImageTo3DDialog", "target": "imageTo3DHeight", "value": "800"})
    check(r.get("ok"), "5: known height 800 typed", r)
    r = ctl({"cmd": "press", "window": "ImageTo3DDialog", "target": "imageTo3DImport"})
    check(r.get("ok"), "5: pressed Import generated result...", r)
    fd = wait_for(lambda: [w for w in ctl({"cmd": "windows", "controls": False}).get("windows", []) if w.get("modal")], 6)
    check(bool(fd), "5: the file window opened", fd)
    if fd:
        ctl({"cmd": "set", "window": fd[0].get("title") or fd[0].get("name"), "target": "file", "value": glb})
        ctl({"cmd": "press", "window": fd[0].get("title") or fd[0].get("name"), "target": "Open"})
    line = wait_for(result_text, 15)
    print("     line:", line)
    check(bool(line), "5: the window shows the result line", line)
    check_chair(wait_for(references, 10), "5 GLB")
    undo1 = ctl({"cmd": "state"}).get("undo", {}).get("steps")
    check(undo0 is not None and undo1 == undo0 + 1, "5: one undo step", (undo0, undo1))
    ctl({"cmd": "view", "name": "Perspective"})
    ctl({"cmd": "run", "text": "ZoomExtents"})
    time.sleep(0.8)
    shot("after_import")
    ctl({"cmd": "run", "text": "Undo"})
    time.sleep(0.6)
    sc = ctl({"cmd": "scene"}).get("objects", [])
    check(not sc, "5: one Undo takes it back", sc)
    layers_after = "\n".join(ctl({"cmd": "history", "lines": 4}).get("lines", []))

    # ---- 6: the OBJ, typed
    ctl({"cmd": "run", "text": "ImageTo3D Import=\"%s\" Height=800" % obj})
    objs = wait_for(references, 10)
    if not objs:
        print("     history:", "\n     ".join(ctl({"cmd": "history", "lines": 8}).get("lines", [])))
    check_chair(objs, "6 OBJ")
    line = wait_for(result_text, 5)
    check(bool(line), "6: the window shows the result line", line)
    ctl({"cmd": "run", "text": "Undo"})
    time.sleep(0.6)
    check(not ctl({"cmd": "scene"}).get("objects", []), "6: one Undo takes it back")
    check(shot("window_row"), "a picture of the whole window (the AI row at its foot)")
finally:
    dog.stop_flag = True
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
