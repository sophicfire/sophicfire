# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""UI placement card (docs/commands/ui_placement.md) live, in a test instance of its own (socket /tmp/fui.sock, scratch
settings, scratch Claude Desktop config; the user's Sophicfire is never touched); a watchdog stops it above 1.5 GB or
when one call takes more than 90 s.

- the Live tab right after Generative with its buttons; the Cloth tab off the tab bar (user 2026-12-10);
- the AI row under the viewports: Form Language and Asset Library right after Architecture, Live Sync right after AI
  Render, each drawn from its own icon;
- the new menu items exist and run their commands (Tools > Live Modeling, Tools > Pattern & Cloth, Tools > Form
  Language..., File > Export glTF... / Export USD... / Export IFC... / Import IFC... / Live Sync..., Edit > Save as Asset...);
- the AI row's Form Language, Asset Library and Live Sync buttons open their windows or start their command;
- WhereIs AddModifier names the menu and the tab;
- pictures: the Live tab, the Tools menu open on Live Modeling, the AI row.

    python3 tests/mcp/test_ui_placement_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

# Card PAUSEAI: clothing and vehicles are paused for AI clients. This test of their own MCP
# paths runs with nothing paused: DNURBS_PAUSED_DOMAINS_FILE, a file with no domains, read by the test instance and its
# bridge (their environment; an AI client cannot set it). tests/mcp/test_paused_ai_live.py tests the pause itself.
_unpaused = os.path.join(tempfile.mkdtemp(prefix="dnunpaused-"), "paused_domains.json")
with open(_unpaused, "w") as _f:
    _f.write('{"domains": []}\n')
os.environ["DNURBS_PAUSED_DOMAINS_FILE"] = _unpaused

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="fui-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/fui.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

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


# FUI_LANG=zh_CN: the instance in that language (its scratch settings), the pictures named with it.
LANG = os.environ.get("FUI_LANG", "")
if LANG:
    ini = os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini")
    os.makedirs(os.path.dirname(ini), exist_ok=True)
    with open(ini, "w", encoding="utf-8") as f:
        f.write("[%%General]\nLanguage=%s\n" % LANG)
