# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card PAUSEAI: clothing, shoes and vehicles are paused for AI clients
(data/mcp/paused_domains.json). Live, in a test instance of its own (socket /tmp/fpauseai.sock, scratch settings, scratch
Claude Desktop config, headless, Full permission; the user's Sophicfire is never touched; each call at most 90 s, the
instance killed above 1.5 GB).

Hidden: tools/list has no cloth tool and no vehicle_* check item, no kind=vehicle, no reference_image op=vehicle, no
intent op=vehicle; find_commands ("car", "vehicle body", "cloth simulation") finds no paused command; get_guide lists
neither topic and answers topic=vehicles as paused; nodes_kinds finds no paused kind.
Refused, with the message and nothing done: run_command (also as typed, -_vehicle), batch with a Pattern line, send_input
typing a paused command, a command file read through run_command, run_code's dn.command, run_script's Python,
describe_command, describe_tool cloth, the cloth tool, check, describe_style, intent, reference_image, nodes add (by key,
by name, a command node), describe_node, nodes set and bake on a graph holding a paused node, set_history_value and
adjust_last on what a paused command made.
Still there: CrvSeam and SrfSeam, pattern.library, a graph without paused nodes; the user's own path (the control
channel, not MCP) still runs Vehicle and adds a vehicle.package node.
    python3 tests/mcp/test_paused_ai_live.py [app] [scratch folder]
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402
import reference  # noqa: E402  (answer_question: the "allow this script?" question)

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnpauseai-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fpauseai.sock"
failed = 0
checks = 0
LIMIT_MB, LIMIT_S = 1500, 90
PAUSED = "paused for AI clients"


def check(ok, what, detail=""):
    global failed, checks
    checks += 1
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


inst = evallib.Instance(app, sock, scratch, tier="Full", headless=True).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, answer=None, **args):
    log = []
    th = threading.Thread(target=reference.answer_question, args=(sock, answer, log)) if answer else None
    if th:
        th.start()
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    if th:
        th.join()
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError")) or "error" in r


def user(req):
    """The user's own path: the control channel, not through MCP (as the app's own scripts and tests use it)."""
    return evallib.ask(sock, req, timeout=LIMIT_S)


def objects():
    return user({"cmd": "state"}).get("objects", -1)


def refused(text, err, name=None):
    return err and PAUSED in text and (name is None or name in text)


