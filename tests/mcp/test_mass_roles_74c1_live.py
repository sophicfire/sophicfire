# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 74C1 (docs/commands/batch74_design_moves_library.md "74C1 完成"): mass roles existing and new through MCP, live
in a test instance of its own (socket /tmp/sf74c1.sock, scratch settings, scratch Claude Desktop config; the user's
Sophicfire is never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

Each of the six relations on a pair of masses (or one mass with its relation said on it): ArchStyle on the masses
untagged (all new: before) and tagged existing / new (after); read_building's old and new; describe_style name=roles;
intent op=mass tagging a mass existing from the words; intent op=design on two briefs ("老厂房改成美术馆", "在一栋老砖楼上
加两层"): the old mass tagged, the new part made, one undo step. With a pictures folder, each before / after is saved
(form74c1_*.png) and put side by side (plain Python PNG joining).

    python3 tests/mcp/test_mass_roles_74c1_live.py [app] [scratch folder] [pictures folder]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn74c1-")
pictures = sys.argv[3] if len(sys.argv) > 3 else ""
os.makedirs(scratch, exist_ok=True)
if pictures:
    os.makedirs(pictures, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf74c1.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2500].replace("\n", "\n     ")), flush=True)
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


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call_raw(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    return r.get("result", {})


def call(tool, **args):
    res = call_raw(tool, **args)
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(res)[:2000]
    return text, bool(res.get("isError"))


def objects():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def clear():
    call("send_input", key="Escape")
    call("run_command", command="Show")
    if objects():
        call("run_command", command="SelAll")
        call("run_command", command="Delete")
    call("send_input", key="Escape")


def box(line):
    t, e = call("run_command", command="Box " + line)
    for l in t.splitlines():
        if l.startswith("new: id "):
            return int(l.split()[2].rstrip(","))
    check(False, "Box " + line, t)
    return 0


def shot(name):
    if not pictures:
        return ""
    call("select", ids=[], mode="none")  # no selection highlight over the colours
    res = call_raw("screenshot", view="Perspective", display="rendered", **{"from": "SW", "max_width": 900})
    for c in res.get("content", []):
        if c.get("type") == "image":
            path = os.path.join(pictures, name + ".png")
            with open(path, "wb") as f:
                f.write(base64.b64decode(c["data"]))
            return path
    return ""


def _png_read(path):
    import struct
    import zlib
    data = open(path, "rb").read()
    pos, w, h, ctype, idat = 8, 0, 0, 0, b""
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or interlace:
                return None
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    bpp = {2: 3, 6: 4}.get(ctype)
    if not bpp:
        return None
    raw, rows, prev, stride = zlib.decompress(idat), [], bytearray(w * bpp), w * bpp
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b, c = prev[i], prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line) if bpp == 3 else bytes(v for k, v in enumerate(line) if k % 4 != 3))
        prev = line
    return w, h, rows


