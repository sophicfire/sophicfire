# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 60D (docs/commands/batch60_ai_reliability.md "60D 无窗口运行（headless MCP）"), live:
- a headless test instance (`--headless`: no window, Qt's offscreen platform) runs a 59E-2 scoring task's reference (the
  twisted tower, data/mcp/eval/curved59/c59_02_twisted_tower.json) through MCP as a window instance does: the same
  objects, and its screenshot from the same camera within a pixel difference of the window instance's;
- window-only tools say there is no window; save_as writes in the instance's --files folder without asking and is
  refused elsewhere (nobody to ask); the quit request keeps unsaved changes in a recovery file and says where;
- start-up time and memory of a headless and a window instance, and the peak of two headless instances working at once.
Test instances of its own (sockets /tmp/sf60d.sock and /tmp/sf60d2.sock, scratch settings and Claude Desktop config); a
watchdog kills them (their pids only) above 1.5 GB, when one call takes more than 120 s, or after 90 s without a call.

    python3 tests/mcp/test_headless_60d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch]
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
import evallib as ev  # noqa: E402
from reference import play  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else ev.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="sf60d-")
os.makedirs(scratch, exist_ok=True)
SOCK, SOCK2 = "/tmp/sf60d.sock", "/tmp/sf60d2.sock"
TASK = os.path.join(HERE, "..", "..", "data", "mcp", "eval", "curved59", "c59_02_twisted_tower.json")
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 120, 90
# The camera both pictures are taken from (the tower 30 m x 30 m x 90 m at the origin, seen from the south-west).
CAMERA = {"view": "Perspective", "eye": [-180000, -240000, 120000], "target": [0, 0, 45000], "lens": 50}
MEAN_LIMIT, SHARE_LIMIT = 6.0, 0.04  # mean difference (0-255) and the share of pixels off by more than 40
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    sys.stdout.flush()
    failed += 0 if ok else 1


def rss_mb(pid):
    try:
        return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(pid)]).strip() or 0) / 1024.0
    except (subprocess.CalledProcessError, ValueError):
        return 0.0


class Watchdog:
    """Watches this test's own instances (their pids only): kills one above LIMIT_MB resident, when a call runs longer
    than LIMIT_S, or after IDLE_S without a call; keeps each one's peak and the peak of their sum."""

    def __init__(self, insts):
        self.insts, self.peaks, self.sum_peak = insts, [0.0] * len(insts), 0.0
        self.calls, self.last, self.stop_flag = 0, time.time(), False
        self.lock = threading.Lock()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            total, now = 0.0, time.time()
            while len(self.peaks) < len(self.insts):
                self.peaks.append(0.0)
            for i, inst in enumerate(list(self.insts)):
                if not inst.proc or inst.proc.poll() is not None:
                    continue
                mb = rss_mb(inst.proc.pid)
                self.peaks[i] = max(self.peaks[i], mb)
                total += mb
                idle = self.calls == 0 and now - self.last > IDLE_S
                if mb > LIMIT_MB or idle:
                    print("watchdog: killed %s (%.0f MB, idle %s)" % (inst.sock, mb, idle))
                    inst.proc.kill()
            self.sum_peak = max(self.sum_peak, total)
            time.sleep(0.25)

    def call(self, m, tool, args):
        with self.lock:
            self.calls += 1
        try:
            r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S)
        finally:
            with self.lock:
                self.calls -= 1
                self.last = time.time()
        return r