try:
    # ---- hidden from discovery ----------------------------------------------------------------------------------------
    listed = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    tools = {t["name"]: t for t in listed}
    check("cloth" not in tools and "run_command" in tools and "check" in tools, "tools/list: no cloth tool (%d tools)" % len(tools))
    ck = tools["check"]["inputSchema"]["properties"]
    check(not any(i.startswith("vehicle") for i in ck["checks"]["items"]["enum"]) and "style_fit" in ck["checks"]["items"]["enum"]
          and "base_surface" in ck["checks"]["items"]["enum"], "check: no vehicle_* item in the enum; style_fit, base_surface kept", ck["checks"]["items"]["enum"])
    check("vehicle" not in ck["kind"]["enum"], "check: no kind=vehicle", ck["kind"]["enum"])
    check("vehicle" not in tools["reference_image"]["inputSchema"]["properties"]["op"]["enum"], "reference_image: no op=vehicle")
    # 2026-12-23: tools/list gives intent slim (its ops named in the description, by family); the full list of ops is
    # describe_tool intent's.
    full_ops = [o["op"] for o in json.loads(call("describe_tool", name="intent", full=True)[0]).get("ops", [])]
    check("vehicle" not in json.dumps(tools["intent"]) and "jewelry" in json.dumps(tools["intent"]) and "vehicle" not in full_ops
          and "jewelry" in full_ops, "intent: no op=vehicle, listed or described (jewelry kept)")
    check("vehicle" not in tools["describe_style"]["inputSchema"]["properties"]["kind"]["enum"], "describe_style: no kind=vehicle")
    dump = json.dumps(listed)
    bad = [w for w in ("vehicle_package", "vehicle_surface", "vehicle_anatomy", "op=vehicle", "kind=vehicle", "ClothSim", "Vehicle line",
                       "Card 67E", "pattern pieces and seams") if w in dump]
    check(not bad, "tools/list advertises none of the paused words", bad)
    check("get_guide topic=cloth" not in m.instructions and "op=vehicle" not in m.instructions and "cloth op=" not in m.instructions,
          "the instructions offer neither")
    for q in ("car", "vehicle body", "a car base mesh", "cloth simulation", "garment pattern", "mannequin"):
        t, e = call("find_commands", query=q, limit=30)
        names = [l for l in ("Vehicle", "VehiclePart", "VehicleStyle", "VehicleDesign", "ClothSim", "Pattern", "Mannequin", "PatternsOut",
                             "ClothBake", "Fabric", "Seam") if ('"name": "%s"' % l) in t or ('"name":"%s"' % l) in t]
        check(not e and not names, "find_commands %r finds no paused command" % q, names or t[:400])
    t, e = call("find_commands", query="seam")
    check(not e and "CrvSeam" in t, "find_commands seam still finds CrvSeam", t[:400])
    t, e = call("get_guide")
    check(not e and "- vehicles:" not in t and "- cloth:" not in t and "- base_surface:" in t, "get_guide's list: no vehicles, no cloth")
    t, e = call("get_guide", topic="vehicles")
    check(refused(t, e) and "topic=base_surface" in t, "get_guide topic=vehicles: paused, with the base-surface method", t)
    t, e = call("get_guide", topic="cloth")
    check(refused(t, e), "get_guide topic=cloth: paused", t)
    res = m.rpc("resources/list", {}).get("result", {}).get("resources", [])
    check(res and not any(r["name"] in ("vehicles", "cloth") for r in res), "resources/list: neither topic")
    for q in ("vehicle package", "cloth", "mannequin body", "garment"):
        t, e = call("nodes_kinds", query=q, limit=50)
        check(not e and not any(k in t for k in ('"vehicle.', '"cloth.', '"garment.')), "nodes_kinds %r: no paused kind" % q, t[:500])
    t, e = call("nodes_kinds", query="pattern library", limit=50)
    check(not e and "pattern.library" in t, "nodes_kinds still finds pattern.library", t[:300])

    # ---- refused, nothing done ----------------------------------------------------------------------------------------
    n0 = objects()
    t, e = call("run_command", command="Vehicle")
    check(refused(t, e, "Vehicle") and "get_guide topic=base_surface" in t and objects() == n0,
          "run_command Vehicle: refused with the message, nothing made", t)
    t, e = call("run_command", command="-_vehicle Type=sedan")
    check(refused(t, e, "Vehicle") and objects() == n0, "run_command -_vehicle: refused", t)
    t, e = call("batch", commands=["Box 0,0,0 10,10,0 5", "Pattern"])
    check(refused(t, e, "Pattern") and objects() == n0, "batch with a Pattern line: refused, the Box not made either", t)
    t, e = call("batch", commands=[{"command": "ClothSim", "inputs": ["Enter"]}])
    check(refused(t, e, "ClothSim"), "batch {command: ClothSim}: refused", t)
    t, e = call("send_input", text="VehicleDesign")
    check(refused(t, e, "VehicleDesign") and objects() == n0, "send_input text=VehicleDesign (nothing running): refused", t)
    t, e = call("plan", calls=[{"tool": "run_command", "command": "Box 0,0,0 1,1,0 1"}, {"tool": "run_command", "command": "Mannequin"}])
    check(refused(t, e, "Mannequin") and objects() == n0, "plan with a Mannequin call: refused", t)
    cmds = os.path.join(scratch, "lines.txt")
    with open(cmds, "w") as f:
        f.write("Box 0,0,0 10,10,0 5\nVehicle\nSphere 50,0,0 3\n")
    t, e = call("run_command", command="ReadCommandFile " + cmds)
    end = time.time() + 30
    st = user({"cmd": "state"})
    while st.get("playing") and time.time() < end:
        time.sleep(0.2)
        st = user({"cmd": "state"})
    hist = "\n".join(user({"cmd": "history", "lines": 40}).get("lines", []))
    check(objects() == n0 + 1 and PAUSED in hist and "Vehicle" in hist, "a command file read by the AI client: Box made, the Vehicle line refused, the file stopped there",
          (t, objects(), hist[-800:]))
    n1 = objects()
    t, e = call("run_code", code='const r = dn.command("ClothSim"); r;')
    check(PAUSED in t and objects() == n1, "run_code dn.command(\"ClothSim\"): refused", t)
    t, e = call("run_code", code='dn.nodes({op: "add", kind: "vehicle.package"});')
    check(PAUSED in t, "run_code dn.nodes add vehicle.package: refused", t)
    for tool, args, name in (("describe_command", {"name": "Vehicle"}, "Vehicle"), ("describe_command", {"name": "ClothSim"}, "ClothSim"),
                             ("describe_tool", {"name": "cloth"}, "cloth"), ("cloth", {"op": "list"}, "cloth"),
                             ("check", {"checks": ["vehicle_package"]}, "vehicle_package"), ("check", {"checks": ["style_fit"], "kind": "vehicle", "style": "sedan"}, "vehicle"),
                             ("describe_style", {"kind": "vehicle"}, "vehicle"), ("intent", {"op": "vehicle", "say": "a sedan"}, "vehicle"),
                             ("reference_image", {"op": "vehicle", "path": "/tmp/none.png"}, "vehicle"), ("describe_node", {"kind": "vehicle.package"}, "vehicle.package"),
                             ("nodes", {"op": "add", "kind": "vehicle.package"}, "vehicle.package"), ("nodes", {"op": "add", "kind": "Cloth Mesh"}, "cloth.mesh"),
                             ("nodes", {"op": "add", "kind": "cmd:tools.vehicle"}, "cmd:tools.vehicle"),
                             ("nodes", {"op": "build", "nodes": [{"name": "b", "kind": "garment.body"}]}, "garment.body"),
                             ("assets", {"op": "list", "kind": "pattern"}, "pattern")):
        t, e = call(tool, **args)
        check(refused(t, e, name), "%s %s: refused" % (tool, json.dumps(args)), t[:500])
    check(objects() == n1, "nothing made by the refused calls")

    # ---- still there ---------------------------------------------------------------------------------------------------
    t, e = call("run_command", command="Circle 0,0,0 10")
    t, e = call("run_command", command="CrvSeam")
    check(PAUSED not in t, "CrvSeam is not refused", t[:300])
    call("send_input", key="Escape")
    t, e = call("nodes", op="add", kind="pattern.library")
    check(not e and PAUSED not in t, "nodes add pattern.library works", t[:300])

    # ---- the user's own path, then the AI client on what it made -------------------------------------------------------
    n2 = objects()
    r = user({"cmd": "run", "text": "Vehicle"})
    end = time.time() + 60
    st = user({"cmd": "state"})
    while (st.get("playing") or st.get("running")) and time.time() < end:
        if st.get("running"):
            user({"cmd": "key", "key": "Enter"})
        time.sleep(0.3)
        st = user({"cmd": "state"})
    check(r.get("ok") and objects() > n2, "the user's Vehicle (control channel, not MCP) still runs and makes its package", (r, objects()))
    # adjust_last follows the AI client's own steps (a paused command it ran is refused above, so there is none); on a
    # Vehicle step the window refuses it as paused, and the user's Vehicle is not the client's step to adjust either way.
    t, e = call("adjust_last")
    check(e and (PAUSED in t or "superseded" in t or "Vehicle" in t), "adjust_last does not adjust the user's Vehicle", t[:400])
    scene = user({"cmd": "scene"}).get("objects", [])
    said = []
    for o in scene[-12:]:
        t, e = call("set_history_value", id=o["id"], key="Wheelbase", value=2500)
        said.append(t)
        if PAUSED in t:
            break
    check(any(PAUSED in s for s in said), "set_history_value on an object Vehicle made: refused", said[-1][:400] if said else "no objects")
    rn = user({"cmd": "nodes", "op": "add", "kind": "vehicle.package"})
    vid = rn.get("id")
    check(rn.get("ok") and vid, "the user adds a vehicle.package node (control channel)", rn)
    t, e = call("nodes", op="set", id=vid, port="Main", value=2600)
    check(refused(t, e, "vehicle.package"), "nodes set on that node: refused", t[:400])
    t, e = call("nodes", op="bake")
    check(refused(t, e, "vehicle.package"), "nodes bake of a graph holding it: refused, not computed", t[:400])
    t, e = call("nodes", op="state")
    check(not e, "nodes state still reads the graph", t[:200])
    t, e = call("nodes", op="remove", id=vid)
    check(not e, "nodes remove takes it away", t[:200])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()

