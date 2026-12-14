# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 47F (docs/commands/tracery.md section 17): scoring an AI client that rebuilds tracery from a picture.

A fresh agent is shown a picture of one of our own tracery designs (a screenshot of its bars from the Top view, nothing
else: no construction, no names, no numbers) and rebuilds it through MCP in a test instance; the design it was made
from is the answer. The score reads both as construction step graphs and compares:
  - symmetry: the rotation order (and whether there are mirrors) of the centre lines, as relations measures them;
  - radius ratios: every circle radius of the centre lines over the largest, each of the answer's matched to the nearest
    of the rebuild's (mean error);
  - tangency: of the rebuild's touch and tangent steps, how many hold;
  - deviation: the centre lines' sample points, both normalised to the size of their own outline, the mean and the
    largest distance from one set to the other (as a part of the size);
  - calls: how many MCP calls the agent made.

Subcommands (one test instance at a time; never the user's Sophicfire: its own socket, scratch settings and Claude
Desktop config; a watchdog kills it above 1.5 GB or after 90 s with no call):
  serve    [--app APP] [--sock S] [--scratch DIR]          start the instance and keep it until it idles out
  prepare  --dir DIR [--sock S]                            make each case, screenshot it, keep the answer, delete it
  call     --dir DIR --agent NAME TOOL ['{json args}']    one MCP call for an agent (logged and counted)
  done     --dir DIR --case CASE --name NAME              keep the agent's rebuild (its graph and relations)
  score    --dir DIR                                       the table

