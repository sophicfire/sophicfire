# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39T (docs/commands/batch39_plan.md): our QuadRemesh against Autoremesher, used only as a black box through its
command line (https://github.com/huxingyi/autoremesher, MIT; built outside this repository, nothing of it copied here).

Stages (each writes into the work folder; run them in order, or `all`):

    make     the test meshes as OBJ: generated here (noisy sphere and torus, SDF figures by surface nets, a scan-like dense
             uneven noisy mesh, an open patch) and made in a test instance of ours (a box with a hole and fillets, a
             machined part from a Brep, the user's 39R graph through Catmull-Clark and Loop)
    ar       Autoremesher on every mesh x target (alarm around every run; /usr/bin/time -l for time and peak memory)
    ours     our QuadRemesh in a test instance (own short socket, scratch settings and Claude config, a watchdog of
             1.5 GB and 90 s a call, 300 s for QuadRemesh); the result exported; both results' deviation from the
             original measured there with `check deviation` (both ways)
    measure  the quad numbers from the OBJ files (this file's own code): quads / triangles / other, irregular inner
             vertices, angle off 90 degrees, aspect ratio, open / non-manifold edges, closed, sharp edges kept
    report   the JSON (data/mcp/eval/results/quadremesh_bench/) and a Markdown table on stdout
    shots    side-by-side close views (ours left, Autoremesher right) through the test instance's screenshot

    python3 tools/eval/quadremesh_bench.py all --work <scratch>/bench39t --ar <autoremesher.app binary>

Our app is build/Sophicfire.app; the user's running Sophicfire and its socket are never touched.
"""
import argparse
import base64
import json
import math
import os
import random
import re
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)

TARGETS = (2000, 8000)
SOCK_TAG = "t39"
SHARP_DEG = 40.0  # an input edge whose faces' normals turn more than this is a sharp edge to keep

# name, kind (organic / hard / scan / open), whether hard edges are asked for
MESHES = [
    ("sphere_noise", "organic", False),
    ("torus_noise", "organic", False),
    ("humanoid_sdf", "organic", False),
    ("quadruped_sdf", "organic", False),
    ("graph39r_cc", "organic", False),
    ("graph39r_loop", "organic", False),
    ("cube_grid", "hard", True),
    ("box_hole_fillet", "hard", True),
    ("machined_part", "hard", True),
    ("scan_like", "scan", False),
    ("open_patch", "open", False),
]


# ------------------------------------------------------------------------------------------------------------ OBJ
def read_obj(path):
    vs, fs = [], []
    with open(path) as f:
        for line in f:
            if line.startswith("v "):
                p = line.split()
                vs.append((float(p[1]), float(p[2]), float(p[3])))
            elif line.startswith("f "):
                idx = []
                for tok in line.split()[1:]:
                    i = int(tok.split("/")[0])
                    idx.append(i - 1 if i > 0 else len(vs) + i)
                fs.append(idx)
    return vs, fs


def write_obj(path, vs, fs):
    with open(path, "w") as f:
        f.write("# quadremesh_bench\n")
        for v in vs:
            f.write("v %.7g %.7g %.7g\n" % v)
        for face in fs:
            f.write("f " + " ".join(str(i + 1) for i in face) + "\n")


def requad_exported(fs):
    """Our Export writes a quad (a b c d) as the triangles (a b c) and (a c d), one after the other: put them back."""
    out, i = [], 0
    while i < len(fs):
        t = fs[i]
        if i + 1 < len(fs) and len(t) == 3:
            u = fs[i + 1]
            if len(u) == 3 and u[0] == t[0] and u[1] == t[2] and u[2] not in t:
                out.append([t[0], t[1], t[2], u[2]])
                i += 2
                continue
        out.append(list(t))
        i += 1
    return out


def weld(vs, fs, tol=1e-9):
    """Points at the same place made one (an export may repeat them per face)."""
    key, remap, nv = {}, [], []
    q = 1.0 / max(tol, 1e-12)
    for p in vs:
        k = (round(p[0] * q), round(p[1] * q), round(p[2] * q))
        if k not in key:
            key[k] = len(nv)
            nv.append(p)
        remap.append(key[k])
    nf = []
    for f in fs:
        g = []
        for i in f:
            j = remap[i]
            if not g or g[-1] != j:
                g.append(j)
        if len(g) > 1 and g[0] == g[-1]:
            g.pop()
        if len(g) >= 3:
            nf.append(g)
    return nv, nf


# ------------------------------------------------------------------------------------------------------- vectors
def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def mul(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a):
    return math.sqrt(dot(a, a))


def unit(a):
    n = norm(a)
    return (a[0] / n, a[1] / n, a[2] / n) if n > 1e-300 else (0.0, 0.0, 0.0)


def face_normal(vs, f):
    n = (0.0, 0.0, 0.0)
    for i in range(len(f)):
        n = add(n, cross(vs[f[i]], vs[f[(i + 1) % len(f)]]))
    return unit(n)


# ------------------------------------------------------------------------------------------------ generated meshes
def icosphere(levels):
    t = (1 + 5 ** 0.5) / 2
    vs = [unit(v) for v in [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
                            (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]]
    fs = [[0, 11, 5], [0, 5, 1], [0, 1, 7], [0, 7, 10], [0, 10, 11], [1, 5, 9], [5, 11, 4], [11, 10, 2], [10, 7, 6], [7, 1, 8],
          [3, 9, 4], [3, 4, 2], [3, 2, 6], [3, 6, 8], [3, 8, 9], [4, 9, 5], [2, 4, 11], [6, 2, 10], [8, 6, 7], [9, 8, 1]]
    for _ in range(levels):
        mid, nf = {}, []

        def m(a, b):
            k = (min(a, b), max(a, b))
            if k not in mid:
                mid[k] = len(vs)
                vs.append(unit(mul(add(vs[a], vs[b]), 0.5)))
            return mid[k]
        for a, b, c in fs:
            ab, bc, ca = m(a, b), m(b, c), m(c, a)
            nf += [[a, ab, ca], [b, bc, ab], [c, ca, bc], [ab, bc, ca]]
        fs = nf
    return vs, fs


def bumps(p, seed, amp):
    rnd = random.Random(seed)
    waves = [(unit((rnd.gauss(0, 1), rnd.gauss(0, 1), rnd.gauss(0, 1))), rnd.uniform(2, 7), rnd.uniform(0, 6.3)) for _ in range(12)]
    return amp * sum(math.sin(k * dot(d, p) + ph) for d, k, ph in waves) / 12.0


def gen_sphere_noise():
    vs, fs = icosphere(5)  # 20480 triangles
    rnd = random.Random(1)
    out = []
    for p in vs:
        r = 10.0 * (1.0 + bumps(p, 7, 0.25)) + rnd.uniform(-0.02, 0.02)
        out.append(mul(p, r))
    return out, fs


def gen_torus_noise():
    R, r, nu, nv = 10.0, 3.5, 160, 64
    rnd = random.Random(2)
    vs, fs = [], []
    for i in range(nu):
        for j in range(nv):
            u, v = 2 * math.pi * i / nu, 2 * math.pi * j / nv
            rr = r * (1 + 0.12 * math.sin(3 * u + 2 * v) + 0.06 * math.sin(7 * v)) + rnd.uniform(-0.03, 0.03)
            vs.append(((R + rr * math.cos(v)) * math.cos(u), (R + rr * math.cos(v)) * math.sin(u), rr * math.sin(v)))
    for i in range(nu):
        for j in range(nv):
            a, b = i * nv + j, ((i + 1) % nu) * nv + j
            c, d = ((i + 1) % nu) * nv + (j + 1) % nv, i * nv + (j + 1) % nv
            if rnd.random() < 0.5:
                fs += [[a, b, c], [a, c, d]]
            else:
                fs += [[a, b, d], [b, c, d]]
    return vs, fs


def sd_capsule(p, a, b, r):
    pa, ba = sub(p, a), sub(b, a)
    h = max(0.0, min(1.0, dot(pa, ba) / dot(ba, ba)))
    return norm(sub(pa, mul(ba, h))) - r


def sd_ellipsoid(p, c, r):
    q = ((p[0] - c[0]) / r[0], (p[1] - c[1]) / r[1], (p[2] - c[2]) / r[2])
    k0 = norm(q)
    k1 = norm((q[0] / r[0], q[1] / r[1], q[2] / r[2]))
    return k0 * (k0 - 1.0) / k1 if k1 > 1e-12 else -min(r)


def smin(a, b, k):
    h = max(k - abs(a - b), 0.0) / k
    return min(a, b) - h * h * k * 0.25


def humanoid(p):
    d = sd_ellipsoid(p, (0, 0, 10.5), (3.2, 2.0, 4.2))  # torso
    d = smin(d, sd_ellipsoid(p, (0, 0, 17.2), (1.7, 1.9, 2.2)), 1.2)  # head
    d = smin(d, sd_capsule(p, (0, 0, 14.0), (0, 0, 15.5), 0.9), 1.0)  # neck
    for s in (-1, 1):
        d = smin(d, sd_capsule(p, (s * 2.6, 0, 13.4), (s * 5.2, 0.6, 9.6), 0.85), 1.0)  # upper arm
        d = smin(d, sd_capsule(p, (s * 5.2, 0.6, 9.6), (s * 6.0, -1.2, 6.2), 0.7), 0.6)  # forearm
        d = smin(d, sd_ellipsoid(p, (s * 6.1, -1.5, 5.4), (0.7, 0.45, 0.95)), 0.5)  # hand
        d = smin(d, sd_capsule(p, (s * 1.4, 0, 7.0), (s * 1.7, 0.4, 3.6), 1.2), 1.0)  # thigh
        d = smin(d, sd_capsule(p, (s * 1.7, 0.4, 3.6), (s * 1.8, 0.0, 0.6), 0.9), 0.6)  # shin
        d = smin(d, sd_ellipsoid(p, (s * 1.8, -0.9, 0.35), (0.8, 1.6, 0.45)), 0.5)  # foot
    return d


def quadruped(p):
    d = sd_ellipsoid(p, (0, 0, 7.0), (7.0, 2.8, 2.6))  # body
    d = smin(d, sd_capsule(p, (5.5, 0, 8.0), (8.5, 0, 11.0), 1.3), 1.5)  # neck
    d = smin(d, sd_ellipsoid(p, (9.6, 0, 11.6), (2.2, 1.3, 1.3)), 1.0)  # head
    for s in (-1, 1):
        d = smin(d, sd_ellipsoid(p, (9.0, s * 0.9, 13.0), (0.35, 0.3, 0.9)), 0.4)  # ears
        for x in (-4.8, 4.6):
            d = smin(d, sd_capsule(p, (x, s * 1.6, 6.0), (x + 0.4, s * 1.7, 0.6), 0.75), 1.0)  # legs
    d = smin(d, sd_capsule(p, (-6.8, 0, 7.6), (-10.5, 0, 9.5), 0.4), 0.6)  # tail
    return d


def surface_nets(f, lo, hi, n, warp=None):
    """Triangles of f = 0 on an n^3 grid over the box lo..hi (surface nets; each quad cut on its shorter diagonal).
    warp maps grid space to space per axis (an uneven grid), identity when None. Blocks far from the surface are
    filled with a sign only."""
    h = [(hi[k] - lo[k]) / n for k in range(3)]
    W = warp or (lambda q: q)

    def pos(i, j, k):
        return W((lo[0] + i * h[0], lo[1] + j * h[1], lo[2] + k * h[2]))
    B = 4
    val = {}
    diag = B * math.sqrt(sum(x * x for x in h)) * (2.0 if warp else 1.0)
    for bi in range(0, n + 1, B):
        for bj in range(0, n + 1, B):
            for bk in range(0, n + 1, B):
                c = f(pos(bi + B / 2, bj + B / 2, bk + B / 2))
                far = abs(c) > diag
                for i in range(bi, min(bi + B, n) + 1):
                    for j in range(bj, min(bj + B, n) + 1):
                        for k in range(bk, min(bk + B, n) + 1):
                            if (i, j, k) not in val:
                                val[(i, j, k)] = (1e9 if c > 0 else -1e9) if far else f(pos(i, j, k))
    vid, vs = {}, []
    corners = [(a, b, c) for a in (0, 1) for b in (0, 1) for c in (0, 1)]
    edges = [(0, 1), (2, 3), (4, 5), (6, 7), (0, 2), (1, 3), (4, 6), (5, 7), (0, 4), (1, 5), (2, 6), (3, 7)]
    for (i, j, k), v0 in val.items():
        if i >= n or j >= n or k >= n:
            continue
        cv = [val[(i + a, j + b, k + c)] for a, b, c in corners]
        if min(cv) > 0 or max(cv) < 0 or abs(v0) >= 1e8 and all(abs(x) >= 1e8 for x in cv) and (min(cv) > 0 or max(cv) < 0):
            continue
        acc, cnt = (0.0, 0.0, 0.0), 0
        for e0, e1 in edges:
            a, b = cv[e0], cv[e1]
            if (a < 0) != (b < 0):
                t = a / (a - b) if abs(a) < 1e8 and abs(b) < 1e8 else 0.5
                p0, p1 = corners[e0], corners[e1]
                acc = add(acc, tuple(p0[x] + t * (p1[x] - p0[x]) for x in range(3)))
                cnt += 1
        if not cnt:
            continue
        g = mul(acc, 1.0 / cnt)
        vid[(i, j, k)] = len(vs)
        vs.append(pos(i + g[0], j + g[1], k + g[2]))
    fs = []
    for (i, j, k), a in val.items():
        for axis in range(3):
            o = [0, 0, 0]
            o[axis] = 1
            key = (i + o[0], j + o[1], k + o[2])
            if key not in val:
                continue
            b = val[key]
            if (a < 0) == (b < 0):
                continue
            u, w = [(0, 1, 0), (0, 0, 1), (1, 0, 0)][axis], [(0, 0, 1), (1, 0, 0), (0, 1, 0)][axis]
            cells = [(i, j, k), (i - u[0], j - u[1], k - u[2]), (i - u[0] - w[0], j - u[1] - w[1], k - u[2] - w[2]),
                     (i - w[0], j - w[1], k - w[2])]
            if not all(c in vid for c in cells):
                continue
            q = [vid[c] for c in cells]
            if a > 0:
                q.reverse()
            if norm(sub(vs[q[0]], vs[q[2]])) <= norm(sub(vs[q[1]], vs[q[3]])):
                fs += [[q[0], q[1], q[2]], [q[0], q[2], q[3]]]
            else:
                fs += [[q[0], q[1], q[3]], [q[1], q[2], q[3]]]
    return vs, fs


def compact(vs, fs):
    used = sorted({i for f in fs for i in f})
    m = {o: n for n, o in enumerate(used)}
    return [vs[i] for i in used], [[m[i] for i in f] for f in fs]


def gen_humanoid():
    return compact(*surface_nets(humanoid, (-8, -4, -1), (8, 4, 20.5), 96))


def gen_quadruped():
    return compact(*surface_nets(quadruped, (-11.5, -4, -0.5), (12.5, 4, 15), 96))


def vertex_normals(vs, fs):
    ns = [(0.0, 0.0, 0.0)] * len(vs)
    for f in fs:
        n = cross(sub(vs[f[1]], vs[f[0]]), sub(vs[f[2]], vs[f[0]]))
        for i in f:
            ns[i] = add(ns[i], n)
    return [unit(n) for n in ns]


def gen_scan_like():
    """The humanoid on an uneven grid (about 3:1 in edge length), each point pushed off along its normal by noise and
    slid a little sideways: the dense, uneven, noisy mesh a scan gives."""
    def warp(q):
        return (q[0] + 1.6 * math.sin(q[0] * 0.35), q[1] + 0.8 * math.sin(q[1] * 0.6), q[2] + 2.2 * math.sin(q[2] * 0.3))

    def f(p):  # the warp is only for the grid: invert nothing, sample the figure where the grid point lands
        return humanoid(p)
    vs, fs = compact(*surface_nets(f, (-8.5, -4.5, -1.5), (8.5, 4.5, 21.5), 150, warp=warp))
    ns = vertex_normals(vs, fs)
    rnd = random.Random(5)
    out = []
    for p, n in zip(vs, ns):
        side = (rnd.uniform(-0.04, 0.04), rnd.uniform(-0.04, 0.04), rnd.uniform(-0.04, 0.04))
        out.append(add(add(p, mul(n, rnd.gauss(0, 0.025) + bumps(p, 11, 0.04))), side))
    return out, fs


def gen_open_patch():
    """A wavy sheet with an uneven outline (an open surface): a 110 x 90 grid cut to a blob-shaped outline."""
    rnd = random.Random(3)
    nu, nv = 110, 90
    vs, idx = [], {}
    for i in range(nu + 1):
        for j in range(nv + 1):
            x, y = -11 + 22.0 * i / nu, -9 + 18.0 * j / nv
            z = 1.6 * math.sin(0.45 * x) * math.cos(0.38 * y) + 0.5 * math.sin(0.9 * x + 0.4 * y)
            idx[(i, j)] = len(vs)
            vs.append((x + rnd.uniform(-0.03, 0.03), y + rnd.uniform(-0.03, 0.03), z))
    fs = []
    for i in range(nu):
        for j in range(nv):
            x, y = -11 + 22.0 * (i + 0.5) / nu, -9 + 18.0 * (j + 0.5) / nv
            ang = math.atan2(y, x)
            r = 1.0 + 0.18 * math.sin(3 * ang) + 0.08 * math.cos(5 * ang)
            if (x / 10.5) ** 2 + (y / 8.5) ** 2 > r * r:
                continue
            a, b, c, d = idx[(i, j)], idx[(i + 1, j)], idx[(i + 1, j + 1)], idx[(i, j + 1)]
            fs += [[a, b, c], [a, c, d]] if (i + j) % 2 else [[a, b, d], [b, c, d]]
    return compact(vs, fs)


def gen_cube_grid():
    """A 10 x 10 x 10 box, each side 24 x 24 cells cut in triangles (even, no slivers): the hard edges alone, apart from a
    CAD tessellation's long thin triangles."""
    n, vs, idx, fs = 24, [], {}, []

    def V(p):
        k = tuple(round(c, 6) for c in p)
        if k not in idx:
            idx[k] = len(vs)
            vs.append(p)
        return idx[k]
    for ax in range(3):
        for s in (0, 1):
            for i in range(n):
                for j in range(n):
                    def P(a, b):
                        p = [0.0, 0.0, 0.0]
                        p[ax], p[(ax + 1) % 3], p[(ax + 2) % 3] = s * 10.0, a * 10.0 / n, b * 10.0 / n
                        return tuple(p)
                    a, b, c, d = V(P(i, j)), V(P(i + 1, j)), V(P(i + 1, j + 1)), V(P(i, j + 1))
                    f = [[a, b, c], [a, c, d]] if (i + j) % 2 else [[a, b, d], [b, c, d]]
                    fs += [t[::-1] for t in f] if s == 0 else f
    return vs, fs


GENERATED = {"cube_grid": gen_cube_grid, "sphere_noise": gen_sphere_noise, "torus_noise": gen_torus_noise, "humanoid_sdf": gen_humanoid,
             "quadruped_sdf": gen_quadruped, "scan_like": gen_scan_like, "open_patch": gen_open_patch}


# ------------------------------------------------------------------------------------------------------- measuring
def edge_faces(fs):
    ef = {}
    for fi, f in enumerate(fs):
        for i in range(len(f)):
            a, b = f[i], f[(i + 1) % len(f)]
            ef.setdefault((min(a, b), max(a, b)), []).append(fi)
    return ef


def flat_as_a_line(vs, f):
    """Card 39W2: a triangle with no area to speak of (sine of its smallest angle under 1e-6; a CAD mesher leaves some
    along a fillet's tangent line): its normal means nothing."""
    if len(f) != 3:
        return False
    p = [vs[i] for i in f]
    e = [norm(sub(p[(k + 1) % 3], p[k])) for k in range(3)]
    hi, lo = max(e), min(e)
    mid = sum(e) - hi - lo
    return hi * mid <= 0 or norm(cross(sub(p[1], p[0]), sub(p[2], p[0]))) < 1e-6 * hi * mid


def sharp_edges(vs, fs, deg=SHARP_DEG):
    """Edges whose two faces' normals turn more than deg (and the open edges are not counted). Card 39W2: not those of a
    face flat as a line (39T counted them: false sharp edges along box_hole_fillet's fillets)."""
    ns = [face_normal(vs, f) for f in fs]
    flat = [flat_as_a_line(vs, f) for f in fs]
    c = math.cos(math.radians(deg))
    out = []
    for (a, b), fl in edge_faces(fs).items():
        if len(fl) == 2 and not flat[fl[0]] and not flat[fl[1]] and dot(ns[fl[0]], ns[fl[1]]) < c:
            out.append((a, b))
    return out


def percentile(xs, q):
    if not xs:
        return 0.0
    s = sorted(xs)
    return s[min(len(s) - 1, int(q * (len(s) - 1) + 0.5))]


def seg_dist(p, a, b):
    ab = sub(b, a)
    L = dot(ab, ab)
    t = 0.0 if L <= 0 else max(0.0, min(1.0, dot(sub(p, a), ab) / L))
    return norm(sub(p, add(a, mul(ab, t))))


class SegGrid:
    """The edges of a mesh in a grid of cells, for the nearest edge to a point."""

    def __init__(self, vs, segs, cell):
        self.vs, self.segs, self.cell, self.g = vs, segs, cell, {}
        for si, (a, b) in enumerate(segs):
            pa, pb = vs[a], vs[b]
            lo = [int(math.floor(min(pa[k], pb[k]) / cell)) for k in range(3)]
            hi = [int(math.floor(max(pa[k], pb[k]) / cell)) for k in range(3)]
            for i in range(lo[0], hi[0] + 1):
                for j in range(lo[1], hi[1] + 1):
                    for k in range(lo[2], hi[2] + 1):
                        self.g.setdefault((i, j, k), []).append(si)

    def nearest(self, p, rings=2):
        c = [int(math.floor(p[k] / self.cell)) for k in range(3)]
        best = float("inf")
        for i in range(c[0] - rings, c[0] + rings + 1):
            for j in range(c[1] - rings, c[1] + rings + 1):
                for k in range(c[2] - rings, c[2] + rings + 1):
                    for si in self.g.get((i, j, k), ()):
                        a, b = self.segs[si]
                        best = min(best, seg_dist(p, self.vs[a], self.vs[b]))
        return best


def measure_mesh(vs, fs, target, src=None, hard=False):
    """The numbers of one result; src = (vs, fs) of the input for the sharp edges kept."""
    vs, fs = weld(vs, fs, 1e-7)
    nq = sum(1 for f in fs if len(f) == 4)
    nt = sum(1 for f in fs if len(f) == 3)
    no = len(fs) - nq - nt
    ef = edge_faces(fs)
    open_e = [e for e, fl in ef.items() if len(fl) == 1]
    nonman = sum(1 for fl in ef.values() if len(fl) > 2)
    # orientation: an edge walked the same way by its two faces
    dirs = {}
    for f in fs:
        for i in range(len(f)):
            dirs[(f[i], f[(i + 1) % len(f)])] = dirs.get((f[i], f[(i + 1) % len(f)]), 0) + 1
    flipped = sum(1 for k, v in dirs.items() if v > 1)
    on_border = {i for e in open_e for i in e}
    val = [0] * len(vs)
    for (a, b) in ef:
        val[a] += 1
        val[b] += 1
    used = {i for f in fs for i in f}
    irregular = sum(1 for i in used if i not in on_border and val[i] != 4)
    irr_border = sum(1 for i in used if i in on_border and val[i] not in (2, 3))
    angles, aspects = [], []
    elen = []
    for f in fs:
        n = len(f)
        lens = [norm(sub(vs[f[(i + 1) % n]], vs[f[i]])) for i in range(n)]
        elen += lens
        if n != 4:
            continue
        for i in range(4):
            a, b = sub(vs[f[i - 1]], vs[f[i]]), sub(vs[f[(i + 1) % 4]], vs[f[i]])
            na, nb = norm(a), norm(b)
            if na > 0 and nb > 0:
                angles.append(abs(math.degrees(math.acos(max(-1.0, min(1.0, dot(a, b) / (na * nb))))) - 90.0))
        if min(lens) > 0:
            aspects.append(max((lens[0] + lens[2]) / (lens[1] + lens[3]), (lens[1] + lens[3]) / (lens[0] + lens[2])))
    # Euler characteristic -> genus (closed) for a sanity look
    nE, nF = len(ef), len(fs)
    chi = len(used) - nE + nF
    out = {
        "faces": len(fs), "quads": nq, "triangles": nt, "other": no, "vertices": len(used),
        "quad_share": round(nq / max(1, len(fs)), 4),
        "target": target, "count_off": round((nq + nt + no) / target - 1.0, 4),
        "irregular_inner": irregular, "irregular_border": irr_border,
        "angle_dev_mean": round(sum(angles) / max(1, len(angles)), 2), "angle_dev_p95": round(percentile(angles, 0.95), 2),
        "angle_dev_max": round(max(angles) if angles else 0.0, 2),
        "share_angle_over_30": round(sum(1 for a in angles if a > 30) / max(1, len(angles)), 4),
        "aspect_mean": round(sum(aspects) / max(1, len(aspects)), 3), "aspect_p95": round(percentile(aspects, 0.95), 3),
        "aspect_max": round(max(aspects) if aspects else 0.0, 2),
        "open_edges": len(open_e), "nonmanifold_edges": nonman, "flipped_edges": flipped,
        "closed": not open_e and not nonman, "euler": chi,
        "edge_mean": sum(elen) / max(1, len(elen)),
    }
    if src is not None and hard:
        svs, sfs = src
        sh = sharp_edges(svs, sfs)
        segs = list(ef.keys())
        cell = max(1e-9, out["edge_mean"] * 1.5)
        grid = SegGrid(vs, segs, cell)
        ds = []
        total = sum(norm(sub(svs[b], svs[a])) for a, b in sh)
        step = max(total / 3000.0, 1e-9)
        for a, b in sh:
            L = norm(sub(svs[b], svs[a]))
            k = max(1, int(L / step))
            for s in range(k):
                t = (s + 0.5) / k
                ds.append(grid.nearest(add(svs[a], mul(sub(svs[b], svs[a]), t))))
        ds = [d if math.isfinite(d) else 3 * cell for d in ds]
        tol = 0.1 * out["edge_mean"]
        out["sharp_input_edges"] = len(sh)
        out["sharp_dist_mean"] = sum(ds) / max(1, len(ds))
        out["sharp_dist_max"] = max(ds) if ds else 0.0
        out["sharp_kept_share"] = round(sum(1 for d in ds if d <= tol) / max(1, len(ds)), 4)
    return out


def bbox_diag(vs):
    lo = [min(v[k] for v in vs) for k in range(3)]
    hi = [max(v[k] for v in vs) for k in range(3)]
    return norm(sub(tuple(hi), tuple(lo)))


# ------------------------------------------------------------------------------------------------------ Autoremesher
def ar_args(name, target):
    # Its defaults everywhere (adaptivity 1, anisotropy 1, sharp edge 90). A 10 x 10 x 10 box (12 x 12 cells a side) tried
    # with --sharp-edge 30 / 60 / 90 / 120 at 600 quads kept none of its 12 edges with any of them (each bevelled by up to
    # 1 to 2.4), 90 the least bad: so the default on the hard-surface meshes too.
    return ["--target-quads", str(target)]


def stage_ar(work, ar_bin, only=None):
    os.makedirs(os.path.join(work, "ar"), exist_ok=True)
    path = os.path.join(work, "ar_runs.json")
    res = json.load(open(path)) if os.path.exists(path) else {}
    for name, kind, hard in MESHES:
        if only and name not in only:
            continue
        src = os.path.join(work, "meshes", name + ".obj")
        if not os.path.exists(src):
            print("ar: no %s, skipped" % src)
            continue
        for target in TARGETS:
            out = os.path.join(work, "ar", "%s_%d.obj" % (name, target))
            if os.path.exists(out):
                os.remove(out)
            cmd = ["/usr/bin/time", "-l", "perl", "-e", "alarm 600; exec @ARGV", ar_bin, "--input", src, "--output", out] + ar_args(name, target)
            t0 = time.time()
            p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            wall = time.time() - t0
            text = p.stdout
            rss = re.search(r"(\d+)\s+maximum resident set size", text)
            said = re.search(r"Time:\s*([0-9.]+) seconds", text)
            quads = re.search(r"Quads:\s*(\d+)", text)
            r = {"ok": os.path.exists(out) and p.returncode == 0, "returncode": p.returncode, "wall_s": round(wall, 2),
                 "said_s": float(said.group(1)) if said else None,
                 "peak_mb": round(int(rss.group(1)) / 1048576.0, 1) if rss else None,
                 "said_quads": int(quads.group(1)) if quads else None, "args": ar_args(name, target)}
            if not r["ok"]:
                r["tail"] = text[-600:]
            res["%s_%d" % (name, target)] = r
            print("ar %-16s %5d: %s" % (name, target, json.dumps(r)[:200]), flush=True)
            json.dump(res, open(path, "w"), indent=1)
    return res


# ------------------------------------------------------------------------------------------- our test instance
class Run:
    """A test instance of ours (evallib.Instance: own short socket, scratch settings and Claude config) with a watchdog
    (copied from tests/mcp/test_batch39q_live.py): killed above 1.5 GB resident or when one call runs too long."""
    LIMIT_MB, LIMIT_S, LIMIT_REMESH_S = 1500, 90, 300
    # Card 39T3: on a machine busy with other builds a QuadRemesh call may take longer; DNURBS_BENCH_REMESH_S raises its
    # limit (the memory limit stays).
    LIMIT_REMESH_S = int(os.environ.get("DNURBS_BENCH_REMESH_S", LIMIT_REMESH_S))

    def __init__(self, app):
        import evallib
        self.evallib = evallib
        self.scratch = tempfile.mkdtemp(prefix="dn39t-")
        # Card 39W2: --tag gives the socket its own prefix (each card's runs on its own short socket).
        self.sock = "/tmp/%s-%d.sock" % (SOCK_TAG, os.getpid())
        self.inst = evallib.Instance(app, self.sock, self.scratch, tier="Full").start()
        self.peak, self.killed, self.call_started, self.limit = 0.0, "", None, self.LIMIT_S
        self.stop_flag = False
        threading.Thread(target=self._loop, daemon=True).start()
        self.m = evallib.Mcp(app, self.sock, self.scratch)

    def rss(self):
        try:
            return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
        except (subprocess.CalledProcessError, ValueError, AttributeError):
            return 0.0

    def _loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started is not None and time.time() - self.call_started > self.limit
            if (mb > self.LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > self.LIMIT_MB else "a call over %d s" % self.limit
                self.inst.proc.kill()
            time.sleep(0.1)

    def raw(self, tool, limit=None, **args):
        self.limit = limit or self.LIMIT_S
        self.call_started = time.time()
        try:
            r = self.m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=self.limit + 10)
        finally:
            self.call_started = None
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        pngs = [base64.b64decode(c["data"]) for c in res.get("content", []) if c.get("type") == "image"]
        return text, pngs

    def call(self, tool, limit=None, **args):
        return self.raw(tool, limit=limit, **args)[0]

    def run(self, line, limit=None):
        return self.call("run_command", limit=limit, command=line)

    def alive(self):
        return self.inst.proc is not None and self.inst.proc.poll() is None

    def ids(self):
        out = []
        for line in self.call("get_scene").splitlines():
            if line.startswith("{"):
                try:
                    o = json.loads(line)
                except ValueError:
                    continue
                if "id" in o:
                    out.append(int(o["id"]))
        return out

    def new_ids(self, before):
        return [i for i in self.ids() if i not in before]

    def select(self, ids):
        """The selection made exactly ids (the select tool; a SelNone command would cancel a command waiting)."""
        self.call("select", ids=list(ids))

    def import_obj(self, path):
        before = set(self.ids())
        t = self.run('-Import "%s"' % path)
        new = self.new_ids(before)
        if len(new) != 1:
            raise RuntimeError("import %s: %s (%s)" % (path, new, t[:300]))
        return new[0]

    def export_only(self, oid, path):
        """`-ExportAll` writes what is shown: everything else hidden for it, then shown again."""
        others = [i for i in self.ids() if i != oid]
        if others:
            self.select(others)
            self.run("Hide")
        if os.path.exists(path):
            os.remove(path)
        t = self.run('-ExportAll "%s"' % path)
        # A file command asks the user first (window mcpAsk): allowed here as the user would (tests/mcp/test_batch39l_live.py).
        end = time.time() + 20
        while time.time() < end and not os.path.exists(path):
            self.evallib.ask(self.sock, {"cmd": "press", "window": "mcpAsk", "target": "Yes"}, timeout=10)
            time.sleep(0.3)
        size = -1
        while time.time() < end and os.path.exists(path) and os.path.getsize(path) != size:
            size = os.path.getsize(path)
            time.sleep(0.5)
        self.run("Show")
        self.run("SelNone")
        if not os.path.exists(path):
            raise RuntimeError("export: %s" % t[:300])

    def delete(self, ids):
        if ids:
            self.select(ids)
            self.run("Delete")

    def deviation(self, a, b):
        t = self.call("check", ids=[a, b], checks=["deviation"])
        for line in t.splitlines():
            if line.startswith("{") and '"deviation"' in line:
                try:
                    r = json.loads(line)
                except ValueError:
                    continue
                if r.get("check") == "deviation" and "max" in r:
                    return {"max": r["max"], "mean": r.get("mean"), "orig_to_result_max": r.get("a_to_b_max"),
                            "result_to_orig_max": r.get("b_to_a_max"), "samples": r.get("samples")}
        return {"error": t[:400]}

    def stop(self):
        self.stop_flag = True
        try:
            self.m.close()
        except Exception:
            pass
        self.inst.stop()


def our_quadremesh(r, oid, target, hard):
    """QuadRemesh with every option given (they are remembered between runs), Output=Mesh, then Enter."""
    before = set(r.ids())
    r.select([oid])
    base = r.rss()
    r.peak = base
    line = ("QuadRemesh TargetQuadCount=%d AdaptiveSize=50 DetectHardEdges=%s Symmetry=None Output=Mesh KeepPolygroups=No "
            "DensityPaint=No" % (target, "Yes" if hard else "No"))
    t0 = time.time()
    t = r.run(line, limit=Run.LIMIT_REMESH_S)
    if "Remeshed" not in t and r.alive():
        t += "\n" + r.call("send_input", limit=Run.LIMIT_REMESH_S, key="Enter")
    wall = time.time() - t0
    new = r.new_ids(before) if r.alive() else []
    m = re.search(r"Remeshed .*?\(from .*?, ([0-9.]+) ?s", t)
    return {"ok": len(new) == 1, "id": new[0] if new else None, "wall_s": round(wall, 2),
            "said_s": float(m.group(1)) if m else None, "peak_mb": round(r.peak, 1), "base_mb": round(base, 1),
            "said": re.findall(r"Remeshed[^\n]*", t)[:1], "killed": r.killed, "text": t[-500:] if len(new) != 1 else ""}


def stage_ours(work, app, only=None, targets=None):
    os.makedirs(os.path.join(work, "ours"), exist_ok=True)
    path = os.path.join(work, "our_runs.json")
    res = json.load(open(path)) if os.path.exists(path) else {}
    for name, kind, hard in MESHES:
        if only and name not in only:
            continue
        src = os.path.join(work, "meshes", name + ".obj")
        if not os.path.exists(src):
            print("ours: no %s, skipped" % src)
            continue
        for target in targets or TARGETS:
            key = "%s_%d" % (name, target)
            r = Run(app)  # a fresh instance for each run (one at a time): nothing of the run before in its memory
            try:
                oid = r.import_obj(src)
                q = our_quadremesh(r, oid, target, hard)
                if not r.alive():
                    q = dict(q, ok=False)
                    print("ours %s: instance stopped (%s)" % (key, r.killed))
                else:
                    if q["ok"]:
                        r.export_only(q["id"], os.path.join(work, "ours", key + ".obj"))
                        q["deviation"] = r.deviation(oid, q["id"])
                        r.delete([q["id"]])
                    arp = os.path.join(work, "ar", key + ".obj")
                    if os.path.exists(arp):
                        aid = r.import_obj(arp)
                        q["ar_deviation"] = r.deviation(oid, aid)
                    print("ours %-22s %s" % (key, json.dumps({k: q[k] for k in ("ok", "wall_s", "said_s", "peak_mb", "said")})[:220]),
                          flush=True)
            finally:
                r.stop()
            if not q["ok"]:  # the Autoremesher result's deviation still measured, in an instance of its own
                arp = os.path.join(work, "ar", key + ".obj")
                if os.path.exists(arp):
                    r = Run(app)
                    try:
                        q["ar_deviation"] = r.deviation(r.import_obj(src), r.import_obj(arp))
                    finally:
                        r.stop()
            res[key] = q
            json.dump(res, open(path, "w"), indent=1)
    return res


# --------------------------------------------------------------------------------------------------- pictures
# One per kind of mesh: (mesh, target, eye offset from the focus as a share of the size, the focus as shares of the box)
SHOTS = [
    ("humanoid_sdf", 2000, (0.35, -1.1, 0.25), (0.5, 0.5, 0.8)),
    ("torus_noise", 2000, (0.2, -0.9, 0.9), (0.5, 0.15, 0.5)),
    ("graph39r_cc", 2000, (0.6, -0.8, 0.6), (0.5, 0.5, 0.6)),
    ("cube_grid", 2000, (1.3, -1.6, 1.2), (0.5, 0.5, 0.5)),
    ("machined_part", 2000, (0.9, -1.1, 0.9), (0.5, 0.5, 0.5)),
    ("box_hole_fillet", 2000, (0.9, -1.1, 0.9), (0.5, 0.5, 0.5)),
    ("scan_like", 8000, (0.3, -0.9, 0.2), (0.5, 0.5, 0.78)),
    ("open_patch", 2000, (0.3, -0.9, 0.9), (0.5, 0.5, 0.5)),
]


def stage_shots(work, app):
    shots = os.path.join(work, "shots")
    os.makedirs(shots, exist_ok=True)
    r = Run(app)
    made = []
    try:
        r.run("MaxViewport Perspective")
        for name, target, eye, focus in SHOTS:
            ours = os.path.join(work, "ours", "%s_%d.obj" % (name, target))
            ar = os.path.join(work, "ar", "%s_%d.obj" % (name, target))
            if not (os.path.exists(ours) and os.path.exists(ar)):
                continue
            vs, fs = read_obj(ours)
            q = os.path.join(work, "ours", "%s_%d_quads.obj" % (name, target))
            # Welded and without flat faces: our own Import refuses a mesh with zero-area faces (machined_part, 39T).
            write_obj(q, *mend_slivers(*weld(vs, requad_exported(fs), 1e-7)))
            lo = [min(v[k] for v in vs) for k in range(3)]
            hi = [max(v[k] for v in vs) for k in range(3)]
            size = max(hi[k] - lo[k] for k in range(3))
            f = tuple(lo[k] + focus[k] * (hi[k] - lo[k]) for k in range(3))
            e = tuple(f[k] + eye[k] * size for k in range(3))
            pics = []
            for who, p in (("ours", q), ("ar", ar)):
                oid = r.import_obj(p)
                r.run("SelNone")
                r.call("set_camera", view="Perspective", eye=list(e), target=list(f), lens=50)
                _, pngs = r.raw("screenshot", view="Perspective", max_width=900)
                out = os.path.join(shots, "%s_%d_%s.png" % (name, target, who))
                if pngs:
                    open(out, "wb").write(pngs[0])
                    pics.append(out)
                r.delete([oid])
            if len(pics) == 2:
                both = os.path.join(shots, "%s_%d_ours_left_ar_right.png" % (name, target))
                # Side by side with Pillow when some python3 here has it (this file needs nothing beyond the standard library).
                join = ("import sys\nfrom PIL import Image\na, b = Image.open(sys.argv[1]), Image.open(sys.argv[2])\n"
                        "c = Image.new('RGB', (a.width + b.width + 8, max(a.height, b.height)), 'white')\n"
                        "c.paste(a, (0, 0)); c.paste(b, (a.width + 8, 0)); c.save(sys.argv[3])\n")
                for py in ("python3", "/usr/local/bin/python3"):
                    subprocess.run(["perl", "-e", "alarm 60; exec @ARGV", py, "-c", join, pics[0], pics[1], both],
                                   stderr=subprocess.DEVNULL)
                    if os.path.exists(both):
                        break
                made.append(both if os.path.exists(both) else pics[0])
            print("shot", name, made[-1] if made else "-", flush=True)
    finally:
        r.stop()
    return made


# ------------------------------------------------------------------------------------- meshes made in our app
# The user's 39R graph (tests/mcp/test_batch39r_live.py): 20 lines -> Mesh From Lines -> Face Frames 2.8 -> Thicken 3.31
# -> Catmull-Clark / Loop, Level 3, Keep Borders No.
G_BOTTOM = [(-14.0808, 27.8446, 0), (-36.0958, 6.38155, 0), (-7.0886, -20.3465, 0), (25.6099, -11.9739, 0), (34.9174, 12.0922, 0),
            (25.156, 27.3672, 0)]
G_TOP = [(-14.0808, 38.0194, 10.4023), (-55.4034, 6.38155, 26.1098), (-7.0886, -20.3465, 22.4975), (25.6099, -23.4911, 23.0574),
         (49.9742, 12.0922, 24.5574), (25.156, 37.049, 26.1098)]
G_APEX = (6.09569, 12.9857, 27.775)
G_LINES = [(G_TOP[3], G_BOTTOM[2]), (G_TOP[3], G_BOTTOM[3]), (G_TOP[4], G_BOTTOM[4]), (G_BOTTOM[3], G_TOP[4]), (G_TOP[5], G_BOTTOM[4]),
           (G_TOP[5], G_BOTTOM[5]), (G_TOP[0], G_BOTTOM[0]), (G_TOP[1], G_BOTTOM[1]), (G_TOP[2], G_BOTTOM[2]), (G_TOP[2], G_BOTTOM[1]),
           (G_BOTTOM[1], G_TOP[0]), (G_TOP[0], G_BOTTOM[5])]


def pt(p):
    return ",".join("%g" % c for c in p)


def new_id(text):
    m = re.findall(r"new: id (\d+)", text)
    return int(m[-1]) if m else None


def make_graph39r(r, work):
    ids = []
    for ring in (G_BOTTOM, G_TOP):
        ids += [int(x) for x in re.findall(r"new: id (\d+)", r.run("Polyline " + " ".join(pt(p) for p in ring) + " Close"))]
    for p in G_TOP:
        ids += [int(x) for x in re.findall(r"new: id (\d+)", r.run("Line %s %s" % (pt(G_APEX), pt(p))))]
    for a, b in G_LINES:
        ids += [int(x) for x in re.findall(r"new: id (\d+)", r.run("Line %s %s" % (pt(a), pt(b))))]
    nodes = [{"name": "pick", "kind": "model.pick", "refs": {"object_ids": ids}}, {"name": "ex", "kind": "curve.explode"},
             {"name": "mfl", "kind": "cmd:mesh.mesh_from_lines"},
             {"name": "fr", "kind": "mesh.frame", "set": {"Width": 2.8, "By Ratio": False}},
             {"name": "th", "kind": "mesh.thicken", "set": {"Distance": 3.31, "Both Sides": False}},
             {"name": "cc", "kind": "mesh.catmull_clark", "set": {"Level": 3, "Keep Borders": False}},
             {"name": "lp", "kind": "mesh.loop", "set": {"Level": 3, "Keep Borders": False}}]
    links = ["pick.Geometry -> ex.Curve", "ex.Segments -> mfl.Geometry [flatten]", "mfl.Result -> fr.Mesh", "fr.Mesh -> th.Mesh",
             "th.Mesh -> cc.Mesh", "th.Mesh -> lp.Mesh"]
    t = r.call("nodes", op="build", clear=True, nodes=nodes, links=links)
    st = {}
    for line in r.call("nodes", op="state").splitlines():
        if line.startswith("{"):
            try:
                o = json.loads(line)
            except ValueError:
                continue
            st[o.get("props", {}).get("name", "")] = o
    for name, out in (("cc", "graph39r_cc"), ("lp", "graph39r_loop")):
        before = set(r.ids())
        r.call("nodes", op="bake", ids=[st.get(name, {}).get("id", 0)])
        new = r.new_ids(before)
        if len(new) != 1:
            print("make: %s not baked (%s)" % (out, t[:300]))
            continue
        r.export_only(new[0], os.path.join(work, "meshes", out + ".obj"))
        r.delete([new[0]])
    r.call("nodes", op="build", clear=True, nodes=[], links=[])
    r.delete(ids)


def make_box_hole_fillet(r, work):
    box = new_id(r.run("Box 0,0,0 60,40,0 30"))
    r.select([box])
    r.run("FilletEdge Radius=5 Variable=No")
    for click in ([0, 0, 15], [60, 0, 15], [60, 40, 15], [0, 40, 15], [30, 0, 30], [60, 20, 30], [30, 40, 30], [0, 20, 30]):
        r.call("send_input", click=click)
    r.call("send_input", key="Enter")
    r.run("SelNone")
    body = r.ids()
    cyl = new_id(r.run("Cylinder 30,20,-5 9 40"))
    r.select([b for b in body])
    t = r.run("BooleanDifference")
    if "running: (none)" not in t:
        r.select([cyl])
        r.call("send_input", key="Enter")
    r.run("SelNone")
    left = r.ids()
    if len(left) != 1:
        print("make: box_hole_fillet left %s" % left)
    r.export_only(left[0], os.path.join(work, "meshes", "box_hole_fillet.obj"))
    r.delete(left)


def make_machined_part(r, work):
    base = new_id(r.run("Box 0,0,0 80,50,0 10"))
    up = new_id(r.run("Box 0,0,0 12,50,0 55"))
    rib = new_id(r.run("Box 12,22,10 40,28,10 25"))
    r.select([base, up, rib])
    r.run("BooleanUnion")
    r.run("SelNone")
    body = r.ids()
    cutters = [new_id(r.run("Cylinder 55,14,-5 5 30")), new_id(r.run("Cylinder 55,36,-5 5 30")),
               new_id(r.run("Box 60,20,6 85,30,6 10"))]
    cutters.append(new_id(r.run("Cylinder Axis=X -5,25,38 8 30")))
    r.select(body)
    t = r.run("BooleanDifference")
    if "running: (none)" not in t:
        r.select([c for c in cutters if c])
        r.call("send_input", key="Enter")
    r.run("SelNone")
    left = r.ids()
    if len(left) != 1:
        print("make: machined_part left %s" % left)
    r.export_only(left[0], os.path.join(work, "meshes", "machined_part.obj"))
    r.delete(left)


def mend_slivers(vs, fs):
    """A Brep's display mesh welded can keep flat triangles (all three corners on one line) lying over an edge that is
    already closed by its two faces: dropped, so the mesh is closed (the same file for both tools)."""
    out = []
    for t in fs:
        p = [vs[i] for i in t]
        L = max(norm(sub(p[(k + 1) % len(p)], p[k])) for k in range(len(p)))
        if len(t) == 3 and norm(cross(sub(p[1], p[0]), sub(p[2], p[0]))) <= 1e-9 * L * L:
            continue
        out.append(t)
    return vs, out


def stage_make(work, app, only=None):
    os.makedirs(os.path.join(work, "meshes"), exist_ok=True)
    for name, gen in GENERATED.items():
        if only and name not in only:
            continue
        vs, fs = gen()
        write_obj(os.path.join(work, "meshes", name + ".obj"), vs, fs)
        print("made %s: %d points, %d triangles" % (name, len(vs), len(fs)), flush=True)
    app_made = [("box_hole_fillet", make_box_hole_fillet), ("machined_part", make_machined_part), ("graph39r_cc", make_graph39r)]
    todo = [(n, f) for n, f in app_made if not only or n in only or (f is make_graph39r and "graph39r_loop" in only)]
    if not todo:
        return
    r = Run(app)
    try:
        for name, f in todo:
            f(r, work)
            print("made %s in our app" % name, flush=True)
    finally:
        r.stop()
    # Exported per object face by face: points at one place made one, flat slivers mended (both tools get this file).
    for name in ("box_hole_fillet", "machined_part", "graph39r_cc", "graph39r_loop"):
        p = os.path.join(work, "meshes", name + ".obj")
        if os.path.exists(p) and (not only or name in only or name.startswith("graph39r")):
            vs, fs = read_obj(p)
            vs, fs = weld(vs, fs, 1e-5 * bbox_diag(vs))
            vs, fs = compact(*mend_slivers(vs, fs))
            write_obj(p, vs, fs)
            m = measure_mesh(vs, fs, 1)
            print("cleaned %s: %d points, %d triangles, open %d, non-manifold %d" % (name, len(vs), len(fs), m["open_edges"],
                                                                                     m["nonmanifold_edges"]), flush=True)


# ---------------------------------------------------------------------------------------------- measure, report
def stage_measure(work, only=None):
    path = os.path.join(work, "measured.json")
    res = json.load(open(path)) if os.path.exists(path) else {}
    for name, kind, hard in MESHES:
        if only and name not in only:
            continue
        src = os.path.join(work, "meshes", name + ".obj")
        if not os.path.exists(src):
            continue
        svs, sfs = read_obj(src)
        diag = bbox_diag(svs)
        for target in TARGETS:
            key = "%s_%d" % (name, target)
            row = {"mesh": name, "kind": kind, "target": target, "input_faces": len(sfs), "diag": diag}
            for who, p, requad in (("ours", os.path.join(work, "ours", key + ".obj"), True), ("ar", os.path.join(work, "ar", key + ".obj"), False)):
                if not os.path.exists(p):
                    row[who] = None
                    continue
                vs, fs = read_obj(p)
                if requad:
                    fs = requad_exported(fs)
                row[who] = measure_mesh(vs, fs, target, (svs, sfs), hard=True)
            res[key] = row
            print("measured", key, flush=True)
            json.dump(res, open(path, "w"), indent=1)
    return res


def f3(x, n=2):
    return "-" if x is None else ("%." + str(n) + "f") % x


def stage_report(work, outdir, out_name="results.json", card="39T"):
    measured = json.load(open(os.path.join(work, "measured.json")))
    ours = json.load(open(os.path.join(work, "our_runs.json")))
    # Card 39W2: a run of ours only (no Autoremesher this time) has no ar_runs.json.
    arp = os.path.join(work, "ar_runs.json")
    ar = json.load(open(arp)) if os.path.exists(arp) else {}
    rows = []
    for name, kind, hard in MESHES:
        for target in TARGETS:
            key = "%s_%d" % (name, target)
            if key not in measured:
                continue
            m = measured[key]
            diag = m["diag"]
            row = {"mesh": name, "kind": kind, "target": target, "input_faces": m["input_faces"], "bbox_diag": round(diag, 4),
                   "hard_edges_asked": hard}
            for who, run, dev in (("ours", ours.get(key, {}), ours.get(key, {}).get("deviation")),
                                  ("autoremesher", ar.get(key, {}), ours.get(key, {}).get("ar_deviation"))):
                q = m["ours" if who == "ours" else "ar"]
                d = {"ran": bool(q), "time_s": run.get("said_s"), "wall_s": run.get("wall_s"), "peak_mb": run.get("peak_mb")}
                if who == "ours":
                    d["instance_base_mb"] = run.get("base_mb")
                    if run.get("killed"):
                        d["stopped_by_watchdog"] = run["killed"]
                if q:
                    d.update({k: q[k] for k in q if k not in ("edge_mean",)})
                    for k in ("sharp_dist_mean", "sharp_dist_max"):
                        if k in q:
                            d[k + "_pct_diag"] = round(100 * q[k] / diag, 3)
                            d.pop(k, None)
                if dev and "max" in dev:
                    d["dev_max_pct_diag"] = round(100 * dev["max"] / diag, 3)
                    d["dev_mean_pct_diag"] = round(100 * dev["mean"] / diag, 4)
                    d["dev_orig_to_result_pct"] = round(100 * (dev.get("orig_to_result_max") or 0) / diag, 3)
                    d["dev_result_to_orig_pct"] = round(100 * (dev.get("result_to_orig_max") or 0) / diag, 3)
                row[who] = d
            rows.append(row)
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, out_name), "w") as f:
        json.dump({"card": card, "date": time.strftime("%Y-%m-%d"), "targets": list(TARGETS), "sharp_deg": SHARP_DEG,
                   "notes": "deviation from `check deviation` in a test instance (about 4000 points each way); quad numbers "
                            "from tools/eval/quadremesh_bench.py; ours: AdaptiveSize=50, DetectHardEdges only on the hard-surface "
                            "meshes, Output=Mesh; Autoremesher: its defaults; times: what each says it took (ours: the command's "
                            "own seconds; Autoremesher: its report), peak_mb: resident (ours: the whole instance)",
                   "rows": rows}, f, indent=1)
    hdr = ("| 网格 | 目标 | 工具 | 面（四/非四） | 偏目标 | 奇异点（每千面） | 角偏均/95% | 长宽比均/95% | 偏差最大/平均 %对角线 | "
           "尖棱保住 | 开口/非流形/同向边 | 秒 | 峰值 MB |")
    lines = [hdr, "|" + "---|" * 13]
    for row in rows:
        for who, label in (("ours", "我们"), ("autoremesher", "AR")):
            if who == "autoremesher" and not ar:
                continue
            d = row.get(who) or {}
            if not d.get("ran"):
                why = "超过 1.5 GB，看门狗停（%s s 时）" % f3(d.get("wall_s"), 0) if d.get("stopped_by_watchdog") else "失败"
                lines.append("| %s | %d | %s | %s |||||||| - | %s |" % (row["mesh"], row["target"], label, why, f3(d.get("peak_mb"), 0)))
                continue
            sharp = "%d%%" % round(100 * d["sharp_kept_share"]) if row["hard_edges_asked"] and "sharp_kept_share" in d else "-"
            lines.append("| %s | %d | %s | %d（%d/%d） | %+.0f%% | %d（%.0f） | %s°/%s° | %s/%s | %s/%s | %s | %d/%d/%d | %s | %s |" % (
                row["mesh"], row["target"], label, d["faces"], d["quads"], d["triangles"] + d["other"], 100 * d["count_off"],
                d["irregular_inner"], 1000.0 * d["irregular_inner"] / max(1, d["faces"]), f3(d["angle_dev_mean"], 1),
                f3(d["angle_dev_p95"], 1), f3(d["aspect_mean"]),
                f3(d["aspect_p95"]), f3(d.get("dev_max_pct_diag"), 2), f3(d.get("dev_mean_pct_diag"), 3), sharp,
                d["open_edges"], d["nonmanifold_edges"], d["flipped_edges"], f3(d.get("time_s"), 1), f3(d.get("peak_mb"), 0)))
    table = "\n".join(lines)
    print(table)
    return table


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stage", choices=["make", "ar", "ours", "measure", "report", "shots", "all"])
    ap.add_argument("--work", required=True)
    ap.add_argument("--ar", default="")
    ap.add_argument("--app", default=os.path.join(REPO, "build", "Sophicfire.app", "Contents", "MacOS", "Sophicfire"))
    ap.add_argument("--only", nargs="*")
    ap.add_argument("--targets", nargs="*", type=int)
    ap.add_argument("--out", default=os.path.join(REPO, "data", "mcp", "eval", "results", "quadremesh_bench"))
    # Card 39W2: a later card's numbers saved beside the first ones (not over them), on a socket of its own.
    ap.add_argument("--name", default="results.json")
    ap.add_argument("--card", default="39T")
    ap.add_argument("--tag", "--sock-prefix", dest="tag", default="t39")
    a = ap.parse_args()
    global SOCK_TAG
    SOCK_TAG = a.tag
    if a.stage in ("make", "all"):
        stage_make(a.work, a.app, a.only)
    if a.stage in ("ar", "all"):
        stage_ar(a.work, a.ar, a.only)
    if a.stage in ("ours", "all"):
        stage_ours(a.work, a.app, a.only, a.targets)
    if a.stage in ("measure", "all"):
        stage_measure(a.work, a.only)
    if a.stage in ("report", "all"):
        stage_report(a.work, a.out, a.name, a.card)
    if a.stage in ("shots", "all"):
        stage_shots(a.work, a.app)


if __name__ == "__main__":
    main()
