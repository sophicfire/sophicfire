# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 45H (docs/commands/procedural_architecture.md, "45H 建筑程序化入口"): the Architecture window live, in a test
instance of its own (socket /tmp/sfarch.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is
never touched); a watchdog stops it above 1.5 GB or when one call takes more than 90 s.

- the Architecture icon in the tool row under the viewports opens the window, with a card for each tool;
- a node card pressed puts its example in the node editor, computed with no problems (the model shows it);
- the ScatterBrush card on a selected site mesh starts ScatterBrush; the ExplodedAssembly card on selected parts opens its
  preview window;
- MCP: run_command ArchitectureTools List lists the cards, Open=<key> opens one, a wrong key is answered with the keys,
  the ImportOSM card is answered with how to run ImportOSM with a path; WhereIs finds ArchitectureTools in the Tools menu;
- screenshots of the tool row and of the window.

    python3 tests/mcp/test_arch_launcher_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="sfarch-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sfarch.sock"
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


# SFARCH_LANG=zh_CN: the instance in that language (its scratch settings), the screenshots named with it.
LANG = os.environ.get("SFARCH_LANG", "")
if LANG:
    ini = os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini")
    os.makedirs(os.path.dirname(ini), exist_ok=True)
    with open(ini, "w", encoding="utf-8") as f:
        f.write("[%%General]\nLanguage=%s\n" % LANG)
SUFFIX = "_" + LANG if LANG else ""
inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10).get("result", {})
    finally:
        dog.call_started = None
    return "\n".join(c.get("text", "") for c in r.get("content", []) if c.get("type") == "text") or json.dumps(r)


def ctl(req, timeout=60):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def window(name):
    for w in ctl({"cmd": "windows"}).get("windows", []):
        if w.get("name") == name:
            return w
    return None