def png_pixels(data):
    """An 8-bit PNG (as Qt writes them) to (width, height, rows of RGB tuples)."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos, idat, w = 8, b"", 0
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            assert depth == 8 and ctype in (0, 2, 4, 6), (depth, ctype)
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    bpp = {0: 1, 2: 3, 4: 2, 6: 4}[ctype]
    raw, stride, prev, rows = zlib.decompress(idat), w * bpp, bytearray(w * bpp), []
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b, c = prev[x], prev[x - bpp] if x >= bpp else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append([(line[i], line[i + 1], line[i + 2]) if bpp >= 3 else (line[i],) * 3 for i in range(0, stride, bpp)])
        prev = line
    return w, h, rows


def shrink(w, h, rows, aspect, out_w=200):
    """The middle of the picture at the given aspect (width / height), box-averaged down to out_w pixels wide."""
    if w / h > aspect:
        cw, ch = int(h * aspect), h
    else:
        cw, ch = w, int(w / aspect)
    x0, y0 = (w - cw) // 2, (h - ch) // 2
    out_h = max(1, int(out_w / aspect))
    out = []
    for oy in range(out_h):
        ya, yb = y0 + oy * ch // out_h, y0 + max(oy * ch // out_h + 1, (oy + 1) * ch // out_h)
        row = []
        for ox in range(out_w):
            xa, xb = x0 + ox * cw // out_w, x0 + max(ox * cw // out_w + 1, (ox + 1) * cw // out_w)
            s, n = [0, 0, 0], 0
            for y in range(ya, yb, max(1, (yb - ya) // 4)):
                for x in range(xa, xb, max(1, (xb - xa) // 4)):
                    p = rows[y][x]
                    s[0] += p[0]; s[1] += p[1]; s[2] += p[2]; n += 1
            row.append((s[0] / n, s[1] / n, s[2] / n))
        out.append(row)
    return out


def difference(a, b):
    """Mean absolute difference (0-255) and the share of pixels off by more than 40 in some channel."""
    total, off, n = 0.0, 0, 0
    for ra, rb in zip(a, b):
        for pa, pb in zip(ra, rb):
            d = [abs(pa[i] - pb[i]) for i in range(3)]
            total += sum(d) / 3
            off += 1 if max(d) > 40 else 0
            n += 1
    return total / n, off / n


def text_of(r):
    return "\n".join(c.get("text", "") for c in r.get("result", {}).get("content", []) if c.get("type") == "text")


def image_of(r):
    imgs = [c for c in r.get("result", {}).get("content", []) if c.get("type") == "image"]
    return base64.b64decode(imgs[0]["data"]) if imgs else b""


class Run:
    """One instance running the task's reference: its start-up time, memory and the picture."""

    def __init__(self, headless, sock, name, dog_insts):
        self.headless, self.sock, self.dir = headless, sock, os.path.join(scratch, name)
        os.makedirs(self.dir, exist_ok=True)
        self.inst = ev.Instance(app, sock, self.dir, tier="Full", headless=headless)
        dog_insts.append(self.inst)
        self.objects, self.png, self.log, self.error = None, b"", [], None

    def start(self):
        self.inst.start(timeout=60)
        self.startup = self.inst.started_seconds
        time.sleep(1.0)
        self.rss_start = rss_mb(self.inst.proc.pid)
        self.m = ev.Mcp(app, self.sock, self.dir)
        return self

    def build(self, dog):
        try:
            task = json.load(open(TASK, encoding="utf-8"))
            steps = [s for s in task["reference"] if not (isinstance(s, dict) and s.get("tool") == "screenshot")]

            class Through:  # the reference's calls through the watchdog
                def __init__(self, m):
                    self.m = m

                def call(self, tool, args=None):
                    r = dog.call(self.m, tool, args or {})
                    return text_of(r), bool(r.get("result", {}).get("isError")) or "error" in r

            play(Through(self.m), self.inst, steps, self.log)
            self.objects = len(ev.ask(self.sock, {"cmd": "scene"}).get("objects", []))
            dog.call(self.m, "set_camera", CAMERA)
            self.png = image_of(dog.call(self.m, "screenshot", {"view": "Perspective", "max_width": 1000}))
            self.rss_end = rss_mb(self.inst.proc.pid)
        except Exception as e:  # noqa: BLE001 - reported as a failure
            self.error = repr(e)


def stop_all(runs):
    for r in runs:
        try:
            r.m.close()
        except Exception:  # noqa: BLE001
            pass
        r.inst.stop()
    for s in (SOCK, SOCK2):
        try:
            os.remove(s)
        except OSError:
            pass


def bridge_killed():
    """`--mcp --headless` killed outright (as a client that crashes): its Sophicfire notices within a few seconds and
    quits, keeping the unsaved model in its recovery file."""
    d = os.path.join(scratch, "bridge")
    os.makedirs(os.path.join(d, "settings"), exist_ok=True)
    with open(os.path.join(d, "claude_desktop_config.json"), "w") as f:
        f.write("{}\n")
    env = dict(os.environ, DNURBS_SETTINGS_DIR=os.path.join(d, "settings"), DNURBS_CLAUDE_DESKTOP_CONFIG=os.path.join(d, "claude_desktop_config.json"))
    log = open(os.path.join(d, "log.txt"), "w+")
    p = subprocess.Popen([app, "--mcp", "--headless", "--control-socket", SOCK, "--recovery-dir", os.path.join(d, "rec")],
                         stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, text=True, env=env)
    child = None
    try:
        p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {},
                                                                                             "clientInfo": {"name": "t", "version": "1"}}}) + "\n")
        p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "run_command", "arguments": {"command": "Sphere 0,0,0 5"}}}) + "\n")
        p.stdin.flush()
        p.stdout.readline()
        p.stdout.readline()
        log.seek(0)
        m = __import__("re").search(r"pid (\d+), socket", log.read())
        child = int(m.group(1)) if m else None
        p.kill()
        p.wait(10)
        gone = False
        for _ in range(100):  # at most 10 s
            try:
                os.kill(child, 0)
            except (OSError, TypeError):
                gone = True
                break
            time.sleep(0.1)
        rec = os.path.join(d, "rec")
        kept = [f for f in os.listdir(rec)] if os.path.isdir(rec) else []
        check(child and gone and len(kept) == 1 and not os.path.exists(SOCK),
              "the bridge killed: its headless Sophicfire quit by itself, the sphere kept in %s" % (kept,), log.name)
    finally:
        if p.poll() is None:
            p.kill()
        if child:
            try:
                os.kill(child, 9)  # only if it is still there (it should not be)
            except OSError:
                pass


