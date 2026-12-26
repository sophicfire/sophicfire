# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-23 (docs/commands/mcp_tool_list.md, "Answers that fit"): what a tool call answers goes into the AI client's
context whole, so a long answer is made to fit before it leaves the bridge.

Measured before, on a building of 321 objects (a 30 x 18 x 12 m box, ArchStyle Style=alvar-aalto): the command's own
answer 27 KB (one line an object, its own words last), get_scene 66 KB, check with no ids 141 KB (1584 passing rows),
describe_tool intent 141 KB.

Checked here, through `--mcp --headless` as a client gets it:
1. a command that makes hundreds of objects: the alike ones (same kind, name, layer) are one line with their ids as
   ranges; the ids list is ranges; the command's own words are still there;
2. get_scene: the alike objects are one row, every id still told once; all=true lists every object; layer= and name=
   only those;
3. check of the whole model: the passing rows are left out and counted; all=true keeps them;
4. an answer over 90 000 characters ends at a line and says what was left out;
5. describe_tool intent: its ops one a line; op=NAME one in full; full=true all of it;
6. DNURBS_MCP_FULL_ANSWERS=1 (the scripts that read every row): the answers as before.

  python3 tests/mcp/test_mcp_answers_fit.py <Sophicfire executable>
"""
import json
import os
import re
import select
import signal
import subprocess
import sys
import tempfile

exe = sys.argv[1]
failed = 0
LIMIT_S = 240  # each call


def check(ok, what, shown=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + (("\n     " + str(shown)[:600]) if not ok and shown else ""), flush=True)
    failed += 0 if ok else 1


class Session:
    def __init__(self, full_answers=False):
        self.folder = tempfile.mkdtemp(prefix="sf_fit_")
        self.sock = os.path.join(self.folder, "h.sock")
        env = dict(os.environ, DNURBS_CLAUDE_DESKTOP_CONFIG=os.path.join(self.folder, "claude.json"), DNURBS_SETTINGS_DIR=os.path.join(self.folder, "settings"))
        env.pop("DNURBS_CONTROL_SOCKET", None)
        env.pop("DNURBS_MCP_FULL_ANSWERS", None)
        if full_answers:
            env["DNURBS_MCP_FULL_ANSWERS"] = "1"
        self.bridge = subprocess.Popen([exe, "--mcp", "--headless", "--control-socket", self.sock, "--recovery-dir", os.path.join(self.folder, "rec")],
                                       stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env, text=True)
        self.ident = 0
        self.call("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "fit", "version": "0"}})

    def call(self, method, params=None):
        self.ident += 1
        self.bridge.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.ident, "method": method, "params": params or {}}) + "\n")
        self.bridge.stdin.flush()
        if not select.select([self.bridge.stdout], [], [], LIMIT_S)[0]:
            raise RuntimeError("no answer to %s within %d s" % (method, LIMIT_S))
        return json.loads(self.bridge.stdout.readline())

    def tool(self, _tool, **args):
        r = self.call("tools/call", {"name": _tool, "arguments": args})["result"]
        return "\n".join(c.get("text", "") for c in r["content"] if c.get("type") == "text"), bool(r.get("isError"))

    def end(self):
        try:
            self.bridge.stdin.close()
            self.bridge.wait(timeout=40)
        except (OSError, subprocess.TimeoutExpired):
            pass
        out = subprocess.run(["ps", "-axo", "pid=,command="], capture_output=True, text=True).stdout
        for line in out.splitlines():  # nothing of this test's is left running
            if self.sock in line:
                try:
                    os.kill(int(line.split()[0]), signal.SIGKILL)
                except OSError:
                    pass


def ids_of(spec):
    """'2-4, 7' -> {2, 3, 4, 7}"""
    out = set()
    for part in spec.split(","):
        part = part.strip()
        if "-" in part:
            a, b = part.split("-")
            out |= set(range(int(a), int(b) + 1))
        elif part:
            out.add(int(part))
    return out


s = Session()
try:
    # ---- 1. a command that makes hundreds of objects
    s.tool("run_command", command="Units Meters")
    s.tool("run_command", command="Box 0,0,0 30,18,0 12")
    s.tool("select", ids=[1])
    t, err = s.tool("run_command", command="ArchStyle Style=alvar-aalto")
    made = re.search(r"^new object ids: (.+) \((\d+) ids\)$", t, re.M)
    n_made = int(made.group(2)) if made else 0
    grouped = re.findall(r"^new: (\d+) x (\S+) (.*): ids ([-\d, ]+)(?:; (?:each|sizes) .*)?$", t, re.M)
    single = re.findall(r"^new: id (\d+) ", t, re.M)
    told = set(int(i) for i in single)
    for count, kind, rest, spec in grouped:
        told |= ids_of(spec)
    check(not err and n_made > 200, "1. ArchStyle made %d objects; its answer is %d characters (27 394 before)" % (n_made, len(t)), t[:400])
    check(len(t) < 12000 and len(grouped) >= 5 and "objects: the alike ones" in t, "1. the alike new objects are one line (%d lines for %d objects)"
          % (len(grouped) + len(single), n_made), t[:600])
    check(made is not None and told == ids_of(made.group(1)) and len(told) == n_made, "1. every new id is told once, in a line and in the ids list (as ranges)")
    check(all(sum(1 for _ in ids_of(spec)) == int(count) for count, kind, rest, spec in grouped), "1. each line's count is its ids")
    check("history:" in t and "The style's moves" in t and t.find("history:") > t.find("new object ids"), "1. the command's own words are still there")

    # ---- 2. get_scene
    t, err = s.tool("get_scene")
    rows = [json.loads(l) for l in t.splitlines() if l.startswith("{")]
    every, err2 = s.tool("get_scene", all=True)
    all_rows = [json.loads(l) for l in every.splitlines() if l.startswith('{"id"')]
    seen = []
    for r in rows:
        seen += sorted(ids_of(r["ids"])) if "ids" in r else [r["id"]]
    check(not err and len(all_rows) == n_made + 1 and len(t) < 0.5 * len(every) and any("ids" in r for r in rows),
          "2. get_scene: %d rows for %d objects, %d characters (%d with all=true)" % (len(rows), len(all_rows), len(t), len(every)), t[:500])
    check(sorted(seen) == sorted(r["id"] for r in all_rows), "2. every object is in one row and only one")
    by_id = {r["id"]: r for r in all_rows}
    ok = True
    for r in rows:
        if "ids" not in r:
            continue
        members = [by_id[i] for i in ids_of(r["ids"])]
        ok = ok and r["count"] == len(members) and all(m["kind"] == r["kind"] and m.get("layer") == r.get("layer") and m.get("name") == r.get("name") for m in members)
        ok = ok and all(abs(r["min"][k] - min(m["min"][k] for m in members)) < 1e-9 and abs(r["max"][k] - max(m["max"][k] for m in members)) < 1e-9 for k in range(3))
        ok = ok and (("each_size" in r and all(m["size"] == r["each_size"] for m in members)) or ("sizes_from" in r and "sizes_to" in r))
    check(ok, "2. a row of alike objects: the same kind, layer and name, their count, the box round them all, their size or its range")
    layer = next(r["layer"] for r in rows if "ids" in r)
    t, err = s.tool("get_scene", layer=layer)
    lr = [json.loads(l) for l in t.splitlines() if l.startswith('{"id"')]
    check(not err and lr and all(r["layer"] == layer for r in lr) and len(lr) == sum(1 for r in all_rows if r["layer"] == layer) and "shown:" in t,
          "2. get_scene layer=%s: its %d objects, each on its own row" % (layer, len(lr)), t[:300])
    t, err = s.tool("get_scene", name="roof")
    nr = [json.loads(l) for l in t.splitlines() if l.startswith('{"id"')]
    check(not err and nr and all("roof" in r.get("name", "").lower() for r in nr), "2. get_scene name=roof: %d objects" % len(nr), t[:300])

    # ---- 3. check of the whole model
    t, err = s.tool("check")
    m = re.search(r"the (\d+) that passed are left out", t)
    every, _ = s.tool("check", all=True)
    n_rows = sum(1 for l in every.splitlines() if l.startswith("{"))
    kept = sum(1 for l in t.splitlines() if l.startswith("{"))
    check(not err and m is not None and int(m.group(1)) + kept == n_rows and len(t) < 0.1 * len(every) and t.startswith(("PASS", "FAIL")),
          "3. check of the whole model: %d characters, %s passing rows left out (%d characters and %d rows with all=true)"
          % (len(t), m.group(1) if m else "?", len(every), n_rows), t[:500])
    check(all(not json.loads(l).get("pass") for l in t.splitlines() if l.startswith("{")), "3. the rows kept are the ones that did not pass")
    check(len(re.findall(r"^- object \d+ ", t, re.M)) <= 3 * max(1, len(re.findall(r"^- objects ", t, re.M))),
          "3. objects not checked for the same reason are one line", "\n".join(l for l in t.splitlines() if l.startswith("- "))[:500])

    # ---- 4. the net
    t, err = s.tool("check", ids=[r["id"] for r in all_rows[:260]])
    tail = t.splitlines()
    note = max(i for i, l in enumerate(tail) if "This answer is cut here" in l) if "This answer is cut here" in t else -1
    check(not err and 60000 < len(t) < 90500 and note >= len(tail) - 3 and tail[note - 1].startswith("{") and tail[note - 1].endswith("}"),
          "4. an answer over 90 000 characters ends at a whole line and says so (%d characters)" % len(t), t[-400:])
    t, err = s.tool("check", ids=[r["id"] for r in all_rows[:20]])
    check(not err and "This answer is cut" not in t and sum(1 for l in t.splitlines() if l.startswith("{")) >= 20, "4. a short one is whole")

    # ---- 5. describe_tool intent
    full, err = s.tool("describe_tool", name="intent", full=True)
    d = json.loads(full)
    ops = [o["op"] for o in d["ops"]]
    t, err = s.tool("describe_tool", name="intent")
    listed = re.findall(r"^- (\w+): .*\[(.*)\]$", t, re.M)
    check(not err and len(t) < 25000 and [o for o, _ in listed] == ops and "describe_tool name=intent op=NAME" in t,
          "5. describe_tool intent: its %d ops one a line, %d characters (%d in full)" % (len(ops), len(t), len(full)), t[:300])
    check(all(a.split(", ") == o["arguments"] for (_, a), o in zip(listed, d["ops"])), "5. each op's line names its arguments")
    t, err = s.tool("describe_tool", name="intent", op="hole")
    check(not err and '"counterbore"' in t and '"example"' in t and len(t) < 12000, "5. describe_tool name=intent op=hole: that op in full (%d characters)" % len(t))
    t, err = s.tool("intent", op="hole", id=1, radius=2)
    check(err and "describe_tool name=intent op=hole" in t, "5. an argument of another op is refused with where the op is described", t[:300])
finally:
    s.end()

# ---- 6. the answers as before, for scripts that read every row
s = Session(full_answers=True)
try:
    for part in range(3):
        s.tool("batch", commands=["Box %d,%d,0 %d,%d,0 %d" % (3 * (k % 10), 3 * (k // 10) + 20 * part, 3 * (k % 10) + 2, 3 * (k // 10) + 20 * part + 2, 1 + k % 3)
                                  for k in range(50)])
    t, err = s.tool("get_scene")
    check(not err and sum(1 for l in t.splitlines() if l.startswith('{"id"')) == 150 and "alike" not in t, "6. DNURBS_MCP_FULL_ANSWERS=1: get_scene lists 150 objects one a row")
    t, err = s.tool("check")
    check(not err and sum(1 for l in t.splitlines() if l.startswith("{")) >= 600 and "left out" not in t, "6. check of the whole model gives every row")
finally:
    s.end()

left = [l for l in subprocess.run(["ps", "-axo", "pid=,command="], capture_output=True, text=True).stdout.splitlines() if "sf_fit_" in l]
check(not left, "nothing of this test's is left running", left)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
