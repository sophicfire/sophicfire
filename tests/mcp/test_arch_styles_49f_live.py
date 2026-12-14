# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 49F (docs/commands/batch49_styles.md "49F", docs/commands/arch_styles.md §12): styles for an AI, live in a test
instance of its own (socket /tmp/sf49f.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

find_styles reads phrases (a style with a change, a mix in Chinese, a name the library lacks); write_style keeps a style
written for an architect the library lacks and one said in words, refuses a library id; describe_style finds them;
ArchStyle builds with one and Save= keeps it in the user's folder (the scratch settings folder); compare_styles answers a
sheet of three tiles; reference_image op=style reads a facade the instance draws itself (a styled building's Front view
screenshot); the modeling guide's MCP example in topic styles runs as written.

    python3 tests/mcp/test_arch_styles_49f_live.py [build/Sophicfire.app/Contents/MacOS/Sophicfire] [scratch folder]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn49f-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
sock = "/tmp/sf49f.sock"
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


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call_full(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    images = [c.get("data", "") for c in res.get("content", []) if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def call(tool, **args):
    t, e, _ = call_full(tool, **args)
    return t, e


def scene():
    return evallib.ask(sock, {"cmd": "scene"}).get("objects", [])


PETER = {"id": "peter-sample", "parent": "brutalism",
         "about": {"name": "Peter Sample", "name_zh": "彼得·样本", "aliases": ["Sample"], "summary": "Brick and concrete bars.",
                   "principles": ["long bars", "brick over concrete"],
                   "works": [{"name": "Sample Hall", "year": "1970", "place": "Nowhere", "features": ["a long bar"]}]},
         "materials": {"wall": {"name": "red brick", "colour": "#9a4b35"}}}

try:
    # ---- phrases
    t, e = call("find_styles", query="like Wright but with a pitched roof")
    check(not e and "| frank-lloyd-wright" in t and "roof.type = gable" in t and "write_style phrase=" in t, "find_styles reads a style with a change", t[:900])
    t, e = call("find_styles", query="七分现代三分中式")
    check(not e and "ArchStyle Style=modernist Mix=chinese-courtyard:0.3" in t and "| 70% |" in t, "find_styles reads a mix said in Chinese", t[:900])
    t, e = call("find_styles", query="after Mies's Barcelona Pavilion")
    check(not e and "Work: Barcelona Pavilion (listed by mies-van-der-rohe-european)" in t and "Work=Barcelona_Pavilion" in t, "find_styles reads a work", t[:900])
    t, e = call("find_styles", query="in the style of Peter Smithson-Gray")
    check(not e and "Not in the library: \"peter smithson-gray\"" in t, "find_styles names an architect the library lacks", t[:900])
    t, e = call("find_styles", query="pilotis ribbon windows")
    check(not e and t.splitlines()[0].startswith("- modernist"), "find_styles plain words as before", t[:300])
    # ---- written by the AI, kept in the document
    t, e = call("write_style", style=json.dumps({"id": "classical", "roof": {"type": "flat"}}))
    check(e and "library style" in t, "write_style refuses a library id", t[:300])
    t, e = call("write_style", style=json.dumps({"id": "x-bad", "parent": "brutalism", "roof": {"type": "dome"}}))
    check(e and "roof.type" in t, "write_style names a mistake", t[:300])
    t, e = call("write_style", style=json.dumps(PETER))
    check(not e and "Wrote the style peter-sample in this document" in t and "inherits: brutalism" in t, "write_style keeps a written style", t[:600])
    t, e = call("describe_style", name="Sample")
    check(not e and "Style peter-sample" in t and "this document's own style" in t, "describe_style finds it by its alias", t[:500])
    t, e = call("describe_style")
    check(not e and "peter-sample" in t and "[this document's]" in t, "describe_style lists it", t[-400:])
    t, e = call("find_styles", query="Sample Hall")
    check(not e and "peter-sample" in t.split("Styles matching")[-1].splitlines()[1], "find_styles finds its work", t[:600])
    t, e = call("write_style", phrase="like Wright but with a flat roof, no balconies", id="wright-flat")
    check(not e and "wright-flat" in t, "write_style phrase= keeps a style said in words", t[:600])
    t, e = call("describe_style", name="wright-flat", format="json")
    js = {}
    try:
        js = json.loads(t)
    except ValueError:
        pass
    check(js.get("roof", {}).get("type") == "flat" and js.get("elements", {}).get("balconies") == "none", "its roof flat and no balconies", t[:500])
    # ---- used, saved
    call("run_command", command="Units Scale=No Meters")
    call("run_command", command="Box 0,0,0 20,12,0 9")
    box = [o["id"] for o in scene()][0]
    call("select", ids=[box])
    t, e = call("run_command", command="ArchStyle Style=peter-sample Masses=Keep")
    check("1 building in the style Peter Sample" in t, "ArchStyle builds with the document's style", t[:500])
    t, e = call("run_command", command="ArchStyle Save=peter-sample")
    saved = os.path.join(scratch, "settings", "arch_styles", "peter-sample.json")
    check("saved to" in t and os.path.exists(saved), "ArchStyle Save= keeps it in the user's folder", t[:400])
    t, e = call("write_style", list=True)
    check(not e and "[saved: yours]" in t and "[this document's]" in t, "write_style list=true", t[:600])
    t, e = call("undo")
    # ---- the comparison sheet
    t, e, imgs = call_full("compare_styles", ids=[box], styles=["classical", "modernist", "peter-sample"])
    check(not e and "3 tiles" in t and len(imgs) == 1, "compare_styles: three tiles and a picture", t[:600])
    if imgs:
        open(os.path.join(scratch, "compare.png"), "wb").write(base64.b64decode(imgs[0]))
    call("select", ids=[box])
    t, e = call("run_command", command="ArchStyleSheet Styles=classical,huizhou")
    check("2 tiles" in t, "ArchStyleSheet on the command line", t[:400])
    # ---- read back from a picture: the instance's own Front view of a styled building
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    call("run_command", command="Box 0,0,0 24,10,0 12.8")
    call("run_command", command="SelAll")
    t, e = call("run_command", command="ArchStyle Style=georgian")
    for line in ("SelNone", "SetView Front", "MaxViewport", "Rendered", "Grid ShowGrid=No ShowAxes=No"):
        call("run_command", command=line)
    call("send_input", key="Enter")
    call("run_command", command="ZoomExtents")
    t, e, imgs = call_full("screenshot", view="Front")
    png = os.path.join(scratch, "front.png")
    if imgs:
        open(png, "wb").write(base64.b64decode(imgs[0]))
    t, e = call("reference_image", op="style", path=png, storeys=4, words="hip roof", id="from-front", keep=True)
    check(not e and "4 storeys" in t and "9 columns" in t and "windows punched" in t and "on an axis" in t and "Kept in this document" in t,
          "reference_image op=style reads the facade (4 storeys, 9 bays, punched, an axis) and keeps it", t[:1200])
    nearest = t.split("Nearest styles by these numbers:")[-1].splitlines()[1:4]
    check(any("georgian" in n for n in nearest), "the style it was drawn in is among the three nearest", "\n".join(nearest))
    t, e = call("describe_style", name="from-front", format="json")
    js = json.loads(t) if not e else {}
    check(abs(js.get("proportion", {}).get("typical_height", 0) - 3.2) < 0.4 and js.get("roof", {}).get("type") == "hip", "its storey about 3.2 m, its roof hip", t[:400])
    # ---- the guide's MCP example (topic styles)
    guide = json.load(open(os.path.join(ROOT, "data", "mcp", "modeling_guide.json"), encoding="utf-8"))
    topic = [x for x in guide["topics"] if x["name"] == "styles"][0]
    ex = [x for x in topic["examples"] if x.get("needs") == "MCP"][0]
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    call("run_command", command="Units Scale=No Millimeters")
    ok = True
    for c in ex["calls"]:
        args = dict(c["arguments"])
        if c["tool"] == "select":  # the guide's ids are a new model's: here the box just made
            args["ids"] = [max(o["id"] for o in scene())]
        t, e = call(c["tool"], **args)
        ok = ok and not e
    check(ok and "1 building" in t, "the guide's MCP example runs (topic styles)", t[:500])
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