DIR holds images/ (shown to agents), answers/ (never shown), results/ and logs/.
"""
import argparse
import base64
import json
import math
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import evallib  # noqa: E402

SOCK = "/tmp/sf47f.sock"
LIMIT_MB, IDLE_S = 1500, 90

# Our own examples (core/TraceryMotifs: motifExample); each made as a design at the origin.
CASES = {
    "circles6": {"example": "circles6"},
    "quatrefoil": {"frame": "circle", "motif": "foils", "count": 4, "size": 100, "bar": 6, "cusps": True},
    "window": {"example": "window"},
}


def heartbeat_path(sock):
    return sock + ".beat"


def beat(sock):
    with open(heartbeat_path(sock), "w") as f:
        f.write(str(time.time()))


# ---------------------------------------------------------------------------------------------------- serve
def serve(a):
    scratch = a.scratch or tempfile.mkdtemp(prefix="sf47f-")
    inst = evallib.Instance(a.app, a.sock, scratch, tier="Modeling").start()
    with open(a.sock + ".scratch", "w") as f:
        f.write(scratch)
    beat(a.sock)
    peak = 0.0
    print("serving pid %d on %s (scratch %s)" % (inst.proc.pid, a.sock, scratch), flush=True)
    try:
        while inst.proc.poll() is None:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError):
                mb = 0.0
            peak = max(peak, mb)
            try:
                idle = time.time() - float(open(heartbeat_path(a.sock)).read().strip())
            except (OSError, ValueError):
                idle = 0
            if mb > LIMIT_MB or idle > a.idle:
                print("stopping: %s" % ("%.0f MB" % mb if mb > LIMIT_MB else "idle %.0f s" % idle), flush=True)
                inst.proc.kill()
                break
            time.sleep(0.5)
    finally:
        inst.stop()
        for p in (a.sock, heartbeat_path(a.sock), a.sock + ".scratch"):
            try:
                os.remove(p)
            except OSError:
                pass
        print("peak %.0f MB" % peak, flush=True)


def ensure_served(app, sock, scratch=None):
    """The test instance, started (detached, with its watchdog) when none answers; one at a time. A model left idle for
    90 s is gone: whatever was built in it is lost, and the caller is told so."""
    if os.path.exists(sock + ".scratch"):
        return False
    log = open(os.path.join(tempfile.gettempdir(), "sf47f-serve.log"), "a")
    args = [sys.executable, os.path.abspath(__file__), "serve", "--app", app, "--sock", sock]
    if scratch:
        args += ["--scratch", scratch]
    subprocess.Popen(args, stdout=log, stderr=log, start_new_session=True)
    end = time.time() + 40
    while time.time() < end and not os.path.exists(sock + ".scratch"):
        time.sleep(0.3)
    time.sleep(0.5)
    return True


def scratch_of(sock):
    try:
        return open(sock + ".scratch").read().strip()
    except OSError:
        raise SystemExit("No test instance on %s: start one with `tracery_rebuild.py serve` first." % sock)


def mcp_call(app, sock, tool, args, timeout=120):
    beat(sock)
    m = evallib.Mcp(app, sock, scratch_of(sock))
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=timeout)
    finally:
        m.close()
        beat(sock)
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    images = [c for c in res.get("content", []) if c.get("type") == "image"]
    return text or json.dumps(r)[:3000], res.get("isError", False), images


def code(app, sock, src):
    t, err, _ = mcp_call(app, sock, "run_code", {"code": src})
    for line in t.splitlines():
        if line.strip().startswith("returned:"):
            try:
                return json.loads(line.strip()[len("returned:"):].strip()), t
            except ValueError:
                break
    return None, t


def ctl(sock, req, timeout=60):
    beat(sock)
    return evallib.ask(sock, req, timeout=timeout)


# ---------------------------------------------------------------------------------------------------- prepare
def prepare(a):
    ensure_served(a.app, a.sock)
    for sub in ("images", "answers", "results", "logs"):
        os.makedirs(os.path.join(a.dir, sub), exist_ok=True)
    for case, spec in CASES.items():
        name = "Src_" + case
        g, t = code(a.app, a.sock, "const r = dn.tracery.design(%s, '%s');\nreturn {name: r.name, bars: r.bars};" % (json.dumps(spec), name))
        if not g:
            print("FAIL %s: %s" % (case, t[:500]))
            continue
        # the answer: its graph worked out and its relations
        ans, t = code(a.app, a.sock, "const g = dn.tracery.get('%s'); const r = dn.tracery.relations('%s'); delete r.tangency.steps;\nreturn {get: {products: g.products.filter(p => p.name.indexOf('c_') !== 0)}, relations: r};" % (name, name))
        with open(os.path.join(a.dir, "answers", case + ".json"), "w") as f:
            json.dump(ans, f)
        # the picture: the bars alone, seen from straight above (the construction and centre lines hidden), shaded
        box, t = code(a.app, a.sock, "const g = dn.tracery.get('%s');\n"
                                     "dn.hide(g.objects.map(o => o.id));\n"
                                     "return dn.bbox([g.bars]);" % name)
        if box:
            lo, hi = box["min"], box["max"]
            c = [(lo[k] + hi[k]) / 2 for k in range(3)]
            size = max(hi[0] - lo[0], hi[1] - lo[1])
            dist = 0.62 * size / math.tan(math.atan(12 / 50.0))
            mcp_call(a.app, a.sock, "set_camera", {"view": "Perspective", "eye": [c[0], c[1] - dist * 0.001, c[2] + dist], "target": c, "lens": 50})
            mcp_call(a.app, a.sock, "run_command", {"command": "SetDisplayMode Shaded"})
            r = ctl(a.sock, {"cmd": "screenshot", "view": "Perspective"})
            if r.get("ok") and r.get("png"):
                with open(os.path.join(a.dir, "images", case + ".png"), "wb") as f:
                    f.write(base64.b64decode(r["png"]))
        else:
            print("no picture for %s: %s" % (case, t[:300]))
        # gone again, so the agent cannot read the answer from the model
        code(a.app, a.sock, "dn.tracery.delete('%s'); return 1;" % name)
        mcp_call(a.app, a.sock, "run_command", {"command": "Show"})
        print("prepared %s" % case)


# ---------------------------------------------------------------------------------------------------- call / done
def call(a):
    args = json.loads(a.args) if a.args else {}
    os.makedirs(os.path.join(a.dir, "logs"), exist_ok=True)
    if ensure_served(a.app, a.sock):
        print("(a new test instance was started: the model is empty; anything built before 90 s without a call is gone)")
    with open(os.path.join(a.dir, "logs", a.agent + ".jsonl"), "a") as f:
        f.write(json.dumps({"t": time.time(), "tool": a.tool, "args": args}) + "\n")
    text, err, images = mcp_call(a.app, a.sock, a.tool, args)
    for k, im in enumerate(images):  # a screenshot: kept as a file the agent can look at
        p = os.path.join(a.dir, "logs", "%s_%d_%d.png" % (a.agent, int(time.time()), k))
        with open(p, "wb") as f:
            f.write(base64.b64decode(im.get("data", "")))
        text += "\n[image written to %s]" % p
    print(("ERROR: " if err else "") + text)


def done(a):
    os.makedirs(os.path.join(a.dir, "results"), exist_ok=True)
    g, t = code(a.app, a.sock, "const g = dn.tracery.get('%s'); const r = dn.tracery.relations('%s'); delete r.tangency.steps;\nreturn {get: {products: g.products.filter(p => p.name.indexOf('c_') !== 0)}, relations: r};" % (a.name, a.name))
    if not g:
        raise SystemExit("could not read %s: %s" % (a.name, t[:600]))
    g["agent"] = a.agent
    with open(os.path.join(a.dir, "results", a.case + ".json"), "w") as f:
        json.dump(g, f)
    print("kept %s for %s" % (a.name, a.case))


# ---------------------------------------------------------------------------------------------------- score
def centre_lines(get):
    out = []
    for p in get.get("products", []):
        if p.get("name", "").startswith("c_"):
            continue
        for c in p.get("curves", []):
            if "/o" in c.get("key", ""):
                continue
            out.append(c)
    return out


def samples(curves, n=24):
    pts = []
    for c in curves:
        k = c.get("kind")
        if k in ("arc", "circle"):
            cx, cy = c["centre"]
            r = c["radius"]
            a0 = math.radians(c.get("start_deg", 0))
            sw = math.radians(c.get("sweep_deg", 360)) if k == "arc" else 2 * math.pi
            for i in range(n + 1):
                t = a0 + sw * i / n
                pts.append((cx + r * math.cos(t), cy + r * math.sin(t)))
        elif k == "segment":
            (x0, y0), (x1, y1) = c["from"], c["to"]
            for i in range(n + 1):
                pts.append((x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n))
    return pts


def normalised(pts):
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
    size = max(max(xs) - min(xs), max(ys) - min(ys)) or 1
    return [((x - cx) / size, (y - cy) / size) for x, y in pts]


def one_way(a, b):
    ds = []
    for p in a:
        ds.append(min(math.hypot(p[0] - q[0], p[1] - q[1]) for q in b))
    return ds


def ratios(curves):
    rs = sorted({round(c["radius"], 6) for c in curves if c.get("kind") in ("arc", "circle")})
    if not rs:
        return []
    top = rs[-1]
    return sorted({round(r / top, 4) for r in rs})


def score(a):
    rows = []
    for case in CASES:
        ap, rp = os.path.join(a.dir, "answers", case + ".json"), os.path.join(a.dir, "results", case + ".json")
        if not os.path.exists(ap):
            continue
        ans = json.load(open(ap))
        if not os.path.exists(rp):
            rows.append({"case": case, "rebuilt": False})
            continue
        res = json.load(open(rp))
        agent = res.get("agent", case)
        calls = 0
        lp = os.path.join(a.dir, "logs", agent + ".jsonl")
        if os.path.exists(lp):
            calls = sum(1 for line in open(lp) if line.strip())
        ac, rc = centre_lines(ans["get"]), centre_lines(res["get"])
        sa, sr = ans["relations"]["symmetry"], res["relations"]["symmetry"]
        sym_ok = sa["order"] == sr["order"] and (sa["mirrors"] > 0) == (sr["mirrors"] > 0)
        ra, rr = ratios(ac), ratios(rc)
        rerr = sum(min(abs(x - y) for y in rr) for x in ra) / len(ra) if ra and rr else 1.0
        tg = res["relations"]["tangency"]
        tang = tg["holding"] / tg["count"] if tg["count"] else 1.0
        pa, pr = normalised(samples(ac)), normalised(samples(rc)) if rc else []
        if pr:
            d = one_way(pa, pr) + one_way(pr, pa)
            dev_mean, dev_max = sum(d) / len(d), max(d)
        else:
            dev_mean = dev_max = 1.0
        # one number: symmetry 25, ratios 25 (full at 0, none at 0.1), tangency 20, deviation 30 (full at 0, none at 5 %)
        total = 25 * sym_ok + 25 * max(0.0, 1 - rerr / 0.1) + 20 * tang + 30 * max(0.0, 1 - dev_mean / 0.05)
        rows.append({"case": case, "rebuilt": True, "symmetry": "C%d%s vs C%d%s" % (sr["order"], "m" if sr["mirrors"] else "", sa["order"], "m" if sa["mirrors"] else ""),
                     "symmetry_ok": sym_ok, "ratio_error": round(rerr, 4), "ratios_answer": ra, "ratios_rebuild": rr,
                     "tangency": "%d/%d" % (tg["holding"], tg["count"]), "deviation_mean_pct": round(100 * dev_mean, 2),
                     "deviation_max_pct": round(100 * dev_max, 2), "calls": calls, "score": round(total, 1)})
    print(json.dumps(rows, indent=1))
    with open(os.path.join(a.dir, "scores.json"), "w") as f:
        json.dump(rows, f, indent=1)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", choices=["serve", "prepare", "call", "done", "score"])
    p.add_argument("tool", nargs="?")
    p.add_argument("args", nargs="?")
    p.add_argument("--app", default=evallib.default_app())
    p.add_argument("--sock", default=SOCK)
    p.add_argument("--scratch")
    p.add_argument("--dir")
    p.add_argument("--agent", default="agent")
    p.add_argument("--case")
    p.add_argument("--name")
    p.add_argument("--idle", type=float, default=IDLE_S)
    a = p.parse_args()
    if a.what != "serve" and not a.dir:
        raise SystemExit("--dir is needed")
    {"serve": serve, "prepare": prepare, "call": call, "done": done, "score": score}[a.what](a)


if __name__ == "__main__":
    main()
