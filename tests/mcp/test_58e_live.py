# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58E (docs/commands/batch58_plan.md, "写教程时发现（58D-4）") live, in a test instance of its own (socket
/tmp/f58e.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched), the paused
domains file the built-in one (vehicles, clothing and shoes dropped and hidden from the interface):

- the Tools menu has no Pattern & Cloth and no vehicle items, the tab bar no Cloth or Vehicles tab; the Curve menu has
  Tracery and Arches, the tab bar a Tracery tab after Scale Tools, Sketch > Architecture Objects the two style items;
- a dropped domain's command typed still runs and says the domain is dropped;
- Contour on a terrain makes contours (it said "Nothing to contour");
- `press Close` closes a window without a Close button of its own (the Form language window);
- with FUI_LANG=zh_CN (or --zh): Tools > 批注, the Form language window's picture buttons 方体 and 管.
Pictures (the Tools and Curve menus, the Tracery tab, the Form language window) go to the shots folder.

    python3 tests/mcp/test_58e_live.py [app] [scratch folder] [shots folder] [--zh]
"""
import base64
import json
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = [a for a in sys.argv[1:] if a != "--zh"]
ZH = "--zh" in sys.argv[1:] or os.environ.get("FUI_LANG") == "zh_CN"
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="f58e-")
shots = argv[2] if len(argv) > 2 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
os.environ.pop("DNURBS_PAUSED_DOMAINS_FILE", None)  # the built-in file: the dropped domains hidden
sock = "/tmp/f58e.sock"
SUFFIX = "_zh" if ZH else ""
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


if ZH:
    ini = os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini")
    os.makedirs(os.path.dirname(ini), exist_ok=True)
    with open(ini, "w", encoding="utf-8") as f:
        f.write("[%General]\nLanguage=zh_CN\n")

inst = evallib.Instance(app, sock, scratch, tier="Modeling").start(60)
print("instance pid", inst.proc.pid, flush=True)


def ctl(req, timeout=120):
    return evallib.ask(sock, req, timeout=timeout)


def shot(name, **where):
    r = ctl(dict({"cmd": "screenshot"}, **where))
    if r.get("png"):
        p = os.path.join(shots, "f58e_%s%s.png" % (name, SUFFIX))
        with open(p, "wb") as f:
            f.write(base64.b64decode(r["png"]))
        print("     picture:", p)
        return True
    print("     no picture:", json.dumps(r)[:300])
    return False


def menu_items(menus, path):
    items = menus
    for name in path:
        nxt = None
        for it in items:
            if it.get("text", "").replace("...", "").replace("&", "").strip() == name.replace("...", "").replace("&", "").strip():
                nxt = it.get("items", [])
        if nxt is None:
            return None
        items = nxt
    return [it.get("text") or "" for it in items]


def history(n=20):
    return "\n".join(ctl({"cmd": "history", "lines": n}).get("lines", []))


def run(text, wait=60):
    r = ctl({"cmd": "run", "text": text})
    evallib.wait_idle(sock, wait)
    return r


def escape():
    for _ in range(2):
        ctl({"cmd": "key", "key": "Escape"})
        time.sleep(0.2)


try:
    ui = ctl({"cmd": "ui", "menus": True})
    tabs = [t.get("name") for t in ui.get("tabs", [])]
    menus = ui.get("menus", [])
    T = (lambda en, zh: zh if ZH else en)

    # ---- 1: the dropped domains are not in the interface
    tools = menu_items(menus, [T("Tools", "工具")]) or []
    check(tools != [], "the Tools menu is read", [m.get("text") for m in menus])
    gone = ["Pattern", "Cloth", "Vehicle", "版片", "布料", "交通"]
    check(not [t for t in tools if any(g in t for g in gone)], "no Pattern & Cloth or vehicle items in Tools", tools)
    check(not [t for t in tabs if t in ("Cloth", "Vehicles", "版片布料", "交通工具")], "no Cloth or Vehicles tab", tabs)

    # ---- 7: Tracery and Arches, the Tracery tab, the style items
    curve = menu_items(menus, [T("Curve", "曲线")]) or []
    tr_name = T("Tracery and Arches", "花窗格与拱")
    check(tr_name in curve, "Curve > %s" % tr_name, curve)
    items = [x for x in (menu_items(menus, [T("Curve", "曲线"), tr_name]) or []) if x]
    check(len(items) == 11, "its eleven items", items)
    ti = tabs.index(T("Tracery", "花窗格")) if T("Tracery", "花窗格") in tabs else -1
    si = tabs.index(T("Scale Tools", "尺度工具")) if T("Scale Tools", "尺度工具") in tabs else -9
    check(ti > 0 and (ti == si + 1 or si < 0), "the Tracery tab after Scale Tools", tabs)
    ao = menu_items(menus, [T("Sketch", "草图"), T("Architecture Objects", "建筑对象")]) or []
    check(any(T("Architectural Style", "建筑风格") in x for x in ao), "Sketch > Architecture Objects has the style items", ao)
    for path, cmd in [([T("Curve", "曲线"), tr_name, T("Volute", "涡卷")], "Volute"),
                      ([T("Curve", "曲线"), tr_name, T("Tracery", "花窗格")], "Tracery")]:
        r = ctl({"cmd": "menu", "path": path})
        time.sleep(0.5)
        st = ctl({"cmd": "state"})
        check(r.get("ok") and (st.get("running") == cmd or cmd in history(6)), "%s runs %s" % (" > ".join(path), cmd), json.dumps(r)[:300])
        escape()
    if ti > 0:
        ctl({"cmd": "tab", "name": tabs[ti]})
        time.sleep(0.6)
        shot("tracery_tab")
    shot("tools_menu", menus=["menu.tools"])
    shot("curve_menu", menus=["menu.curve", "menu.curve_tracery"])

    # ---- 1: a dropped command typed still runs, saying so
    run("Pattern")
    h = history(8)
    check("dropped" in h or "已放弃" in h, "Pattern typed says clothing is dropped", h[-500:])
    escape()

    # ---- 4: Contour on a terrain
    run("Terrain 0,0,0 40,40,0")
    run("SelAll")
    before = len(ctl({"cmd": "scene"}).get("objects", []))
    run("Contour 0,0,0 1,0,0 10")  # across the (flat) terrain: a line every 10
    h = history(10)
    after = len(ctl({"cmd": "scene"}).get("objects", []))
    check("Nothing to contour" not in h and after > before, "Contour on a terrain makes contours", h[-400:])

    # ---- 8: press Close on a window without a Close button
    run("FormStyle")
    time.sleep(1.5)
    wins = ctl({"cmd": "windows", "controls": False}).get("windows", [])
    names = [w.get("name") for w in wins]
    check("FormStyleWindow" in names, "the Form language window opens", names)
    if ZH:
        r = ctl({"cmd": "windows", "controls": True})
        texts = json.dumps(r, ensure_ascii=False)
        check("方体" in texts and "\"管\"" in texts and "气球管" not in texts, "its picture buttons read 方体 and 管", texts[:600])
    shot("form_language_window", window="FormStyleWindow")
    r = ctl({"cmd": "press", "window": "FormStyleWindow", "target": "Close"})
    time.sleep(0.5)
    names = [w.get("name") for w in ctl({"cmd": "windows", "controls": False}).get("windows", [])]
    check(r.get("ok") and r.get("closed") is True and "FormStyleWindow" not in names, "press Close closes it", json.dumps(r)[:300] + " | " + json.dumps(names))
    r = ctl({"cmd": "press", "window": "main", "target": "Close"})
    check(not r.get("ok"), "press Close does not close the main window", r)

    # ---- 6: zh Tools > Callout
    if ZH:
        check("批注" in tools and "Callout" not in tools, "Tools > 批注 (Callout translated)", tools)
finally:
    inst.stop()

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
