#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-1: `mark X,Y,R N` lines for a node-graph picture of the node book, from the node places nodebook.py wrote
beside it (NODEBOOK_POS=<folder> when shooting).

    NODEBOOK_POS=<folder> python3 tools/tutorial_book/shots/marks.py en/nodes-02/convert.png 1=no 2=mid.in.A 3=n.out.Value

A spec is (spaces in a port name written as _) N=NODE (its title), N=NODE.in.PORT, N=NODE.out.PORT, N=NODE.foot (its footer) or N=NODE.box.PORT (the
value box of an input), and @KIND is the first node of that kind (a subnet). --shown W sizes the rings for a picture shown W px wide. Optional :R after it sets the ring's radius in picture pixels.
"""
import json
import os
import struct
import sys

W, TITLE, ROW0, ROW = 190.0, 13.0, 36.5, 20.0  # a node's width, its title's middle, its first row and a row, in scene units
ORIGIN = (60.0, 52.0)                            # where the top left node's corner lands in a picture shot at scale 2
EXTRA = {"slider": 1, "panel": 0}
IMG = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))), "docs", "tutorials", "book", "img")               # rows under the ports (a slider's bar)


def main():
    pos = os.environ.get("NODEBOOK_POS")
    args = sys.argv[1:]
    shown = 0.0  # --shown W: the picture's width on the page (CSS px); rings are then sized for the page, not the picture
    if args[0] == "--shown":
        shown, args = float(args[1]), args[2:]
    pic = args[0]
    d = json.load(open(os.path.join(pos, pic + ".json")))
    nodes = d["nodes"]
    with open(os.path.join(IMG, pic), "rb") as f:
        size = struct.unpack(">II", f.read(24)[16:24])  # the picture's pixels (PNG header)
    k = 2.0 * d["width"] / d["natural"]
    x0 = min(n["x"] for n in nodes.values())
    y0 = min(n["y"] for n in nodes.values())
    origin = ORIGIN
    if d.get("source"):  # card 77H: worked out from the picture's own canvas rectangle (frames or not), not guessed
        sx, sy = d["source"][0], d["source"][1]
        sc, cut = d.get("scale", 2.0), d.get("cut", 0)
        origin = ((x0 - sx) * sc - cut, (y0 - sy) * sc - cut)
        k = sc * d["width"] / d["natural"]
    o = (origin[0] * d["width"] / d["natural"], origin[1] * d["width"] / d["natural"])

    def at(sx, sy):
        return o[0] + (sx - x0) * k, o[1] + (sy - y0) * k

    for spec in args[1:]:
        num, what = spec.split("=", 1)
        r = None
        if ":" in what:
            what, r = what.split(":")
            r = float(r)
        parts = what.split(".")
        if parts[0].startswith("@"):  # @KIND: the first node of that kind (a subnet has no name of ours)
            n = next(v for v in nodes.values() if str(v["kind"]).startswith(parts[0][1:]))
        else:
            n = nodes[parts[0]]
        if len(parts) == 1:
            p, rr = at(n["x"] + W / 2, n["y"] + TITLE), 40
        elif parts[1] == "foot":
            rows = max(len(n["in"]), len(n["out"])) + EXTRA.get(n["kind"], 0)
            p, rr = at(n["x"] + 55, n["y"] + ROW0 + ROW * rows + 3), 30
        else:
            port = ".".join(parts[2:]).replace("_", " ")
            side = n["in"] if parts[1] in ("in", "box") else n["out"]
            i = side.index(port)
            y = n["y"] + ROW0 + ROW * i
            x = n["x"] if parts[1] == "in" else (n["x"] + W * 0.55 if parts[1] == "box" else n["x"] + W)
            p, rr = at(x, y), 16 if parts[1] != "box" else 26
        if shown:  # 9 page px round a port, 16 round a node
            rr = {40: 16, 30: 14, 26: 12, 16: 9}[rr] * d["width"] / shown
        else:
            rr = rr * d["width"] / d["natural"]
        rad = r or rr
        # A ring must stay inside its picture: one sticking out above the top lands on the page before it.
        x = min(max(p[0], rad + 2), size[0] - rad - 2)
        y = min(max(p[1], rad + 2), size[1] - rad - 2)
        print("mark %d,%d,%d %s" % (round(x), round(y), round(rad), num))


if __name__ == "__main__":
    main()