# run_script asks the user first, so it needs a window: a second instance (the first one stopped; one at a time), the
# question answered Yes by the test. Its Python's requests come over the control channel, not MCP: refused all the same.
if "--no-window" not in sys.argv:
    scratch2 = os.path.join(scratch, "windowed")
    os.makedirs(scratch2, exist_ok=True)
    inst = evallib.Instance(app, sock, scratch2, tier="Full", headless=False).start()
    dog = Watchdog(inst)
    m = evallib.Mcp(app, sock, scratch2)
    try:
        n0 = objects()
        code = ("import dnurbs\n"
                "for req in ({'cmd': 'run', 'text': 'Vehicle'}, {'cmd': 'nodes', 'op': 'add', 'kind': 'cloth.mesh'},\n"
                "            {'cmd': 'run', 'text': 'Circle 0,0,0 5'}):\n"
                "    try:\n"
                "        print(dnurbs.request(req))\n"
                "    except dnurbs.DnurbsError as x:\n"
                "        print('refused:', x)\n")
        t, e = call("run_script", answer="Yes", code=code, timeout=40)
        # run_script waits for the script's end and answers what it printed: the two refusals, the Circle made.
        check(t.count(PAUSED) >= 2 and objects() == n0 + 1, "run_script's Python: its Vehicle line and cloth.mesh node refused, its Circle made",
              (t[:1200], objects(), n0))
    finally:
        dog.stop_flag = True
        m.close()
        inst.stop()

print("peak %.0f MB" % dog.peak)
print("%s: %d checks, %d failed" % ("PASS" if not failed else "FAIL", checks, failed))
sys.exit(1 if failed else 0)
