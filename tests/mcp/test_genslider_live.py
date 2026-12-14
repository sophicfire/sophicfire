# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card GENSLIDER (docs/commands/code_generators.md §10): the Generator Sliders panel live, in one headless test instance
of its own (socket /tmp/fgenslider.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched):
  1. run_code generator=Block (a parametric box: width, depth, height, a lid switch, a count), get_object's made_by
     lists each parameter's value, control and slider range, the last run's time;
  2. the panel follows the selection; a drag of width through three values runs as it moves (a quick generator), keeps
     the id, and leaves one undo step and one RunGenerator line; pictures of the panel and the view before and after;
  3. the threshold at 0 (as a slow generator): nothing runs while dragging, one run on release;
  4. the SectionCage half body (HalfBody): its run's time decides how the slider runs it; a drag of its length is one
     step either way; pictures of the panel before and after;
  undo takes each drag back whole.
    python3 tests/mcp/test_genslider_live.py [app] [shots folder]
"""
import json
import os
import re
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
shots = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dngenslider-shots-")
os.makedirs(shots, exist_ok=True)
scratch = tempfile.mkdtemp(prefix="dngenslider-")
sock = "/tmp/fgenslider.sock"
failed = 0
calls = 0

BODY = r"""// A car-like half body: 6 stations along x, 7 points each from the roof's centre round to the floor's centre.
// @param length number 4500 min=3000 max=6000 step=10 overall length along x
// @param width number 2000 min=1400 max=2600 overall width (both sides)
// @param height number 1400 min=1000 max=2000 roof height
// @param mirror boolean true both halves
const L = params.length, W = params.width / 2, H = params.height;
const at = [0, 0.1, 0.3, 0.6, 0.8, 0.96];
const roof = [0.37, 0.5, 0.62, 1.0, 0.82, 0.64];
const half = [0.84, 0.95, 0.99, 1.0, 0.97, 0.86];
const sec = (r, w) => {
  const s = Math.min(0.9 * r, 0.58);
  return [[0, r], [0.62 * w, 0.98 * r], [0.92 * w, s], [w, 0.2 + (s - 0.2) * 0.5], [0.99 * w, 0.2], [0.8 * w, 0.11], [0, 0.11]];
};
const table = at.map((a, i) => (a * L).toFixed(1) + ':' +
  sec(roof[i], half[i]).map(p => (p[0] * W).toFixed(1) + ',' + (p[1] * H).toFixed(1)).join(';')).join('/');
