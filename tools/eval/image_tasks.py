#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 35L-D (docs/commands/ai_modeling_logic.md): make the reference images of the image tasks from DNURBS's own
models. For each task: a fresh test instance, the task's reference build (the original), its construction curves
hidden, the camera set (the task's `image.camera`, else from the front right and above, framing the model), DNURBS's own
screenshot of that viewport scaled to at most 800 pixels wide (macOS sips), and points spread over the original's
surfaces (the judge's deviation). Writes data/mcp/eval/images/<id>.png and <id>.points.json, and the task's
`image.camera` and `image.original` (size, masses, holes, openings).

  image_tasks.py --render TASK [TASK ...] | --render --all
  image_tasks.py --list
"""
import argparse
import base64
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import evallib as ev  # noqa: E402
import evallib_image as im  # noqa: E402
import reference as refrun  # noqa: E402

POINTS = 2000


def default_camera(box, direction=(1.0, -1.6, 0.9), lens=50):
    d = math.sqrt(sum(c * c for c in direction))
    diag = math.sqrt(sum(s * s for s in box["size"]))
    dist = 2.0 * diag
    t = box["center"]
    eye = [t[i] + direction[i] / d * dist for i in range(3)]
    return {"eye": [round(v, 3) for v in eye], "target": [round(v, 3) for v in t], "lens": lens}


def render(task, app, scratch_root, sock=None):
    scratch = tempfile.mkdtemp(prefix=task["id"][:20] + "-", dir=scratch_root)
    # Card 59E-2: the test instance's own short socket in /tmp, never the user's support folder.
    sock = sock or "/tmp/sfimg-%d.sock" % os.getpid()
    inst = ev.Instance(app, sock, scratch).start()
    log = []
    try:
        mcp = ev.Mcp(app, sock, scratch)
        try:
            refrun.play(mcp, inst, task.get("setup", []) + task["reference"], log)
            snap = ev.snapshot(sock)
            solids = im._solid_objs(snap["objects"])
            box = im._box(solids)
            if box is None:
                raise SystemExit("%s: the reference build made no solids:\n%s" % (task["id"], "\n".join(log)))
            curves = [o["id"] for o in snap["objects"] if ev.kind_matches(o.get("kind"), "curve") or (o.get("kind") or "").lower() in ("point", "pointcloud")]
            if curves:
                mcp.call("select", {"ids": curves})
                mcp.call("run_command", {"command": "Hide"})
            if any(isinstance(s, dict) and s.get("tool") == "nodes" for s in task["reference"]):
                for n in range(1, 41):  # the node graph's preview off: only the baked model in the picture
                    ev.ask(sock, {"cmd": "nodes", "op": "preview", "id": n, "on": False})
            mcp.call("run_command", {"command": "SelNone"})
            view = task["image"].get("view", "Perspective")
            cam = task["image"].get("camera") or default_camera(box)
            text, err = mcp.call("set_camera", dict(cam, view=view))
            if err:
                raise SystemExit("%s: set_camera: %s" % (task["id"], text))
            shot = ev.ask(sock, {"cmd": "screenshot", "view": view})
            if not shot.get("ok"):
                raise SystemExit("%s: screenshot: %s" % (task["id"], shot.get("error")))
            os.makedirs(ev.IMAGES, exist_ok=True)
            png = os.path.join(ev.IMAGES, task["id"] + ".png")
            with open(png, "wb") as f:
                f.write(base64.b64decode(shot["png"]))
            subprocess.run(["sips", "-Z", "800", png], check=True, capture_output=True)
            r = ev.ask(sock, {"cmd": "check", "ids": [o["id"] for o in solids], "sample": POINTS}, timeout=300)
            pts = next((x.get("points") for x in r.get("results", []) if x.get("check") == "sample"), None) if r.get("ok") else None
            if not pts:
                raise SystemExit("%s: no sample points: %s" % (task["id"], r.get("error")))
            with open(os.path.join(ev.IMAGES, task["id"] + ".points.json"), "w", encoding="utf-8") as f:
                area = sum(o.get("area") or 0 for o in solids)
                json.dump({"task": task["id"], "box": {k: box[k] for k in ("min", "max", "size")},
                           "spacing": round(math.sqrt(area / len(pts)), 4),
                           "points": [[round(c, 3) for c in p] for p in pts]}, f, separators=(",", ":"))
            holes = sum(im.topology_of(o)[0] or 0 for o in solids)
            openings = sum(im.topology_of(o)[1] or 0 for o in solids)
        finally:
            mcp.close()
    finally:
        inst.stop()
        shutil.rmtree(scratch, ignore_errors=True)
        try:
            os.remove(sock)
        except OSError:
            pass
    task["image"]["camera"] = cam
    task["image"]["points"] = task["id"] + ".points.json"
    task["image"]["file"] = task["id"] + ".png"
    task["image"]["original"] = {"size": [round(s, 3) for s in box["size"]], "masses": len(solids), "holes": holes, "openings": openings}
    path = task.pop("_file")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(task, f, indent=1, ensure_ascii=False)
        f.write("\n")
    print("%s: %s, %d solids, holes %d, openings %d, size %s" % (task["id"], png, len(solids), holes, openings,
                                                                    ev.fmt_vec(task["image"]["original"]["size"])))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("tasks", nargs="*")
    p.add_argument("--render", action="store_true")
    p.add_argument("--all", action="store_true")
    p.add_argument("--list", action="store_true")
    p.add_argument("--app", default=ev.default_app())
    p.add_argument("--socket", help="the test instance's socket (default /tmp/sfimg-<pid>.sock; card 59E-2)")
    a = p.parse_args()
    tasks = [t for t in ev.load_tasks() if t.get("image")] if a.all or a.list else [ev.load_task(t) for t in a.tasks]
    if a.list:
        for t in tasks:
            print("%-26s %-22s %s" % (t["id"], t["image"].get("from", ""), t["image"].get("known", {})))
        return 0
    if not a.render:
        p.error("--render TASK ... or --list")
    scratch_root = tempfile.mkdtemp(prefix="dnurbs-img-")
    for t in tasks:
        render(t, a.app, scratch_root, a.socket)
    return 0


if __name__ == "__main__":
    sys.exit(main())
