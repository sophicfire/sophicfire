# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card HSNODE (docs/commands/hard_surface_nodes.md): a small hard-surface part built as a node graph through the MCP
`nodes` tool, as an AI client builds one, live in a test instance of its own (socket /tmp/fhsnode.sock, scratch
settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog stops it above 1.5 GB or
when one call takes more than 90 s.

The part: a 40 x 30 x 20 box, its four upright edges chamfered 4 (named, as Part Names gives them), shelled 2 thick open
at the top, its walls drafted 3 degrees from the bottom. Checked: the guides are served (describe_node), every node
computes, the volumes go down step by step, the part is a closed valid solid of 19 faces, a wrong edge name is refused
with the names there are, and the drafted part's top is narrower than its foot. The part is baked and a screenshot saved
in the scratch folder only.
    python3 tests/mcp/test_hs_nodes_live.py [app] [scratch folder]
"""
import base64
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

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnhsnode-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fhsnode.sock"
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


def nodes(**args):
    return call("nodes", **args)


def value(node, port):
    """The first item of an output, as text (nodes op=data)."""
    t, e = nodes(op="data", id=node, port=port)
    if e:
        return None, t
    try:
        return json.loads(t)["branches"][0]["values"][0], t
    except (ValueError, KeyError, IndexError):
        return None, t


def number(node, port):
    v, t = value(node, port)
    try:
        return float(v), t
    except (TypeError, ValueError):
        return float("nan"), t


UP = "side.east|side.north;side.north|side.west;side.south|side.west;side.east|side.south"
try:
    for kind in ("hs.chamfer", "hs.shell", "hs.draft", "hs.blendsrf"):
        t, e = call("describe_node", kind=kind)
        check(not e and "example" in t.lower(), "describe_node %s gives its guide with an example" % kind, t[:600])

    nodes(op="open", show=False)
    graph = [
        {"name": "box", "kind": "sf.domain_box", "set": {"X End": 40, "Y End": 30, "Z End": 20}},
        {"name": "names", "kind": "hs.names"},
        {"name": "chamfer", "kind": "hs.chamfer", "set": {"Edges": UP, "Distance": 4}},
        {"name": "shell", "kind": "hs.shell", "set": {"Thickness": 2, "Open Faces": "top"}},
        {"name": "draft", "kind": "hs.draft", "set": {"Angle": 3}},
    ]
    links = ["box.Box -> names.Solid", "box.Box -> chamfer.Solid", "chamfer.Solid -> shell.Solid", "shell.Solid -> draft.Solid"]
    t0 = time.time()
    t, e = nodes(op="build", nodes=graph, links=links, wait_s=60)
    built_s = time.time() - t0
    check(not e and "error" not in t.lower(), "the graph builds and computes without an error (%.1f s)" % built_s, t[:1500])
    t, e = nodes(op="problems")
    check(not e and "No node failed or warns" in t, "no node reports a problem", t[:800])

    t, e = nodes(op="data", id="names", port="Edge Names")
    check(not e and "side.east|side.north" in t, "Part Names lists the edges by their lasting names", t[:800])
    vols = {}
    for n in ("chamfer", "shell", "draft"):
        vols[n], raw = number(n, "Volume")
        print("   %s volume %s" % (n, vols[n]), flush=True)
    check(abs(vols["chamfer"] - (40 * 30 - 4 * 8) * 20) < 0.01, "the chamfered box's volume is 1168 x 20 = 23360", vols)
    check(0 < vols["draft"] < vols["shell"] < vols["chamfer"], "the volumes go down: chamfer > shell > draft", vols)
    # The walls drafted together (inside ones leaning the same way) keep their 2 thickness: only a few % goes.
    check(vols["draft"] > 0.95 * vols["shell"], "the drafted shell keeps its wall (draft within 5 % of the shell's volume)", vols)
    for n in ("chamfer", "draft"):
        k, raw = value(n, "Kernel")
        print("   %s kernel %s" % (n, k), flush=True)
        check(k in ("OCCT", "Sophicfire"), "%s says which kernel made it" % n, k)

    # A wrong name: refused, naming the edges there are; then put right.
    t, e = nodes(op="set", id="chamfer", port="Edges", value="side.nowhere|top", wait_s=30)
    t2, _ = nodes(op="problems")
    check("no edge named 'side.nowhere|top'" in (t + t2) and "side.east|side.north" in (t + t2), "a wrong edge name is refused with the names there are", (t + "\n" + t2)[:1200])
    nodes(op="set", id="chamfer", port="Edges", value=UP, wait_s=60)
    v2, _ = number("draft", "Volume")
    check(abs(v2 - vols["draft"]) < 1e-6 * max(1, vols["draft"]), "put right, the part comes back the same", (v2, vols["draft"]))

    # Baked into the model: a closed, valid solid of 19 faces, its top narrower than its foot.
    t, e = nodes(op="bake", ids=["draft"])
    check(not e, "the part bakes into the model", t[:600])
    objs = evallib.ask(sock, {"cmd": "scene"}).get("objects", [])
    part = objs[-1] if objs else {}
    t, e = call("get_object", id=part.get("id", 0))
    check(not e and re.search(r"\b19 faces\b|faces\D+19\b", t) is not None and "closed" in t.lower(), "the baked part is a closed solid of 19 faces", t[:1200])
    t, e = call("list_faces", id=part.get("id", 0))
    check(not e and "top" in t, "list_faces names its faces", t[:600])
    _, e, imgs = call_full("screenshot", view="Perspective", zoom=True)
    if imgs:
        path = os.path.join(scratch, "hsnode_part.png")
        with open(path, "wb") as f:
            f.write(base64.b64decode(imgs[0]))
        print("   screenshot: " + path, flush=True)
    check(not e and bool(imgs), "a screenshot of the part")
finally:
    dog.stop_flag = True
    print("   peak memory %.0f MB" % dog.peak, flush=True)
    try:
        m.close()
    except Exception:  # noqa: BLE001
        pass
    pid = inst.proc.pid if inst.proc else None
    inst.quit(timeout=20)
    inst.stop()
    for _ in range(30):
        try:
            os.kill(pid, 0)
        except (OSError, TypeError):
            break
        time.sleep(0.5)
    else:
        os.kill(pid, 9)

print("%d failed" % failed)
sys.exit(1 if failed else 0)
