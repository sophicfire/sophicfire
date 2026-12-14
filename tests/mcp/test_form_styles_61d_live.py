# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 61D (docs/commands/batch61_form_styles.md "61D"): form languages for an AI, through MCP, live in a test instance
of its own (socket /tmp/f61d.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched). A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

How a language is said (find_styles kind=form: the card's three phrases, a question asked back), get_guide
topic=form_styles, a language written on the spot (write_style kind=form: checked, tried on the test box, kept in the
document; a size in a work refused; a said mix kept as one), the comparison sheet (compare_styles kind=form, FormStyle
Sheet= Export=), a mix applied (the lighter language's operations after the heaviest's), a language read back from a
picture of our own (reference_image op=form_style: what it read and what not, kept, the storyboard drafted), a pavilion
in Serra's manner (intent op=mass) and the question when the manner is not said, FormStyle typed alone (the window).
With --shots DIR it saves the pictures: the window in English (and, with --zh, run again with DNURBS_SYSTEM_LANGUAGE=zh_CN),
the comparison sheet, the picture read back and what was made from it, the pavilion (form61d_*.png).

    python3 tests/mcp/test_form_styles_61d_live.py [app] [scratch folder] [--shots DIR] [--zh]
"""
import base64
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
shots = None
zh = "--zh" in argv
window_only = "--window" in argv  # the window's picture: an instance with a window (shown off to one side), nothing else
if window_only:
    argv.remove("--window")
if zh:
    argv.remove("--zh")
if "--shots" in argv:
    i = argv.index("--shots")
    shots = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dn61d-")
os.makedirs(scratch, exist_ok=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = os.path.join(scratch, "node_cache")
if zh:
    os.environ["DNURBS_SYSTEM_LANGUAGE"] = "zh_CN"
sock = "/tmp/f61d.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
tag = "_zh" if zh else ""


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


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=not window_only).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    imgs = [c.get("data") for c in res.get("content", []) if c.get("type") == "image"]
    call.images = imgs
    return text, bool(res.get("isError"))


def ask(req):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None


def objects():
    return ask({"cmd": "scene"}).get("objects", [])


def newest_id():
    objs = objects()
    return max(o["id"] for o in objs) if objs else 0


def save_png(b64, name):
    if not shots or not b64:
        return None
    os.makedirs(shots, exist_ok=True)
    path = os.path.join(shots, name)
    with open(path, "wb") as f:
        f.write(base64.b64decode(b64))
    print("   picture: " + path, flush=True)
    return path


def shoot_view(name, view="Front"):
    # The maximised view (the reverse step leaves Front maximised: a big picture), shaded.
    r = ask({"cmd": "screenshot", "view": view, "display": "shaded"})
    if not r.get("ok"):  # set_camera made it a perspective view: the shown one that is not a plan or an elevation
        r = ask({"cmd": "screenshot", "view": "Perspective", "display": "shaded"})
    if r.get("ok"):
        return save_png(r.get("png"), name)
    print("   no picture: " + str(r.get("error")), flush=True)
    return None


def window_pictures():
    """The Form language window (an instance with a window): the default four on the box, then the blob with four
    sculptors, a selected solid of the model; each picture when the languages are all made (bounded waits)."""
    title = "造型语言" if zh else "Form language"

    def grab(name, rounds=24):
        r = {}
        for _ in range(rounds):
            time.sleep(1.5)
            r = ask({"cmd": "screenshot", "window": title})
        if r.get("ok"):
            save_png(r.get("png"), name)
        else:
            print("   no window picture: " + str(r.get("error")), flush=True)
        return r.get("ok")

    t, e = call("run_command", command="FormStyle")
    check(not e, "FormStyle opens the window", t[:300])
    check(bool(grab("form61d_window_box%s.png" % tag)), "the window's picture (the default four on the box)")
    t, e = call("run_command", command="FormStyle Sheet=henry-moore,barbara-hepworth,constantin-brancusi,steel-band Shape=box")
    grab("form61d_window_sculptors%s.png" % tag)


try:
    if window_only:
        window_pictures()
        raise SystemExit
    # ---- 1. words to a language
    t, e = call("find_styles", kind="form", query="做成硬表面，像工业产品那样克制")
    check(not e and "| restrained-industrial" in t and "100%" in t and "hard surface" in t, "find_styles kind=form: 做成硬表面，像工业产品那样克制", t[:900])
    t, e = call("find_styles", kind="form", query="有机硬表面，七分流线三分机械")
    check(not e and "| streamline" in t and "70%" in t and "| biomechanical" in t and "30%" in t and "Mix=biomechanical:0.3" in t,
          "find_styles kind=form: 七分流线三分机械 -> a mix table", t[:900])
    t, e = call("find_styles", kind="form", query="参考塞拉的手法做一个入口雕塑")
    check(not e and "| steel-band" in t and "entrance sculpture" in t and "walk-in" in t, "find_styles kind=form: 参考塞拉的手法做一个入口雕塑", t[:900])
    t, e = call("find_styles", kind="form", query="要有机械感")
    check(not e and "ask:" in t and "military-heavy" in t, "a word with several readings is asked back", t[:600])
    t, e = call("find_styles", query="七分流线三分机械")
    check(not e and "(kind=form)" in t and "streamline" in t, "find_styles without kind reads it as a form language too", t[:600])
    t, e = call("get_guide", topic="form_styles")
    check(not e and "Form languages" in t and "style_fit" in t and "compare_styles kind=form" in t, "get_guide topic=form_styles", t[:500])

    # ---- 2. written on the spot
    lang = {"id": "soft-monolith-studio", "parent": "organic-essentialism",
            "about": {"name": "Soft monolith studio", "name_zh": "柔软整块工作室", "family": "organic-hard-surface",
                      "principles": ["one block, every edge drawn soft", "a single opening grows from the skin"],
                      "works": [{"name": "a low stool", "features": ["the seat and its foot one soft block"]}],
                      "differs_from": ["against organic-essentialism: shorter and squatter, one opening only"]},
            "massing": {"proportion": [1.6, 1.2, 1], "strength": 0.7},
            "sequence": {"ops": [{"op": "proportion"}, {"op": "hole", "axis": "short", "size": 0.35},
                                 {"op": "fillet", "on": "all", "size": 0.3}]},
            "recognition": {"criteria": [{"measure": "elongation", "max": 2.2, "what": "squat"},
                                         {"measure": "through_holes", "min": 1, "what": "one opening"},
                                         {"measure": "hard_edge_share", "max": 0.2, "what": "soft"}]}}
    t, e = call("write_style", kind="form", style=json.dumps(lang, ensure_ascii=False))
    check(not e and "Wrote the form language soft-monolith-studio" in t and "Tried on the test box" in t, "write_style kind=form keeps a new language", t[:900])
    t, e = call("describe_style", kind="form", name="soft-monolith-studio")
    check(not e and "this document's own form language" in t, "describe_style: the document's own", t[:500])
    bad = dict(lang, id="sized-copy", about=dict(lang["about"], works=[{"name": "a stool", "features": ["seat 450 mm high"]}]))
    t, e = call("write_style", kind="form", style=json.dumps(bad))
    check(e and "dimensions" in t, "a work's size is refused (method only)", t[:400])
    t, e = call("write_style", phrase="有机硬表面，七分流线三分机械", id="flow-mech")
    check(not e and "form language flow-mech" in t, "write_style phrase= (a form phrase) keeps a said mix as one language", t[:600])
    t, e = call("write_style", kind="form", list=True)
    check(not e and "soft-monolith-studio" in t and "flow-mech" in t, "write_style kind=form list=true", t[:400])

    # ---- 4. the comparison sheet
    t, e = call("compare_styles", kind="form", styles=["restrained-industrial", "dieter-rams", "soft-monolith-studio", "streamline+biomechanical:0.3"], shape="box")
    check(not e and "4 tiles" in t and call.images, "compare_styles kind=form: four tiles on the box", t[:900])
    if call.images:
        save_png(call.images[0], "form61d_sheet_box%s.png" % tag)
    t, e = call("compare_styles", kind="form", styles=["henry-moore", "barbara-hepworth", "pierced-mass", "mirror-void"], shape="box")
    # Under load the sheet's 70 s may run out: what was left is said, not hidden (the call comes back in time).
    check(not e and ("4 tiles" in t or ("3 tiles" in t and "this sheet's time" in t)) and "labels overlap" not in t,
          "compare_styles kind=form: four sculptors on the box", t[:900])
    if call.images:
        save_png(call.images[0], "form61d_sheet_sculptors%s.png" % tag)
    out = os.path.join(scratch, "sheet.png")
    t, e = call("run_command", command="FormStyle Sheet=military-heavy,syd-mead,hadid-objects Shape=cylinder Export=%s" % out)
    check(not e and os.path.exists(out), "FormStyle Sheet= Export= writes the sheet", t[:500])

    # ---- the mix applied
    call("run_command", command="Box 0,0,0 120,40,0 24")  # on the blob the ribs after the taper can take OCCT past 90 s (61B gap)
    blob = newest_id()
    t, e = call("intent", op="form_style", id=blob, style="streamline", mix="biomechanical 0.3")
    check(not e and "(biomechanical)" in t and "style_fit" in t, "a mix applied: biomechanical's operations after streamline's", t[:1200])

    # ---- 3. reverse from a picture (our own rendering: a box in the restrained industrial language, seen from the front)
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    call("run_command", command="Box 0,0,0 120,40,0 36")
    box = newest_id()
    call("intent", op="form_style", id=box, style="restrained-industrial")
    for line in ["SelNone", "SetView Front", "MaxViewport", "Rendered", "ZoomExtents"]:
        call("run_command", command=line)
    call("run_command", command="Grid ShowGrid=No ShowAxes=No")
    call("send_input", key="Enter")
    r = ask({"cmd": "screenshot", "view": "Front"})
    pic = os.path.join(scratch, "front.png")
    if r.get("ok"):
        with open(pic, "wb") as f:
            f.write(base64.b64decode(r["png"]))
        if shots:
            os.makedirs(shots, exist_ok=True)
            shutil.copy(pic, os.path.join(shots, "form61d_reverse_source%s.png" % tag))
    t, e = call("reference_image", op="form_style", path=pic, id="read-back", keep=True, storyboard=True)
    print("   " + t[:1500].replace("\n", "\n   "), flush=True)
    check(not e and "Read from the picture" in t and "NOT read" in t and "Nearest library languages" in t and "Kept in this document as read-back" in t,
          "reference_image op=form_style reads a picture back (what it read and what not), keeps it", t[:1500])
    check("Storyboard drafted" in t, "and drafts the storyboard", t[-600:])
    t, e = call("storyboard", op="get")
    check(not e and "relations" in t and "commands" in t, "storyboard op=get: the four levels", t[:600])
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    call("run_command", command="Box 0,0,0 100,30,0 30")
    body = newest_id()
    t, e = call("intent", op="form_style", id=body, style="read-back")
    check(not e and "style_fit read-back" in t, "the language read back applied to a new body", t[:900])
    if shots:
        call("run_command", command="SelNone")
        call("run_command", command="ZoomExtents")  # the same front elevation as the picture read, to compare
        shoot_view("form61d_reverse_result%s.png" % tag)

    # ---- 5. a pavilion in Serra's manner; the question when the manner is not said
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    t, e = call("intent", op="mass", say="塞拉的板做成一个展亭")
    check(not e and "form language steel-band" in t and "style_fit" in t, "intent op=mass: 塞拉的板做成一个展亭", t[:1200])
    objs = objects()
    check(any(str(o.get("name", "")).startswith("Pavilion / ") for o in objs), "a pavilion object", json.dumps([o.get("name") for o in objs])[:300])
    if shots:
        call("run_command", command="SelNone")
        call("set_camera", view="Front", eye=[-12000, -16000, 9000], target=[7000, 4500, 1800], lens=35)
        call("run_command", command="ZoomExtents")  # frame the whole pavilion whatever its size and place
        shoot_view("form61d_pavilion_serra%s.png" % tag)
        # A person's height beside it for scale: a 1.8 m post.
        call("run_command", command="Cylinder 16000,-2000,0 250 1800")
        call("run_command", command="ZoomExtents")
        shoot_view("form61d_pavilion_serra_scale%s.png" % tag)
    t, e = call("intent", op="mass", say="做一个雕塑一样的展亭")
    check("ask:" in t and "form_style=" in t, "a sculpture without a manner is asked back", t[:600])

    # ---- 7. FormStyle alone opens the window; its picture
    call("run_command", command="SelAll")
    call("run_command", command="Delete")
    t, e = call("run_command", command="FormStyle")
    check(not e and ("Form language window" in t or "造型语言窗口" in t), "FormStyle typed alone opens the Form language window", t[:400])
    if shots:
        time.sleep(1)
        for k in range(20):  # the languages are made one at a time: give them time (bounded)
            r = ask({"cmd": "screenshot", "window": "Form language" if not zh else "造型语言"})
            time.sleep(1.5)
        if r.get("ok"):
            save_png(r.get("png"), "form61d_window%s.png" % tag)
        else:
            print("   no window picture: " + str(r.get("error")), flush=True)
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
