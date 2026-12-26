# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""docs/commands/mcp.md: `DNURBS --mcp` speaks MCP on standard input and output. With no DNURBS window reachable (a
socket path nothing listens on) it still answers the handshake and lists its tools, and a tool call says what to do."""
import json
import re
import subprocess
import sys
import tempfile
import os

exe = sys.argv[1]


def headless_pass():
    """Card 60D (docs/commands/batch60_ai_reliability.md): `--mcp --headless` starts a Sophicfire of its own with no
    window and works it: the same handshake and tools; a command, undo and redo, a screenshot of a viewport; a
    window-only tool says there is no window; closing the client's end quits it, the unsaved model kept in a recovery
    file the log names, which --open opens again. Scratch settings and Claude Desktop config; its socket in a scratch
    folder; each call given at most 120 s."""
    import base64
    import re
    import select
    import shutil
    import time
    scratch = tempfile.mkdtemp(prefix="sf60d-hs-")
    settings = os.path.join(scratch, "settings")
    os.makedirs(settings)
    cfg = os.path.join(scratch, "claude_desktop_config.json")
    with open(cfg, "w") as f:
        f.write("{}\n")
    env = dict(os.environ, DNURBS_SETTINGS_DIR=settings, DNURBS_CLAUDE_DESKTOP_CONFIG=cfg)
    env.pop("DNURBS_CONTROL_SOCKET", None)
    bad = [0]

    def ok(cond, what):
        print(("ok   " if cond else "FAIL ") + "headless: " + what)
        bad[0] += 0 if cond else 1

    def start(extra):
        log = open(os.path.join(scratch, "log%d.txt" % len(os.listdir(scratch))), "w+")
        sk = os.path.join(scratch, "h.sock")
        t0 = time.time()
        q = subprocess.Popen([exe, "--mcp", "--headless", "--control-socket", sk, "--recovery-dir", os.path.join(scratch, "rec")] + extra,
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, text=True, env=env)
        return q, log, t0

    def talk(q, msg, timeout=120):
        q.stdin.write(json.dumps(msg) + "\n")
        q.stdin.flush()
        if "id" not in msg:
            return None
        ready, _, _ = select.select([q.stdout], [], [], timeout)
        line = q.stdout.readline() if ready else ""
        return json.loads(line) if line else {"error": {"message": "no answer"}}

    def text(r):
        return "\n".join(c.get("text", "") for c in r.get("result", {}).get("content", []) if c.get("type") == "text")

    def call(q, n, tool, args=None):
        return talk(q, {"jsonrpc": "2.0", "id": n, "method": "tools/call", "params": {"name": tool, "arguments": args or {}}})

    def finish(q, log):
        q.stdin.close()
        try:
            q.wait(60)
        except subprocess.TimeoutExpired:
            q.kill()
        log.seek(0)
        return log.read()

    q, log, t0 = start([])
    r = talk(q, {"jsonrpc": "2.0", "id": 1, "method": "initialize",
                 "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test-headless", "version": "1"}}})
    ok(r.get("result", {}).get("serverInfo", {}).get("name") == "sophicfire" and "Z is up" in r["result"].get("instructions", ""), "initialize")
    ins_h = r.get("result", {}).get("instructions", "")
    print("     (initialize answered %.1f s after the start)" % (time.time() - t0))
    talk(q, {"jsonrpc": "2.0", "method": "notifications/initialized"})
    names = {t["name"] for t in talk(q, {"jsonrpc": "2.0", "id": 2, "method": "tools/list"})["result"]["tools"]}
    ok({"run_command", "screenshot", "undo", "save_as", "get_markup"} <= names, "the same tools as with a window")
    st = json.loads(text(call(q, 3, "get_state")))
    ok(st.get("headless") is True and st.get("recovery_file", "").startswith(os.path.join(scratch, "rec")) and st.get("objects") == 0,
       "get_state: headless, where unsaved changes go")
    r = call(q, 4, "run_command", {"command": "Sphere 0,0,0 5"})
    ok(not r["result"].get("isError") and "revision" in text(r), "run_command Sphere")
    n = lambda k: json.loads(text(call(q, k, "get_state"))).get("objects")
    ok(n(5) == 1, "one object")
    call(q, 6, "undo")
    ok(n(7) == 0, "undo")
    call(q, 8, "redo")
    ok(n(9) == 1, "redo")
    r = call(q, 10, "screenshot", {"view": "Perspective", "max_width": 600})
    img = [c for c in r.get("result", {}).get("content", []) if c.get("type") == "image"]
    png = base64.b64decode(img[0]["data"]) if img else b""
    ok(png[:8] == b"\x89PNG\r\n\x1a\n" and len(png) > 2000, "screenshot of the Perspective viewport (%d bytes)" % len(png))
    r = call(q, 11, "screenshot", {})
    ok(not r["result"].get("isError") and "Headless (no window)" in text(r), "screenshot with no view: the Perspective viewport")
    g = text(call(q, 13, "get_guide", {"topic": "start"}))
    ok(g == ins_h and len(g) > 20000, "get_guide topic=start: the instructions in full (%d characters)" % len(g))
    r = call(q, 12, "get_markup")
    ok(r["result"].get("isError") is True and "not available without a window" in text(r), "get_markup: not available without a window")
    out = finish(q, log)
    m = re.search(r"unsaved changes kept in (\S+\.3dm)", out)
    kept = m.group(1) if m else ""
    ok(bool(kept) and os.path.exists(kept), "closed with the sphere unsaved: kept in a recovery file the log names")
    ok(q.returncode == 0 and not os.path.exists(os.path.join(scratch, "h.sock")), "the bridge and its Sophicfire ended, the socket removed")
    child = re.search(r"pid (\d+), socket", out)
    if child:
        try:
            os.kill(int(child.group(1)), 0)
            ok(False, "the headless Sophicfire ended")
        except OSError:
            ok(True, "the headless Sophicfire ended")
    if kept:
        q, log, t0 = start(["--open", kept])
        talk(q, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "t", "version": "1"}}})
        st = json.loads(text(call(q, 2, "get_state")))
        ok(st.get("objects") == 1, "--open the recovery file: the sphere is back")
        out = finish(q, log)
        ok("nothing unsaved" in out, "nothing changed, nothing kept")
    shutil.rmtree(scratch, ignore_errors=True)
    return bad[0]


if "--headless" in sys.argv[2:]:
    sys.exit(1 if headless_pass() else 0)
sock = os.path.join(tempfile.mkdtemp(), "none.sock")
p = subprocess.Popen([exe, "--mcp", "--control-socket", sock], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                     stderr=subprocess.DEVNULL, text=True)
failed = 0


def check(ok, what):
    global failed
    print(("ok   " if ok else "FAIL ") + what)
    failed += 0 if ok else 1


def rpc(msg):
    p.stdin.write(json.dumps(msg) + "\n")
    p.stdin.flush()
    return json.loads(p.stdout.readline()) if "id" in msg else None


r = rpc({"jsonrpc": "2.0", "id": 1, "method": "initialize",
         "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}}})
r0 = r
check(r["result"]["protocolVersion"] == "2025-06-18" and r["result"]["serverInfo"]["name"] == "sophicfire", "initialize")
check("describe_command" in r["result"]["instructions"] and "Z is up" in r["result"]["instructions"], "instructions say how commands are used")
check("Every command takes options as Name=Value" in r["result"]["instructions"], "instructions: Name=Value works everywhere (batch 27B)")
check("nodes_kinds" in r["result"]["instructions"] and "run_script" in r["result"]["instructions"], "instructions tell about nodes and scripts")
check("tools" in r["result"]["capabilities"], "tools capability")
check("select_parts" in r["result"]["instructions"] and "part=" in r["result"]["instructions"], "instructions say faces and edges go by index (27A)")
check("list_vertices" in r["result"]["instructions"] and "Meshes and SubD too" in r["result"]["instructions"], "instructions: meshes and SubD by index (29C)")
check("resources" in r["result"]["capabilities"], "resources capability (batch 27C: the modeling guide)")
check("get_guide" in r["result"]["instructions"], "instructions point to get_guide")
check("get_guide logic" in r["result"]["instructions"] and "plan by levels" in r["result"]["instructions"], "instructions: get_guide logic and plan by levels first (35L)")
# Batch 28A (docs/commands/mcp_ai_followups.md): objects by id, a click turns the view, Enter with nothing waiting.
check("object={" in r["result"]["instructions"] and "ArrayCrv's path" in r["result"]["instructions"], "instructions: send_input object= (28A)")
check("does not repeat the last command" in r["result"]["instructions"], "instructions: Enter with nothing waiting does nothing (28A)")
# Card 71G (docs/commands/batch71_blender_unreal.md): a line for each batch-71 tool or op.
check(all(w in r["result"]["instructions"] for w in ("export op=gltf|usd", "op=live", "adjust_last options=", "kind=actions",
                                                     "nodes op=save_tool", "assets op=find", "topic=render_elsewhere",
                                                     "topic=assets", "topic=node_tools")),
      "instructions: export, live sync, adjust_last, actions, assets, node tools (71G)")
# Card PAUSEAI: clothing and vehicles are paused for AI clients: the instructions no
# longer offer the cloth tool, get_guide topic=cloth or intent op=vehicle.
check("get_guide topic=cloth" not in r["result"]["instructions"] and "op=place piece=" not in r["result"]["instructions"]
      and "op=vehicle" not in r["result"]["instructions"],
      "instructions: no cloth tool, cloth guide or vehicle intent (paused for AI clients, PAUSEAI; were 63D, 67E)")
# Batch 30A (docs/commands/ai_native_schema.md): describe_command gives the exported structure; describe_tool the tools'.
check("exported from the command" in r["result"]["instructions"] and "describe_tool NAME" in r["result"]["instructions"],
      "instructions: describe_command's structure and describe_tool (30A)")
# Batch 31A (docs/commands/ai_native_plan_check.md): plan, previewed on a copy, then run as one undo step.
check("mode=dry_run" in r["result"]["instructions"] and "one undo step" in r["result"]["instructions"], "instructions: plan (31A)")
check("Check before handing in" in r["result"]["instructions"] and "clearance=0.5" in r["result"]["instructions"],
      "instructions: check before handing in (31B)")
# Batch 32B (docs/commands/ai_native_features.md): list_features, and send_input feature=.
check("list_features first" in r["result"]["instructions"] and "feature={" in r["result"]["instructions"],
      "instructions: list_features first when editing a part, feature= (32B)")
# Batch 33A (docs/commands/ai_native_intents.md): the intent tool.
check("Intents:" in r["result"]["instructions"] and "op=hole" in r["result"]["instructions"] and "dry_run=true" in r["result"]["instructions"],
      "instructions: intents (33A)")
# Batch 34A (docs/commands/ai_freeform.md): surface quality by numbers.
check("Surfaces by numbers" in r["result"]["instructions"] and "level=\"G2\"" in r["result"]["instructions"]
      and "checks=[\"fairness\"]" in r["result"]["instructions"], "instructions: surface quality by numbers (34A)")
check("Buildings (card 35C)" in r["result"]["instructions"] and "read_building" in r["result"]["instructions"],
      "instructions: buildings read back with read_building (35C)")
ins = r["result"]["instructions"]
# 2026-12-23: a client may show only the start of the instructions (one cut them at 4096 characters): which tool for
# what, and where the whole text is read, come within the first 2000.
check(0 < ins.find("Which tool") < 900 and 0 < ins.find("describe_tool name=NAME arg=ARG") < 2000 and "get_guide topic=start" in ins[:1000]
      and all(w in ins[:2000] for w in ("run_command", "describe_command", "find_commands", "intent", "plan", "batch", "check", "nodes", "run_code",
                                        "get_guide topic=logic", "get_scene", "list_faces")),
      "instructions: which tool for what within the first 2000 characters (the lead ends at %d of %d)" % (ins.find("arg=ARG") + 8, len(ins)))
check("想改结果，就改参数" in ins and "层高改了全楼跟着" in ins and "从左到右逐渐变大" in ins and "门的开合" in ins
      and "op=drive" in ins and "MorphBlend" in ins and "cloners op=bake" in ins and "get_guide live_modeling" in ins,
      "instructions: change a result by its values, the intent-to-tool lines (62F)")
check(ins.index("想改结果") > ins.index("Cloners (card 62E)"), "instructions: 62F's rule after the 62A-62E paragraphs")
check("dnurbs://guide/live_modeling" in [x["uri"] for x in rpc({"jsonrpc": "2.0", "id": 34, "method": "resources/list"})["result"]["resources"]],
      "resources/list: the live_modeling guide topic (62F)")
rpc({"jsonrpc": "2.0", "method": "notifications/initialized"})
r = rpc({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})
names = [t["name"] for t in r["result"]["tools"]]
want = ["get_state", "get_scene", "get_object", "list_faces", "list_edges",
        "list_vertices",  # batch 29C
        "get_history", "screenshot", "find_commands", "describe_command",
        "describe_tool",  # batch 30A
        "get_guide", "get_markup", "get_camera", "get_render_request", "run_command", "send_input", "select",
        "select_parts", "callouts", "push_face",  # batch 27A; callouts: card 39I
        "undo", "redo", "set_camera",
        "nodes", "nodes_kinds", "describe_node", "run_script",  # batch 27D: the node editor and scripts
        "plan",  # batch 31A
        "batch",  # card 60C
        "check",  # batch 31B
        "list_features",  # batch 32B
        "find_objects", "name_object", "relations", "set_history_value",  # batch 32C
        "intent",  # batch 33A + 33B
        "read_building",  # card 35C
        "view_proportions", "reference_image",  # cards 35L-0 / 35L-A
        "reference_mesh",  # card 39N
        "mesh_skeleton",  # card 39Y
        "sculpt",  # card SCULPT-AI-A
        "storyboard",  # card 39X2
        "diagram",  # card 41C
        "run_code", "describe_script_api",  # card 37F
        "save_as",  # card 38C
        "describe_style", "find_styles",  # card 49A
        "write_style", "compare_styles",  # card 49F
        "find_moves", "describe_move", "apply_move",  # card 74B
        "describe_component",  # card 50A
        "schedule",  # card 51B
        "drawings",  # card 57E
        "design_options",  # card 51C
        "structure",  # card 52E (a tool of its own; check's "structure" entry is card 39L's)
        "modifiers",  # card 62A
        "params", "fields",  # cards 62C, 62D
        "cloners",  # card 62E
        "export", "render_window", "adjust_last", "assets",  # cards 71A, THREE-RENDER, 71C, 71E
        "explore",  # card 72C
        # "cloth": card 63A, paused for AI clients (card PAUSEAI, data/mcp/paused_domains.json): not listed
        "read_music",  # card 64A
        "design_loop"]  # batch 55
check(names == want, "%d tools: " % len(want) + "" + ", ".join(names))
check(all(t["inputSchema"]["type"] == "object" and t["description"] for t in r["result"]["tools"]), "each has a schema and a description")
tools = {t["name"]: t for t in r["result"]["tools"]}
# 2026-12-23 (docs/commands/mcp_tool_list.md): what tools/list gives is kept short: nodes and intent slim, a description
# over 2000 characters ended at a sentence with the tool's ops and where the rest is read, an argument's over 400 the
# same. The full definitions (what a call is checked against) are tools/list full=true, which the checks below read.
listed = tools
listed_bytes = len(json.dumps(r["result"]["tools"]))
rf = rpc({"jsonrpc": "2.0", "id": 8999, "method": "tools/list", "params": {"full": True}})
tools = {t["name"]: t for t in rf["result"]["tools"]}
full_bytes = len(json.dumps(rf["result"]["tools"]))
check(list(tools) == list(listed) and full_bytes > 300000 and listed_bytes < 0.82 * full_bytes,
      "tools/list: %d bytes listed, %d in full (full=true)" % (listed_bytes, full_bytes))
too_long = [n for n, t in listed.items() if len(t["description"]) > 2000]
check(not too_long, "tools/list: no description over 2000 characters %s" % too_long)
cut = [n for n in listed if listed[n]["description"] != tools[n]["description"] and n not in ("nodes", "intent")]
check(len(cut) >= 8 and all(("describe_tool name=%s" % n) in listed[n]["description"] and listed[n]["description"].startswith(tools[n]["description"][:900])
                            for n in cut), "tools/list: a cut description starts as the full one and says where the rest is (%s)" % ", ".join(cut))
check("Its ops: place, remove, overlay, camera, measure" in listed["reference_image"]["description"], "tools/list: a cut description names the tool's ops")
long_args = [(n, k) for n, t in listed.items() for k, v in t["inputSchema"]["properties"].items()
             if len(v.get("description", "")) > 400 and (n, k) != ("select_parts", "where")]
check(not long_args and len(listed["select_parts"]["inputSchema"]["properties"]["where"]["description"]) > 1000
      and "describe_tool name=check arg=building" in listed["check"]["inputSchema"]["properties"]["building"]["description"],
      "tools/list: no argument description over 400 characters (select_parts' where kept whole), each cut one says where the rest is %s" % long_args[:6])
check(all(json.dumps({k: v for k, v in t["inputSchema"].items() if k != "properties"}) == json.dumps({k: v for k, v in tools[n]["inputSchema"].items() if k != "properties"})
          and list(t["inputSchema"]["properties"]) == list(tools[n]["inputSchema"]["properties"]) for n, t in listed.items() if n not in ("nodes", "intent")),
      "tools/list: every tool but nodes and intent keeps all its arguments, their types and values")
# 2026-12-25 (roadmap 16, item 4): the five large tools that work by op are listed with brief arguments: an argument
# that is for one op says which, in a few words that are the start of its full text; its type and values stay; the
# tool's description says where an op's arguments are read in full, and describe_tool name=TOOL op=OP gives them.
BRIEF = ("check", "diagram", "reference_image", "sculpt", "render_window")
def _brief(n):
    return [k for k, v in listed[n]["inputSchema"]["properties"].items() if v.get("description") != tools[n]["inputSchema"]["properties"][k].get("description")
            and "(More: describe_tool" not in v.get("description", "")]
check(all(len(json.dumps(listed[n])) < 0.75 * len(json.dumps(tools[n])) and len(json.dumps(listed[n])) < 10000 for n in BRIEF),
      "tools/list: the five large op tools listed short (%s)" % ", ".join("%s %d of %d" % (n, len(json.dumps(listed[n])), len(json.dumps(tools[n]))) for n in BRIEF))
check(all(len(_brief(n)) >= 15 and all(len(listed[n]["inputSchema"]["properties"][k]["description"]) <= 70
                                        and tools[n]["inputSchema"]["properties"][k]["description"].startswith(listed[n]["inputSchema"]["properties"][k]["description"].split(" (")[0].split(",")[0])
                                        for k in _brief(n)) for n in BRIEF),
      "tools/list: a brief argument says what it is for, in the first words of its full text (%s)" % ", ".join("%s %d" % (n, len(_brief(n))) for n in BRIEF))
check(all(("describe_tool name=%s op=NAME" % n) in listed[n]["description"] for n in BRIEF), "tools/list: each of the five says where an op's arguments are read in full")
check(listed["sculpt"]["inputSchema"]["properties"]["rule"]["description"] == "mask" and len(listed["sculpt"]["inputSchema"]["properties"]["rule"]["enum"]) > 8
      and listed["sculpt"]["inputSchema"]["properties"]["brush"] == tools["sculpt"]["inputSchema"]["properties"]["brush"]
      and listed["sculpt"]["inputSchema"]["properties"]["dry"] == tools["sculpt"]["inputSchema"]["properties"]["dry"]
      and listed["render_window"]["inputSchema"]["properties"]["amplitude"]["description"] == "physics quake"
      and listed["diagram"]["inputSchema"]["properties"]["bands"]["description"] == "roles"
      and listed["check"]["inputSchema"]["properties"]["colour_top"]["description"] == "colour_map",
      "tools/list: sculpt's rule is 'mask' with its values, brush and dry whole; 'physics quake'; a card's number left out; an argument named for another")
def _op(tool, op):
    r_ = rpc({"jsonrpc": "2.0", "id": 8996, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": tool, "op": op}}})
    return r_["result"]["content"][0]["text"], r_["result"].get("isError") is True
_t, _e = _op("sculpt", "mask")
_d = json.loads(_t)
_own = {a_["name"]: a_ for a_ in _d["arguments"]}
_all = {a_["name"] for a_ in _d["arguments_for_every_op"]}
check(not _e and _d["op"] == "mask" and "rule" in _own and _own["rule"]["description"] == tools["sculpt"]["inputSchema"]["properties"]["rule"]["description"]
      and "brush" not in _own and "since" not in _own and _all == {"dry", "id", "op", "radius"} and "op=mask" in _d["what"] and len(_t) < 8000,
      "describe_tool name=sculpt op=mask: the mask's arguments in full, not the stroke's (%d characters; the tool in full %d)" % (len(_t), len(json.dumps(tools["sculpt"]))))
_d = json.loads(_op("sculpt", "stroke")[0])
check({"brush", "points", "depth", "by", "strength", "on"} <= {a_["name"] for a_ in _d["arguments"]} and "rule" not in {a_["name"] for a_ in _d["arguments"]},
      "describe_tool name=sculpt op=stroke: the brush's arguments")
_d = json.loads(_op("check", "deviation")[0])
check(_d.get("check") == "deviation" and {"max_deviation", "way", "colour_map", "colour_top", "bands"} <= {a_["name"] for a_ in _d["arguments"]}
      and "building" not in {a_["name"] for a_ in _d["arguments"]} | {a_["name"] for a_ in _d["arguments_for_every_check"]},
      "describe_tool name=check op=deviation: a check by its name, with the arguments named for colour_map; building's are not there")
_d = json.loads(_op("check", "building")[0])
check([a_["name"] for a_ in _d["arguments"]] == ["building"] and len(_d["arguments"][0]["description"]) > 400, "describe_tool name=check op=building: the building argument in full")
_d = json.loads(_op("diagram", "roles")[0])
check({"role", "roles", "bands", "ids"} <= {a_["name"] for a_ in _d["arguments"]} and not {"explode_by", "gap", "wind_speed", "sheet"} & {a_["name"] for a_ in _d["arguments"]},
      "describe_tool name=diagram op=roles: kind=exploded's arguments go with draw")
_d = json.loads(_op("reference_image", "place")[0])
check({"mode", "origin", "width"} == {a_["name"] for a_ in _d["arguments"]} and {"path", "opacity", "view"} <= {a_["name"] for a_ in _d["arguments_for_every_op"]},
      "describe_tool name=reference_image op=place: mode=plane's origin and width with it")
_d = json.loads(_op("render_window", "physics")[0])
check({"tool", "gravity", "amplitude", "ball_speed"} <= {a_["name"] for a_ in _d["arguments"]} and "texture" not in {a_["name"] for a_ in _d["arguments"]},
      "describe_tool name=render_window op=physics")
_t, _e = _op("sculpt", "carve")
check(_e and "no op \"carve\"" in _t and "stroke, mark, evaluate" in _t, "describe_tool name=sculpt op=carve: refused, the ops named")
for _n in BRIEF:  # every argument is shown with some op, and with fewer than all of them unless it is for all
    _props = tools[_n]["inputSchema"]["properties"]
    _ops = _props.get("op", {}).get("enum") or _props["checks"]["items"]["enum"]
    _seen = set()
    for _o in _ops:
        _d = json.loads(_op(_n, _o)[0])
        _seen |= {a_["name"] for a_ in _d["arguments"]} | {a_["name"] for a_ in _d.get("arguments_for_every_op", _d.get("arguments_for_every_check", []))}
    check(_seen == set(_props), "describe_tool name=%s op=...: every argument is shown with one of its %d ops %s" % (_n, len(_ops), sorted(set(_props) - _seen)))
_r = rpc({"jsonrpc": "2.0", "id": 8998, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "check", "arg": "likeness"}}})
_a = json.loads(_r["result"]["content"][0]["text"])
check(_a.get("tool") == "check" and _a["argument"]["name"] == "likeness"
      and _a["argument"]["description"] == tools["check"]["inputSchema"]["properties"]["likeness"]["description"] and len(_r["result"]["content"][0]["text"]) < 6000,
      "describe_tool name=check arg=likeness: that argument in full, nothing else")
_r = rpc({"jsonrpc": "2.0", "id": 8997, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "check", "arg": "likenes"}}})
check(_r["result"].get("isError") is True and "likeness" in _r["result"]["content"][0]["text"], "describe_tool arg=: an unknown argument is refused with the tool's arguments")
# Card NODEAI (docs/commands/nodes_for_ai.md): tools/list gives the nodes tool slim (the common ops' arguments, no op
# enum, other arguments still taken); its full definition is describe_tool nodes, which the checks below read.
slim = listed["nodes"]
check(len(json.dumps(slim)) < 6000 and slim["inputSchema"].get("additionalProperties") is True
      and "enum" not in slim["inputSchema"]["properties"]["op"] and "describe_tool name=nodes op=" in slim["description"]
      and all(k in slim["inputSchema"]["properties"] for k in ("op", "id", "ids", "kind", "name", "port", "value", "from", "out", "to", "in", "full", "nodes", "links")),
      "nodes: listed slim, with the common ops' arguments and where to read the rest (NODEAI)")
_d = rpc({"jsonrpc": "2.0", "id": 9001, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "nodes"}}})
_d = json.loads(_d["result"]["content"][0]["text"])
_props = {}
for _a in _d["arguments"]:
    _p = {k: _a[k] for k in ("type", "description") if k in _a and _a[k] is not None}
    if "values" in _a:
        _p["enum"] = _a["values"]
    _props[_a["name"]] = _p
tools["nodes"] = {"name": "nodes", "description": _d["what"], "inputSchema": {"type": "object", "properties": _props}}
# 2026-12-23 (docs/commands/mcp_tool_list.md): tools/list gives the intent tool slim too (the ops by family, the commonest
# ops' arguments, other arguments still taken); its full definition is describe_tool intent, which the checks below read.
slim = listed["intent"]
check(len(json.dumps(slim)) < 7000 and len(slim["description"]) <= 2000 and slim["inputSchema"].get("additionalProperties") is True and slim["inputSchema"].get("required") == ["op"]
      and "enum" not in slim["inputSchema"]["properties"]["op"] and "describe_tool name=intent op=" in slim["description"]
      and all(w in slim["description"] for w in ("hole, fillet, chamfer", "drop, place, gap", "subd_from_blocks", "levels, walls", "ONE undo step"))
      and all(k in slim["inputSchema"]["properties"] for k in ("op", "id", "ids", "on", "at", "say", "dry_run", "face", "edges", "feature", "radius",
                                                               "diameter", "depth", "through", "plane", "keep", "expected_revision")),
      "intent: listed slim (%d bytes), the ops by family, the commonest ops' arguments and where to read the rest" % len(json.dumps(slim)))
_ops = tools["intent"]["inputSchema"]["properties"]["op"]["enum"]
check(len(_ops) > 60 and all(re.search(r"\b%s\b" % o, slim["description"]) for o in _ops), "intent: the slim description names every op (%d)" % len(_ops))
_l = rpc({"jsonrpc": "2.0", "id": 9006, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "intent"}}})["result"]["content"][0]["text"]
check(len(_l) < 25000 and [m for m in re.findall(r"^- (\w+): ", _l, re.M)] == _ops and "describe_tool name=intent op=NAME" in _l and "full=true" in _l,
      "describe_tool intent: its ops one a line (%d characters; full=true gives everything)" % len(_l))
_o = rpc({"jsonrpc": "2.0", "id": 9004, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "intent", "op": "hole"}}})
_o = json.loads(_o["result"]["content"][0]["text"])
check("counterbore" in _o.get("arguments", []) and _o.get("example"), "describe_tool name=intent op=hole: its arguments (counterbore among them) and an example")
# An argument the slim tool does not list is still taken (checked against the full definition): this call gets as far as
# asking the window; one no op has is still refused by name.
_r = rpc({"jsonrpc": "2.0", "id": 9005, "method": "tools/call", "params": {"name": "intent", "arguments": {
    "op": "hole", "on": {"id": 1, "face": 0}, "diameter": 6, "depth": 4, "counterbore": {"diameter": 11, "depth": 2}}}})
_t = _r["result"]["content"][0]["text"]
check("counterbore" not in _t or "Unknown" not in _t, "intent: an argument the slim tool does not list (counterbore) is still taken")
_o = rpc({"jsonrpc": "2.0", "id": 9002, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "nodes", "op": "connect"}}})
_o = json.loads(_o["result"]["content"][0]["text"])
check(_o.get("op") == "connect" and [a["name"] for a in _o["arguments"]][:4] == ["from", "out", "to", "in"] and _o.get("example"),
      "describe_tool name=nodes op=connect: its arguments and an example (NODEAI)")
# Card 77F: every op's arguments and its example's are arguments the tool takes (loop_round's round was refused).
_bad = []
for _op in _props["op"].get("enum", []):
    _o = rpc({"jsonrpc": "2.0", "id": 9003, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "nodes", "op": _op}}})
    if _o["result"].get("isError"):
        continue
    _o = json.loads(_o["result"]["content"][0]["text"])
    _ex = _o.get("example") or {}
    _ex = json.loads(_ex) if isinstance(_ex, str) else _ex
    _bad += ["%s %s" % (_op, _k) for _k in list(_ex.get("arguments", _ex)) + [_a["name"] for _a in _o.get("arguments", [])]
             if _k not in _props and _k not in ("name", "arguments")]
check(not _bad and "round" in _props, "nodes: every op's arguments and example are taken by the tool: " + ", ".join(_bad))
# Card 38C (docs/commands/batch38_nodes_from_gh.md): save_as path=; nodes by name; a script node's ports.
check(tools["save_as"]["inputSchema"].get("required") == ["path"] and "Full" in tools["save_as"]["description"],
      "save_as takes path, Full permission (38C)")
np_ = tools["nodes"]["inputSchema"]["properties"]
check(all(k in np_ for k in ("inputs", "outputs")) and "name" in np_["id"]["description"] and "type" not in np_["id"],
      "nodes: script inputs / outputs, and id takes a name (38C)")
check("5 branches x 25 numbers -> 125 runs" in tools["nodes"]["description"] and "Flatten" in tools["nodes"]["description"],
      "nodes: a tree against a plain list multiplies the runs, and Flatten pairs them (30D)")
obj = tools["send_input"]["inputSchema"]["properties"].get("object", {})
check(obj.get("required") == ["id"] and obj["properties"]["end"]["enum"] == ["start", "end"], "send_input takes object={id, end} (28A)")
check("turns the view" in tools["send_input"]["description"], "send_input: a click the view does not show turns it (28A)")
go = tools["get_object"]["inputSchema"]
check("id" in go["properties"] and "ids" in go["properties"] and "required" not in go, "get_object takes id or ids (28A)")
check(all("ids" in tools[n]["inputSchema"]["properties"] for n in ("list_faces", "list_edges")), "list_faces / list_edges take ids of one (28A)")
# Batch 29C (docs/commands/mcp_ai_round3.md): a mesh's and a SubD's parts by index.
check(all(k in tools[n]["inputSchema"]["properties"] for n in ("list_faces", "list_edges", "list_vertices")
          for k in ("near", "count", "normal", "angle")), "list_faces / list_edges / list_vertices filter by near and normal (29C)")
check(tools["list_vertices"]["inputSchema"].get("required") == ["id"], "list_vertices needs an id (29C)")
check("vertices" in tools["select_parts"]["inputSchema"]["properties"] and "SubD" in tools["select_parts"]["description"],
      "select_parts takes a mesh's or SubD's vertices (29C)")
check("ExtractSrf take the picked faces" in tools["select_parts"]["description"],
      "select_parts says Delete and ExtractSrf take the picked faces (card N-D)")
check("those that write files" in tools["run_command"]["description"],
      "run_command says only file commands that write files need the user's yes (card N-D)")
check("vertex" in tools["send_input"]["inputSchema"]["properties"]["part"]["properties"] and "InsertEdge" in tools["send_input"]["description"],
      "send_input part= takes a vertex, and InsertEdge is named (29C)")
check("out=Cells" in tools["nodes"]["description"], "nodes: bake out= one output (28A)")
check("best first" in tools["find_commands"]["description"], "find_commands scores words (28A)")
# Batch 31B (docs/commands/ai_native_plan_check.md): check answers checks with pass / fail and numbers.
ck = tools["check"]["inputSchema"]["properties"]
check(all(k in ck for k in ("ids", "id", "checks", "against", "clearance", "min_wall", "expect", "symmetry", "tol"))
      and "required" not in tools["check"]["inputSchema"]
      and ck["checks"]["items"]["enum"] == ["valid", "closed", "volume", "area", "box", "clearance", "wall", "expect", "printable", "symmetry",
                                            "capacity",  # batch 33C
                                            "continuity", "curvature", "fairness", "reflection", "draft", "deviation",  # batch 34A
                                            "volume_diff",  # card SCULPT-AI (2026-12-25: this list had not been given it, and the check failed since)
                                            "building",  # card 35C
                                            "openings",  # card 39J2
                                            "tracery",  # card 47F
                                            "curved",  # card 59E-2
                                            "style_fit",  # card 61A
                                            # vehicle_package, vehicle_surface, vehicle_anatomy (cards 67A, 67B, 67F): paused (PAUSEAI)
                                            "mesh_health",  # card 54C
                                            "base_surface",  # card BASE-B
                                            "likeness",  # card LIKE
                                            "structure"]  # card 39L (appended last by extendStructureTools)
      and all(k in ck for k in ("level", "angle_tol", "curvature_tol", "direction", "min_radius", "max_inflections", "min_draft",
                                "max_deviation"))  # batch 34A
      and "building" in ck  # card 35C
      and "tracery" in ck  # card 47F
      and "base_surface" in ck  # card BASE-B
      and "likeness" in ck  # card LIKE
      and "style" in ck and "kind" in ck and ck["kind"]["enum"] == ["form", "arch"]  # card 61A: style_fit; PAUSEAI: no kind=vehicle
      and "Read Only" in tools["check"]["description"], "check: its arguments and the eighteen checks (31B, 33C: capacity, 34A: surface quality, 35C: building)")
# Card 51B (docs/commands/batch51_light_bim.md): schedule, the live area table with targets (read, set, export).
sch = tools["schedule"]["inputSchema"]["properties"]
check(sch["op"]["enum"] == ["read", "set", "export"] and all(k in sch for k in ("targets", "site", "path", "replace", "floors", "image"))
      and all(k in sch["targets"]["properties"] for k in ("far", "coverage", "gfa", "floor", "uses")), "schedule: ops, targets, site, export (51B)")
check("Area schedule (card 51B)" in r0["result"]["instructions"], "instructions: the area schedule (51B)")
# Card 52E (docs/commands/batch52_structure.md): structure, the structural-system assistant; check's own "structure"
# (card 39L, the part structure) stays an entry of check's list, apart from it.
stt = tools["structure"]["inputSchema"]["properties"]
check(stt["op"]["enum"] == ["suggest", "funicular", "layout", "compare", "diagram", "systems"]
      and stt["kind"]["enum"] == ["steps", "axon", "section", "plan", "views", "compare"]
      and all(k in stt for k in ("ids", "system", "systems", "supports", "ground", "draw", "image", "path", "material", "grid", "spacing"))
      and "structural engineer" in tools["structure"]["description"], "structure: ops, diagram kinds, arguments, concept only (52E)")
check("Structure (card 52E)" in r0["result"]["instructions"], "instructions: the structure tool (52E)")
# Card 51D: diagram op=view, saved live diagram views and sheets.
dg = tools["diagram"]["inputSchema"]["properties"]
check(dg["op"]["enum"][-1] == "view" and dg["action"]["enum"] == ["list", "create", "change", "delete", "draw", "export", "show"]
      and all(k in dg for k in ("view", "sheet", "name", "names", "path", "folder", "suffix", "format")),
      "diagram: op=view with its actions and arguments (51D)")
# Card 48D (docs/commands/proportions.md section 10): set_camera and screenshot frame an object on a root rectangle's eye.
check(all("compose" in tools[n]["inputSchema"]["properties"] for n in ("set_camera", "screenshot"))
      and all(k in tools["set_camera"]["inputSchema"]["properties"]["compose"]["properties"] for k in ("object", "ids", "point", "at", "root", "armature", "eye", "fill", "crop"))
      and "eye_UR" in tools["screenshot"]["description"], "set_camera / screenshot take compose={object, at, root, fill, crop} (48D)")
# Card 35C (docs/commands/arch_objects_semantics.md): read_building reads the building; check's building requirements.
rb = tools["read_building"]
check("Read Only" in rb["description"] and all(k in rb["inputSchema"]["properties"] for k in ("include", "walls", "rooms", "entrance", "sun"))
      and "climate" in rb["inputSchema"]["properties"]["include"]["items"]["enum"], "read_building: its sections and arguments (35C)")
check(all(k in ck["building"]["properties"] for k in ("reach", "exits", "door_width", "wwr", "cross_vent", "max_symmetry", "scale")),
      "check building={reach, exits, door_width, wwr, cross_vent, max_symmetry, scale ...} (35C)")
# Batch 30A: describe_tool answers without the window (like tools/list): every tool's arguments and an example call.
for i, n in enumerate(names):
    # (intent: full=true, its whole definition; without it describe_tool intent lists its ops one a line, 2026-12-23)
    r = rpc({"jsonrpc": "2.0", "id": 500 + i, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": n, "full": True} if n == "intent" else {"name": n}}})
    ok = r["result"].get("isError") is not True
    d = json.loads(r["result"]["content"][0]["text"]) if ok else {}
    args = {a["name"] for a in d.get("arguments", [])}
    ex = d.get("example", {})
    ok = ok and d.get("tool") == n and args == set(tools[n]["inputSchema"].get("properties", {}).keys()) \
        and isinstance(ex.get("arguments"), dict) and ex.get("what_it_does") and set(ex["arguments"]) <= args \
        and all(k in ex["arguments"] for k in tools[n]["inputSchema"].get("required", []))
    check(ok, "describe_tool %s: arguments and an example that gives what it needs (30A)" % n)
r = rpc({"jsonrpc": "2.0", "id": 600, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "push_face"}}})
d = json.loads(r["result"]["content"][0]["text"])
check(d["example"]["arguments"] == {"id": 3, "faces": [5], "distance": 10}
      and [a for a in d["arguments"] if a["name"] == "boolean"][0]["values"] == ["auto", "none"], "row 3: describe_tool push_face (30A)")
# Batch 33A: intent's schema and describe_tool intent (every op with its arguments and an example).
ia = tools["intent"]["inputSchema"]
check(ia.get("required") == ["op"] and ia["properties"]["op"]["enum"][:7] == ["hole", "fillet", "chamfer", "boss", "pocket", "shell", "cut_plane"]
      and all(k in ia["properties"] for k in ("dry_run", "on", "at", "offset", "diameter", "depth", "through", "counterbore", "countersink",
                                              "edges", "feature", "face", "radius", "distance", "shape", "size", "height", "open_faces",
                                              "thickness", "plane", "keep", "id")), "intent: op and every op's arguments (33A)")
r = rpc({"jsonrpc": "2.0", "id": 603, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "intent", "full": True}}})
d = json.loads(r["result"]["content"][0]["text"])
check([o["op"] for o in d.get("ops", [])] == ia["properties"]["op"]["enum"]
      and all(o["example"]["arguments"]["op"] == o["op"] and set(o["example"]["arguments"]) - {"op"} <= set(o["arguments"]) for o in d["ops"]),
      "describe_tool intent: each op with its arguments and an example (33A)")
r = rpc({"jsonrpc": "2.0", "id": 604, "method": "tools/call", "params": {"name": "intent", "arguments": {"op": "fillet", "id": 1, "radius": 2, "diameter": 3}}})
check(r["result"].get("isError") is True and "does not take diameter" in r["result"]["content"][0]["text"],
      "intent: an argument of another op is refused before asking the window (33A)")
r = rpc({"jsonrpc": "2.0", "id": 605, "method": "tools/call", "params": {"name": "intent", "arguments": {"op": "hole", "colour": 1}}})
check(r["result"].get("isError") is True and "colour" in r["result"]["content"][0]["text"], "intent: an unknown argument is refused (33A)")
r = rpc({"jsonrpc": "2.0", "id": 601, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {}}})
check(all(("- " + n + " ") in r["result"]["content"][0]["text"] for n in names), "describe_tool with no name lists every tool (30A)")
r = rpc({"jsonrpc": "2.0", "id": 602, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "no_such"}}})
check(r["result"].get("isError") is True and "No tool named" in r["result"]["content"][0]["text"], "describe_tool: no such tool (30A)")
r = rpc({"jsonrpc": "2.0", "id": 40, "method": "tools/call", "params": {"name": "get_object", "arguments": {}}})
check(r["result"].get("isError") is True and "Give id" in r["result"]["content"][0]["text"], "get_object with no id: says to give one (28A)")
r = rpc({"jsonrpc": "2.0", "id": 41, "method": "tools/call", "params": {"name": "list_faces", "arguments": {"ids": [1, 2]}}})
check(r["result"].get("isError") is True and "one object at a time" in r["result"]["content"][0]["text"], "list_faces with two ids: one at a time (28A)")
r = rpc({"jsonrpc": "2.0", "id": 43, "method": "tools/call", "params": {"name": "list_vertices", "arguments": {"id": 3, "normal": [0, 0, 1]}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "list_vertices asks the window (29C)")
r = rpc({"jsonrpc": "2.0", "id": 45, "method": "tools/call", "params": {"name": "check", "arguments": {"ids": [3], "against": [4], "clearance": 0.5}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "check asks the window (31B)")
r = rpc({"jsonrpc": "2.0", "id": 42, "method": "tools/call", "params": {"name": "get_object", "arguments": {"id": 3}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "get_object id=3 asks the window (28A)")
r = rpc({"jsonrpc": "2.0", "id": 3, "method": "tools/call", "params": {"name": "get_state", "arguments": {}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "no window: says to turn on AI control")
# Batch 30C (docs/commands/ai_native_schema.md): every refusal starts with "error:", as a failed command's answer does.
check(r["result"]["content"][0]["text"].startswith("error: "), "a refusal starts with 'error:' (30C)")
r = rpc({"jsonrpc": "2.0", "id": 44, "method": "tools/call", "params": {"name": "get_object", "arguments": {}}})
check(r["result"]["content"][0]["text"].startswith("error: Give id"), "a refusal made by the bridge starts with 'error:' too (30C)")
check("remove id (or ids" in tools["nodes"]["description"], "nodes: remove takes ids (30C)")
# Card N-A (docs/commands/node_editor_gh.md): limits, cancel and progress; an answer waits at most wait_s; connect takes mods.
nodes_props = tools["nodes"]["inputSchema"]["properties"]
check(all(o in nodes_props["op"]["enum"] for o in ("cancel", "limits", "progress")), "nodes: ops cancel, limits, progress (N-A)")
check(all(k in nodes_props for k in ("wait_s", "runs", "objects", "memory_mb", "seconds")), "nodes: wait_s and the limits' arguments (N-A)")
check(all(o in nodes_props["op"]["enum"] for o in ("find", "problems")) and "limit" in nodes_props and "find:" in nodes_props["query"]["description"]
      and "After changing the graph, look at problems first" in tools["nodes"]["description"],
      "nodes: ops find [query limit] and problems, and the description says to look at problems after a change (40J)")
check("pickpoints" in nodes_props["op"]["enum"] and all(k in nodes_props for k in ("indices", "near_points", "on_points", "region"))
      and "Points by Region BelowZ into Anchor" in tools["nodes"]["description"], "nodes: op pickpoints and its arguments (NPICK)")
check(all(o in nodes_props["op"]["enum"] for o in ("data", "watch")) and "count" in nodes_props and "data:" in nodes_props["offset"]["description"]
      and "watch" in nodes_props["port"]["description"] and "data id port" in tools["nodes"]["description"]
      and "type" not in nodes_props["offset"],
      "nodes: ops data [offset count side] and watch [on], the description says data reads a whole output (40K)")
check("freeze" in nodes_props["op"]["enum"] and "freeze" in nodes_props["on"]["description"] and "preview" in nodes_props["mode"]["description"]
      and "freeze ids on=" in tools["nodes"]["description"] and "preview mode=selected" in tools["nodes"]["description"],
      "nodes: op freeze [ids on], preview takes ids and mode=all|selected (40L)")
check("profile" in nodes_props["op"]["enum"] and "top" in nodes_props and "Slow? profile first" in tools["nodes"]["description"],
      "nodes: op profile [top], and the description says to profile first when slow (40I)")
# Card 40E: explain and annotate a graph, frames in build, the editor's own ops, examples, a script saved as a kind.
check(all(o in nodes_props["op"]["enum"] for o in ("explain", "comment", "tip", "bypass", "align", "duplicate", "copy", "paste",
                                                    "examples", "example", "savekind"))
      and all(k in nodes_props for k in ("frames", "title", "text", "colour", "group", "delete_frame", "subnet", "selected",
                                         "language", "description"))
      and "align:" in nodes_props["mode"]["description"] and "savekind" in nodes_props["name"]["description"]
      and "explain [ids=" in tools["nodes"]["description"] and "build frames=" in tools["nodes"]["description"]
      and "savekind name=" in tools["nodes"]["description"] and "never the system" in tools["nodes"]["description"],
      "nodes: ops explain, comment, tip, bypass, align, duplicate, copy, paste, examples, example, savekind and build frames (40E)")
# Card NODEIMG (docs/commands/node_image_export.md): a picture of the graph, its arguments and its op line.
check("image" in nodes_props["op"]["enum"] and all(k in nodes_props for k in ("path", "format", "scale", "width", "scope", "margin"))
      and "image:" in nodes_props["scope"]["description"] and "image [path]" in tools["nodes"]["description"],
      "nodes: op image [path format scale width scope] (NODEIMG)")
_i = rpc({"jsonrpc": "2.0", "id": 9003, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "nodes", "op": "image"}}})
_i = json.loads(_i["result"]["content"][0]["text"])
check(_i.get("op") == "image" and "scope" in [a["name"] for a in _i["arguments"]] and "full detail" in _i.get("what", ""),
      "describe_tool name=nodes op=image: its arguments and what it draws (NODEIMG)")
check("100,000 results" in tools["nodes"]["description"] and "mods=graft" in tools["nodes"]["description"],
      "nodes: the description gives the limits and connect's mods (N-A)")
# Card 34E (docs/commands/ai_freeform.md): a graph in one call, templates, parameters by name, subnets through MCP.
check(all(o in nodes_props["op"]["enum"] for o in ("build", "template", "templates", "params", "subnet", "explode", "enter", "exit")),
      "nodes: ops build, template, templates, params and the subnet ops (34E)")
check(all(k in nodes_props for k in ("nodes", "links", "disconnect", "clear", "params", "values", "bake", "replace", "prefix", "levels")),
      "nodes: the arguments of build, template, params and bake replace (34E)")
check("Parametric in one call" in tools["nodes"]["description"] and "attractor_facade" in tools["nodes"]["description"],
      "nodes: the description tells about build, templates and params (34E)")
# Card 37A (docs/commands/batch37_plan.md): model objects in one call; where a bake goes; the new template.
check("reference" in nodes_props["op"]["enum"] and all(k in nodes_props for k in ("object_ids", "object_name", "layer", "mode", "offset", "at")),
      "nodes: op reference and its arguments, bake offset / at (37A)")
check(nodes_props["objects"].get("type") == "integer" and nodes_props["object_ids"].get("type") == "array",
      "nodes: object_ids is a list; objects stays the limits' number (37A)")
check("reference object_ids=" in tools["nodes"]["description"] and "surface_components" in tools["nodes"]["description"],
      "nodes: the description tells about reference and surface_components (37A)")
# Batch 27C: the guide's topics as resources; listed without a window, read only through it (Allow AI Control).
r = rpc({"jsonrpc": "2.0", "id": 30, "method": "resources/list"})
uris = [x["uri"] for x in r["result"]["resources"]]
check(len(uris) >= 10 and "dnurbs://guide/solids" in uris and all(x["mimeType"] == "text/markdown" and x["description"] for x in r["result"]["resources"]),
      "resources/list: %d guide topics" % len(uris))
r = rpc({"jsonrpc": "2.0", "id": 31, "method": "resources/read", "params": {"uri": "dnurbs://guide/no_such"}})
check(r["error"]["code"] == -32002, "resources/read of an unknown topic: not found")
r = rpc({"jsonrpc": "2.0", "id": 32, "method": "resources/read", "params": {"uri": "dnurbs://guide/solids"}})
check("error" in r and "Allow AI Control" in r["error"]["message"], "resources/read with no window: says to turn on AI control")
r = rpc({"jsonrpc": "2.0", "id": 33, "method": "tools/call", "params": {"name": "get_guide", "arguments": {}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "get_guide with no window: says to turn on AI control")
# Batch 31A (docs/commands/ai_native_plan_check.md): plan. Its calls are read before anything runs: a tool it does not
# take, undo inside a plan, a bad mode or expect are refused without the window; well-formed calls need the window.
check("dry_run" in tools["plan"]["description"] and "ONE undo step" in tools["plan"]["description"]
      and tools["plan"]["inputSchema"]["properties"]["mode"]["enum"] == ["dry_run", "run"]
      and "expect" in tools["plan"]["inputSchema"]["properties"]["calls"]["items"]["properties"], "plan: dry_run, run as one undo step, expect (31A)")
r = rpc({"jsonrpc": "2.0", "id": 700, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "plan"}}})
d = json.loads(r["result"]["content"][0]["text"])
check(d["example"]["arguments"]["mode"] == "dry_run" and len(d["example"]["arguments"]["calls"]) >= 3, "describe_tool plan: an example plan (31A)")
for i, (args, says) in enumerate([({"calls": []}, "give calls"),
                                  ({"calls": [{"tool": "undo"}]}, "does not take"),
                                  ({"calls": [{"tool": "no_such"}]}, "not a tool a plan takes"),
                                  ({"calls": [{"tool": "run_command", "command": "Box", "expect": 3}]}, "expect is an object"),
                                  ({"mode": "maybe", "calls": [{"tool": "get_scene"}]}, "mode is dry_run")]):
    r = rpc({"jsonrpc": "2.0", "id": 701 + i, "method": "tools/call", "params": {"name": "plan", "arguments": args}})
    check(r["result"].get("isError") is True and says in r["result"]["content"][0]["text"], "plan refuses %s (31A)" % json.dumps(args))
# Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): plan's steps by level, refused without the window when unreadable.
pp = tools["plan"]["inputSchema"]["properties"]
check(all(k in pp for k in ("steps", "until_level", "from_level")) and pp["until_level"]["enum"] == ["relations", "masses", "details", "commands"]
      and all(k in pp["steps"]["items"]["properties"] for k in ("level", "name", "what", "inputs", "params", "why", "depends", "ratios", "unsure", "calls"))
      and all(k in pp["calls"]["items"]["properties"] for k in ("level", "product", "why", "params"))
      and "required" not in tools["plan"]["inputSchema"] and "until_level" in tools["plan"]["description"],
      "plan takes steps by level, until_level and from_level (35L)")
for i, (args, says) in enumerate([({"steps": [{"level": "walls"}]}, "none of relations, masses"),
                                  ({"steps": [{"level": "masses"}], "calls": [{"tool": "get_state"}]}, "not both"),
                                  ({"calls": [{"tool": "get_state"}], "until_level": "masses"}, "need steps")]):
    r = rpc({"jsonrpc": "2.0", "id": 730 + i, "method": "tools/call", "params": {"name": "plan", "arguments": args}})
    check(r["result"].get("isError") is True and says in r["result"]["content"][0]["text"], "plan refuses %s (35L)" % json.dumps(args))
r = rpc({"jsonrpc": "2.0", "id": 735, "method": "tools/call", "params": {"name": "plan", "arguments": {"steps": [
    {"level": "relations", "what": "a cup about as tall as wide", "ratios": {"whole.w/whole.h": 1.0}},
    {"level": "masses", "name": "cup body", "what": "revolve the profile", "params": {"★height": 90}}]}}})
t = r["result"]["content"][0]["text"]
check(r["result"].get("isError") is not True and "Layered plan: 2 steps (relations 1, masses 1)" in t and "★height=90" in t
      and "No step has calls" in t, "plan with steps and no calls: the layered table, without the window (35L)")
vp_ = tools["view_proportions"]["inputSchema"]["properties"]
check(all(k in vp_ for k in ("view", "ids", "names", "parts", "curves", "compare", "tol", "sections", "axis", "path", "depth", "outline")) and "Read Only" in tools["view_proportions"]["description"],
      "view_proportions: its arguments, read only (35L)")
check(vp_["image"]["type"] == ["object", "string"] and "path=" in vp_["image"]["description"] and "image=" in vp_["path"]["description"],
      "view_proportions: image= (the boxes) and path= (the file) told apart; a file in image= taken (39G1)")
ri = tools["reference_image"]["inputSchema"]
check(ri.get("required") == ["op"] and ri["properties"]["op"]["enum"] == ["place", "remove", "overlay", "camera", "measure", "guess", "ellipse", "widths", "style", "form_style"]  # 39B1: measure, guess; 39F: ellipse; 39H1: widths; 49F: style; 61D: form_style; 67E's vehicle paused (PAUSEAI)
      and all(k in ri["properties"] for k in ("path", "mode", "origin", "width", "opacity", "side", "vanishing", "image_size", "level", "target", "normal", "circle", "touches", "ellipses",
                                                    "along", "seams", "seam_colour", "centre_on", "positions", "fractions", "count", "units_per_px", "snap", "lines",
                                                    "camera", "score", "words", "storeys", "rects", "keep"))  # 39G2: along, seams; 39H1: the rest; 39J1: camera, score; 49F: op=style
      and all(k in pp for k in ("assumptions", "overlay", "dry_run")),  # 39J1: plan's assumptions, a preview against the image
      "reference_image: place, remove, overlay, camera (35L)")
r = rpc({"jsonrpc": "2.0", "id": 740, "method": "tools/call", "params": {"name": "view_proportions", "arguments": {"view": "Front"}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "view_proportions with no window: says to turn on AI control (35L)")
r = rpc({"jsonrpc": "2.0", "id": 710, "method": "tools/call",
         "params": {"name": "plan", "arguments": {"calls": [{"tool": "run_command", "command": "Box 0,0,0 10,10,0 5"}]}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "plan with no window: says to turn on AI control (31A)")
# Batch 32A (docs/commands/ai_native_features.md, decision 3): an argument a tool does not know is an error naming the
# tool's own arguments (it was ignored without a word), before the window is asked; in a plan's calls too.
r = rpc({"jsonrpc": "2.0", "id": 720, "method": "tools/call", "params": {"name": "select", "arguments": {"all": True}}})
t = r["result"]["content"][0]["text"]
check(r["result"].get("isError") is True and "does not know the argument all" in t and "ids" in t and "Allow AI Control" not in t,
      "select all=true: an unknown argument, its arguments listed (32A)")
r = rpc({"jsonrpc": "2.0", "id": 721, "method": "tools/call", "params": {"name": "nodes_kinds", "arguments": {"filter": "grid"}}})
t = r["result"]["content"][0]["text"]
# Batch 33C: filter is taken as query (nodes op=kinds calls it so): it goes on to the window, not refused.
check("does not know" not in t and "Allow AI Control" in t, "nodes_kinds filter=: taken as query (33C)")
check("query" in tools["nodes"]["inputSchema"]["properties"], "nodes op=kinds takes query= as well as filter= (33C)")
r = rpc({"jsonrpc": "2.0", "id": 722, "method": "tools/call",
         "params": {"name": "plan", "arguments": {"calls": [{"tool": "select", "all": True}]}}})
t = r["result"]["content"][0]["text"]
check(r["result"].get("isError") is True and "call 1" in t and "does not know the argument all" in t, "plan: a call's unknown argument refused (32A)")
r = rpc({"jsonrpc": "2.0", "id": 723, "method": "tools/call", "params": {"name": "get_state", "arguments": {}}})
check("does not know" not in r["result"]["content"][0]["text"], "known arguments (none) pass on to the window (32A)")
check("view" not in tools["get_camera"]["inputSchema"].get("required", []), "get_camera: view may be left out (the active one, 32A)")
# Card 60C (docs/commands/batch60_ai_reliability.md): batch (command lines all or nothing), expected_revision on the
# changing tools, and a wrong type refused before the window is asked.
bp = tools["batch"]["inputSchema"]
check(bp.get("required") == ["commands"] and bp["properties"]["commands"]["maxItems"] == 500 and "dry_run" in bp["properties"] and "stop_on_error" in bp["properties"]
      and "ONE undo step" in tools["batch"]["description"] and "inputs" in tools["batch"]["description"], "batch: commands (500 at most, CMDFIX2), dry_run, stop_on_error, one undo step (60C)")
check(all("expected_revision" in tools[n]["inputSchema"]["properties"] for n in ("run_command", "send_input", "batch", "plan", "undo", "intent", "push_face"))
      and "expected_revision" not in tools["get_scene"]["inputSchema"]["properties"], "changing tools take expected_revision, reading ones do not (60C)")
r = rpc({"jsonrpc": "2.0", "id": 6000, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "batch"}}})
d = json.loads(r["result"]["content"][0]["text"])
check(len(d["example"]["arguments"]["commands"]) == 3 and d["example"]["arguments"]["commands"][2]["inputs"][-1] == "Enter", "describe_tool batch: an example with inline inputs (60C)")
for i, (args, says) in enumerate([({"commands": []}, "give commands"),
                                  ({"commands": ["Box 0,0,0 1,1,0 1", "Undo"]}, "does not take"),
                                  ({"commands": [{"command": "Polyline", "input": ["0,0,0"]}]}, "does not know input"),
                                  ({"commands": [5]}, "a command line"),
                                  ({"commands": "Box 0,0,0 1,1,0 1"}, "commands is array (given a string)")]):
    r = rpc({"jsonrpc": "2.0", "id": 6001 + i, "method": "tools/call", "params": {"name": "batch", "arguments": args}})
    t = r["result"]["content"][0]["text"]
    check(r["result"].get("isError") is True and says in t and "Allow AI Control" not in t, "batch refuses %s without the window (60C): %s" % (json.dumps(args), t[:200]))
for i, (tool, args, says) in enumerate([("list_faces", {"id": "3"}, "id is integer (given a string)"),
                                        ("get_history", {"lines": True}, "lines is integer (given true/false)"),
                                        ("run_command", {"command": "Box", "expected_revision": 2.5}, "expected_revision is integer (given a number)"),
                                        ("select", {"ids": ["3"]}, "a list of integer (one item is a string)")]):
    r = rpc({"jsonrpc": "2.0", "id": 6010 + i, "method": "tools/call", "params": {"name": tool, "arguments": args}})
    t = r["result"]["content"][0]["text"]
    check(r["result"].get("isError") is True and says in t and "Its arguments:" in t and "Allow AI Control" not in t, "%s %s: a wrong type refused, arguments listed (60C): %s" % (tool, json.dumps(args), t[:200]))
r = rpc({"jsonrpc": "2.0", "id": 6020, "method": "tools/call", "params": {"name": "get_object", "arguments": {"ids": 3}}})
check("Allow AI Control" in r["result"]["content"][0]["text"], "get_object ids=3: a single id for the list still passes on (28A, 60C)")
r = rpc({"jsonrpc": "2.0", "id": 6021, "method": "tools/call", "params": {"name": "screenshot", "arguments": {"zoom": True}}})
check("Allow AI Control" in r["result"]["content"][-1]["text"], "screenshot zoom=true: 59G's guess passes the strict check (60C)")

# Card 60A (docs/commands/batch60_ai_reliability.md): faces and edges by name as well as index; names survive edits.
check("Names survive edits; indices don't" in r0["result"]["instructions"], "instructions: names survive edits, indices don't (60A)")
check(all("names" in tools[n]["inputSchema"]["properties"] for n in ("list_faces", "list_edges", "list_vertices")), "list_faces / list_edges / list_vertices take names= (60A)")
check(tools["select_parts"]["inputSchema"]["properties"]["faces"]["items"]["type"] == ["integer", "string"]
      and tools["push_face"]["inputSchema"]["properties"]["faces"]["items"]["type"] == ["integer", "string"]
      and tools["send_input"]["inputSchema"]["properties"]["part"]["properties"]["edge"]["type"] == ["integer", "string"],
      "select_parts / push_face / send_input part= take names (60A)")
for i, (tool, args) in enumerate([("select_parts", {"id": 1, "faces": ["top", 3]}), ("push_face", {"id": 1, "faces": ["top"], "distance": 2}),
                                  ("list_faces", {"id": 1, "names": ["top", "hole1.wall"]})]):
    r = rpc({"jsonrpc": "2.0", "id": 6030 + i, "method": "tools/call", "params": {"name": tool, "arguments": args}})
    t = json.dumps(r["result"])
    check("Its arguments:" not in t and "does not know" not in t, "%s with names passes the strict check (60A): %s" % (tool, t[:200]))
r = rpc({"jsonrpc": "2.0", "id": 6033, "method": "tools/call", "params": {"name": "list_faces", "arguments": {"id": 1, "names": "top"}}})
check(r["result"].get("isError") is True and "names is array" in r["result"]["content"][0]["text"], "list_faces names= one string: wrong type (60A)")

# Batch 32B: list_features needs the solid's id and asks the window; send_input takes feature={id, feature}.
check(tools["list_features"]["inputSchema"].get("required") == ["id"] and "Read Only" in tools["list_features"]["description"]
      and "counterbore" in tools["list_features"]["description"], "list_features: needs an id, read only, says what it lists (32B)")
fe = tools["send_input"]["inputSchema"]["properties"]["feature"]
check(fe.get("required") == ["id", "feature"] and "MoveHole" in tools["send_input"]["description"], "send_input takes feature={id, feature} (32B)")
r = rpc({"jsonrpc": "2.0", "id": 60, "method": "tools/call", "params": {"name": "list_features", "arguments": {}}})
check(r["result"].get("isError") is True and "Give the solid's id" in r["result"]["content"][0]["text"], "list_features with no id: says to give one (32B)")
r = rpc({"jsonrpc": "2.0", "id": 61, "method": "tools/call", "params": {"name": "list_features", "arguments": {"id": 3}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "list_features asks the window (32B)")
r = rpc({"jsonrpc": "2.0", "id": 4, "method": "ping"})
check(r["result"] == {}, "ping")
r = rpc({"jsonrpc": "2.0", "id": 5, "method": "no/such"})
check(r["error"]["code"] == -32601, "unknown method")
r = rpc({"jsonrpc": "2.0", "id": 6, "method": "initialize",
         "params": {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "old", "version": "1"}}})
check(r["result"]["protocolVersion"] == "2024-11-05", "an older protocol version answered in kind")
# Batch 32C (docs/commands/ai_native_features.md): names, tags, where objects came from, relations.
ins = r0["result"]["instructions"]
check("name_object" in ins and "relations ids=[3, 4]" in ins and "made_by" in ins and "set_history_value" in ins,
      "instructions: name the parts, read relations before changing one, made_by (32C)")
check(all(k in tools["select"]["inputSchema"]["properties"] for k in ("name", "tag")), "select takes name= and tag= (32C)")
check(all(k in tools["find_objects"]["inputSchema"]["properties"] for k in ("name", "tag", "kind", "min_size", "max_size", "face_name")),
      "find_objects: by name, tag, kind, size, face name (32C)")
check(all(k in tools["name_object"]["inputSchema"]["properties"] for k in ("id", "name", "tags", "add_tags", "remove_tags", "face", "faces")),
      "name_object: names and tags objects and faces (32C)")
check(tools["set_history_value"]["inputSchema"].get("required") == ["id", "key", "value"], "set_history_value needs id, key, value (32C)")
check("made_by" in tools["get_object"]["description"], "get_object tells about made_by (32C)")
for n in ("find_objects", "name_object", "relations", "set_history_value"):
    r = rpc({"jsonrpc": "2.0", "id": 900, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": n}}})
    d = json.loads(r["result"]["content"][0]["text"])
    check(d.get("example") and d["example"].get("arguments"), "describe_tool %s: an example (32C)" % n)
r = rpc({"jsonrpc": "2.0", "id": 901, "method": "tools/call", "params": {"name": "relations", "arguments": {}}})
check(r["result"].get("isError") is True and "give ids" in r["result"]["content"][0]["text"], "relations with no ids: says to give them (32C)")
r = rpc({"jsonrpc": "2.0", "id": 902, "method": "tools/call", "params": {"name": "relations", "arguments": {"ids": [3, 4]}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "relations asks the window (32C)")
check("declared" in tools["relations"]["inputSchema"]["properties"] and all(k in pp for k in ("ask", "structure"))  # card 39L
      and "structure" in tools["check"]["inputSchema"]["properties"]["checks"]["items"]["enum"], "relations declared, plan ask / structure, check structure (39L)")
# Batch 33C (docs/commands/ai_native_intents.md, card 33C): select ids="all"; check capacity.
ids = tools["select"]["inputSchema"]["properties"]["ids"]
check("string" in ids.get("type", []) and "all" in ids.get("description", "") and "all" in tools["select"]["description"],
      "select takes ids=\"all\" (33C)")
r = rpc({"jsonrpc": "2.0", "id": 940, "method": "tools/call", "params": {"name": "select", "arguments": {"ids": "all"}}})
t = r["result"]["content"][0]["text"]
check("does not know" not in t and "Allow AI Control" in t, "select ids=\"all\" goes on to the window (33C)")
chk = tools["check"]["inputSchema"]["properties"]["checks"]["items"]["enum"]
check("capacity" in chk and "capacity" in tools["check"]["description"], "check knows capacity (33C)")

# Batch 33B (docs/commands/ai_native_intents.md): intent, the placement ops. Its op and arguments are checked before the
# window is asked; describe_tool intent lists every op with an example (run by tests/mcp/test_intent_place.py).
it = tools["intent"]
check(it["inputSchema"].get("required") == ["op"] and set(it["inputSchema"]["properties"]["op"]["enum"]) >= {
    "place", "drop", "gap", "align", "distribute", "pattern", "respace", "mirror"} and "ONE undo step" in it["description"]
      and "dry_run" in it["inputSchema"]["properties"], "intent: op= the placement ops, one undo step, dry_run (33B)")
check("intent op=drop" in ins and "describe_tool intent" in ins, "instructions: intents (33B)")
r = rpc({"jsonrpc": "2.0", "id": 950, "method": "tools/call", "params": {"name": "describe_tool", "arguments": {"name": "intent", "full": True}}})
d = json.loads(r["result"]["content"][0]["text"])
ops = {o["op"]: o for o in d.get("ops", [])}
check(set(ops) >= {"place", "drop", "gap", "align", "distribute", "pattern", "respace", "mirror"}
      and all(o["example"]["arguments"]["op"] == n and set(o["example"]["arguments"]) - {"op"} <= set(o["arguments"]) for n, o in ops.items()),
      "describe_tool intent: every op with its arguments and an example that uses only them (33B)")
for i, (args, says) in enumerate([({}, "needs op="),
                                  ({"op": "fly"}, "no op 'fly'"),
                                  ({"op": "drop", "ids": [2], "spacing": 3}, "does not know the argument spacing"),
                                  ({"op": "gap", "id": 2, "to": 3, "distance": 1, "plane": "x"}, "does not know the argument plane")]):
    r = rpc({"jsonrpc": "2.0", "id": 951 + i, "method": "tools/call", "params": {"name": "intent", "arguments": args}})
    t = r["result"]["content"][0]["text"]
    check(r["result"].get("isError") is True and says in t and "Allow AI Control" not in t, "intent refuses %s without the window (33B)" % json.dumps(args))
r = rpc({"jsonrpc": "2.0", "id": 960, "method": "tools/call", "params": {"name": "intent", "arguments": {"op": "drop", "ids": [2, 3]}}})
check(r["result"].get("isError") is True and "Allow AI Control" in r["result"]["content"][0]["text"], "intent asks the window (33B)")
# Card 34C (docs/commands/ai_freeform.md): SubD parts by a condition, face groups, mirrored picks, the SubD intents.
sp = tools["select_parts"]["inputSchema"]["properties"]
check(all(k in sp for k in ("where", "kind", "group", "mirror")) and all("where" in tools[n]["inputSchema"]["properties"] for n in ("list_faces", "list_edges", "list_vertices")),
      "select_parts and list_* take where=, select_parts group= and mirror= (34C)")
check(set(it["inputSchema"]["properties"]["op"]["enum"]) >= {"subd_from_blocks", "thicken", "smooth", "crease", "grow", "bridge"}
      and "subd_from_blocks" in ins and "where=" in ins and set(ops) >= {"subd_from_blocks", "grow", "bridge"}, "intent: the SubD ops, instructions (34C)")
r = rpc({"jsonrpc": "2.0", "id": 970, "method": "tools/call", "params": {"name": "intent", "arguments": {"op": "grow", "id": 1, "spacing": 3}}})
check(r["result"].get("isError") is True and "does not know spacing" in r["result"]["content"][0]["text"], "intent op=grow refuses an argument it does not take (34C)")
# Card 34D (docs/commands/ai_freeform.md): the hard-surface intents.
hard = {"groove", "recess", "boolean", "fillet_chain", "mirror_feature", "round_corners"}
props = it["inputSchema"]["properties"]
check(set(props["op"]["enum"]) >= hard and set(ops) >= hard and "op=groove" in ins and all(k in props for k in ("finish", "finish_size", "floor_radius", "cutters", "end_radius")),
      "intent: the hard-surface ops, their arguments and instructions (34D)")
r = rpc({"jsonrpc": "2.0", "id": 980, "method": "tools/call", "params": {"name": "intent", "arguments": {"op": "groove", "id": 1, "spacing": 3}}})
check(r["result"].get("isError") is True and "does not know the argument spacing" in r["result"]["content"][0]["text"], "intent op=groove refuses an argument it does not take (34D)")
# Card 35B (docs/commands/arch_objects_semantics.md): the architecture intents.
archops = {"levels", "walls", "room", "door", "window", "windows", "slab", "stair", "roof", "set", "name_many", "layout"}
check(set(props["op"]["enum"]) >= archops and set(ops) >= archops and "op=layout" in ins and all(k in props for k in ("between", "wwr", "params", "rule", "rooms", "volumes")),
      "intent: the architecture ops, their arguments and instructions (35B)")
r = rpc({"jsonrpc": "2.0", "id": 990, "method": "tools/call", "params": {"name": "intent", "arguments": {"op": "door", "between": ["A", "B"], "spacing": 3}}})
check(r["result"].get("isError") is True and "does not know the argument spacing" in r["result"]["content"][0]["text"], "intent op=door refuses an argument it does not take (35B)")
# Card 59B (docs/commands/batch59_curved_architecture.md): the flowing form ops, their arguments and instructions.
flowops = {"flow_loft", "flow_blob", "ribbon", "shell_roof", "ruled", "crumple", "planarize", "flow_check"}
check(set(props["op"]["enum"]) >= flowops and set(ops) >= flowops and "op=flow_loft" in ins and "op=shell_roof" in ins
      and all(k in props for k in ("min_radius", "fit_size", "width", "end_width", "twist", "supports", "edge_rise", "nudge", "density", "amount", "bend_limit", "seed")),
      "intent: the flowing form ops, their arguments and instructions (59B)")
r = rpc({"jsonrpc": "2.0", "id": 995, "method": "tools/call", "params": {"name": "intent", "arguments": {"op": "ribbon", "id": 1, "width": 3, "spacing": 3}}})
check(r["result"].get("isError") is True and "does not know the argument spacing" in r["result"]["content"][0]["text"], "intent op=ribbon refuses an argument it does not take (59B)")
# Card 59E-2: intent op=mass (curved masses as said) and check curved's limits.
check("mass" in props["op"]["enum"] and "mass" in ops and "op=mass" in ins and all(k in props for k in ("say", "ops", "form", "building", "function", "structure", "floors"))
      and "curved" in tools["check"]["inputSchema"]["properties"]
      and all(k in tools["check"]["inputSchema"]["properties"]["curved"]["properties"] for k in ("max_slope", "min_headroom", "panel", "bend_limit", "walkable")),
      "intent op=mass, its arguments and instructions; check curved's limits (59E-2)")
r = rpc({"jsonrpc": "2.0", "id": 996, "method": "tools/call", "params": {"name": "intent", "arguments": {"op": "mass", "say": "a tower twisted 30 degrees", "spacing": 3}}})
check(r["result"].get("isError") is True and "does not know the argument spacing" in r["result"]["content"][0]["text"], "intent op=mass refuses an argument it does not take (59E-2)")
# Card 59G: the arguments scoring 59E-2's clients guessed are read as what they meant (said in the answer); from= looks
# from a side, framed; intent's function takes 59F's public.
check(all("from" in tools[n]["inputSchema"]["properties"] for n in ("set_camera", "screenshot")) and "public" in props["function"]["enum"] and "windows" in props["facade"]["enum"],
      "set_camera / screenshot take from=; intent function= public (59G)")
r = rpc({"jsonrpc": "2.0", "id": 997, "method": "tools/call", "params": {"name": "screenshot", "arguments": {"view": "Perspective", "zoom": "extents", "camera": "SW"}}})
check("does not know" not in json.dumps(r["result"]) and "read as fit=true" in json.dumps(r["result"]), "screenshot zoom= / camera= read as fit= / from= (59G)")
r = rpc({"jsonrpc": "2.0", "id": 998, "method": "tools/call", "params": {"name": "set_camera", "arguments": {"view": "Perspective", "direction": [1, 1, -0.7]}}})
check("does not know" not in json.dumps(r["result"]), "set_camera direction= read as eye and target (59G)")
r = rpc({"jsonrpc": "2.0", "id": 999, "method": "tools/call", "params": {"name": "intent", "arguments": {"text": "像素堆叠的住宅", "dry_run": True}}})
check("does not know" not in json.dumps(r["result"]) and "needs op=" not in json.dumps(r["result"], ensure_ascii=False) and "op=mass" in json.dumps(r["result"]),
      "intent text= with no op= read as say= and op=mass (59G)")
p.stdin.close()
p.wait(10)
sys.exit(1 if failed else 0)
