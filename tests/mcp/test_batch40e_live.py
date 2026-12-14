# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 40E (docs/commands/batch40_plan.md): AI explaining, annotating and building node graphs, live in a test instance of
Sophicfire of its own (own socket, scratch settings with their own user nodes folder, scratch Claude Desktop config; the
user's Sophicfire is never touched). A watchdog stops the instance above 1.5 GB or when one call takes more than 90 s.

- a graph built in one call from a written description (nodes, links, values and comment frames), one undo step; a
  request with a wrong port changes nothing and names the node and port;
- comment frames added and changed (title kept when only the text is given), explain reads them back;
- explain gives inputs, stages, outputs, frames; tip, bypass, align, duplicate, copy / paste;
- a JavaScript node written by the client saved as a kind (Modeling, no question), found by nodes_kinds, used in a build;
  a Python one saved after the user's yes, used too;
- the examples list, one opened and explained with no problems.

    python3 tests/mcp/test_batch40e_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import os
import re
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn40e-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dn40e-", dir="/tmp")
sock = os.path.join(sockdir, "s.sock")
LIMIT_MB, LIMIT_S = 1500, 90
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1800].replace("\n", "\n     ")))
    failed += 0 if ok else 1


# The 39D live test's Watchdog and Session (its checks run only when it is the main script).
src = open(os.path.join(here, "test_batch39d_live.py")).read()
head = src[: src.index("\ns = Session()")]
ns = {"__file__": os.path.join(here, "test_batch39d_live.py"), "__name__": "live39d"}
saved = sys.argv
sys.argv = [saved[0], app, scratch]
exec(compile(head, "test_batch39d_live.py", "exec"), ns)
sys.argv = saved
ns["sock"] = sock
ns["LIMIT_MB"], ns["LIMIT_S"] = LIMIT_MB, LIMIT_S
Session = ns["Session"]


def node_lines(text):
    out = []
    for line in text.splitlines():
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


def named(text, name):
    for o in node_lines(text):
        if o.get("props", {}).get("name") == name:
            return o
    return {}


def count_nodes(text):
    m = re.search(r"nodes_in_graph[\"']?:\s*(\d+)", text)
    return int(m.group(1)) if m else len(node_lines(text))


