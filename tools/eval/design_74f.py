# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 74F (docs/commands/batch74_design_moves_library.md "74F"): the design-moves library on 20 vague briefs.

Each brief of tools/eval/design_briefs_74f.json is made twice in a test instance of its own (headless, socket
/tmp/sf74f.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched), on the same mass:
  - base: without the library, the style path as before batch 74: find_styles query=<brief>, the best style, a Box of
    the brief's size, ArchStyle Style=<it>;
  - lib: with the library, intent op=design say=<brief> size= height= (the same mass);
  - steps (for the briefs listed in "step_by_step"): the guide's path by hand: Box, find_moves, apply_move the first two
    ready moves in different slots.
For each run: the calls, the seconds, the errors, a picture from the south-west with the same camera for every run of a
brief, style_fit (the run's own style, and for lib also the base's style) and, for lib and steps, every chosen move's
checks (pass / value). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s (that brief is
recorded as failed and the instance started again).

    python3 tools/eval/design_74f.py --out DIR [--briefs b01,b02] [--app PATH] [--socket /tmp/sf74f.sock]
        writes DIR/results.json and DIR/pictures/<brief>_<run>.png
    python3 tools/eval/design_74f.py --out DIR --judge JUDGE_DIR [--seed N] [--prefix form74f]
        the blind pairs: JUDGE_DIR/<prefix>_<brief>.png (base and lib side by side, randomly left / right),
        JUDGE_DIR/prompt.md, and JUDGE_DIR/../judge<card>_key.json (kept apart: never shown to the judge; card 74I:
        --prefix form74i writes judge74i_key.json)

Standard library only.
"""
import argparse
import base64
import json
import os
import random
import re
import struct
import subprocess
import sys
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import evallib  # noqa: E402

LIMIT_MB, LIMIT_S = 1500, 90
BRIEFS = os.path.join(HERE, "design_briefs_74f.json")


class Watchdog:
    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag, self.killed = inst, 0.0, None, False, ""
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            proc = self.inst.proc
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(proc.pid)]).strip() or 0) / 1024.0 if proc else 0.0
            except (subprocess.CalledProcessError, ValueError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and proc and proc.poll() is None:
                self.killed = "%.0f MB%s" % (mb, ", a call over %d s" % LIMIT_S if over else "")
                print("WATCHDOG: killing the instance (%s)" % self.killed, flush=True)
                proc.kill()
            time.sleep(0.25)


class Session:
    """The instance, its MCP client and the counters of one run."""

    def __init__(self, app, sock, scratch):
        self.app, self.sock, self.scratch = app, sock, scratch
        self.start()

    def start(self):
        self.inst = evallib.Instance(self.app, self.sock, self.scratch, tier="Modeling", headless=True).start()
        self.dog = Watchdog(self.inst)
        try:
            self.m = evallib.Mcp(self.app, self.sock, self.scratch)
            self.reset()
            self.call("run_command", count=False, command="Units Scale=No Millimeters")
        except BaseException:
            self.dog.stop_flag = True
            self.inst.stop()
            raise

    def stop(self):
        self.dog.stop_flag = True
        try:
            self.m.close()
        except Exception:
            pass
        self.inst.stop()

    def restart(self):
        self.stop()
        if os.path.exists(self.sock):
            os.remove(self.sock)
        self.start()

    def alive(self):
        return self.inst.proc is not None and self.inst.proc.poll() is None

    def reset(self):
        self.calls, self.errors, self.seconds = 0, [], 0.0

    def call(self, tool, count=True, **args):
        """(text, images, error); counted in the run's calls and seconds unless count=False."""
        self.dog.call_started = time.time()
        t0 = time.time()
        try:
            r = self.m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None
        dt = time.time() - t0
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        images = [c.get("data", "") for c in res.get("content", []) if c.get("type") == "image"]
        err = bool(res.get("isError")) or "error" in r
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        if count:
            self.calls += 1
            self.seconds += dt
            if err:
                self.errors.append("%s: %s" % (tool, text[:300]))
        return text, images, err

    def objects(self):
        return evallib.ask(self.sock, {"cmd": "scene"}).get("objects", [])

    def clear(self):
        self.call("send_input", count=False, key="Escape")
        self.call("run_command", count=False, command="Show")
        if self.objects():
            self.call("run_command", count=False, command="SelAll")
            self.call("run_command", count=False, command="Delete")
        self.call("send_input", count=False, key="Escape")
        # what was deleted stays in the undo history: a 24-storey building is ~250 MB, and four of them reached the
        # watchdog's 1.5 GB (the runs never undo across briefs)
        self.call("run_command", count=False, command="ClearUndo Yes")