SUFFIX = "_" + LANG if LANG else ""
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
        with open(os.path.join(shots, "ui_%s%s.png" % (name, SUFFIX)), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    print("     no picture:", json.dumps(r)[:300])
    return False


def window(name):
    for w in ctl({"cmd": "windows", "controls": False}).get("windows", []):
        if w.get("name") == name:
            return w
    return None


def running():
    return ctl({"cmd": "state"}).get("running") or ""


def escape():
    for _ in range(2):
        ctl({"cmd": "key", "key": "Escape"})
        time.sleep(0.2)


def tab_index(tabs, *names):
    for i, t in enumerate(tabs):
        if t.get("name") in names:
            return i
    return -1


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


try:
    ui = ctl({"cmd": "ui", "menus": True})
    tabs = ui.get("tabs", [])
    names = [t.get("name") for t in tabs]
    live = tab_index(tabs, "Live", "活的建模")
    cloth = tab_index(tabs, "Cloth", "版片布料")
    check(live > 0 and live == tab_index(tabs, "Generative", "生成式") + 1, "the Live tab right after Generative", names)
    check(cloth < 0, "the Cloth tab is off the tab bar (user 2026-12-10: clothing paused)", names)
    lefts = {b.get("left") for b in ui.get("buttons", [])}
    rights = {b.get("right") for b in ui.get("buttons", [])}
    want_left = ["tools.add_modifier", "tools.edit_modifiers", "tools.make_unique", "tools.add_field", "tools.edit_field",
                 "tools.cloner", "tools.edit_cloner"]
    check(all(x in lefts for x in want_left), "every Live button is made", [x for x in want_left if x not in lefts])
    check({"tools.collapse_modifiers", "tools.sel_references", "tools.bake_cloner"} <= rights, "the three right clicks are there")

    # ---- the AI row
    row = ui.get("toolRow", [])
    ids = [b.get("id") for b in row]
    a = ids.index("tools.architecture_tools") if "tools.architecture_tools" in ids else -9
    check(ids[a + 1:a + 3] == ["tools.form_style", "window.asset_library"], "Form Language, then Asset Library, right after Architecture", ids)
    r = ids.index("view.ai_render") if "view.ai_render" in ids else -9
    check(ids[r + 1:r + 2] == ["file.live_export"], "Live Sync right after AI Render", ids)
    for b in row:
        if b.get("id") in ("tools.form_style", "window.asset_library", "file.live_export"):
            check(b.get("artwork") is True, "%s is drawn from its own icon" % b.get("name"), b)
    check([b.get("name") for b in row if b.get("id") in ("tools.form_style", "window.asset_library", "file.live_export")] ==
          ["toolRowFormLanguage", "toolRowAssetLibrary", "toolRowLiveSync"], "the three buttons are named for the control channel")

    # ---- the menus
    menus = ui.get("menus", [])
    lm = menu_items(menus, ["Tools", "Live Modeling"]) or menu_items(menus, ["工具", "活的建模"])
    check(lm is not None and len(lm) == 10, "Tools > Live Modeling has the ten Live commands", lm)
    pc = menu_items(menus, ["Tools", "Pattern  Cloth"]) or menu_items(menus, ["工具", "版片与布料"])
    check(pc is not None and len(pc) == 5, "Tools > Pattern & Cloth has the five Cloth commands", pc)
    tools = menu_items(menus, ["Tools"]) or menu_items(menus, ["工具"]) or []
    check(any("Form Language" in (t or "") or "造型语言" in (t or "") for t in tools), "Tools > Form Language...", tools)
    filem = menu_items(menus, ["File"]) or menu_items(menus, ["文件"]) or []
    check(any("glTF" in (t or "") for t in filem) and any("USD" in (t or "") for t in filem) and
          any("Export IFC" in (t or "") or "导出 IFC" in (t or "") for t in filem) and
          any("Import IFC" in (t or "") or "导入 IFC" in (t or "") for t in filem) and
          any("Live Sync" in (t or "") or "实时同步" in (t or "") for t in filem), "File > Export glTF..., Export USD..., Export IFC..., Import IFC..., Live Sync...", filem)
    for path, cmd in [(["Tools", "Live Modeling", "Add Modifier"], "AddModifier"),
                      (["Tools", "Live Modeling", "Edit Cloner..."], "EditCloner"),
                      (["Tools", "Pattern & Cloth", "Seam"], "Seam"),
                      (["Tools", "Pattern & Cloth", "Pattern Pieces"], "Pattern"),
                      (["File", "Export glTF..."], "ExportGltf"),
                      (["File", "Export USD..."], "ExportUsd"),
                      (["File", "Export IFC..."], "ExportIfc"),
                      (["File", "Import IFC..."], "ImportIfc"),
                      (["File", "Live Sync..."], "LiveExport")]:
        r = ctl({"cmd": "menu", "path": path})
        time.sleep(0.4)
        now = running()
        hist = "\n".join(ctl({"cmd": "history", "lines": 6}).get("lines", []))
        check(r.get("ok") and (now == cmd or cmd in hist), "%s runs %s" % (" > ".join(path), cmd), json.dumps(r)[:200] + " | " + now + " | " + hist[-300:])
        escape()
    r = ctl({"cmd": "menu", "path": ["Edit", "Save as Asset..."]})
    time.sleep(0.4)
    hist = "\n".join(ctl({"cmd": "history", "lines": 6}).get("lines", []))
    wins = [w.get("name") for w in ctl({"cmd": "windows", "controls": False}).get("windows", [])]
    check(r.get("ok") and ("SaveAsAsset" in hist or running() == "SaveAsAsset" or any("sset" in (w or "") for w in wins)),
          "Edit > Save as Asset... runs SaveAsAsset", hist[-300:] + " | " + json.dumps(wins))
    escape()

    # ---- the AI row's new buttons
    r = ctl({"cmd": "press", "window": "main", "target": "toolRowFormLanguage"})
    time.sleep(1.0)
    check(r.get("ok") and window("FormStyleWindow") is not None, "the Form Language button opens the Form language window", r)
    shot("form_language_window", window="FormStyleWindow")
    escape()
    r = ctl({"cmd": "press", "window": "main", "target": "toolRowAssetLibrary"})
    time.sleep(1.0)
    check(r.get("ok") and window("assetLibraryWindow") is not None, "the Asset Library button opens the Asset Library", r)
    r = ctl({"cmd": "press", "window": "main", "target": "toolRowLiveSync"})
    time.sleep(0.5)
    check(r.get("ok") and running() == "LiveExport", "the Live Sync button starts LiveExport (it asks for the folder)", running())
    escape()

    # ---- WhereIs
    ctl({"cmd": "type", "text": "WhereIs AddModifier"})
    ctl({"cmd": "key", "key": "Enter"})
    t, end = "", time.time() + 6
    while time.time() < end:
        time.sleep(0.5)
        t = "\n".join(ctl({"cmd": "history", "lines": 12}).get("lines", []))
        t = t[t.rfind("WhereIs AddModifier"):]
        if "Live Modeling" in t and "Live tab" in t:
            break
    check("Live Modeling" in t and "Live tab" in t, "WhereIs AddModifier names Tools > Live Modeling and the Live tab", t[-600:])
    escape()

    # ---- pictures
    for name, label in (("live_tab", "Live"),):  # the Cloth tab is off the tab bar (user 2026-12-10)
        r = ctl({"cmd": "tab", "name": label})
        time.sleep(0.6)
        check(r.get("ok"), "showed the %s tab" % label, r)
        shot(name)
    check(shot("tools_menu_live_modeling", menus=["menu.tools", "menu.tools_live_modeling"]), "a picture of Tools > Live Modeling")
    shot("tools_menu_pattern_cloth", menus=["menu.tools", "menu.tools_pattern_cloth"])
    shot("file_menu", menus=["menu.file"])
    check(shot("window"), "a picture of the whole window (the AI row at its foot)")
finally:
    dog.stop_flag = True
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