s = Session()
try:
    # 1. "A row of columns: a slider for how many and one for the spacing; each column a 1 x 1 x 6 box standing on the
    #    ground along X; frame the inputs and the columns with a note each."  One call.
    desc = {"op": "build", "clear": True,
            "nodes": [{"name": "count", "kind": "slider", "set": {"Min": 1, "Max": 30, "Value": 8}},
                      {"name": "spacing", "kind": "slider", "set": {"Min": 1, "Max": 10, "Value": 3}},
                      {"name": "xs", "kind": "list.series", "set": {"Start": 0}},
                      {"name": "base", "kind": "point", "set": {"Z": 3}},
                      {"name": "columns", "kind": "sf.center_box", "set": {"X": 0.5, "Y": 0.5, "Z": 3}}],
            "links": ["count.Value -> xs.Count", "spacing.Value -> xs.Step", "xs.Series -> base.X", "base.Point -> columns.Base"],
            "frames": [{"title": "Inputs", "text": "How many columns and how far apart.", "nodes": ["count", "spacing"], "colour": "#d8c27a"},
                       {"title": "Columns", "text": "One box per position, standing on the ground.", "nodes": ["xs", "base", "columns"]}]}
    t = s.call("nodes", **desc)
    check(not t.startswith("error") and "frames" in t and "Geometry x8" in t, "build: a row of 8 columns with two frames in one call", t[:1500])
    st = s.call("nodes", op="state")
    check(st.count('"note"') >= 2 or "How many columns" in st, "state: the frames' notes are listed with the groups", st[-1500:])
    u = s.call("nodes", op="undo")
    check(count_nodes(u) == 0 and "Inputs" not in u, "one undo takes the whole build away, frames too", u[:800])
    r = s.call("nodes", op="redo")
    check(count_nodes(r) == 5, "redo brings it back", r[:800])

    bad = dict(desc, clear=False, nodes=[{"name": "extra", "kind": "point"}], links=["extra.Point -> columns.Centre"], frames=[])
    t = s.call("nodes", **bad)
    check(t.startswith("error") and "Nothing was changed" in t and "columns" in t and "Centre" in t and "Base" in t,
          "a wrong port: nothing changed, the answer names the node, the port and its inputs", t[:800])
    t = s.call("nodes", op="build", nodes=[{"name": "p2", "kind": "point"}], frames=[{"title": "X", "text": "y", "nodes": ["nope"]}])
    check(t.startswith("error") and "nope" in t, "a frame naming a node that is not there: refused", t[:600])
    st = s.call("nodes", op="state")
    check(count_nodes(st) == 5, "and the graph still has its 5 nodes", st[:400])

    # 2. Annotating.
    t = s.call("nodes", op="comment", ids=["columns"], title="Output", text="Bake this node for the model.")
    fid = re.search(r"frame[\"']?:\s*(\d+)", t)
    check(fid is not None and not t.startswith("error"), "comment: a frame around a node by name", t[:600])
    if fid:
        t = s.call("nodes", op="comment", group=int(fid.group(1)), text="Bake this node: 8 boxes.")
        check(not t.startswith("error"), "comment group=: the text changed", t[:400])
    ex = s.call("nodes", op="explain")
    check("Output" in ex and "8 boxes" in ex and "Inputs" in ex, "explain: the frames with their titles and notes (title kept)", ex[:2000])
    check("summary" in ex and "inputs" in ex and "flow" in ex and "outputs" in ex and "Box" in ex and "count" in ex,
          "explain: summary, inputs, flow, outputs", ex[:2000])
    part = s.call("nodes", op="explain", ids=["base", "columns"])
    check("from_outside" in part and "xs" in part, "explain ids=: a part, with the links from outside it", part[:1500])
    if fid:
        t = s.call("nodes", op="comment", group=int(fid.group(1)), delete_frame=True)
        check("removed_frame" in t, "comment delete_frame: the frame goes, the nodes stay", t[:400])

    # 3. The control channel's ops through MCP.
    t = s.call("nodes", op="tip", to="columns", **{"in": "Base"})
    check(not t.startswith("error") and ("port" in t or "Base" in t), "tip: a port's hover text", t[:500])
    t = s.call("nodes", op="bypass", ids=["columns"], on=True)
    check('"bypass": true' in t or "bypass" in t, "bypass ids on", t[:400])
    s.call("nodes", op="bypass", ids=["columns"], on=False)
    t = s.call("nodes", op="align", mode="tidy")
    check(not t.startswith("error"), "align mode=tidy", t[:300])
    c = s.call("nodes", op="copy", ids=["base", "columns"])
    check(not c.startswith("error") and "text" in c, "copy: the selection's text, not the clipboard", c[:300])
    text = None
    for line in c.splitlines():
        if line.startswith("text:"):
            text = line[5:].strip()
            if text.startswith('"'):
                text = json.loads(text)
    try:
        text = json.loads(c).get("text") if text is None and c.strip().startswith("{") else text
    except ValueError:
        pass
    m = re.search(r'"text":\s*("(?:[^"\\]|\\.)*")', c)
    if text is None and m:
        text = json.loads(m.group(1))
    if text:
        p = s.call("nodes", op="paste", text=text, x=0, y=600)
        check(not p.startswith("error") and count_nodes(p) == 7, "paste text=: two nodes more", p[:500])
    else:
        check(False, "copy gave text to paste", c[:800])
    t = s.call("nodes", op="paste")
    check(t.startswith("error") and "clipboard" in t, "paste without text: refused (the clipboard is not read)", t[:300])
    d = s.call("nodes", op="duplicate", ids=["count"])
    check(not d.startswith("error") and "added" in d, "duplicate ids", d[:300])

    # 4. A node written by the client and saved as a kind (JavaScript: Modeling, no question).
    t, q = s.answered("nodes", "No", op="savekind", name="Ring of Points", description="n points on a circle of radius r",
                      language="javascript", inputs="n:Integer;r:Number", outputs="pts:Point",
                      code="pts = [];\nfor (let i = 0; i < n; i++) { const a = 2 * Math.PI * i / n; pts.push([r * Math.cos(a), r * Math.sin(a), 0]); }\n")
    kind = re.search(r"(user:My Nodes/[A-Za-z_]+)", t)
    check(q is None and kind is not None, "savekind javascript: saved without a question, the kind's key given", (t[:800], q))
    k = s.call("nodes_kinds", query="Ring of Points")
    check(kind is not None and kind.group(1) in k, "nodes_kinds finds the new kind", k[:800])
    if kind:
        t = s.call("nodes", op="build", clear=True,
                   nodes=[{"name": "n", "kind": "slider", "set": {"Min": 3, "Max": 40, "Value": 7}},
                          {"name": "ring", "kind": kind.group(1), "set": {"r": 5}}],
                   links=["n.Value -> ring.n"])
        check(not t.startswith("error") and "Point x7" in t, "the saved kind used in a build: 7 points", t[:1500])
    files = os.listdir(os.path.join(scratch, "settings", "nodes")) if os.path.isdir(os.path.join(scratch, "settings", "nodes")) else []
    check(any(f.startswith("Ring_of_Points") for f in files), "its file is in the scratch user nodes folder", files)

    # Python: Full, the user's one yes.
    t, q = s.answered("nodes", "Yes", op="savekind", name="Double It", description="x times two", language="python",
                      inputs="x:Number", outputs="y:Number", code="y = x * 2\n")
    pk = re.search(r"(user:My Nodes/[A-Za-z_]+)", t)
    check(q is not None and pk is not None, "savekind python: asked once, saved on yes", (t[:800], q))
    if pk:
        t = s.call("nodes", op="build", nodes=[{"name": "dbl", "kind": pk.group(1), "set": {"x": 21}}])
        check(not t.startswith("error") and "42" in t, "the Python kind computes 21 -> 42", t[:1200])
    t, q = s.answered("nodes", "No", op="savekind", name="Nope", language="python", inputs="x:Number", outputs="y:Number", code="y = x\n")
    check(t.startswith("error") and q is not None, "savekind python: the user's no is respected", (t[:300], q))
    t = s.call("nodes", op="savekind", name="Bad", language="javascript", inputs="1x:Number", outputs="y:Number", code="y = 1")
    check(t.startswith("error") and "Nothing was saved" in t, "savekind with a bad port name: refused, nothing saved", t[:300])

    # 5. Examples.
    e = s.call("nodes", op="examples")
    check(e.count("category") >= 30 and "first_steps" in e and "environment_sun" in e, "examples: the list (one or more per category)", e[:800])
    t = s.call("nodes", op="example", name="first_steps")
    check(not t.startswith("error") and "summary" in t and "no problems" in t and "Inputs" in t, "example first_steps: opened and explained, no problems", t[:1500])
    t = s.call("nodes", op="example", name="environment_sun")
    check(not t.startswith("error") and "no problems" in t and "Shadow" in t, "example environment_sun (the native pack) computes with no problems", t[:1500])
    t = s.call("nodes", op="example", name="nope")
    check(t.startswith("error") and "first_steps" in t, "an unknown example: the names are listed", t[:300])
finally:
    s.close()
    print("peak %.0f MB%s" % (s.dog.peak, (", killed: " + s.dog.killed) if s.dog.killed else ""))
print("%s: %d failed" % ("FAIL" if failed else "PASS", failed))
sys.exit(1 if failed else 0)