def mm(v):
    return int(round(v * 1000))


def camera(b):
    """The same south-west view for every run of a brief: framed on the brief's mass, with room for what a move adds."""
    L, D, H = b["size"][0], b["size"][1], b["height"]
    tx, ty, tz = L / 2, D / 2, H * 0.45
    reach = max(L, D * 1.4, H * 1.6) * 1.55 + 4  # a tower's height counts more (its top was cut off at 1.1)
    ex, ey, ez = tx - reach * 0.62, ty - reach * 0.78, tz + reach * 0.45
    return {"view": "Perspective", "eye": [mm(ex), mm(ey), mm(ez)], "target": [mm(tx), mm(ty), mm(tz)], "lens": 35}


def picture(s, b, path):
    s.call("run_command", count=False, command="SelNone")  # no selection highlight or gizmo in the picture
    s.call("set_camera", count=False, **camera(b))
    t, imgs, e = s.call("screenshot", count=False, view="Perspective", display="rendered", max_width=900)
    if imgs:
        with open(path, "wb") as f:
            f.write(base64.b64decode(imgs[0]))
        return path
    return ""


def visible_ids(s):
    return [o["id"] for o in s.objects() if not o.get("hidden") and o.get("visible", True)]


def style_fit(s, ids, style):
    if not ids or not style:
        return None
    t, _, e = s.call("check", count=False, ids=ids, checks=["style_fit"], style=style)
    for line in t.splitlines():  # one JSON line per building read: its criteria, each pass or not
        if line.startswith("{") and '"criteria"' in line:
            try:
                crit = json.loads(line).get("criteria", [])
            except ValueError:
                continue
            return {"style": style, "passed": sum(1 for c in crit if c.get("pass")), "total": len(crit),
                    "failed": ["%s %s" % (c.get("measure"), c.get("value")) for c in crit if not c.get("pass")]}
    return {"style": style, "error": t[:300]}


def top_style(text):
    """The first architectural style find_styles lists (its rows "- id: Name (matched ...) - ..."; form languages,
    listed after, are not for buildings)."""
    for line in text.split("Form languages", 1)[0].splitlines():
        m = re.match(r"- ([a-z0-9][a-z0-9-]+): ", line)
        if m:
            return m.group(1)
    m = re.search(r"ArchStyle Style=([a-z0-9-]+)", text)
    return m.group(1) if m else ""


def move_checks(text, last_move=""):
    """Every check line of the moves on the final building: [{move, check, value, pass}]. The answer says
    "Checks (n of m pass):" for the move just applied and "Checks of <id>, applied before (...):" for the earlier ones."""
    out, move = [], ""
    applied = re.findall(r"apply_move id=([a-z0-9-]+)", text)
    last = applied[-1] if applied else last_move
    for line in text.splitlines():
        m = re.match(r"\s*Checks of ([a-z0-9-]+)\b", line)
        if m:
            move = m.group(1)
            continue
        if re.match(r"\s*Checks \(\d+ of \d+ pass\)", line):
            move = last
            continue
        m = re.match(r"\s*- ([a-z_][a-z0-9_]*) = (.*?): (pass|FAIL)\b", line)
        if m and move:
            out.append({"move": move, "check": m.group(1), "value": m.group(2), "pass": m.group(3) == "pass"})
    return out