def _png_write(path, w, h, rows):
    import struct
    import zlib

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff)
    raw = b"".join(b"\x00" + r for r in rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def join(paths, out, across):
    """The pictures side by side (across) or one over the other, padded white; plain Python (no imaging library)."""
    imgs = [_png_read(p) for p in paths if p and os.path.exists(p)]
    imgs = [i for i in imgs if i]
    if not pictures or len(imgs) < 2:
        return ""
    if across:
        h = max(i[1] for i in imgs)
        rows = [b"".join(i[2][y] if y < i[1] else b"\xff" * (3 * i[0]) for i in imgs) for y in range(h)]
        _png_write(out, sum(i[0] for i in imgs), h, rows)
    else:
        w = max(i[0] for i in imgs)
        rows = [r + b"\xff" * (3 * (w - i[0])) for i in imgs for r in i[2]]
        _png_write(out, w, len(rows), rows)
    return out


def side_by_side(paths, out):
    return join(paths, out, True)


def stack(paths, out):
    return join(paths, out, False)


# relation: (style, [(box line, tags)])
CASES = [
    ("stack", "minimalism", [("0,0,0 24,12,0 10.5", ["existing"]), ("0,0,10.5 24,12,10.5 6.6", ["new"])]),
    ("front_back", "high-tech", [("0,0,0 20,12,0 9", ["existing"]), ("20,0,0 36,12,0 12.6", ["new"])]),
    ("wrap", "sanaa", [("0,0,0 30,12,0 8", ["existing"]), ("-0.5,-0.5,0 10,12.5,0 11.5", ["new"])]),
    ("face", "minimalism", [("0,0,0 24,12,0 9", ["existing", "relation:face"])]),
    ("roof", "kengo-kuma", [("0,0,0 20,10,0 7", ["existing", "relation:roof"])]),
    ("inside", "minimalism", [("0,0,0 9,25,0 9", ["existing", "relation:inside"])]),
]

rows = []
try:
    call("run_command", command="Units Scale=No Meters")
    t, e = call("describe_style", name="roles")
    check(not e and "shadow_gap" in t and "glass_link" in t and "existing_share" in t, "describe_style name=roles lists the relations and joints", t[:600])

    for rel, style, masses in CASES:
        pair = []
        for tagged in (False, True):
            clear()
            ids = []
            for line, tags in masses:
                i = box(line)
                ids.append(i)
                if tagged and i:
                    t, e = call("name_object", id=i, add_tags=tags)
                    check(not e, "%s: name_object tags %s" % (rel, tags), t)
            call("select", ids=ids)
            t, e = call("run_command", command="ArchStyle Style=%s" % style)
            check(not e and "ArchStyle:" in t, "%s %s: ArchStyle Style=%s" % (rel, "after" if tagged else "before", style), t)
            if tagged:
                check("old and new" in t and ("relation " + rel) in t, "%s: ArchStyle says old and new, relation %s" % (rel, rel), t)
                b, e = call("read_building")
                check(not e and "old_new" in b and "existing" in b, "%s: read_building has old_new" % rel, b[:800])
            pair.append(shot("form74c1_%s_%s" % (rel, "after" if tagged else "before")))
        rows.append(side_by_side(pair, os.path.join(pictures, "form74c1_%s_pair.png" % rel)) if pictures else "")
    if pictures:
        stack(rows[:3], os.path.join(pictures, "form74c1_relations_1.png"))
        stack(rows[3:], os.path.join(pictures, "form74c1_relations_2.png"))

    # intent op=mass: an old building said on a given mass
    clear()
    i = box("0,0,0 30,14,0 9")
    t, e = call("intent", op="mass", say="老厂房改造", host=i)
    check(not e and "tagged existing" in t, "intent op=mass tags the mass existing from the words", t)
    sc = [o for o in objects() if o.get("id") == i]
    check(sc and "existing" in (sc[0].get("tags") or []), "the mass carries the tag existing", sc[:1])

    # intent op=design on two briefs
    briefs = []
    for n, say in (("gallery", "老厂房改成美术馆"), ("addstoreys", "在一栋老砖楼上加两层")):
        clear()
        t, e = call("intent", op="design", say=say)
        check(not e and "done as one undo step" in t, "intent op=design %s: one undo step" % say, t)
        check("an existing building" in t and "tagged existing" in t, "intent op=design %s: the old building read and tagged" % say, t[:2500])
        if n == "addstoreys":
            check("stack" in t and "2 storeys" in t, "intent op=design %s: two storeys stacked" % say, t[:2500])
        else:
            check("front_back" in t, "intent op=design %s: a new part beside it" % say, t[:2500])
        b, e = call("read_building")
        check(not e and "old_new" in b, "intent op=design %s: read_building has old_new" % say, b[:800])
        briefs.append(shot("form74c1_brief_%s" % n))
    if pictures:
        side_by_side(briefs, os.path.join(pictures, "form74c1_briefs.png"))
finally:
    dog.stop_flag = True
    try:
        m.close()
    except Exception:  # noqa: BLE001
        pass
    inst.stop()

print("peak memory %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