def shot(path, **where):
    r = ctl(dict({"cmd": "screenshot"}, **where))
    if r.get("png"):
        with open(path, "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def history():
    return json.dumps(ctl({"cmd": "state"}), ensure_ascii=False)


def wait_nodes(seconds=60):
    """Until the editor's graph is computed; its state."""
    end = time.time() + seconds
    g = {}
    while time.time() < end:
        g = ctl({"cmd": "nodes", "op": "state", "wait": False})
        if not g.get("computing"):
            return g
        time.sleep(0.5)
    return g


def problems():
    p = call("nodes", op="problems")
    return p, ("level\":\"error" in p.replace(" ", ""))


try:
    st = ctl({"cmd": "state"})
    units = str(st.get("units", "")).lower()
    k = 1000.0 if units.startswith("mill") else 1.0

    # ---- the icon in the tool row, the window
    r = ctl({"cmd": "press", "window": "main", "target": "toolRowArchitecture"})
    check(r.get("ok"), "pressed the Architecture icon in the tool row", r)
    time.sleep(1.0)
    w = window("archLauncher")
    check(w is not None, "the Architecture window opened")
    names = [c.get("name", "") for c in (w or {}).get("controls", [])]
    cards = [n for n in names if n.startswith("archCard_")]
    check(len(cards) == 16, "16 cards in it", names)  # 50E added the components card
    shot(os.path.join(shots, "01_tool_row%s.png" % SUFFIX))
    shot(os.path.join(shots, "02_launcher%s.png" % SUFFIX), window="archLauncher")

    # ---- node cards: the example in the editor, computed, no problems
    for key in ["roofs", "tower", "terrain_presets"]:
        r = ctl({"cmd": "press", "window": "archLauncher", "target": "archCard_" + key})
        check(r.get("ok"), "pressed the card %s" % key, r)
        time.sleep(1.0)
        g = wait_nodes()
        n = len(g.get("nodes", [])) if isinstance(g.get("nodes"), list) else 0
        p, bad = problems()
        check(n > 3 and not bad, "%s: the example in the node editor, %d nodes, no errors" % (key, n), p[:600])
        check(window("archLauncher") is not None, "%s: the Architecture window stays open" % key)
        if key == "tower":
            call("set_camera", view="Perspective", eye=[60 * k, -70 * k, 55 * k], target=[0, 0, 20 * k], lens=50)
            time.sleep(1.0)
            shot(os.path.join(shots, "03_tower_card_opened%s.png" % SUFFIX))
    call("nodes", op="close")

    # ---- command cards
    t = call("run_command", command="MeshPlane XFaces=20 YFaces=20 0,0,0 %g,%g,0" % (40 * k, 40 * k))
    scene = ctl({"cmd": "scene"}).get("objects", [])
    ids = [o["id"] for o in scene]
    check(len(ids) == 1, "a site mesh", t[:300])
    call("select", ids=ids)
    r = ctl({"cmd": "press", "window": "archLauncher", "target": "archCard_density_brush"})
    time.sleep(0.5)
    st = ctl({"cmd": "state"})
    check(st.get("running") == "ScatterBrush" or "ScatterBrush" in json.dumps(st), "the density brush card starts ScatterBrush",
          json.dumps(st)[:500])
    ctl({"cmd": "key", "key": "Escape"})
    time.sleep(0.3)
    call("run_command", command="Box 0,0,0 %g,%g,0 %g" % (4 * k, 4 * k, 1 * k))
    call("run_command", command="Box 0,0,%g %g,%g,%g %g" % (1 * k, 4 * k, 4 * k, 1 * k, 2 * k))
    call("run_command", command="SelAll")
    r = ctl({"cmd": "press", "window": "archLauncher", "target": "archCard_exploded_assembly"})
    time.sleep(1.0)
    wins = [x.get("name") or x.get("title") for x in ctl({"cmd": "windows", "controls": False}).get("windows", [])]
    check(any("iagram" in (x or "") for x in wins), "the exploded assembly card opens its preview window", wins)

    # ---- MCP
    t = call("run_command", command="ArchitectureTools List")
    check("roofs" in t and "import_map" in t and "exploded_assembly" in t, "ArchitectureTools List lists the cards", t[:800])
    t = call("run_command", command="ArchitectureTools Open=hillside")
    time.sleep(0.5)
    g = wait_nodes()
    kinds = [x.get("kind", "") for x in g.get("nodes", [])] if isinstance(g.get("nodes"), list) else []
    check(any(x == "terrain.grade" for x in kinds), "Open=hillside put the hillside example in the editor", t[:300] + " | " + ",".join(kinds)[:300])
    p, bad = problems()
    check(not bad, "the hillside example computes with no errors", p[:500])
    t = call("run_command", command="ArchitectureTools Open=nope")
    check(("no card" in t or "没有卡片" in t) and "roofs" in t, "a wrong key is answered with the keys", t[:400])
    t = call("run_command", command="ArchitectureTools Open=import_map")
    check("ImportOSM" in t and ("path" in t or "路径" in t), "the map card through MCP says to run ImportOSM with a path", t[:400])
    st = ctl({"cmd": "state"})
    check(not st.get("running"), "and nothing is left running", json.dumps(st)[:300])
    t = call("find_commands", query="architecture tools")
    check("ArchitectureTools" in t, "find_commands finds ArchitectureTools", t[:400])
    # WhereIs is typed on the command line (not offered through MCP's run_command).
    ctl({"cmd": "type", "text": "WhereIs ArchitectureTools"})
    ctl({"cmd": "key", "key": "Enter"})
    t, end = "", time.time() + 5
    while time.time() < end:
        time.sleep(0.5)
        t = "\n".join(ctl({"cmd": "history", "lines": 12}).get("lines", []))
        t = t[t.rfind("WhereIs ArchitectureTools"):]
        if "Tools > Architecture Tools" in t:
            break
    check("Tools > Architecture Tools" in t,
          "WhereIs finds ArchitectureTools in the Tools menu", t[-600:])
    ctl({"cmd": "key", "key": "Escape"})
    ctl({"cmd": "key", "key": "Escape"})
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
