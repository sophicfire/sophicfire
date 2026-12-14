# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 59D (docs/commands/batch59_curved_architecture.md, 59D 风格接上): the curved and non-orthogonal styles, live,
through MCP as an AI client does it: describe_style shows a style's massing.form; write_style takes a style with a
form and refuses a wrong one; compare_styles detail=mass draws the styles' masses (Hadid early blades against late's
one band, Gehry's crumpled panels, MVRDV's coloured pixels, BIG's warped roof, OMA's leaning stack) and detail=simple
their buildings; ArchStyle makes a building with a form's skin, the same in a millimetre and a metre model; MassForm
takes pull's warped heights. A test instance of its own (socket /tmp/sf59d.sock, scratch settings and Claude Desktop
config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB, when one call takes more than 90 s
or after 90 s without a call. The sheets are written to the shots folder (never committed).

    python3 tests/mcp/test_styles_59d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch] [shots]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn59d-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf59d.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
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


def call_full(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    images = [c.get("data", "") for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def call(tool, **args):
    t, e, _ = call_full(tool, **args)
    return t, e


def run(line):
    return call("run_command", command=line)[0]


def scene():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


def sheet(name, styles, detail, box):
    t0 = time.time()
    t, e, imgs = call_full("compare_styles", ids=[box], styles=styles, detail=detail)
    dt = time.time() - t0
    if imgs:
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(imgs[0]))
    return t, e, imgs, dt


try:
    # ---- the format
    t, e = call("describe_style", name="zaha-hadid-late", format="json")
    js = {}
    try:
        js = json.loads(t)
    except ValueError:
        pass
    check(js.get("massing", {}).get("form", {}).get("kind") == "ribbon", "describe_style: late Hadid's massing.form is a ribbon", t[:400])
    t, e = call("describe_style", name="zaha-hadid-early", format="json")
    try:
        js = json.loads(t)
    except ValueError:
        js = {}
    check(js.get("massing", {}).get("form", {}).get("kind") == "shards", "early Hadid's is shards", t[:400])
    good = {"id": "flow-sample", "parent": "neutral", "about": {"name": "Flow Sample"},
            "massing": {"ops": [{"op": "twist", "angle": 40}], "form": {"kind": "flow", "swell": 0.15, "sections": 6}}}
    t, e = call("write_style", style=good)
    check(not e and "flow-sample" in t, "write_style takes a style with a form", t[:400])
    bad = {"id": "flow-bad", "parent": "neutral", "about": {"name": "Flow Bad"}, "massing": {"form": {"kind": "wobble"}}}
    t, e = call("write_style", style=bad)
    check(e or "kind" in t, "a wrong form kind is refused with the field named", t[:400])
    # ---- the masses (millimetres)
    run("Box 0,0,0 40000,26000,0 21000")
    box = max(o["id"] for o in scene())
    t, e, imgs, dt = sheet("live_mass_a", ["zaha-hadid-early", "zaha-hadid-late", "frank-gehry", "mvrdv"], "mass", box)
    check(not e and "4 tiles" in t and len(imgs) == 1, "compare_styles detail=mass: four tiles (%.0f s)" % dt, t[:600])
    t, e, imgs, dt = sheet("live_mass_b", ["big-bjarke-ingels", "rem-koolhaas", "sanaa", "flow-sample"], "mass", box)
    check(not e and "4 tiles" in t and len(imgs) == 1, "compare_styles detail=mass with the document's own style (%.0f s)" % dt, t[:600])
    t, e, imgs, dt = sheet("live_building", ["zaha-hadid-late", "oscar-niemeyer", "parametric", "metabolism"], "simple", box)
    check(not e and "4 tiles" in t and len(imgs) == 1, "compare_styles detail=simple: their buildings (%.0f s)" % dt, t[:600])
    call("select", ids=[box])
    t = run("ArchStyleSheet Styles=toyo-ito,ma-yansong Detail=Mass")
    check("2 tiles" in t, "ArchStyleSheet Detail=Mass on the command line", t[:400])
    t = run("ArchStyleSheet Detail=Wobbly")
    # ---- a building with a form's skin, millimetres and metres alike
    counts, names = {}, {}
    for units, size in (("Millimeters", (40000, 26000, 21000)), ("Meters", (40, 26, 21))):
        run("SelAll")
        run("Delete")
        run("Units Scale=No " + units)
        run("Box 0,0,0 %g,%g,0 %g" % size)
        b = max(o["id"] for o in scene())
        call("select", ids=[b])
        t = run("ArchStyle Style=zaha-hadid-late")
        objs = [o for o in scene() if o.get("name", "").startswith("Building")]  # (the masses ArchStyle hid stay hidden)
        counts[units] = len(objs)
        names[units] = sorted("%s|%s" % (o.get("name", ""), o.get("layer", "")) for o in objs)
        check("1 building" in t, "ArchStyle Style=zaha-hadid-late in %s" % units, t[:500])
    check(counts.get("Millimeters") == counts.get("Meters") and counts.get("Meters", 0) > 3,
          "the same building in millimetres and metres (%s)" % counts,
          names)
    # ---- MassForm with pull's warped heights
    run("SelAll")
    run("Delete")
    run("Units Scale=No Meters")
    run("Rectangle 0,0,0 30,22,0")
    fp = max(o["id"] for o in scene())
    call("select", ids=[fp])
    t = run("MassForm Ops=pull,heights=SW=0.05/SE=0.3/NE=1/NW=0.15 Height=80 Storeys=24")
    check("hyperbolic paraboloid" in t, "MassForm: pull with corner heights makes a warped roof", t[:600])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
