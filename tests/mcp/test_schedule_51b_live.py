# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 51B (docs/commands/batch51_light_bim.md, 51B 实时明细表): the live area schedule, through MCP as an AI client
does it, and the Schedule panel. A twisted tower cut into floors (51A): schedule reads its floors and GFA; a site drawn
and picked with schedule op=set; targets that pass, then targets that fail (FAR over by how much, floors over 600 m2);
the tower scaled: the schedule follows and the panel flashes what changed; export CSV and the card (PNG, SVG). A dome
hall with rooms: its low-headroom area apart. A 45C building (the arch_building_block example: shops under housing)
baked with its storey plates: uses and shares, a housing share target missed. Pictures of the panel (and of the window
with it) to the shots folder: run once as it is and once with DNURBS_CALLOUT_THEME=dark for the dark ones. A test
instance of its own (socket /tmp/sf51b.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never
touched); a watchdog stops it above 1.5 GB, when one call takes more than 90 s or after 90 s without a call.

    python3 tests/mcp/test_schedule_51b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
"""
import base64
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn51b-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
theme = "dark" if os.environ.get("DNURBS_CALLOUT_THEME") == "dark" else "light"
sock = "/tmp/sf51b.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after IDLE_S without a call."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        self.last = time.time()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            now = time.time()
            over = self.call_started and now - self.call_started > LIMIT_S
            idle = not self.call_started and now - self.last > IDLE_S
            if (mb > LIMIT_MB or over or idle) and self.inst.proc and self.inst.proc.poll() is None:
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]
    images = [c for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def run(line):
    return call("run_command", command=line)[0]


def ask(req, timeout=60):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None
        dog.last = time.time()


def shot(name):
    r = ask({"cmd": "screenshot"})
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, "%s_%s.png" % (name, theme)), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def panel(name, all_numbers=None, wait=0.0):
    req = {"cmd": "schedule_ui", "grab": os.path.join(shots, "%s_panel_%s.png" % (name, theme))}
    if all_numbers is not None:
        req["all"] = all_numbers
    if wait:
        time.sleep(wait)
    r = ask(req)
    return r.get("ok") and r.get("saved")


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def view(eye, target, lens=35):
    run("SelNone")
    call("set_camera", view="Perspective", eye=eye, target=target, lens=lens)
    time.sleep(1.0)


def ellipse(z, a, b, deg):
    t = math.radians(deg)
    return "Ellipse 0,0,%d %d,%d,%d %d,%d,%d" % (z, a * math.cos(t), a * math.sin(t), z, -b * math.sin(t), b * math.cos(t), z)


def hide_levels():
    lv = [o["id"] for o in objects() if "level" in str(o.get("arch") or o.get("kind") or "").lower()]
    if lv:
        call("select", ids=lv)
        run("Hide")


def number(text, key):
    mm = re.search(r"^%s: ([-\d,.]+)" % re.escape(key), text, re.M)
    return float(mm.group(1).replace(",", "")) if mm else None


try:
    run("SetDisplayMode Shaded")
    run("MaxViewport")
    # ---- the twisted tower of 51A: ellipses turned 90 degrees over 60 m, swelling at mid-height
    sections = []
    for k in range(7):
        swell = 1 + 0.18 * math.sin(math.pi * k / 6)
        run(ellipse(10000 * k, 16000 * swell, 10000 * swell, 15 * k))
        sections.append(objects()[-1]["id"])
    call("select", ids=sections)
    run("Loft Enter")
    call("select", ids=[objects()[-1]["id"]])
    run("Cap")
    tower = objects()[-1]["id"]
    for s in sections:
        call("select", ids=[s])
        run("Hide")
    call("select", ids=[tower])
    t = run("FloorsFromMass Levels=New First=4500 Typical=3600")
    check("FloorsFromMass:" in t, "the tower cut into floors", t[:400])

    t, e, _ = call("schedule")
    gfa = number(t, "gfa_m2")
    check(not e and gfa and gfa > 5000 and "floors: 1" in t and "site: none" in t, "schedule: floors and GFA, no site yet", t[:900])
    print("     " + t.replace("\n", "\n     ")[:1400])
    # A site 90 x 70 m round the tower, picked by id.
    run("Rectangle -45000,-35000,0 45000,35000,0")
    site = objects()[-1]["id"]
    t, e, _ = call("schedule", op="set", site=site, targets={"far": {"max": 2.5}, "coverage": [None, 40], "floor": 2000})
    far = number(t, "far")
    check(not e and number(t, "site_m2") == 6300 and far and abs(far - gfa / 6300) < 0.01 and "targets: all met" in t,
          "schedule op=set: the site picked, FAR worked out, targets met", t[:900])
    # Kept in the file: the document text.
    t, e, _ = call("schedule", floors=False)
    check("ok   FAR" in t and "floors: " in t and " at " not in t, "schedule floors=false: totals and checks only", t[:600])
    hide_levels()
    view([-80000, -110000, 80000], [0, 0, 24000], 35)
    check(panel("51b_tower_pass", all_numbers=False), "picture: the panel, targets met")
    shot("51b_tower_pass_window")
    # Targets the tower misses: FAR at most 1.0 (it is ~%.2f), no floor over 600 m2.
    t, e, _ = call("schedule", op="set", targets={"far": {"max": 1.0}, "floor": {"max": 600}, "uses": {"residential": [60, 70]}})
    check(not e and "MISS FAR" in t and "over 1.00 by" in t and "floors over 600 m2" in t and "targets: 3 missed" in t,
          "targets missed: FAR over by how much, the floors over 600 m2, housing share", t[:900])
    print("     " + "\n     ".join(l for l in t.split("\n") if "MISS" in l or "ok  " in l))
    check(panel("51b_tower_fail"), "picture: the panel, targets missed")
    check(panel("51b_tower_fail_all", all_numbers=True), "picture: the panel with every number")
    ask({"cmd": "schedule_ui", "all": False})
    # The tower made narrower: the schedule follows at the step's end, the panel flashes what changed.
    ask({"cmd": "schedule_ui", "rebase": True})
    call("select", ids=[tower])
    t = run("Scale1D 0,0,0 0.8 1,0,0")
    t2, e, _ = call("schedule")
    gfa2 = number(t2, "gfa_m2")
    check(gfa2 and gfa2 < gfa * 0.9, "the tower narrower: GFA %s -> %s" % (gfa, gfa2), t[:400])
    check(panel("51b_tower_flash", wait=0.25), "picture: the panel flashing what changed")
    check(panel("51b_tower_flash_later", wait=2.0), "picture: the change written beside the numbers after the wash")
    # Exports.
    csvp, pngp, svgp = (os.path.join(scratch, "schedule." + x) for x in ("csv", "png", "svg"))
    t, e, _ = call("schedule", op="export", path=csvp)
    text = open(csvp).read() if os.path.exists(csvp) else ""
    check(not e and text.startswith("item,value,unit,target,status") and "FAR," in text and "\nfloor,elevation_m" in text, "export CSV", text[:500])
    t, e, _ = call("schedule", op="export", path=pngp)
    check(not e and os.path.getsize(pngp) > 5000, "export the card as PNG")
    t, e, _ = call("schedule", op="export", path=svgp)
    svg = open(svgp, encoding="utf-8").read() if os.path.exists(svgp) else ""
    check(not e and "<svg" in svg and "GROSS FLOOR AREA" in svg, "export the card as SVG")
    if theme == "light":
        import shutil
        shutil.copy(pngp, os.path.join(shots, "51b_card_tower.png"))
    t, e, imgs = call("schedule", image=True, floors=False)
    check(imgs and imgs[0].get("mimeType") == "image/png", "schedule image=true: the card as a picture")
    # Undo takes the targets back (each set is a step of its own).
    call("undo")  # the scale
    call("undo")  # the second targets
    t, e, _ = call("schedule", floors=False)
    check("targets: all met" in t, "undo: the earlier targets back", t[:500])

    # ---- the dome hall of 51A: low headroom apart
    run("SelAll")
    run("Show")
    run("SelAll")
    run("Delete")
    run("Sphere 0,0,0 12000")
    dome = objects()[-1]["id"]
    run("Line 0,-14000,0 0,14000,0")
    divider = objects()[-1]["id"]
    call("select", ids=[dome, divider])
    run("FloorsFromMass Levels=New Ground=0 First=5000 Typical=4000 Use=public")
    run("Rectangle -20000,-20000,0 20000,20000,0")
    site = objects()[-1]["id"]
    t, e, _ = call("schedule", op="set", site=site, targets={"far": None, "floor": None, "uses": {"residential": None}})
    low = number(t, "low_headroom_m2")
    check(not e and low and low > 10 and "pub " in t, "the dome: low headroom apart, rooms' use public", t[:900])
    call("select", ids=[dome])
    run("SetObjectDisplayMode Mode=Ghosted")
    hide_levels()
    view([-30000, -38000, 30000], [0, 0, 4000], 35)
    check(panel("51b_dome"), "picture: the dome's panel")
    shot("51b_dome_window")

    # ---- a 45C building: the block example (shops under housing), storey plates baked
    run("SelAll")
    run("Show")
    run("SelAll")
    run("Delete")
    run("Units Scale=No Meters")
    t, e, _ = call("nodes", op="example", name="arch_building_block")
    check(not e, "the 45C block example opened", t[:400])
    for port in ("Slabs", "Walls", "Glass", "Roof", "Floors"):
        call("nodes", op="bake", ids=["block"], out=port)
    call("nodes", op="preview", ids=["block"], on=False)
    call("nodes", op="select", ids=[])
    run("SelNone")
    t, e, _ = call("schedule")
    check(not e and "com " in t and "res " in t, "the block: uses read from the storey plates (shops and housing)", t[:900])
    print("     " + t.replace("\n", "\n     ")[:900])
    # The site: the four streets' extent (the lots are many: none is guessed).
    run("Rectangle -10,-10,0 190,150,0")
    site = objects()[-1]["id"]
    t, e, _ = call("schedule", op="set", site=site, targets={"far": {"max": 3.0}, "coverage": {"max": 45}, "uses": {"residential": [80, 90]}})
    check(not e and "Housing share" in t, "the block: a housing share target", t[:900])
    print("     " + "\n     ".join(l for l in t.split("\n") if "MISS" in l or "ok  " in l or l.startswith(("far", "coverage", "uses"))))
    view([-75, -120, 95], [87, 67, 6], 35)
    check(panel("51b_block"), "picture: the block's panel")
    shot("51b_block_window")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)
    if os.path.exists(sock):
        try:
            os.remove(sock)
        except OSError:
            pass
print("%d failed" % failed)
sys.exit(1 if failed else 0)