def run_base(s, b, pics):
    s.clear()
    s.reset()
    L, D, H = b["size"][0], b["size"][1], b["height"]
    t, _, e = s.call("find_styles", query=b["say"], limit=5)
    style = top_style(t)
    known = {o["id"] for o in s.objects()}
    s.call("run_command", command="Box 0,0,0 %d,%d,0 %d" % (mm(L), mm(D), mm(H)))
    box = [o["id"] for o in s.objects() if o["id"] not in known]
    s.call("select", ids=box)
    t2, _, e2 = s.call("run_command", command="ArchStyle Style=%s" % (style or "neutral"))
    evallib.wait_idle(s.sock, 60)
    ids = visible_ids(s)
    r = {"style": style or "neutral", "find_styles": t[:1500], "answer": t2[:1500], "calls": s.calls,
         "seconds": round(s.seconds, 2), "errors": list(s.errors), "objects": len(ids)}
    r["picture"] = picture(s, b, os.path.join(pics, "%s_base.png" % b["id"]))
    r["style_fit"] = style_fit(s, ids, r["style"])
    return r


def run_lib(s, b, pics, base_style):
    s.clear()
    s.reset()
    L, D, H = b["size"][0], b["size"][1], b["height"]
    t, _, e = s.call("intent", op="design", say=b["say"], size=[mm(L), mm(D)], height=mm(H), storeys=b["storeys"])
    evallib.wait_idle(s.sock, 60)
    ids = visible_ids(s)
    m = re.search(r"^Style:?\s*([a-z0-9-]+)", t, re.M) or re.search(r"style[: ]+([a-z0-9-]+)", t)
    style = m.group(1) if m else "neutral"
    moves = re.findall(r"^\s*\d\.\s+([a-z0-9-]+)\s+\[", t, re.M)
    note = re.search(r"^note: (.*)$", t, re.M)  # card 74I: what the library lacks for this type
    why = re.search(r"^style: [a-z0-9-]+ \((.*)\)$", t, re.M)
    r = {"style": style, "style_why": why.group(1) if why else "", "note": note.group(1) if note else "", "moves": moves, "answer": t,
         "calls": s.calls, "seconds": round(s.seconds, 2),
         "errors": list(s.errors), "objects": len(ids), "checks": move_checks(t)}
    r["picture"] = picture(s, b, os.path.join(pics, "%s_lib.png" % b["id"]))
    r["style_fit"] = style_fit(s, ids, style)
    r["style_fit_base"] = style_fit(s, ids, base_style) if base_style and base_style != style else None
    return r


def ready_moves(text):
    """find_moves' rows in order: (id, status, slot)."""
    return re.findall(r"^\s*\d+[.)]\s+([a-z0-9-]+)\b[^\n]*?\b(ready|partial|needs_op)\b(?:[^\n]*?\b(mass|wall|skin|roof|ground)\b)?", text, re.M)


def run_steps(s, b, pics):
    s.clear()
    s.reset()
    L, D, H = b["size"][0], b["size"][1], b["height"]
    known = {o["id"] for o in s.objects()}
    s.call("run_command", command="Box 0,0,0 %d,%d,0 %d" % (mm(L), mm(D), mm(H)))
    box = [o["id"] for o in s.objects() if o["id"] not in known]
    t, _, _ = s.call("find_moves", query=b["say"], limit=8)
    chosen, slots = [], set()
    for mid, status, slot in ready_moves(t):
        if status != "ready" or (slot and slot in slots):
            continue
        chosen.append(mid)
        if slot:
            slots.add(slot)
        if len(chosen) == 2:
            break
    last = ""
    for mid in chosen:
        last, _, _ = s.call("apply_move", id=mid, target=box[0] if box else 0, seed=1)
    evallib.wait_idle(s.sock, 60)
    ids = visible_ids(s)
    r = {"moves": chosen, "find_moves": t[:2500], "answer": last, "calls": s.calls, "seconds": round(s.seconds, 2),
         "errors": list(s.errors), "objects": len(ids), "checks": move_checks(last, chosen[-1] if chosen else "")}
    r["picture"] = picture(s, b, os.path.join(pics, "%s_steps.png" % b["id"]))
    return r


