# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card CODEGEN2 (docs/commands/code_generators.md, "CODEGEN2 完成"): a generator that reads the model, live in a test
instance of its own (socket /tmp/fcodegen2.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire
is never touched):
  1. a reference mesh (an elongated body, run_code dn.mesh); a generator with an object parameter reads it by id
     (dn.section at each station) and builds a SectionCage half body, its shoulder creased and its belt named (soft);
  2. the belt creased by its name (SelID #ID/loop:belt, Crease), then FitBase to the reference;
  3. set_history_value stations 6 -> 8: the same id, both steps again, the creases on the new cage's named loops;
  4. the reference moved: the cage is made again by itself (in the same step);
  5. check clearance with a hidden curve among the ids returns, quickly.
    python3 tests/mcp/test_codegen2_live.py [app] [scratch folder]
"""
import json
import os
import re
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dncodegen2-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fcodegen2.sock"
failed = 0
calls = 0

# An elongated body as a mesh: an ellipsoid 4200 x 1800 x 1300, its floor at z 0.
REF = r"""const V = [], F = [], nu = 48, nv = 24;
for (let j = 0; j <= nv; j++) for (let i = 0; i < nu; i++) {
  const p = Math.PI * j / nv - Math.PI / 2, t = 2 * Math.PI * i / nu;
  V.push([2100 + 2100 * Math.sin(p), 900 * Math.cos(p) * Math.cos(t), 650 + 650 * Math.cos(p) * Math.sin(t)]);
}
for (let j = 0; j < nv; j++) for (let i = 0; i < nu; i++) {
  const i1 = (i + 1) % nu;
  F.push([j * nu + i, j * nu + i1, (j + 1) * nu + i1, (j + 1) * nu + i]);
}
return dn.mesh(V, F).id;
"""

STATIONS = r"""// A half body read off a reference: its stations' heights and half widths from sections of it.
// @param ref object - the reference body the stations are read from
// @param stations integer 6 min=4 max=20 how many stations along x
const r = dn.get(params.ref);
const n = params.stations, x0 = r.min[0], L = r.max[0] - r.min[0];
const rows = [];
for (let i = 0; i < n; i++) {
  const x = x0 + L * (0.04 + 0.92 * i / (n - 1));
  let top = 0, low = 1e9, wide = 0;
  for (const loop of dn.section(params.ref, {x: x})) { top = Math.max(top, loop.max[2]); low = Math.min(low, loop.min[2]); wide = Math.max(wide, loop.max[1]); }
  const H = Math.max(top, 100), B = Math.min(low, H - 100), W = Math.max(wide, 100), h = H - B;
  const pts = [[0, H], [0.6 * W, B + 0.97 * h], [0.95 * W, B + 0.75 * h], [W, B + 0.5 * h], [0.95 * W, B + 0.25 * h], [0.6 * W, B + 0.04 * h], [0, B]];
  rows.push(x.toFixed(1) + ':' + pts.map(p => p[0].toFixed(1) + ',' + p[1].toFixed(1)).join(';'));
}
dn.command('SectionCage Axis=X Mirror=Yes Cap=Both Crease=shoulder@p2,belt@p4:soft Table=' + rows.join('/'));
"""


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


def call(m, tool, **args):
    global calls
    calls += 1
    return m.call(tool, args)


def returned(m, code):
    """What a read-only script returns (run_code dry_run), as JSON when it reads."""
    t, e = call(m, "run_code", code=code, dry_run=True)
    s = t.split("returned", 1)[-1].strip().lstrip(":").strip()
    try:
        return json.loads(s.splitlines()[0])
    except (ValueError, IndexError):
        return None


def box(m, oid):
    return returned(m, "const g = dn.get(%d); return [g.min, g.max];" % oid)


def user_text(m, oid, key):
    t, e = call(m, "get_object", id=oid)
    n = re.search(r'"%s":\s*"([^"]*)"' % re.escape(key), t)
    return n.group(1) if n else None


def creased(m, oid):
    """The creased edges' list_edges numbers."""
    t, e = call(m, "select_parts", id=oid, kind="edges", where={"creased": True})
    call(m, "select_parts", id=oid, mode="none", edges=[])
    if e or "Picked edges" not in t:
        return (set() if "0 edges" in t else None), t
    return set(int(x) for x in re.findall(r"\b%d:(\d+)" % oid, t.split("Picked edges", 1)[1].splitlines()[0])), t


def shot(m, path, view="Perspective"):
    import base64
    global calls
    calls += 1
    r = m.rpc("tools/call", {"name": "screenshot", "arguments": {"view": view, "max_width": 1200}})
    for c in r.get("result", {}).get("content", []):
        if c.get("type") == "image":
            with open(path, "wb") as f:
                f.write(base64.b64decode(c["data"]))
            return path
    return None


def edges_of(text):
    return set(int(x) for x in text.split(",") if x.strip()) if text else set()


settings = os.path.join(scratch, "s1")
shots = os.path.join(scratch, "shots")
os.makedirs(shots, exist_ok=True)
inst = evallib.Instance(app, sock, settings, tier="Full", headless=True)
inst.start(timeout=60)
m = evallib.Mcp(app, sock, settings)
try:
    # ---- 1: the reference, the generator reading it ----------------------------------------------------------------------
    t, e = call(m, "run_code", code=REF)
    ref = int(re.search(r"returned\D*(\d+)", t).group(1)) if re.search(r"returned\D*(\d+)", t) else None
    check(not e and ref, "a reference mesh", t[:400])
    t, e = call(m, "run_code", generator="Stations", about="a half body read off a reference", code=STATIONS, values={"ref": ref})
    n = re.search(r"made 1 object\(s\): (\d+)", t)
    cage = int(n.group(1)) if n else None
    check(not e and cage and ("read input object(s) %d" % ref) in t, "run_code generator=Stations read the reference by id and made a cage", t[:900])
    b = box(m, cage)
    check(b and abs(b[0][0] - 0.04 * 4200) < 5 and abs(b[1][0] - 0.96 * 4200) < 5 and 1200 < b[1][2] < 1320, "the cage's stations follow the reference (%s)" % b)
    belt, shoulder = edges_of(user_text(m, cage, "cage.loop.belt")), edges_of(user_text(m, cage, "cage.loop.shoulder"))
    check(len(belt) == 5 * 2 and len(shoulder) == 5 * 2, "named loops: belt %d edges, shoulder %d (5 spans, both halves)" % (len(belt), len(shoulder)))
    c0, t0 = creased(m, cage)
    check(c0 is not None and shoulder <= c0 and not (belt & c0), "the shoulder creased, the belt named only", t0[:600])

    # ---- 2: crease the belt by its name, fit ---------------------------------------------------------------------------
    t, e = call(m, "run_command", command="SelID #%d/loop:belt" % cage)
    check(not e and "10 SubD parts picked" in t, "SelID #%d/loop:belt picks the belt" % cage, t[:400])
    t, e = call(m, "run_command", command="Crease")
    c1, t1 = creased(m, cage)
    check(not e and c1 and belt <= c1 and len(c1) == len(c0) + len(belt), "the belt creased (%d -> %d edges)" % (len(c0 or ()), len(c1 or ())), t1[:500])
    call(m, "select", ids=[cage])
    t, e = call(m, "run_command", command="FitBase Target=%d Iterations=4 KeepCreases=Yes" % ref)
    check(not e, "FitBase to the reference", t[:400])
    shot(m, os.path.join(shots, "1_six_stations.png"))
    t, e = call(m, "get_history", kind="actions")
    check("/loop:belt" in t, "the actions page keeps the step after the run by the loop's name", t[-1200:])

    # ---- 3: 6 -> 8 stations --------------------------------------------------------------------------------------------
    t, e = call(m, "set_history_value", id=cage, key="stations", value=8)
    print("     set_history_value: " + t[:700])
    check(not e and "keeping their ids" in t and "2 step(s)" in t, "stations 8: in place, both steps again", t)
    belt8, shoulder8 = edges_of(user_text(m, cage, "cage.loop.belt")), edges_of(user_text(m, cage, "cage.loop.shoulder"))
    c8, t8 = creased(m, cage)
    check(len(belt8) == 7 * 2 and len(shoulder8) == 7 * 2, "the new cage's named loops (belt %d, shoulder %d)" % (len(belt8), len(shoulder8)))
    check(c8 is not None and belt8 <= c8 and shoulder8 <= c8, "the creases on the new belt and shoulder", t8[:600])
    rims = (c8 or set()) - belt8 - shoulder8
    rims0 = (c0 or set()) - shoulder
    check(len(rims) >= len(rims0) and len(c8 or ()) - len(belt8) - len(shoulder8) == len(rims), "no crease off the named loops but the cage's own (%d)" % len(rims))
    shot(m, os.path.join(shots, "2_eight_stations.png"))

    # ---- 4: the reference moved: followed ------------------------------------------------------------------------------
    before = box(m, cage)
    call(m, "select", ids=[ref])
    t, e = call(m, "run_command", command="Move 0,0,0 400,0,0")
    after = box(m, cage)
    print("     moved: " + t[:500])
    check(not e and before and after and abs(after[0][0] - before[0][0] - 400) < 5, "the reference moved 400: the cage made again (%s -> %s)" % (before and before[0][0], after and after[0][0]), t[:600])
    c9, _ = creased(m, cage)
    check(c9 == c8, "its creases kept on the named loops")
    shot(m, os.path.join(shots, "3_followed.png"))

    # ---- 5: check clearance with a hidden curve ------------------------------------------------------------------------
    t, e = call(m, "run_command", command="InterpCrv 1000,0,0 1000,700,600 1000,0,1300 Enter")
    ids = [int(x) for x in re.findall(r'"id":\s*(\d+)', call(m, "get_scene")[0])]
    crv = max(ids)
    call(m, "select", ids=[crv])
    call(m, "run_command", command="Hide")
    t0 = time.time()
    t, e = call(m, "check", ids=[cage, crv, ref], checks=["clearance"])
    took = time.time() - t0
    check("clearance" in t and took < 60, "check clearance with a hidden curve returned in %.1f s" % took, t[:900])
finally:
    m.close()
    inst.quit()
    print("calls: %d; screenshots in %s" % (calls, shots))
    print("FAILED %d" % failed if failed else "ALL PASSED")
sys.exit(1 if failed else 0)
