# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card NODEIMG (docs/commands/node_image_export.md): nodes op=image, live in a test instance of its own (socket
/tmp/fnodeimg.sock, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched).

Builds a two-attractor circle field like the user's (three sliders, a square grid, two attractor points, two distances,
their minimum, a division, circles on the grid's points; two comment frames with notes), collapses one slider, then asks
for pictures: a PNG at x2 (comes back as an image and a file in the temporary folder), an SVG (port names and slider
values as text), a PDF, the selected nodes, one frame; a path outside the temporary folder is refused at Modeling
permission. The pictures are copied into the scratch folder to be looked at.
    python3 tests/mcp/test_nodes_image_live.py [app] [scratch folder] [--window]
"""
import base64
import json
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

argv = list(sys.argv[1:])
window = "--window" in argv  # a real window (the platform's fonts) instead of headless
if window:
    argv.remove("--window")
app = argv[0] if len(argv) > 0 else evallib.default_app()
scratch = argv[1] if len(argv) > 1 else tempfile.mkdtemp(prefix="dnnodeimg-")
os.makedirs(scratch, exist_ok=True)
sock = "/tmp/fnodeimg.sock"
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")), flush=True)
    failed += 0 if ok else 1


inst = evallib.Instance(app, sock, scratch, tier="Modeling", headless=not window).start()
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=180)
    res = r.get("result", {})
    content = res.get("content", [])
    text = "\n".join(c.get("text", "") for c in content if c.get("type") == "text") or json.dumps(r)[:2000]
    images = [c for c in content if c.get("type") == "image"]
    return text, bool(res.get("isError")), images


def path_of(text):
    for line in text.splitlines():
        if line.startswith("Node graph picture"):
            return line.split("): ", 1)[1].strip()
    return ""


try:
    t, e, _ = call("nodes", op="build", clear=True, nodes=[
        {"name": "size", "kind": "slider", "set": {"Min": 1, "Max": 10, "Value": 2}},
        {"name": "count", "kind": "slider", "set": {"Min": 2, "Max": 20, "Value": 8}},
        {"name": "scale", "kind": "slider", "set": {"Min": 1, "Max": 20, "Value": 6.5}},
        {"name": "grid", "kind": "grid.square"},
        {"name": "a1", "kind": "point", "set": {"X": 3, "Y": 4}},
        {"name": "a2", "kind": "point", "set": {"X": 12, "Y": 11}},
        {"name": "d1", "kind": "vec.distance"},
        {"name": "d2", "kind": "vec.distance"},
        {"name": "near", "kind": "math.min"},
        {"name": "div", "kind": "math.divide"},
        {"name": "circles", "kind": "crv.circle"},
    ], links=[
        "size.Value -> grid.Size", "count.Value -> grid.Extent X", "count.Value -> grid.Extent Y",
        "grid.Points -> d1.A", "a1.Point -> d1.B", "grid.Points -> d2.A", "a2.Point -> d2.B",
        "d1.Distance -> near.A", "d2.Distance -> near.B", "near.Result -> div.A", "scale.Value -> div.B",
        "grid.Points -> circles.Plane", "div.Result -> circles.Radius",
    ], frames=[
        {"title": "Two attractors", "text": "Each grid point's distance to the two attractor points; the nearer one wins (Minimum).",
         "nodes": ["a1", "a2", "d1", "d2", "near"]},
        {"title": "Circles", "text": "The distance divided by the scale slider is each circle's radius, so circles grow away from the attractors.",
         "nodes": ["div", "circles"]},
    ])
    check(not e, "build: the two-attractor circle field", t)
    # One slider collapsed (through the control channel, as the canvas's menu does): the picture still says its value.
    col = evallib.ask(sock, {"cmd": "nodes", "op": "collapse", "ids": ["scale"], "on": True})
    check(col.get("ok"), "collapse the scale slider", col)

    # PNG at x2: an image back, and the file in the temporary folder.
    t, e, imgs = call("nodes", op="image", scale=2)
    png = path_of(t)
    check(not e and imgs and imgs[0].get("mimeType") == "image/png", "image: a PNG comes back as an image", t)
    check(png.endswith(".png") and os.path.exists(png) and os.path.getsize(png) > 20000, "image: the PNG file is written", t)
    check("pixels at scale 2" in t and "11 nodes" in t, "image: says its size, scale and node count", t)
    if png and os.path.exists(png):
        shutil.copy(png, os.path.join(scratch, "graph_x2.png"))
    if imgs:
        with open(os.path.join(scratch, "graph_inline.png"), "wb") as f:
            f.write(base64.b64decode(imgs[0]["data"]))

    # SVG: text stays text (port names, slider values, frame notes).
    t, e, imgs = call("nodes", op="image", format="svg")
    svg = path_of(t)
    check(not e and not imgs and svg.endswith(".svg") and os.path.exists(svg), "image format=svg: a file, no inline image", t)
    body = open(svg, encoding="utf-8").read() if svg and os.path.exists(svg) else ""
    for word in ("Radius", "Extent X", "Distance", "Two attractors", "Circles", "6.5", "nearer one wins"):
        check(word in body, "svg has %r as text" % word)
    if svg and os.path.exists(svg):
        shutil.copy(svg, os.path.join(scratch, "graph.svg"))

    # PDF.
    t, e, _ = call("nodes", op="image", format="pdf", path=os.path.join(scratch, "graph.pdf"))
    pdf = path_of(t)
    check(not e and pdf.endswith("graph.pdf") and os.path.exists(pdf) and open(pdf, "rb").read(5) == b"%PDF-", "image format=pdf into the scratch folder (temporary: no question)", t)

    # Part of the graph: ids, one frame, the selection.
    t, e, imgs = call("nodes", op="image", ids=["near", "div", "circles"])
    check(not e and "3 nodes" in t, "image ids=[...]: those nodes", t)
    t, e, imgs = call("nodes", op="image", scope="group:Circles", scale=1)
    check(not e and "2 nodes" in t and imgs, "image scope=group:Circles", t)
    if imgs:
        with open(os.path.join(scratch, "frame_circles.png"), "wb") as f:
            f.write(base64.b64decode(imgs[0]["data"]))
    t, e, _ = call("nodes", op="image", scope="group:Nowhere")
    check(e and "Two attractors" in t, "image scope=group:<unknown>: refused, naming the frames", t)
    call("nodes", op="select", ids=["d1", "d2"])
    t, e, _ = call("nodes", op="image", scope="selected", width=800)
    check(not e and "2 nodes" in t and ("800 x" in t or "801 x" in t), "image scope=selected width=800", t)
    t, e, _ = call("nodes", op="image", format="gif")
    check(e and "png, svg or pdf" in t, "image format=gif: refused", t)

    # Outside the temporary folder: a file for the user (Full and asked); refused at Modeling, nothing written.
    outside = os.path.join(os.path.expanduser("~"), "sophicfire-nodeimg-test-never-written.png")
    t, e, _ = call("nodes", op="image", path=outside)
    check(e and "Full" in t and not os.path.exists(outside), "image path outside the temporary folder: needs Full", t)

    # The guide and describe_tool tell of it.
    t, e, _ = call("get_guide", topic="nodes")
    check("op=image" in t, "get_guide nodes: look at the graph with op=image", t[:300])
    t, e, _ = call("describe_tool", name="nodes", op="image")
    check(not e and "full detail" in t, "describe_tool nodes op=image", t)
finally:
    m.close()
    inst.quit()
    inst.stop()

print("pictures in", scratch)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
