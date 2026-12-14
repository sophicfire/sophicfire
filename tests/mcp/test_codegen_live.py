# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card CODEGEN (docs/commands/code_generators.md): code generators as an AI client uses them, live in test instances of
their own (socket /tmp/fcodegen.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never
touched), one at a time:
  1. Full: run_code generator=HalfBody saves a script that writes one SectionCage line from length / width / height and runs
     it; a reference sphere; three edges creased; FitBase to the sphere; set_history_value length 4500 -> 4200: the same
     id, the creases and the fit made again, check base_surface runs; the RunGenerator lines on the actions page; the model
     saved (save_as, in the scratch folder).
  2. Full, the same settings, the saved model opened at start: the generator and its run came with it; the replay of the
     actions page's lines in a new document makes the same cage.
  3. Modeling, the same settings: set_history_value re-runs (trusted, unchanged); RunGenerator Name= and saving a
     generator are refused (they need Full).
  4. Full, fresh settings (another Sophicfire): the model's script is not trusted here; headless, nobody to ask: refused.
    python3 tests/mcp/test_codegen_live.py [app] [scratch folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dncodegen-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fcodegen.sock"
failed = 0
calls = 0

BODY = r"""// A car-like half body: 6 stations along x, 7 points each from the roof's centre round to the floor's centre.
// @param length number 4500 min=3000 max=6000 step=10 overall length along x
// @param width number 2000 min=1400 max=2600 overall width (both sides)
// @param height number 1400 min=1000 max=2000 roof height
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
dn.command('SectionCage Axis=X Mirror=Yes Cap=Both Crease=shoulder@p2 Table=' + table);
"""


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


def session(settings, tier, extra_args=()):
    inst = evallib.Instance(app, sock, settings, tier=tier, headless=True)
    inst.extra_args = list(extra_args)
    inst.start(timeout=60)
    return inst, evallib.Mcp(app, sock, settings)


def call(m, tool, **args):
    global calls
    calls += 1
    return m.call(tool, args)


def size_of(m, oid):
    """The object's bounding box size [x, y, z] (run_code's dn.get: Modeling, read only)."""
    t, e = call(m, "run_code", code="return dn.get(%d).size;" % oid, dry_run=True)
    nums = re.findall(r"-?\d+(?:\.\d+)?", t.split("returned", 1)[-1]) if "returned" in t else re.findall(r"\[(-?[\d.]+), (-?[\d.]+), (-?[\d.]+)\]", t)
    try:
        if nums and isinstance(nums[0], tuple):
            return [float(x) for x in nums[0]]
        return [float(x) for x in nums[:3]]
    except ValueError:
        return None


def creased(m, oid):
    t, e = call(m, "select_parts", id=oid, kind="edges", where={"creased": True})
    call(m, "select_parts", id=oid, mode="none", edges=[])
    n = re.search(r"(\d+) edges?", t)
    return int(n.group(1)) if n else -1, t


def shot(m, path, view="Perspective"):
    """A screenshot of one view, written to the scratch folder (the image content of the answer)."""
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


def made_id(text):
    n = re.search(r"made 1 object\(s\): (\d+)", text)
    return int(n.group(1)) if n else None


settings1 = os.path.join(scratch, "s1")
model = os.path.join(settings1, "codegen_body.3dm")  # a headless instance writes without asking only in its own folder
shots = os.path.join(scratch, "shots")
os.makedirs(shots, exist_ok=True)
cage = None
try:
    # ---- 1: save, run, crease, fit, re-run ----------------------------------------------------------------------------
    inst, m = session(settings1, "Full")
    try:
        t, e = call(m, "run_code", generator="HalfBody", about="a car-like half body from its sizes", code=BODY)
        cage = made_id(t)
        check(not e and "Saved generator HalfBody" in t and cage is not None, "run_code generator=HalfBody saved and ran it", t)
        t, e = call(m, "get_object", id=cage)
        check('"generator"' in t and "HalfBody" in t and "set_history_value" in t, "get_object: made_by.generator with its values", t[:1500])
        size0 = size_of(m, cage)
        check(size0 and abs(size0[0] - 0.96 * 4500) < 2 and 1900 < size0[1] <= 2001, "the cage is 4320 long, about 2000 wide (the limit surface)", size0)
        n0, _ = creased(m, cage)
        t, e = call(m, "run_command", command="Sphere 2200,0,700 1100")
        ids = [int(x) for x in re.findall(r'"id":\s*(\d+)', call(m, "get_scene")[0])]
        ref = max(i for i in ids if i != cage) if len(ids) > 1 else None
        check(ref is not None, "a reference sphere", ids)
        t, e = call(m, "select_parts", id=cage, edges=[40, 41, 42])
        t, e = call(m, "run_command", command="Crease")
        n1, t1 = creased(m, cage)
        check(not e and n1 > n0, "three edges creased (%d -> %d creased edges)" % (n0, n1), t1)
        call(m, "select", ids=[cage])
        t, e = call(m, "run_command", command="FitBase Target=%d Iterations=6 KeepCreases=Yes" % ref)
        check(not e, "FitBase to the sphere", t)
        size_fit = size_of(m, cage)
        shot(m, os.path.join(shots, "1_fitted.png"))
        t, e = call(m, "set_history_value", id=cage, key="length", value=4200)
        print("     set_history_value: " + t[:900])
        check(not e and "keeping their ids" in t and "2 step(s)" in t, "set_history_value length 4200: in place, the 2 steps run again", t)
        size1 = size_of(m, cage)
        check(size1 and size_fit and size1[0] < size_fit[0] - 50, "it is shorter (%s -> %s)" % (size_fit, size1))
        n2, t2 = creased(m, cage)
        check(n2 == n1, "the creases are kept (%d, before %d)" % (n2, n1), t2)
        t, e = call(m, "check", checks=["base_surface"], ids=[cage])
        check(not e and "base_surface" in t, "check base_surface runs on the re-made cage", t[:800])
        shot(m, os.path.join(shots, "2_rerun_4200.png"))
        t, e = call(m, "get_history", kind="actions")
        acts = [l[5:] if l.startswith("[AI] ") else l for l in t.splitlines()]
        lines = [l for l in acts if l.startswith("RunGenerator")]
        check(any(l.startswith("RunGenerator Name=HalfBody length=4500") for l in lines) and
              any(l.startswith("RunGenerator Id=%d length=4200" % cage) for l in lines), "the actions page has both RunGenerator lines", t[-1500:])
        actions = acts
        t, e = call(m, "save_as", path=model)
        check(os.path.exists(model), "saved as the scratch 3dm", t)
    finally:
        m.close()
        inst.quit()

    # ---- 2: reopened (same settings) ----------------------------------------------------------------------------------
    inst, m = session(settings1, "Full", [model])
    try:
        t, e = call(m, "run_code", generator="HalfBody")
        check(not e and "Runs:" in t and "length=4200" in t, "reopened: the generator and its run came with the model", t[:800])
        t, e = call(m, "get_object", id=cage)
        check('"generator"' in t and "4200" in t, "reopened: the cage still knows its generator and values", t[:600])
        # The actions page's lines replayed in this session (the script from the reopened 3dm), the ids the first session
        # had mapped to the ones this replay makes.
        ids_now = lambda: set(int(x) for x in re.findall(r'"id":\s*(\d+)', call(m, "get_scene")[0]))
        # The objects the model came with taken away first (the replay picks by name, as the user's own lines do).
        call(m, "run_command", command="SelAll")
        call(m, "run_command", command="Delete")
        mapping, errors, new_cage = {}, [], None
        for line in actions:
            if not line.startswith(("RunGenerator", "Sphere", "SelID", "SelNone", "SelName", "Crease", "FitBase")):
                continue
            for old, new in mapping.items():
                line = re.sub(r"#%d/" % old, "#%d/" % new, line)
                line = re.sub(r"(Target|Id)=%d\b" % old, r"\g<1>=%d" % new, line)
            before = ids_now()
            t, e = call(m, "run_command", command=line)
            if e or "error" in t[:200].lower():
                errors.append(line[:80] + ": " + t[:200])
            made = sorted(ids_now() - before)
            if made and line.startswith("RunGenerator Name="):
                mapping[cage], new_cage = made[0], made[0]
            elif made and line.startswith("Sphere"):
                mapping[ref] = made[0]
        check(not errors and new_cage, "the recorded lines replayed (%d ids mapped)" % len(mapping), errors)
        size_r = size_of(m, new_cage) if new_cage else None
        check(size_r and size1 and all(abs(a - b) < 1 for a, b in zip(size_r, size1)), "the replayed cage is the re-run's (%s, was %s)" % (size_r, size1))
        n_r, _ = creased(m, new_cage) if new_cage else (-1, "")
        check(n_r == n2, "the replay's creases (%d, was %d)" % (n_r, n2))
        shot(m, os.path.join(shots, "3_reopened_replayed.png"))
    finally:
        m.close()
        inst.quit()

    # ---- 3: Modeling ---------------------------------------------------------------------------------------------------
    inst, m = session(settings1, "Modeling", [model])
    try:
        t, e = call(m, "set_history_value", id=cage, key="width", value=1900)
        check(not e and "keeping their ids" in t, "Modeling: set_history_value re-runs a trusted generator", t[:800])
        t, e = call(m, "run_command", command="RunGenerator Name=HalfBody length=4000")
        check(e or "needs Full" in t, "Modeling: RunGenerator Name= refused (needs Full)", t[:600])
        t, e = call(m, "run_code", generator="Other", code="dn.box([0,0,0],[1,1,1]);")
        check(e and "needs Full" in t, "Modeling: saving a generator refused", t[:600])
    finally:
        m.close()
        inst.quit()

    # ---- 4: another Sophicfire (fresh settings): asked first; headless means no ----------------------------------------
    inst, m = session(os.path.join(scratch, "s4"), "Full", [model])
    try:
        t, e = call(m, "set_history_value", id=cage, key="length", value=4000)
        check(e and ("nobody is here" in t or "not allowed" in t or "did not allow" in t), "a model from elsewhere: not run without a yes", t[:800])
        sizes = call(m, "run_code", code="return dn.get(%d).size;" % cage, dry_run=True)[0]
        check("4000" not in sizes.split("returned", 1)[-1][:40], "nothing re-made", sizes[:300])
    finally:
        m.close()
        inst.quit()
finally:
    print("calls: %d; screenshots in %s" % (calls, shots))
    print("FAILED %d" % failed if failed else "ALL PASSED")
sys.exit(1 if failed else 0)