dn.command('SectionCage Axis=X Mirror=' + (params.mirror ? 'Yes' : 'No') + ' Cap=Both Crease=shoulder@p2 Table=' + table);
"""

BLOCK = r"""// A block on the ground, a lid on it when asked, count of them in a row.
// @param width number 600 min=100 max=2000 step=10 along x
// @param depth number 400 min=100 max=2000 step=10 along y
// @param height number 300 min=50 max=1500 step=5 up
// @param lid boolean false a thin slab on top
// @param count integer 1 min=1 max=5 how many in a row
for (let i = 0; i < params.count; i++) {
  const x = i * (params.width + 100);
  dn.box([x, 0, 0], [x + params.width, params.depth, params.height]);
  if (params.lid) dn.box([x - 20, -20, params.height], [x + params.width + 20, params.depth + 20, params.height + 30]);
}
"""


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


def call(m, tool, **args):
    global calls
    calls += 1
    return m.call(tool, args)


def ui(**req):
    global calls
    calls += 1
    req["cmd"] = "genslider_ui"
    return evallib.ask(sock, req, timeout=120)


def size_of(m, oid):
    t, e = call(m, "run_code", code="return dn.get(%d).size;" % oid, dry_run=True)
    nums = re.findall(r"-?\d+(?:\.\d+)?", t.split("returned", 1)[-1]) if "returned" in t else []
    return [float(x) for x in nums[:3]] if len(nums) >= 3 else None


def length_of(m, oid):
    s = size_of(m, oid)
    return s[0] if s else None


def view_shot(m, path):
    import base64
    global calls
    calls += 1
    r = m.rpc("tools/call", {"name": "screenshot", "arguments": {"view": "Perspective", "max_width": 900}})
    for c in r.get("result", {}).get("content", []):
        if c.get("type") == "image":
            with open(path, "wb") as f:
                f.write(base64.b64decode(c["data"]))
            return path
    return None


inst = evallib.Instance(app, sock, os.path.join(scratch, "s1"), tier="Full", headless=True)
inst.start(timeout=60)
m = evallib.Mcp(app, sock, os.path.join(scratch, "s1"))
try:
    # ---- 1: the generator, and what get_object says about its parameters
    t, e = call(m, "run_code", generator="Block", about="a parametric block", code=BLOCK)
    n = re.search(r"made 1 object\(s\): (\d+)", t)
    block = int(n.group(1)) if n else None
    check(not e and block, "run_code generator=Block saved and ran it", t)
    t, e = call(m, "get_object", id=block)
    gi = t[t.find('"generator"'):]
    check(re.search(r'"control":\s*"slider"', gi) is not None and re.search(r'"control":\s*"switch"', gi) is not None,
          "made_by.generator.params: a slider for the numbers, a switch for lid", gi[:2500])
    sl = re.search(r'"slider":\s*\{[^}]*\}', gi)
    check(sl is not None and re.search(r'"min":\s*100\b', sl.group(0)) and re.search(r'"max":\s*2000\b', sl.group(0)) and re.search(r'"step":\s*10\b', sl.group(0)),
          "width's slider: 100..2000, step 10", sl.group(0) if sl else gi[:2500])
    check(re.search(r'"value":\s*600\b', gi) is not None and "last_run_seconds" in gi and "slider_runs" in gi,
          "its value now, the last run's time and how a slider runs it", gi[:2500])
    secs = re.search(r'"last_run_seconds":\s*([\d.]+)', gi)
    print("     Block's last run: %s s" % (secs.group(1) if secs else "?"))
    w0 = length_of(m, block)

    # ---- 2: the panel follows the selection; a live drag
    call(m, "select", ids=[block])
    s = ui(action="show")
    check(s.get("ok") and s.get("has_run") and s.get("generator") == "Block" and s.get("object") == block and s.get("trusted") and s.get("live"),
          "the panel shows the selected block's run, live", s)
    ui(action="shot", path=os.path.join(shots, "genslider_panel_before.png"))
    ui(action="shot", what="window", path=os.path.join(shots, "genslider_window_before.png"))
    view_shot(m, os.path.join(shots, "genslider_view_before.png"))
    d = ui(action="drag", param="width", values=[900, 1203, 1500])
    print("     drag: " + json.dumps(d)[:700])
    check(d.get("ok") and d.get("live") and d.get("ran") and d.get("value") == 1500 and d.get("shown") == [900, 1200, 1500],
          "dragged width 600 -> 1500: live, values on the steps of 10", d)
    check(d.get("undo_steps_added") == 1, "one undo step for the drag", d)
    check(d.get("previews", 0) >= 3, "it ran while dragging (%s runs)" % d.get("previews"), d)
    w1 = length_of(m, block)
    check(w1 and abs(w1 - 1500) < 1e-6, "the same id, now %.0f wide (was %.0f)" % (w1 or 0, w0 or 0))
    ui(action="shot", path=os.path.join(shots, "genslider_panel_after.png"))
    ui(action="shot", what="window", path=os.path.join(shots, "genslider_window_after.png"))
    view_shot(m, os.path.join(shots, "genslider_view_after.png"))
    t, e = call(m, "get_history", kind="actions")
    lines = [l[5:] if l.startswith("[AI] ") else l for l in t.splitlines()]
    rg = [l for l in lines if "RunGenerator Id=%d" % block in l]
    check(len(rg) == 1 and "width=1500" in rg[0], "one RunGenerator line for the drag", rg or t[-1200:])

    # ---- 3: as a slow generator: shown while dragging, run on release
    ui(action="live_below", seconds=0)
    d = ui(action="drag", param="height", values=[400, 500, 600])
    print("     slow drag: " + json.dumps(d)[:600])
    check(d.get("ok") and not d.get("live") and d.get("ran") and d.get("previews") == 0 and d.get("undo_steps_added") == 1,
          "slow: nothing ran while dragging, one run on release", d)
    ui(action="live_below", seconds=0.2)
    sz = size_of(m, block)
    check(sz and abs(sz[0] - 1500) < 1e-6 and abs(sz[2] - 600) < 1e-6, "the block is 1500 wide, 600 high", sz)
    # ---- undo takes each drag back whole
    call(m, "undo")
    sz = size_of(m, block)
    check(sz and abs(sz[0] - 1500) < 1e-6 and abs(sz[2] - 300) < 1e-6, "undo: the slow drag taken back (300 high, still 1500 wide)", sz)
    call(m, "undo")
    sz = size_of(m, block)
    check(sz and abs(sz[0] - 600) < 1e-6, "undo: the live drag taken back whole (600 wide)", sz)

    # ---- 4: the SectionCage half body
    t, e = call(m, "run_code", generator="HalfBody", about="a car-like half body from its sizes", code=BODY)
    n = re.search(r"made 1 object\(s\): (\d+)", t)
    cage = int(n.group(1)) if n else None
    check(not e and cage, "run_code generator=HalfBody saved and ran it", t[:600])
    call(m, "select", ids=[cage])
    s = ui(action="show")
    print("     HalfBody: " + s.get("status", ""))
    check(s.get("generator") == "HalfBody" and s.get("object") == cage, "the panel follows the selection to the cage", s)
    ui(action="shot", path=os.path.join(shots, "genslider_halfbody_before.png"))
    view_shot(m, os.path.join(shots, "genslider_halfbody_view_before.png"))
    l0 = length_of(m, cage)
    d = ui(action="drag", param="length", values=[4800, 5203, 5600])
    print("     cage drag: " + json.dumps(d)[:600])
    check(d.get("ok") and d.get("ran") and d.get("undo_steps_added") == 1 and d.get("shown") == [4800, 5200, 5600],
          "the cage's length dragged to 5600: one step (%s)" % ("live, %s runs" % d.get("previews") if d.get("live") or d.get("previews") else "on release"), d)
    l1 = length_of(m, cage)
    check(l1 and abs(l1 - 0.96 * 5600) < 2, "the same cage, now %.0f long (was %.0f)" % (l1 or 0, l0 or 0))
    ui(action="shot", path=os.path.join(shots, "genslider_halfbody_after.png"))
    view_shot(m, os.path.join(shots, "genslider_halfbody_view_after.png"))

    call(m, "undo")  # the cage's drag, whole
    l2 = length_of(m, cage)
    check(l2 and l0 and abs(l2 - l0) < 1, "undo: the cage back to %.0f" % (l2 or 0))
finally:
    m.close()
    inst.quit()
    shutil.rmtree(scratch, ignore_errors=True)

print("%d calls; %s" % (calls, "all passed" if not failed else "%d FAILED" % failed))
print("pictures in " + shots)
sys.exit(1 if failed else 0)