insts = []
dog = Watchdog(insts)
try:
    bridge_killed()
    # 1. One headless instance: the task, the window-only tools, save_as, quit with a recovery file.
    h = Run(True, SOCK, "headless", insts).start()
    st = ev.ask(SOCK, {"cmd": "state"})
    check(st.get("headless") is True and st.get("recovery_file", "").startswith(os.path.join(h.dir, "recovery")),
          "headless instance: state says headless and where the recovery file goes", st)
    h.build(dog)
    check(h.error is None and h.objects and h.png[:4] == b"\x89PNG", "headless: the twisted tower's reference built and shot (%s objects)" % h.objects,
          h.error or "\n".join(h.log)[-3000:])
    r = dog.call(h.m, "get_markup", {})
    check(r.get("result", {}).get("isError") and "not available without a window" in text_of(r), "headless: get_markup says there is no window", text_of(r))
    r = dog.call(h.m, "get_render_request", {})
    check(r.get("result", {}).get("isError") and "not available without a window" in text_of(r), "headless: get_render_request says there is no window", text_of(r))
    inside = os.path.join(h.dir, "tower.3dm")
    r = dog.call(h.m, "save_as", {"path": inside})
    check(not r.get("result", {}).get("isError") and os.path.exists(inside), "headless: save_as in its --files folder, without asking", text_of(r))
    outside_dir = tempfile.mkdtemp(prefix="sf60d-out-")
    outside = os.path.join(outside_dir, "tower.3dm")
    r = dog.call(h.m, "save_as", {"path": outside})
    check(r.get("result", {}).get("isError") and "runs headless" in text_of(r) and not os.path.exists(outside),
          "headless: save_as elsewhere refused (nobody to ask)", text_of(r))
    shutil.rmtree(outside_dir, ignore_errors=True)
    dog.call(h.m, "run_command", {"command": "Sphere 0,0,100000 3000"})
    h.m.close()
    q = h.inst.quit()
    kept = q.get("recovery", "")
    check(q.get("ok") and kept.startswith(os.path.join(h.dir, "recovery")) and os.path.getsize(kept) > 1000,
          "headless: quit keeps the unsaved sphere in a recovery file and says where", q)
    check(not os.path.exists(SOCK), "headless: its socket removed on quit")

    # 2. A window instance, the same task, the same camera.
    w = Run(False, SOCK2, "window", insts).start()
    w.build(dog)
    check(w.error is None and w.objects == h.objects, "window instance: the same task, the same objects (%s and %s)" % (h.objects, w.objects),
          w.error or "\n".join(w.log)[-3000:])
    stop_all([w])
    if h.png and w.png:
        hw, hh, hr = png_pixels(h.png)
        ww, wh, wr = png_pixels(w.png)
        aspect = min(hw / hh, ww / wh)
        mean, share = difference(shrink(hw, hh, hr, aspect), shrink(ww, wh, wr, aspect))
        check(mean < MEAN_LIMIT and share < SHARE_LIMIT,
              "screenshot headless (%dx%d) against window (%dx%d): mean difference %.2f (limit %.1f), %.1f%% of pixels off (limit %.0f%%)"
              % (hw, hh, ww, wh, mean, MEAN_LIMIT, share * 100, SHARE_LIMIT * 100))
        with open(os.path.join(scratch, "headless.png"), "wb") as f:
            f.write(h.png)
        with open(os.path.join(scratch, "window.png"), "wb") as f:
            f.write(w.png)
    hp, wp = dog.peaks[insts.index(h.inst)], dog.peaks[insts.index(w.inst)]
    print("     start-up: headless %.1f s, window %.1f s" % (h.startup, w.startup))
    print("     memory: headless %.0f MB at start, %.0f MB peak; window %.0f MB at start, %.0f MB peak" % (h.rss_start, hp, w.rss_start, wp))

    # 3. Two headless instances at once, the same task in each.
    dog.sum_peak = 0.0
    a, b = Run(True, SOCK, "headless_a", insts), Run(True, SOCK2, "headless_b", insts)
    t0 = time.time()
    starters = [threading.Thread(target=x.start) for x in (a, b)]
    [t.start() for t in starters]
    [t.join() for t in starters]
    builders = [threading.Thread(target=x.build, args=(dog,)) for x in (a, b)]
    [t.start() for t in builders]
    [t.join() for t in builders]
    took = time.time() - t0
    check(a.error is None and b.error is None and a.objects == b.objects == h.objects, "two headless instances at once: both built the tower",
          (a.error, b.error, a.objects, b.objects))
    print("     two at once: %.1f s for both; peak %.0f MB and %.0f MB, together %.0f MB" % (took, dog.peaks[insts.index(a.inst)], dog.peaks[insts.index(b.inst)], dog.sum_peak))
    for x in (a, b):
        x.m.close()
        x.inst.quit()
    stop_all([a, b])
finally:
    dog.stop_flag = True
    for inst in insts:
        inst.stop()
    for s in (SOCK, SOCK2):
        try:
            os.remove(s)
        except OSError:
            pass
    if len(sys.argv) <= 2:
        shutil.rmtree(scratch, ignore_errors=True)
print("FAILED %d" % failed if failed else "all passed")
sys.exit(1 if failed else 0)
