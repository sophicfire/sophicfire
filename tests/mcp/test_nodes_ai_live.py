# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card NODEAI (docs/commands/nodes_for_ai.md): the `nodes` tool as an AI client uses it, live in a test instance of its
own (socket /tmp/fnodeai.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched).
A watchdog stops it above 1.5 GB or when one call takes more than 90 s.

Part 1 (measure; runs on any build, so the numbers before and after the card come from the same script): tools/list's
size and the nodes tool's, then a small graph built the way an AI builds one, call by call (add, set, connect; a port
typed in lower case, a connect without out, then a few values changed), each call's answer size in bytes. A call the
build refuses is followed by the corrected call (as a client does after reading the error), so the call count says what
the mistakes cost.
Part 2 (checks; this card's build): an edit answers only the nodes it touched and full=true all; warnings for a set on a
linked input, a link between types that do not convert, the link a connect replaced; names (add name=, a kind's name),
ports in any case, did-you-mean for nodes, ports and ops; the slim tools/list entry, describe_tool name=nodes op=NAME,
and old calls (an argument only the full schema has) still taken.
    python3 tests/mcp/test_nodes_ai_live.py [app] [scratch folder] [--measure-only] [--json FILE]
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
measure_only = "--measure-only" in argv
if measure_only:
    argv.remove("--measure-only")
json_out = None
if "--json" in argv:
    i = argv.index("--json")
    json_out = argv[i + 1]
    del argv[i:i + 2]
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnnodeai-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fnodeai.sock"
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


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)
log = []  # every nodes call of part 1: (arguments, bytes, error)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]
    return text, bool(res.get("isError"))


def nodes(**args):
    return call("nodes", **args)


def measured(args, fallback=None):
    """A part-1 call; when refused and a fallback is given, the corrected call follows (counted too)."""
    t, e = nodes(**args)
    log.append({"args": args, "bytes": len(t.encode("utf-8")), "error": e})
    if e and fallback is not None:
        t, e = nodes(**fallback)
        log.append({"args": fallback, "bytes": len(t.encode("utf-8")), "error": e, "retry": True})
    return t, e


def added_id(text):
    m_ = re.search(r"added node (\d+)", text)
    return int(m_.group(1)) if m_ else None


def node_lines(text):
    return [l for l in text.splitlines() if l.startswith('{"id":')]


numbers = {}
try:
    # ---- part 1: measure ------------------------------------------------------------------------------------------
    listed = m.rpc("tools/list", {}).get("result", {}).get("tools", [])
    numbers["tools_list_bytes"] = len(json.dumps(listed, ensure_ascii=False).encode("utf-8"))
    nodes_tool = [t for t in listed if t["name"] == "nodes"][0]
    numbers["nodes_tool_bytes"] = len(json.dumps(nodes_tool, ensure_ascii=False).encode("utf-8"))
    numbers["nodes_tool_description_bytes"] = len(nodes_tool["description"].encode("utf-8"))
    numbers["nodes_tool_arguments"] = len(nodes_tool["inputSchema"]["properties"])
    print("tools/list %d bytes; nodes tool %d bytes (description %d, %d arguments)" % (
        numbers["tools_list_bytes"], numbers["nodes_tool_bytes"], numbers["nodes_tool_description_bytes"], numbers["nodes_tool_arguments"]), flush=True)

    nodes(op="open", show=False)
    t, _ = measured({"op": "add", "kind": "crv.circle"})
    ring = added_id(t)
    measured({"op": "set", "id": ring, "port": "radius", "value": 20}, {"op": "set", "id": ring, "port": "Radius", "value": 20})
    t, _ = measured({"op": "add", "kind": "crv.divide"})
    div = added_id(t)
    measured({"op": "connect", "from": ring, "to": div, "in": "Curve"}, {"op": "connect", "from": ring, "out": "Circle", "to": div, "in": "Curve"})
    measured({"op": "set", "id": div, "port": "Count", "value": 12})
    t, _ = measured({"op": "add", "kind": "crv.circle"})
    dots = added_id(t)
    measured({"op": "connect", "from": div, "out": "Points", "to": dots, "in": "Plane"})
    measured({"op": "set", "id": dots, "port": "Radius", "value": 2})
    t, _ = measured({"op": "add", "kind": "crv.polyline"})
    poly = added_id(t)
    measured({"op": "connect", "from": div, "out": "Points", "to": poly, "in": "Points"})
    measured({"op": "set", "id": poly, "port": "Closed", "value": "Yes"})
    # A second, separate chain (a line and its points): what an answer listing every node carries along.
    t, _ = measured({"op": "add", "kind": "crv.line"})
    line = added_id(t)
    t, _ = measured({"op": "add", "kind": "crv.divide.length"})
    div2 = added_id(t)
    measured({"op": "connect", "from": line, "out": "Line", "to": div2, "in": "Curve"})
    # Changing values, as an AI tries variants.
    t, _ = measured({"op": "set", "id": ring, "port": "Radius", "value": 30})
    print("   the answer to set Radius=30 on the first circle:\n     " + t.replace("\n", "\n     "), flush=True)
    measured({"op": "set", "id": div, "port": "Count", "value": 24})
    measured({"op": "set", "id": dots, "port": "Radius", "value": 3})
    # The same small change in a bigger graph: 20 more nodes (ten lines, each divided) made in one build call.
    more = []
    links = []
    for i in range(10):
        more += [{"name": "l%d" % i, "kind": "crv.line", "set": {"End": "%d,10,0" % (i + 1)}}, {"name": "d%d" % i, "kind": "crv.divide"}]
        links.append("l%d.Line -> d%d.Curve" % (i, i))
    nodes(op="build", nodes=more, links=links)
    t, _ = nodes(op="set", id=dots, port="Radius", value=2.5)
    numbers["set_in_26_node_graph_bytes"] = len(t.encode("utf-8"))
    print("in a graph of 26 nodes, a set on a node nothing follows answers %d bytes" % numbers["set_in_26_node_graph_bytes"], flush=True)
    nodes(op="remove", ids=[x["name"] for x in more])
    edits = [x for x in log if x["args"]["op"] != "add"]
    numbers["calls"] = len(log)
    numbers["refused"] = sum(1 for x in log if x["error"])
    numbers["answer_bytes_total"] = sum(x["bytes"] for x in log)
    numbers["edit_answer_bytes_total"] = sum(x["bytes"] for x in edits)
    numbers["last_set_bytes"] = log[-1]["bytes"]
    print("graph built in %d calls (%d refused), answers %d bytes in all; edits %d bytes; the last set %d bytes" % (
        numbers["calls"], numbers["refused"], numbers["answer_bytes_total"], numbers["edit_answer_bytes_total"], numbers["last_set_bytes"]), flush=True)
    for x in log:
        print("   %5d B %s%s %s" % (x["bytes"], "ERR " if x["error"] else "", "(retry)" if x.get("retry") else "", json.dumps(x["args"])), flush=True)
    check(numbers["calls"] >= 17, "part 1 ran (%d calls)" % numbers["calls"])
    if json_out:
        with open(json_out, "w") as f:
            json.dump({"numbers": numbers, "calls": log}, f, indent=1)

    if not measure_only:
        # ---- part 2: checks ---------------------------------------------------------------------------------------
        # A: only the touched nodes; full=true every node.
        t, e = nodes(op="set", id=dots, port="Radius", value=4)
        ids = [json.loads(l)["id"] for l in node_lines(t)]
        check(not e and ids == [dots], "set answers only the node it changed (nothing feeds from it)", t)
        check("unchanged:" in t and "nodes_in_graph" in t, "the answer says how many did not change", t)
        t, e = nodes(op="set", id=ring, port="Radius", value=25)
        ids = sorted(json.loads(l)["id"] for l in node_lines(t))
        check(not e and ids == sorted([ring, div, dots, poly]), "set on the first circle lists it and the nodes after it, not the line chain", (ids, t))
        t, e = nodes(op="set", id=ring, port="Radius", value=25, full=True)
        check(not e and len(node_lines(t)) == 6, "full=true lists every node", t)
        t, e = nodes(op="state")
        check(not e and len(node_lines(t)) == 6, "state lists every node", t)

        # B: warnings.
        t, e = nodes(op="set", id=div, port="Curve", value="0,0,0")
        check("the link wins" in t and ("%d.Circle" % ring) in t, "set on a linked input warns that the link wins", t)
        t, e = nodes(op="connect", **{"from": ring, "out": "Circle", "to": dots, "in": "Radius"})
        check(not e and "do not convert" in t, "a link from a curve into a Number warns that the types do not convert", t)
        check("value_unused" in t, "and that the input's own value is no longer used", t)
        t, e = nodes(op="connect", **{"from": line, "out": "Line", "to": div, "in": "Curve"})
        check(not e and "replaced" in t and ("%d.Circle -> %d.Curve" % (ring, div)) in t, "a connect says which link it replaced", t)
        nodes(op="connect", **{"from": ring, "out": "Circle", "to": div, "in": "Curve"})
        nodes(op="disconnect", to=dots, **{"in": "Radius"})
        t, e = nodes(op="connect", **{"from": div, "out": "Points", "to": dots, "in": "Plane"})
        check(not e and "warnings" not in t.split("nodes (one a line)")[0], "a point into a Plane input gives no warning", t)
        t, e = nodes(op="connect", **{"from": ring, "out": "Circle", "to": dots, "in": "Plane", "add": True})
        check(not e and "only point objects convert" in t, "a curve into a Plane input warns that only point objects convert", t)
        nodes(op="undo")

        # C: names.
        t, e = nodes(op="add", kind="number", name="rad")
        rad = added_id(t)
        check(not e and rad, "add name= gives the node a name", t)
        t, e = nodes(op="add", kind="number", name="RAD")
        check(e and "already" in t, "a name another node has is refused", t)
        t, e = nodes(op="set", id="rad", value=7)
        check(not e and "7" in t, "set by name, port left out on a node with one input", t)
        t, e = nodes(op="connect", **{"from": "rad", "to": dots, "in": "radius"})
        check(not e, "connect by name with out left out and the input in lower case", t)
        t, e = nodes(op="set", id="Polyline", port="closed", value="No")
        check(not e, "a node taken by its kind's name (one Polyline in the graph)", t)
        t, e = nodes(op="set", id="Circle on Plane", port="Radius", value=5)
        check(e and "is the kind of 2 nodes" in t, "a kind's name that two nodes have is refused with their ids", t)
        t, e = nodes(op="set", id="rda", value=3)
        check(e and "did you mean rad" in t, "an unknown name suggests the nearest", t)
        t, e = nodes(op="set", id=dots, port="Raduis", value=3)
        check(e and "did you mean Radius" in t and "Plane" in t, "an unknown port suggests the nearest and lists the ports", t)
        t, e = nodes(op="connect", **{"from": div, "out": "Point", "to": poly, "in": "Points"})
        check(e and "did you mean Points" in t, "an output nearly named suggests it", t)
        t, e = nodes(op="conect")
        check(e and "did you mean connect" in t, "an unknown op suggests the nearest", t)
        t, e = nodes(op="add", kind="crv.cirle")
        check(e and "crv.circle" in t, "an unknown kind suggests the nearest", t)

        # D: the slim tool, one op described, old calls still taken.
        check(nodes_tool["inputSchema"].get("additionalProperties") is True and "enum" not in nodes_tool["inputSchema"]["properties"]["op"],
              "the listed nodes tool takes other arguments and has no op enum")
        check("describe_tool name=nodes op=" in nodes_tool["description"], "its description says where the other ops are")
        t, e = call("describe_tool", name="nodes", op="wedge")
        d = json.loads(t) if not e else {}
        check(not e and d.get("op") == "wedge" and any(a["name"] == "metrics" and a.get("description") for a in d.get("arguments", [])),
              "describe_tool nodes op=wedge gives its arguments with descriptions", t[:600])
        t, e = call("describe_tool", name="nodes", op="wedgie")
        check(e and "did you mean wedge" in t, "describe_tool nodes op= with a wrong op suggests the nearest", t)
        t, e = call("describe_tool", name="nodes")
        check(not e and "loop_storyboard" in t and "metrics" in t, "describe_tool nodes still gives the whole tool", t[:300])
        t, e = nodes(op="limits", runs=150000)
        check(not e, "an argument only the full schema has (limits runs=) is still taken", t)
        t, e = nodes(op="preview", ids=[line], on=False)
        check(not e, "preview ids on (old call) still works", t)
        t, e = nodes(op="build", nodes=[{"name": "cnt", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 8}}],
                     links=["cnt.Value -> %d.Count" % div])
        check(not e and "cnt" in t, "build with names still works", t)

        # 2026-12-25 (roadmap 16, item 5): op=state of a large graph is its troubled nodes, its starts and its ends, the
        # others counted by kind with their ids; ids=[...] the nodes named; full=true every node.
        chain = [{"name": "s", "kind": "slider", "set": {"Value": 2}}] + [
            {"name": "e%d" % i, "kind": "expression", "set": {"Expression": "x+1"}} for i in range(199)]
        t, e = nodes(op="build", clear=True, nodes=chain, links=["s.Value -> e0.x"] + ["e%d.Result -> e%d.x" % (i, i + 1) for i in range(198)])
        check(not e, "a chain of 200 nodes built", t[:400])
        t, e = nodes(op="state")
        rows = node_lines(t)
        numbers["state_200_bytes"] = len(t)
        check(not e and len(rows) == 2 and len(t) < 2000, "op=state of 200 nodes lists the start and the end (%d rows, %d bytes)" % (len(rows), len(t)), t[:900])
        check("nodes_in_graph: 200" in t and "198 other nodes" in t and "198 x expression" in t and "ids=[...]" in t and "full=true" in t,
              "... and says how many there are, the others' kinds and ids, and how to see them", t[:900])
        full, e = nodes(op="state", full=True)
        numbers["state_200_full_bytes"] = len(full)
        check(not e and len(node_lines(full)) == 200 and len(full) > 20 * len(t), "op=state full=true lists all 200 (%d bytes)" % len(full), full[:300])
        t, e = nodes(op="state", ids=["e50", "e51", "s"])
        rows = node_lines(t)
        check(not e and len(rows) == 3 and '"e50"' in t and '"e51"' in t and '"s"' in t and "nodes_in_graph: 200" in t,
              "op=state ids=[...] lists the nodes named, by name or id", t[:900])
        t, e = nodes(op="state", ids=["nope"])
        check(e and "nope" in t, "op=state ids= with a name no node has is refused, naming it", t[:300])
        t, e = nodes(op="set", id="e100", port="Expression", value="x/0")
        t, e = nodes(op="state")
        rows = node_lines(t)
        check(not e and 20 <= len(rows) <= 24 and "division by zero" in t and "op=problems" in t and len(t) < 12000,
              "with a node failing, op=state lists the first twenty troubled ones with the start and the end (%d rows, %d bytes)" % (len(rows), len(t)),
              t[:900])
        t, e = nodes(op="build", clear=True, nodes=chain[:40], links=["s.Value -> e0.x"] + ["e%d.Result -> e%d.x" % (i, i + 1) for i in range(38)])
        t, e = nodes(op="state")
        check(not e and len(node_lines(t)) == 40 and "not_listed" not in t, "a graph of 40 nodes: op=state lists every node, as before", t[:300])
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()

print(json.dumps(numbers))
print("peak %.0f MB" % dog.peak)
print("%s: %d failed" % ("PASS" if not failed else "FAIL", failed))
sys.exit(1 if failed else 0)
