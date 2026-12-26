# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card SCULPT-AI-D (docs/commands/sculpt_ai.md, section 5), live, in a headless test instance of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched):

- the check tool lists volume_diff and the cell argument;
- a ball of radius 10 marked as the reference, the same ball moved 2 along x as the clay:
  check deviation way="both" (and with the ids alone) says where the clay has too much (outside the reference, 55% of its area, the largest 2 on
  the far side) and too little (45%, the largest 2 on the near side), each way;
  check volume_diff (no against: the model's references) gives the two volumes (the two caps, about 626 each of the
  ball's 4,189: 15%), one place a side, where each lies and how thick;
- the same with the clay a smaller ball inside the reference: nothing too much, the shell too little;
- both checks change nothing (the model's revision as it was).

    python3 tests/mcp/test_sculpt_signed_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder]
"""
import json
import math
import os
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dnsigned-")
os.makedirs(scratch, exist_ok=True)
sockdir = tempfile.mkdtemp(prefix="dnsg-", dir="/tmp")  # short: a socket path has a length limit
sock = os.path.join(sockdir, "s.sock")
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:2500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


def result_of(text, name):
    """The row of check `name` in the check tool's answer (its results come one a line, each a JSON object)."""
    for line in text.splitlines():
        line = line.strip()
        if not line.startswith("{"):
            continue
        try:
            j = json.loads(line)
        except ValueError:
            continue
        if j.get("check") == name:
            return j
    return None


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=True).start()
mcp = None
try:
    mcp = evallib.Mcp(app, sock, scratch)
    call = mcp.call
    t, err = call("describe_tool", {"name": "check"})
    check(not err and "volume_diff" in t and "too_much" in t and "cell" in t, "describe_tool check: volume_diff, the sides and cell are there", t[:800])

    def state():
        return json.loads(call("get_state", {})[0])

    t, err = call("run_command", {"command": "MeshSphere VerticalFaces=40 AroundFaces=80 0,0,0 10"})
    check(not err, "the reference ball", t)
    call("select", {"ids": [1]})
    t, err = call("run_command", {"command": "SetReference"})
    check(not err, "SetReference", t)
    t, err = call("run_command", {"command": "MeshSphere VerticalFaces=40 AroundFaces=80 2,0,0 10"})
    check(not err, "the clay: the same ball moved 2 along x", t)
    rev = state().get("revision")

    t, err = call("check", {"checks": ["deviation"], "ids": [2], "way": "both"})
    print("  deviation ->", t[:1600].replace("\n", " | "))
    r = result_of(t, "deviation")
    check(not err and r is not None, "check deviation way=both answers", t[:600])
    if r:
        to, back = r.get("ids_to_against", {}), r.get("against_to_ids", {})
        more, less = to.get("too_much", {}), to.get("too_little", {})
        check(abs(more.get("share", 0) - 0.55) < 0.02 and abs(less.get("share", 0) - 0.45) < 0.02,
              "the clay outside the reference over 55%% of its area, inside over 45%% (%s, %s)" % (more.get("share"), less.get("share")), to)
        check(abs(more.get("max", 0) - 2) < 0.05 and more.get("max_at", [0])[0] > 11.5, "too much: the largest 2, on the far side (%s at %s)" % (more.get("max"), more.get("max_at")))
        check(abs(less.get("max", 0) - 2) < 0.05 and less.get("max_at", [0])[0] < -7.5, "too little: the largest 2, on the near side (%s at %s)" % (less.get("max"), less.get("max_at")))
        check(to.get("signed_mean", 0) > 0 and "winding" in to.get("sides_by", ""), "signed mean above 0, sides by the winding number", to.get("sides_by"))
        check(abs(back.get("too_much", {}).get("share", 0) - 0.45) < 0.02 and abs(back.get("too_little", {}).get("share", 0) - 0.55) < 0.02,
              "from the reference: 45% of it lies inside the clay (too much there), 55% outside", back)
    check("too much (the ids outside the reference) over 55%" in t and "too little (inside it) over 45%" in t, "the summary says both sides in words", t[:900])

    t, err = call("check", {"checks": ["deviation"], "ids": [2]})
    r = result_of(t, "deviation")
    check(not err and r is not None and "too_much" in r.get("ids_to_against", {}) and "the model's references" in r.get("summary", ""),
          "ids alone: measured against the model's reference, with the sides", t[:500])

    t, err = call("check", {"checks": ["volume_diff"], "ids": [2]})
    print("  volume_diff ->", t[:2000].replace("\n", " | "))
    r = result_of(t, "volume_diff")
    check(not err and r is not None and r.get("against") == [1], "check volume_diff answers, against the model's reference", t[:600])
    cap = 4.0 / 3.0 * math.pi * 1000 - math.pi * 42 * 18 * 18 / 12.0  # the ball less the lens two balls 2 apart share
    if r:
        more, less = r.get("too_much", {}), r.get("too_little", {})
        check(abs(more.get("volume", 0) - cap) < 0.06 * cap and abs(less.get("volume", 0) - cap) < 0.06 * cap,
              "too much and too little about %.0f each (%s, %s)" % (cap, more.get("volume"), less.get("volume")), r)
        check(more.get("places") == 1 and less.get("places") == 1, "one place a side", r)
        check(abs(more.get("share_of_against", 0) - 0.15) < 0.02, "15%% of the reference (%s)" % more.get("share_of_against"))
        places = r.get("places", [])
        check(len(places) == 2 and all(("centre" in p and "size" in p and "thick" in p and "deepest_at" in p) for p in places), "each place has centre, size, thickness and deepest point", places)
        for p in places:
            far = p["kind"] == "too_much"
            check((p["centre"][0] > 5) == far and abs(p["thick"] - 2) < 0.35 and (p["deepest_at"][0] > 10) == far,
                  "%s: round x %.2f, up to %.2f thick at x %.2f" % (p["kind"], p["centre"][0], p["thick"], p["deepest_at"][0]), p)
        check("cells of" in r.get("accuracy", ""), "the accuracy is said", r.get("accuracy"))
    check("too much (the ids fill, the reference does not)" in t, "the summary says it in words", t[:900])

    t, err = call("check", {"checks": ["volume_diff"], "ids": [2], "against": [1], "cell": 0.5})
    r2 = result_of(t, "volume_diff")
    check(not err and r2 is not None and r2.get("cell") == 0.5, "cell=0.5 is taken", t[:500])

    # A smaller ball inside the reference: nothing too much, the shell between them too little.
    t, err = call("run_command", {"command": "MeshSphere VerticalFaces=40 AroundFaces=80 0,0,0 9"})
    rev = state().get("revision")
    t, err = call("check", {"checks": ["deviation", "volume_diff"], "ids": [3], "way": "to"})
    print("  smaller ->", t[:1500].replace("\n", " | "))
    d, v = result_of(t, "deviation"), result_of(t, "volume_diff")
    check(not err and d is not None and v is not None, "both checks in one call", t[:600])
    if d and v:
        to = d.get("ids_to_against", {})
        check(to.get("too_little", {}).get("share", 0) > 0.999 and to.get("too_much", {}).get("share", 1) < 0.001 and abs(to.get("signed_mean", 0) + 1) < 0.03,
              "the smaller ball: inside everywhere, signed mean -1 (%s)" % to.get("signed_mean"), to)
        shell = 4.0 / 3.0 * math.pi * (1000 - 729)
        check(v["too_much"]["volume"] == 0 and abs(v["too_little"]["volume"] - shell) < 0.05 * shell,
              "by volume: nothing too much, the shell too little (%s; the shell is %.0f)" % (v["too_little"]["volume"], shell), v)
    check(state().get("revision") == rev, "the checks changed nothing")

    t, err = call("check", {"checks": ["volume_diff"], "ids": [1]})
    check("volume_diff" in t and ("give against" in t or "all in against" in t or "SetReference" in t), "the reference against itself is refused in words", t[:400])
finally:
    if mcp:
        mcp.close()
    inst.quit()
    inst.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