def run_all(a):
    data = json.load(open(BRIEFS, encoding="utf-8"))
    want = set(a.briefs.split(",")) if a.briefs else None
    pics = os.path.join(a.out, "pictures")
    os.makedirs(pics, exist_ok=True)
    os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(a.out, "node_cache")
    res_path = os.path.join(a.out, "results.json")
    results = json.load(open(res_path, encoding="utf-8")) if os.path.exists(res_path) else {}
    s = Session(a.app, a.socket, os.path.join(a.out, "instance"))
    try:
        for b in data["briefs"]:
            if want and b["id"] not in want:
                continue
            print("== %s %s" % (b["id"], b["say"]), flush=True)
            row = {"brief": b}
            for run in ("read", "base", "lib", "steps"):
                if run == "steps" and b["id"] not in data.get("step_by_step", []):
                    continue
                if not s.alive():
                    s.restart()
                try:
                    if run == "read":  # how intent reads the brief by itself (no size given): a diagnostic, not timed
                        s.clear()
                        t, _, e = s.call("intent", count=False, op="design", say=b["say"], dry_run=True)
                        m = re.search(r"^Read: .*$", t, re.M)
                        row["read"] = m.group(0) if m else t[:400]
                        continue
                    if run == "base":
                        row["base"] = run_base(s, b, pics)
                    elif run == "lib":
                        row["lib"] = run_lib(s, b, pics, row.get("base", {}).get("style"))
                    else:
                        row["steps"] = run_steps(s, b, pics)
                    r = row[run]
                    print("   %-5s %2d calls %6.1f s %d errors %3d objects %s" % (run, r["calls"], r["seconds"], len(r["errors"]), r["objects"],
                          " ".join("%s:%s" % (c["check"], "ok" if c["pass"] else "FAIL") for c in r.get("checks", []))), flush=True)
                except Exception as ex:  # the instance died (the watchdog) or the socket broke: record it, start again
                    row[run] = {"crashed": "%s %s" % (type(ex).__name__, ex), "watchdog": s.dog.killed, "calls": s.calls,
                                "seconds": round(s.seconds, 2), "errors": list(s.errors) + ["crashed"], "objects": 0}
                    print("   %s CRASHED: %s" % (run, row[run]["crashed"]), flush=True)
                    s.restart()
            results[b["id"]] = row
            with open(res_path, "w", encoding="utf-8") as f:
                json.dump(results, f, ensure_ascii=False, indent=1)
    finally:
        s.stop()
        print("peak %.0f MB" % s.dog.peak)


def make_judge(a):
    """The blind pairs: base and lib side by side in a random order; the key kept outside the judge's folder."""
    results = json.load(open(os.path.join(a.out, "results.json"), encoding="utf-8"))
    os.makedirs(a.judge, exist_ok=True)
    rng = random.Random(a.seed)
    key, lines = {}, []
    for bid in sorted(results):
        row = results[bid]
        pb, pl = row.get("base", {}).get("picture"), row.get("lib", {}).get("picture")
        if not pb or not pl or not os.path.exists(pb) or not os.path.exists(pl):
            continue
        left, right = (pb, pl) if rng.random() < 0.5 else (pl, pb)
        key[bid] = {"L": "base" if left == pb else "lib", "R": "lib" if left == pb else "base"}
        out = os.path.join(a.judge, "%s_%s.png" % (a.prefix, bid))
        side_by_side(left, right, out)
        lines.append("- %s: `%s_%s.png` - brief: \"%s\"" % (bid, a.prefix, bid, row["brief"]["say"]))
    with open(os.path.join(os.path.dirname(os.path.abspath(a.judge)), key_name(a.prefix)), "w", encoding="utf-8") as f:
        json.dump(key, f, indent=1)
    with open(os.path.join(a.judge, "prompt.md"), "w", encoding="utf-8") as f:
        f.write(PROMPT.replace("74F", card_of(a.prefix).upper()) % "\n".join(lines))
    print("%d pairs in %s; key beside it (%s)" % (len(key), a.judge, key_name(a.prefix)))


def card_of(prefix):
    """"form74i" -> "74i"."""
    return prefix[4:] if prefix.startswith("form") else prefix


def key_name(prefix):
    return "judge%s_key.json" % card_of(prefix)


