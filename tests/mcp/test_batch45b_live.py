# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 45B (docs/commands/procedural_architecture.md, 45B): streets, blocks, lots and footprints through MCP, live in a
test instance of its own (socket /tmp/sf45b.sock, scratch settings, scratch Claude Desktop config, the node cache in the
scratch folder; the user's Sophicfire is never touched). A watchdog stops it above 1.5 GB or when one call takes more
than 90 s.

Opens the node example urban_blocks_lots (four roads round a site, a through street and a T street), checks it computes
clean, compares the three lot schemes with the Wedge node (number of lots, mean area, corner lots), exports the
comparison sheet, bakes each scheme into its own layer and draws them side by side as a plan diagram in the user's
grammar (diagram tool, source groups, view plan), and takes viewport screenshots (Top and Perspective).

    python3 tests/mcp/test_batch45b_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn45b-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
cache = os.path.join(scratch, "node_cache")
shutil.rmtree(cache, ignore_errors=True)
os.environ["DNURBS_NODE_CACHE_DIR"] = cache
sock = "/tmp/sf45b.sock"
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


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    save = args.pop("_save", None)
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    for c in res.get("content", []):
        if c.get("type") == "image" and save:
            with open(os.path.join(shots, save), "wb") as f:
                f.write(base64.b64decode(c["data"]))
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:2000]


def control(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def shot(name, view=None):
    req = {"cmd": "screenshot"}
    if view:
        req["view"] = view
    r = control(req, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


SCHEMES = [(0, "SPLIT  对分"), (1, "ROWS  背靠背两排"), (2, "PERIMETER  沿街一圈")]

try:
    t = call("nodes", op="example", name="urban_blocks_lots")
    check(not t.startswith("error") and "urban" in t.lower(), "open the example urban_blocks_lots", t[:600])
    pr = call("nodes", op="problems")
    check("error" not in pr.lower() or "errors: 0" in pr.lower(), "no problems", pr[:800])
    for port in ("Count", "Mean Area", "Corner Lots"):
        print("     lots.%s:" % port, call("nodes", op="data", id="lots", port=port)[:200].replace("\n", " "))
    a = call("nodes", op="data", id="lots", port="Lots", attributes=True, count=3)
    check("frontage" in a and "corner" in a and "orientation" in a, "lots carry frontage, corner, orientation", a[:800])
    a = call("nodes", op="data", id="buildings", port="Masses", attributes=True, count=3)
    check("storeys" in a and "height" in a and "type" in a, "masses carry storeys, height, type", a[:800])

    # The three schemes with the Wedge node.
    t = call("nodes", op="wedge", action="define", id="compare", params=[{"id": "scheme", "values": [0, 1, 2]}],
             metrics=[{"id": "lots", "out": "Count", "summary": "first", "goal": "max", "label": "lots"},
                      {"id": "lots", "out": "Mean Area", "summary": "first", "goal": "max", "label": "mean area"},
                      {"id": "lots", "out": "Corner Lots", "summary": "first", "goal": "max", "label": "corner lots"}],
             show=[{"id": "buildings", "out": "Masses"}, {"id": "lots", "out": "Lots"}], context=[{"id": "streets", "out": "Kerbs"}])
    check(not t.startswith("error") and "3" in t, "wedge define: 3 schemes", t[:900])
    r = control({"cmd": "nodes", "op": "wedge", "via": "mcp", "action": "run", "limit": 3})
    check(r.get("ok") and r.get("results") == 3 and r.get("failed") == 0, "wedge run: 3 schemes computed", r)
    rows = r.get("rows", [])
    with open(os.path.join(shots, "wedge_run.json"), "w") as f:
        json.dump(r, f, indent=1, ensure_ascii=False)
    for row in rows:
        print("     scheme %s: %s" % (row.get("values"), row.get("metrics")))
    counts = [row["metrics"].get("lots") for row in rows]
    check(len(set(counts)) >= 2, "the schemes give different lot counts", counts)
    e = control({"cmd": "nodes", "op": "wedge", "via": "mcp", "action": "export"})
    check(e.get("ok") and len(e.get("files", [])) == 4, "export the comparison sheet", e)
    for f in e.get("files", []):
        shutil.copy(f, os.path.join(shots, "wedge_sheet" + os.path.splitext(f)[1]))

    # Each scheme baked into its own layer, then a plan diagram of the three side by side.
    groups = []
    for value, title in SCHEMES:
        t = call("nodes", op="wedge", action="apply", variant=value + 1)
        check("applied" in t, "apply scheme %d" % value, t[:300])
        layer = "Scheme %d" % value
        ids, roles = [], {}
        for node, port, role in (("streets", "Carriageway", "context"), ("lots", "Lots", "lot"), ("buildings", "Masses", None)):
            before = set(o["id"] for o in control({"cmd": "scene"}).get("objects", []))
            t = call("nodes", op="bake", ids=[node], layer=layer, out=port)
            check(not t.startswith("error"), "bake %s (scheme %d)" % (node, value), t[:300])
            new = [o["id"] for o in control({"cmd": "scene"}).get("objects", []) if o["id"] not in before]
            ids += new
            if role:
                roles.update({str(i): role for i in new})
        row = [x for x in rows if x.get("values", {}).get("scheme") == value]
        cap = ""
        if row:
            mt = row[0]["metrics"]
            cap = "%d lots · mean %.0f m² · %d corner lots" % (mt.get("lots", 0), mt.get("mean area", 0), mt.get("corner lots", 0))
        groups.append({"ids": ids, "title": title, "caption": cap, "roles": roles})
        check(len(ids) > 20, "scheme %d baked into its layer" % value, len(ids))
    out = os.path.join(shots, "plan_schemes.png")
    t = call("diagram", op="draw", source="groups", groups=groups, view="plan", columns=3, export=out, _save="plan_schemes_answer.png")
    check(os.path.exists(out), "plan diagram of the three schemes", t[:900])
    print("     diagram:", t[:600].replace("\n", " "))
    out = os.path.join(shots, "axon_schemes.png")
    t = call("diagram", op="draw", source="groups", groups=groups, view="axon", columns=3, export=out)
    check(os.path.exists(out), "axon diagram of the three schemes", t[:600])

    # Viewport: the last scheme (perimeter) from the top and in perspective.
    for layer in ("Scheme 0", "Scheme 1"):
        call("run_command", command="-Layer Off \"%s\"" % layer)
    call("run_command", command="SelNone")
    call("run_command", command="Zoom All Extents")
    control({"cmd": "view", "name": "Top", "action": "camera", "fit": "all"}, timeout=30)
    time.sleep(1.0)
    check(shot("viewport_top", "Top"), "screenshot Top")
    control({"cmd": "view", "name": "Perspective", "action": "camera", "fit": "all"}, timeout=30)
    time.sleep(1.0)
    check(shot("viewport_perspective", "Perspective"), "screenshot Perspective")
    shot("app_window")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    print("peak %.0f MB" % dog.peak)

print("FAILED %d" % failed if failed else "ALL OK")
sys.exit(1 if failed else 0)
