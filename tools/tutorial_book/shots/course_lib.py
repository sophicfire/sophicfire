# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58K: what the worked-example chapters of the node book (18 to 20) share: the stand-in surface the course examples
use, comment frames in both languages, and one example shot (graph, hero view, variation view)."""

# The stand-in surface of data/node_examples/course_*: a wavy curve slid along another (Sum Surface), 40 x 30, about 6 high.
SURFACE = [
    {"name": "wave_x", "kind": "point", "set": {"X": "0;10;20;30;40", "Y": 0, "Z": "0;6;-3;5;0"}},
    {"name": "wave_y", "kind": "point", "set": {"X": 0, "Y": "0;10;20;30", "Z": "0;4;-4;2"}},
    {"name": "curve_x", "kind": "curve.nurbs", "set": {"Degree": 3}},
    {"name": "curve_y", "kind": "curve.nurbs", "set": {"Degree": 3}},
    {"name": "surface", "kind": "sf.sum"},
]
SURFACE_LINKS = ["wave_x.Point -> curve_x.Points", "wave_y.Point -> curve_y.Points", "curve_x.Curve -> surface.A",
                 "curve_y.Curve -> surface.B"]
SURFACE_HIDE = ["wave_x", "wave_y", "curve_x", "curve_y"]
SURFACE_FRAME = ("Surface", "曲面", "A stand-in: pick your own surface from the model in its place",
                 "替代曲面：换成从模型拾取的你自己的曲面", ["wave_x", "wave_y", "curve_x", "curve_y", "surface"])


def frames(lang, rows):
    """rows: (en title, zh title, en text, zh text, node names)."""
    out = []
    for et, zt, ex, zx, names in rows:
        out.append({"title": zt if lang == "zh" else et, "text": zx if lang == "zh" else ex, "nodes": list(names)})
    return out


COL, GAP_X, GAP_Y, HEAD = 250, 70, 110, 60


def height(n, small=()):
    if n["props"].get("name") in small:
        return 34
    h = 26 + 20 * max(len(n.get("in", [])), len(n.get("out", [])), 1) + 30
    if n.get("kind") == "slider":
        h += 30
    if n.get("kind") == "panel":
        h += 130
    return h


MAXW = 100000  # one band: a long graph is shown in parts (example(parts=...)) rather than wrapped


def layout(s, r, links, rows, small=()):
    """Frame by frame: each frame a block (its nodes in columns by depth inside it), the blocks in columns by the
    frames' own depth (a frame after the frames that feed it), stacked where they share a column."""
    info = {n["props"].get("name"): n for n in r.get("nodes", [])}
    order = list(info)
    frame_of = {}
    groups = [list(x[4]) for x in rows]
    for i, g in enumerate(groups):
        for k in g:
            frame_of.setdefault(k, i)
    for k in order:  # a node in no frame: a block of its own
        if k not in frame_of:
            frame_of[k] = len(groups)
            groups.append([k])
    ins = {k: [] for k in order}
    for l in links:
        a, b = [x.strip() for x in l.split("[")[0].split("->")]
        src, dst = a.split(".")[0], b.split(".")[0]
        if src in info and dst in info:
            ins[dst].append(src)
    memo = {}

    def depth(k):  # inside its frame
        if k not in memo:
            memo[k] = 0
            same = [x for x in ins[k] if frame_of[x] == frame_of[k]]
            memo[k] = 1 + max(depth(x) for x in same) if same else 0
        return memo[k]
    fmemo = {}

    def fdepth(i):
        if i not in fmemo:
            fmemo[i] = 0
            feed = {frame_of[x] for k in groups[i] for x in ins[k] if frame_of[x] != i}
            fmemo[i] = 1 + max(fdepth(j) for j in feed) if feed else 0
        return fmemo[i]
    blocks = []
    for i, g in enumerate(groups):
        cols = {}
        for k in g:
            cols.setdefault(depth(k), []).append(k)
        local, w, h = {}, 0, 0
        for c in sorted(cols):
            y = 0
            for k in cols[c]:
                local[k] = (c * COL, y)
                y += height(info[k], small) + 30
            h = max(h, y)
            w = max(w, (c + 1) * COL)
        blocks.append((fdepth(i), local, w - (COL - 200), h))
    # columns of blocks, wrapped into bands below each other when a band gets wider than MAXW
    xs, x, band, top, band_h = {}, 0, {}, 0, 0
    for d in sorted({b[0] for b in blocks}):
        w = max(b[2] for b in blocks if b[0] == d)
        h = sum(HEAD + b[3] + GAP_Y for b in blocks if b[0] == d)
        if x and x + w > MAXW:
            top, x, band_h = top + band_h, 0, 0
        xs[d], band[d] = x, top
        band_h = max(band_h, h)
        x += w + GAP_X
    ys = {}
    for d, local, w, h in blocks:
        y = ys.get(d, band[d])
        for k, (lx, ly) in local.items():
            s.ask({"cmd": "nodes", "via": "mcp", "op": "move", "id": k, "x": xs[d] + lx, "y": y + HEAD + ly})
        ys[d] = y + HEAD + h + GAP_Y


def example(s, views, name, nodes, links, rows, hide=(), variation=None, hero_after=None, eye=None, target=None, small=None,
            parts=None):
    """One worked example: the graph built and checked, its picture <name>.png, the result <name>_view.png; then the
    variation (a dict of port values {node: {port: value}}) and its result <name>_var.png."""
    r = s.build(nodes, links, frames=frames(s.lang, rows))
    names = {n["name"] for n in nodes}
    small = [k for k in (SURFACE_HIDE if small is None else small) if k in names]
    if small:  # the stand-in's inner nodes folded to their title bars
        s.mcp("collapse", ids=small)
    layout(s, r, links, rows, small)
    if hide:
        s.mcp("preview", ids=list(hide), on=False)
    if hero_after:
        hero_after(s)
    if parts:  # the graph in pieces: <name>_1.png ... each the nodes of some frames (by their index in rows)
        for i, idx in enumerate(parts):
            s.graph("%s_%d.png" % (name, i + 1), ids=[k for j in idx for k in rows[j][4]])
    else:
        s.graph(name + ".png")
    if views:
        s.view(name + "_view.png", eye=eye, target=target)
    if callable(variation):
        variation(s)
    elif variation:
        for node, ports in variation.items():
            for port, value in ports.items():
                s.set(node, port, value)
    if variation and views:
        s.view(name + "_var.png", eye=eye, target=target)


def shrink(s):
    """Every picture of the chapter made a palette PNG (png8.py)."""
    import os
    import png8
    for d in (os.path.join(s_img(), s.chapter), os.path.join(s_img(), s.lang, s.chapter)):
        if os.path.isdir(d):
            for f in sorted(os.listdir(d)):
                if f.endswith(".png"):
                    png8.shrink(os.path.join(d, f))


def s_img():
    import shoot
    return shoot.IMG