PROMPT = """# Blind judging: 74F

Each picture below shows two building models side by side, labelled L (left) and R (right), seen from the same corner
with the same camera. Both were made by an AI modeller from the same short, vague brief. They are massing models in
grey: judge the architectural idea, not rendering quality.

For each pair, answer: **which one reads as more designed and fits the brief better, and why, in two sentences.**
Choose L or R (no ties unless they are truly indistinguishable; then write "tie").

Write your answers as JSON into `answers.json` in this folder:

```
{"b01": {"pick": "L", "why": "..."}, "b02": {"pick": "R", "why": "..."}, ...}
```

The pairs:

%s
"""


def side_by_side(left, right, out):
    compose([left, right], 2, out, labels=["L", "R"])


# ------------------------------------------------------------------------------- pictures (standard library only)
def png_read(path):
    """(width, height, rows of RGB bytes) of an 8-bit RGB / RGBA, non-interlaced PNG."""
    data = open(path, "rb").read()
    pos, idat, w, h, bpp = 8, b"", 0, 0, 3
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            if depth != 8 or ctype not in (2, 6):
                raise ValueError("%s: only 8-bit RGB / RGBA" % path)
            bpp = 3 if ctype == 2 else 4
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    raw, stride, rows, prev = zlib.decompress(idat), w * bpp, [], bytearray(w * bpp)
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b, c = prev[i], (prev[i - bpp] if i >= bpp else 0)
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        if bpp == 4:
            rgb = bytearray(w * 3)
            rgb[0::3], rgb[1::3], rgb[2::3] = line[0::4], line[1::4], line[2::4]
            rows.append(rgb)
        else:
            rows.append(line)
    return w, h, rows


def png_write(path, w, h, rows):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff)
    raw = b"".join(b"\x00" + bytes(r) for r in rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


GLYPHS = {"L": ["1000", "1000", "1000", "1000", "1111"], "R": ["1110", "1001", "1110", "1010", "1001"]}


def compose(tiles, cols, out, labels=None, gap=12, top=40):
    """Pictures in a grid (each scaled to the first's size by nearest pixel), an optional letter (L / R) above each."""
    pics = [png_read(p) for p in tiles]
    tw, th = pics[0][0], pics[0][1]
    nrows = (len(pics) + cols - 1) // cols
    W, H = cols * tw + (cols - 1) * gap, nrows * (th + top) + (nrows - 1) * gap
    canvas = [bytearray(b"\xff" * (W * 3)) for _ in range(H)]
    for k, (w, h, rows) in enumerate(pics):
        x0, y0 = (k % cols) * (tw + gap), (k // cols) * (th + top + gap) + top
        for y in range(th):
            src = rows[min(h - 1, y * h // th)]
            line = canvas[y0 + y]
            if w == tw:
                line[x0 * 3:(x0 + tw) * 3] = src[:tw * 3]
            else:
                for x in range(tw):
                    sx = min(w - 1, x * w // tw) * 3
                    line[(x0 + x) * 3:(x0 + x) * 3 + 3] = src[sx:sx + 3]
        g = GLYPHS.get(labels[k]) if labels else None
        if g:
            s, gx, gy = 6, x0 + tw // 2 - 12, y0 - top + 5
            for r, bits in enumerate(g):
                for c, bit in enumerate(bits):
                    if bit == "1":
                        for yy in range(gy + r * s, gy + (r + 1) * s):
                            canvas[yy][(gx + c * s) * 3:(gx + (c + 1) * s) * 3] = b"\x00" * (s * 3)
    png_write(out, W, H, canvas)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", required=True)
    p.add_argument("--briefs", default="")
    p.add_argument("--app", default=evallib.default_app())
    p.add_argument("--socket", default="/tmp/sf74f.sock")
    p.add_argument("--judge", default="")
    p.add_argument("--seed", type=int, default=74)
    p.add_argument("--prefix", default="form74f", help="the pictures' names in the judge folder (card 74I: form74i)")
    a = p.parse_args()
    if a.judge:
        make_judge(a)
    else:
        run_all(a)


if __name__ == "__main__":
    main()
