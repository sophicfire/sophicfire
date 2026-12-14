# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58L: shared pieces of the node book's worked-example chapters (21 form finding, 22 fabrication, 23 works).

The examples start from the committed course graphs (data/node_examples/course_*.dnnodes, their own stand-in inputs): a
graph file is read into the form nodes op=build takes (names, kinds, values, links with their flatten/graft), then each
chapter tidies it (nodes dropped or merged, sliders renamed and given ranges, frames rewritten in both languages) and
builds it in one call. The layout is ours: each frame a band of its own, nodes in columns by data flow, so frames never
overlap.
"""
import json
import os

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
EXAMPLES = os.path.join(REPO, "data", "node_examples")
COL = 270    # a column's width in scene units
GAP = 34     # between nodes in a column
BAND = 110   # between frames (room for the next frame's title and text)
WRAP = 6     # a graph more columns wide than this has each frame start at the left, frames one under another


def _value(v):
    out = []
    for x in v:
        if isinstance(x, dict):
            for k in ("n", "i", "b", "t", "s"):
                if k in x:
                    out.append(x[k])
                    break
        else:
            out.append(x)
    return out[0] if len(out) == 1 else out


def example(name):
    """(nodes, links) of a committed example, in op=build's form (frames are written by each chapter)."""
    d = json.load(open(os.path.join(EXAMPLES, name + ".dnnodes")))
    names, nodes = {}, []
    for n in d["nodes"]:
        nm = n.get("props", {}).get("name") or "n%d" % n["id"]
        names[n["id"]] = nm
        row = {"name": nm, "kind": n["kind"]}
        vals = {k: _value(v) for k, v in n.get("values", {}).items()}
        if vals:
            row["set"] = vals
        row["_mods"] = n.get("mods", {}).get("in", {})
        nodes.append(row)
    mods = {r["name"]: r.pop("_mods") for r in nodes}
    links = []
    for l in d["links"]:
        a, b = names[l["from"]], names[l["to"]]
        m = mods.get(b, {}).get(l["in"], [])
        links.append("%s.%s -> %s.%s%s" % (a, l["out"], b, l["in"], "".join(" [%s]" % x for x in m)))
    return nodes, links


def tidy(nodes, links, drop=(), values=None, add=(), links_add=(), links_drop=(), rename=None):
    """A tidied copy: nodes dropped (and their links), values set, nodes renamed, nodes and links added or dropped."""
    rename = rename or {}
    values = values or {}
    out = []
    for n in nodes:
        if n["name"] in drop:
            continue
        n = dict(n, set=dict(n.get("set", {})))
        n["set"].update(values.get(n["name"], {}))
        if not n["set"]:
            n.pop("set")
        n["name"] = rename.get(n["name"], n["name"])
        out.append(n)
    out += list(add)

    def ends(l):
        a, b = [x.strip() for x in l.split("->")]
        return a.split(".")[0], b.split(".")[0]

    def ren(l):
        a, b = [x.strip() for x in l.split("->")]
        a0, a1 = a.split(".", 1)
        b0, b1 = b.split(".", 1)
        return "%s.%s -> %s.%s" % (rename.get(a0, a0), a1, rename.get(b0, b0), b1)
    bare = {x.split(" [")[0].strip() for x in links_drop}
    ls = [l for l in links if not (set(ends(l)) & set(drop))]
    ls = [ren(l) for l in ls]
    ls = [l for l in ls if l.split(" [")[0].strip() not in bare]
    return out, list(dict.fromkeys(ls + list(links_add)))


def frames_for(s, frames):
    """frames as [(nodes, (title_en, text_en), (title_zh, text_zh)), ...] -> op=build's frames in the shooter's language."""
    out = []
    for f in frames:
        nodes, en, zh = f[0], f[1], f[2]
        t, x = zh if s.lang == "zh" else en
        row = {"title": t, "text": x, "nodes": list(nodes)}
        if len(f) > 3:
            row["colour"] = f[3]
        out.append(row)
    return out


def build(s, nodes, links, frames, hide=(), expect=()):
    """Built in one call, laid out in bands (one per frame), the in-between results hidden in the viewport."""
    fr = frames_for(s, frames)
    r = s.build(nodes, links, frames=fr, expect=expect)
    place(s, r, links, frames)
    if hide:
        s.mcp("preview", ids=list(hide), on=False)
    return r


def place(s, r, links, frames):
    rows = {n["props"].get("name"): n for n in r.get("nodes", [])}
    order = [n["props"].get("name") for n in r.get("nodes", [])]
    ins = {k: [] for k in order}
    for l in links:
        a, b = [x.strip() for x in l.split("->")]
        src, dst = a.split(".")[0], b.split(".")[0]
        if dst in ins and src in rows:
            ins[dst].append(src)
    depth = {}

    def d(k, seen=()):
        if k not in depth:
            depth[k] = 0 if not ins[k] or k in seen else 1 + max(d(x, seen + (k,)) for x in ins[k])
        return depth[k]
    for k in order:
        d(k)
    outs = {k: [] for k in order}
    for k in order:
        for x in ins[k]:
            outs[x].append(k)
    # every node pulled right to just before the first node it feeds in its own frame (sliders and halves sit by
    # their users, without stretching their frame towards another one)
    fof = {}
    for i, f in enumerate(frames):
        for k in f[0]:
            fof.setdefault(k, i)
    for k in sorted(order, key=lambda k: -depth[k]):
        mine = [x for x in outs[k] if fof.get(x) == fof.get(k)]
        if mine:
            depth[k] = max(depth[k], min(depth[x] for x in mine) - 1)
    used = sorted(set(depth.values()))
    col = {c: i for i, c in enumerate(used)}   # no empty columns

    def height(n):
        h = 26 + 20 * max(len(n.get("in", [])), len(n.get("out", [])), 1) + 30
        if n.get("kind") == "slider":
            h += 30
        if n.get("kind") == "panel":
            h += 130
        return h
    band_of = {}
    for i, f in enumerate(frames):
        for k in f[0]:
            band_of.setdefault(k, i)
    loose = [k for k in order if k not in band_of]
    bands = [[k for k in order if band_of.get(k) == i] for i in range(len(frames))]
    if loose:
        bands.append(loose)
    placed = []  # (first column, last column, bottom) of each band laid out
    for b in bands:
        stack = {}
        lo0 = min(col[depth[k]] for k in b)
        for k in b:
            # a wide graph (more than WRAP columns) is wrapped like text: each frame starts again at the left
            c = col[depth[k]] - (lo0 if len(col) > WRAP else 0)
            stack.setdefault(c, []).append(k)
        lo, hi = min(stack), max(stack)
        # under the lowest band it shares a column with (a band in columns of its own sits beside, not below)
        y0 = max([bot + BAND for (a, z, bot) in placed if not (z < lo or a > hi)] + [0])
        low = y0
        for c, ks in stack.items():
            y = y0
            for k in ks:
                s.ask({"cmd": "nodes", "via": "mcp", "op": "move", "id": k, "x": c * COL, "y": y})
                y += height(rows[k]) + GAP
            low = max(low, y)
        placed.append((lo, hi, low))
