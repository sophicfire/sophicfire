// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 46E: homes on a storey split into units (BuildingUnits.h). Our own rules, from how housing plans are commonly
// drawn (unit frontages a whole number of structural bays, corridors 1.5-1.8 m, cores on the corridor, lobbies round a
// tower's core); no code from elsewhere.
#include "core/arch/BuildingUnits.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "core/arch/StraightSkeleton.h"

namespace dn::arch::building::units {

namespace urban = dn::urban;
namespace skel = dn::arch::skel;

Ring Core::ring() const
{
    const ON_2dVector n(-dir.y, dir.x);
    return {c - dir * (l / 2) - n * (w / 2), c + dir * (l / 2) - n * (w / 2), c + dir * (l / 2) + n * (w / 2), c - dir * (l / 2) + n * (w / 2)};
}

namespace {

double len(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

Ring rectRing(const Pt& o, const ON_2dVector& u, double u0, double u1, const ON_2dVector& n, double v0, double v1)
{
    return {o + u * u0 + n * v0, o + u * u1 + n * v0, o + u * u1 + n * v1, o + u * u0 + n * v1};
}

void addRing(const Ring& r, std::vector<urban::Seg>& segs) { urban::addSegments(r, segs); }

// The middle line as segments with their place along it.
struct AxisSeg {
    Pt a, b;
    ON_2dVector u, n;  // along, left
    double s0 = 0, L = 0, width = 0;
    int line = 0;
    bool first = false, last = false;  // of an open line
};

struct Line {
    double length = 0, e0 = 0, e1 = 0;  // e0, e1: how far the plan goes on past its open ends
    bool closed = false;
    int n = 1;                           // slices
    std::vector<double> cuts;            // where one slice ends and the next begins (along it, from its start)
    int base = 0;                        // first label of its units
    double c0 = 0, c1 = 0;               // the corridor's run along it
    double side = 1;                     // single-loaded: the corridor's side (+1 left of the line, -1 right)
};

// How far from p along d to the ring (the nearest crossing ahead; 0 if none).
double rayToRing(const Pt& p, const ON_2dVector& d, const Ring& r)
{
    double best = 0;
    bool any = false;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt& a = r[i];
        const Pt& b = r[(i + 1) % r.size()];
        const ON_2dVector e = b - a;
        const double den = d.x * e.y - d.y * e.x;
        if (std::fabs(den) < 1e-12) continue;
        const ON_2dVector w = a - p;
        const double t = (w.x * e.y - w.y * e.x) / den, s = (w.x * d.y - w.y * d.x) / den;
        if (t > 1e-9 && s >= -1e-9 && s <= 1 + 1e-9 && (!any || t < best)) best = t, any = true;
    }
    return best;
}

}  // namespace

Layout layout(const Region& plan, const std::vector<Core>& cores, const Params& p)
{
    Layout out;
    const double m = p.m;
    std::vector<Pt> all = plan.outer;
    for (const Ring& h : plan.holes) all.insert(all.end(), h.begin(), h.end());
    const double eps = urban::epsFor(all);
    // Inside the outer walls.
    Region inner;
    {
        auto parts = urban::inset(plan, p.wall, eps);
        if (parts.empty()) return out.notes.push_back("the plan is too small for units inside its walls"), out;
        inner = *std::max_element(parts.begin(), parts.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
    }
    std::vector<Ring> coreRings;
    double coreArea = 0;
    for (const Core& c : cores) {
        coreRings.push_back(c.ring());
        coreArea += c.l * c.w;
    }
    auto inCore = [&](const Pt& q) {
        for (const Ring& r : coreRings)
            if (urban::inRing(r, q)) return true;
        return false;
    };
    out.net = inner.area() - coreArea;
    const double cw = std::max(0.9 * m, p.corridor);
    const double target = std::max(25.0 * m * m, p.unitArea);

    // The middle line.
    std::vector<skel::Loop> loops{{plan.outer, {}}};
    for (const Ring& h : plan.holes) loops.push_back({h, {}});
    std::string why;
    const auto ax = skel::medialAxis(loops, false, 0, &why);
    double total = 0, wsum = 0;
    for (const auto& l : ax)
        for (size_t i = 1; i < l.pts.size(); ++i) {
            const double sl = len(l.pts[i] - l.pts[i - 1]);
            total += sl;
            if (l.width.size() == l.pts.size()) wsum += sl * 0.5 * (l.width[i] + l.width[i - 1]);
        }
    const urban::Obb ob = urban::orientedBox(plan.outer);
    const double depth = total > 0 && wsum > 0 ? wsum / total : 2 * ob.hv;
    std::string access = p.access;
    if (access != "point" && access != "double" && access != "single") {
        const bool compact = plan.holes.empty() && total < std::max(0.5 * 36 * m, 6 * m);
        access = p.type == "point" || compact || ax.empty() ? "point" : depth >= p.minDouble ? "double" : "single";
    }
    if (access != "point" && ax.empty()) access = "point";
    out.access = access;

    std::vector<urban::Seg> segs;
    addSegments(inner, segs);
    for (const Ring& r : coreRings) addRing(r, segs);
    std::vector<Ring> corridorRects;
    std::function<int(const Pt&)> unitLabel;
    int labels = 1;  // 0: corridor

    if (access == "point") {
        // A lobby round each core; the units round it, cut at even lengths of facade from the middle of the longest side.
        Pt centre = ob.c;
        if (!cores.empty()) {
            centre = Pt(0, 0);
            for (const Core& c : cores) centre = centre + ON_2dVector(c.c.x, c.c.y) / double(cores.size());
            for (const Core& c : cores) {
                Core g = c;
                g.l += 2 * cw, g.w += 2 * cw;
                corridorRects.push_back(g.ring());
            }
        } else {
            // No core (a small plan): a small hall in the middle.
            Core g{ob.c, ob.u, 2 * cw, 2 * cw};
            corridorRects.push_back(g.ring());
        }
        double lobby = 0;
        for (const Ring& r : corridorRects) lobby += std::fabs(urban::signedArea(r));
        const double unitsArea = std::max(0.0, out.net - lobby + coreArea);  // the lobby boxes hold the cores
        const int n = std::clamp(int(std::lround(unitsArea / target)), 2, 12);
        // Points round the inside face at even lengths, from the middle of the longest edge.
        const Ring& o = inner.outer;
        std::vector<double> at(o.size() + 1, 0);
        size_t longest = 0;
        for (size_t i = 0; i < o.size(); ++i) {
            const double l = len(o[(i + 1) % o.size()] - o[i]);
            at[i + 1] = at[i] + l;
            if (l > len(o[(longest + 1) % o.size()] - o[longest])) longest = i;
        }
        const double per = at.back();
        const double start = at[longest] + 0.5 * (at[longest + 1] - at[longest]);
        std::vector<double> angles;
        for (int k = 0; k < n; ++k) {
            double s = std::fmod(start + per * k / n, per);
            size_t i = 0;
            while (i + 1 < at.size() - 1 && at[i + 1] < s) ++i;
            const double t = (s - at[i]) / std::max(1e-12, at[i + 1] - at[i]);
            const Pt q = o[i] + (o[(i + 1) % o.size()] - o[i]) * t;
            const ON_2dVector d = q - centre;
            angles.push_back(std::atan2(d.y, d.x));
            segs.push_back({centre, centre + d * 1.6});
        }
        std::vector<double> sorted = angles;
        std::sort(sorted.begin(), sorted.end());
        unitLabel = [sorted, centre](const Pt& q) {
            const double a = std::atan2(q.y - centre.y, q.x - centre.x);
            int k = int(std::upper_bound(sorted.begin(), sorted.end(), a) - sorted.begin()) - 1;
            if (k < 0) k = int(sorted.size()) - 1;
            return 1 + k;
        };
        labels = 1 + n;
    } else {
        // Corridor along the middle line (double) or along its north / courtyard side (single).
        std::vector<AxisSeg> as;
        std::vector<Line> lines;
        for (size_t li = 0; li < ax.size(); ++li) {
            const auto& l = ax[li];
            if (l.pts.size() < 2) continue;
            Line L;
            L.closed = len(l.pts.front() - l.pts.back()) < 10 * eps;
            const size_t first = as.size();
            for (size_t i = 1; i < l.pts.size(); ++i) {
                AxisSeg s;
                s.a = l.pts[i - 1], s.b = l.pts[i];
                s.L = len(s.b - s.a);
                if (!(s.L > eps)) continue;
                s.u = (s.b - s.a) / s.L, s.n = ON_2dVector(-s.u.y, s.u.x);
                s.s0 = L.length;
                s.width = l.width.size() == l.pts.size() ? 0.5 * (l.width[i] + l.width[i - 1]) : depth;
                s.line = int(lines.size());
                L.length += s.L;
                as.push_back(s);
            }
            if (as.size() == first) continue;
            if (!L.closed) {
                as[first].first = true, as.back().last = true;
                L.e0 = rayToRing(as[first].a, -as[first].u, inner.outer);
                L.e1 = rayToRing(as.back().b, as.back().u, inner.outer);
            }
            lines.push_back(L);
        }
        if (as.empty()) return out.notes.push_back("no middle line to lay units along"), out;
        // Which side the single-loaded corridor takes: the courtyard for a loop (its inside), else the north.
        for (size_t li = 0; li < lines.size(); ++li) {
            double northness = 0, turn = 0;
            for (const AxisSeg& s : as)
                if (s.line == int(li)) northness += s.n.y * s.L, turn += s.a.x * s.b.y - s.b.x * s.a.y;
            lines[li].side = lines[li].closed ? (turn >= 0 ? 1 : -1) : (northness >= 0 ? 1 : -1);
        }
        // Slices: a whole number of bays wide, about the target area each. Double-loaded lines end in full-depth units
        // half a slice long (as large as the others); the corridor reaches them and every core.
        for (Line& L : lines) {
            const double run = L.e0 + L.length + L.e1;
            const double unitDepth = access == "double" ? std::max(3 * m, 0.5 * (depth - 2 * p.wall - cw)) : std::max(3 * m, depth - 2 * p.wall - cw);
            const double bays = std::max(2.0, std::round(target / unitDepth / p.bay));
            const double want = bays * p.bay;
            const bool ends = access == "double" && !L.closed;
            if (ends && run >= 2 * want) {
                const int inner = std::max(1, int(std::lround(run / want)) - 1);
                const double w = run / (inner + 1);
                for (int k = 0; k <= inner; ++k) L.cuts.push_back(-L.e0 + w / 2 + k * w);
            } else {
                const int n = std::max(1, int(std::lround(run / want)));
                for (int k = 1; k < n; ++k) L.cuts.push_back(-L.e0 + k * run / n);
            }
            L.n = int(L.cuts.size()) + 1;
            L.base = labels;
            labels += 2 * L.n;
            if (!ends) L.c0 = -L.e0, L.c1 = L.length + L.e1;
            else if (L.n >= 3) L.c0 = L.cuts.front(), L.c1 = L.cuts.back();
            else L.c0 = -L.e0 + cw, L.c1 = L.length + L.e1 - cw;
        }
        // The corridor's reach covers the cores on it.
        for (const Core& c : cores) {
            double best = 1e300;
            const AxisSeg* near = nullptr;
            for (const AxisSeg& s : as) {
                double t = 0;
                const double d = urban::distToSegment(c.c, s.a, s.b, &t);
                if (d < best) best = d, near = &s;
            }
            if (!near) continue;
            Line& L = lines[size_t(near->line)];
            if (L.closed) continue;
            const double sc = near->s0 + (c.c - near->a) * near->u;
            const double half = 0.5 * (std::fabs(c.dir * near->u) * c.l + std::fabs(c.dir * near->n) * c.w);
            L.c0 = std::min(L.c0, sc - half), L.c1 = std::max(L.c1, sc + half);
        }
        for (Line& L : lines) L.c0 = std::max(L.c0, -L.e0), L.c1 = std::min(L.c1, L.length + L.e1);
        // Corridor rectangles per segment (overlapping a corridor's width at bends), and lobbies joining the cores to a
        // single-loaded corridor.
        // A strip at offset v (left of the line positive) meets its neighbour's on the mitre: at a joint turning left by
        // phi it starts v tan(phi/2) along the segment (shorter on the inside of the turn, longer on the outside). Each
        // strip runs to the farther of its two edges' mitre points, so the strips meet without stubs past the bend.
        auto joint = [&](size_t i, bool atStart) -> const AxisSeg* {
            const AxisSeg& s = as[i];
            if (atStart ? s.first : s.last) return nullptr;
            const int line = s.line;
            size_t j = i;
            if (atStart) {
                if (i > 0 && as[i - 1].line == line) return &as[i - 1];
                while (j + 1 < as.size() && as[j + 1].line == line) ++j;  // a closed line: its last segment
            } else {
                if (i + 1 < as.size() && as[i + 1].line == line) return &as[i + 1];
                while (j > 0 && as[j - 1].line == line) --j;  // its first
            }
            return j != i ? &as[j] : nullptr;
        };
        auto mitreTan = [](const ON_2dVector& u0, const ON_2dVector& u1) {
            const double phi = std::atan2(u0.x * u1.y - u0.y * u1.x, u0 * u1);  // left turn positive
            return std::tan(std::clamp(phi, -2.6, 2.6) / 2);
        };
        for (size_t si = 0; si < as.size(); ++si) {
            const AxisSeg& s = as[si];
            const Line& L = lines[size_t(s.line)];
            const double half = 0.5 * s.width;
            double v0 = -cw / 2, v1 = cw / 2;
            if (access == "single") {
                const double outer = half - p.wall;
                v0 = L.side > 0 ? outer - cw : -outer, v1 = L.side > 0 ? outer : -outer + cw;
            }
            double da = L.e0, db = L.e1;
            if (const AxisSeg* q = joint(si, true)) {
                const double t = mitreTan(q->u, s.u);
                da = -std::min(v0 * t, v1 * t);
            }
            if (const AxisSeg* q = joint(si, false)) {
                const double t = mitreTan(s.u, q->u);
                db = -std::min(v0 * t, v1 * t);
            }
            double a = std::max(s.s0 - da, L.c0), b = std::min(s.s0 + s.L + db, L.c1);
            if (!(b > a)) continue;
            corridorRects.push_back(rectRing(s.a, s.u, a - s.s0, b - s.s0, s.n, v0, v1));
            if (access == "single")
                for (const Core& c : cores) {
                    const double sc = s.s0 + (c.c - s.a) * s.u;
                    if (sc < s.s0 || sc > s.s0 + s.L) continue;
                    const double oc = (c.c - s.a) * s.n;
                    if (std::fabs(oc) > half) continue;
                    const double hu = 0.5 * (std::fabs(c.dir * s.u) * c.l + std::fabs(c.dir * s.n) * c.w);
                    const double hn = 0.5 * (std::fabs(c.dir * s.n) * c.l + std::fabs(c.dir * s.u) * c.w);
                    const double lo = std::min(oc - hn, v0), hi = std::max(oc + hn, v1);
                    corridorRects.push_back(rectRing(s.a, s.u, sc - hu - s.s0, sc + hu - s.s0, s.n, lo, hi));
                }
        }
        // Cut lines across the middle line between slices, and the bisectors at its bends.
        for (const Line& L : lines) {
            for (const double sk : L.cuts) {
                for (const AxisSeg& s : as) {
                    if (s.line != int(&L - &lines[0])) continue;
                    const bool in = (sk >= s.s0 || s.first) && (sk <= s.s0 + s.L || s.last);
                    if (!in) continue;
                    const Pt q = s.a + s.u * (sk - s.s0);
                    segs.push_back({q - s.n * (1.5 * s.width), q + s.n * (1.5 * s.width)});
                    break;
                }
            }
        }
        for (size_t i = 0; i < as.size(); ++i) {
            // The bend before segment i (a closed line's first segment: after its last).
            const AxisSeg* prev = joint(i, true);
            if (!prev) continue;
            ON_2dVector bis = prev->n + as[i].n;
            if (len(bis) < 1e-9) continue;
            bis = bis / len(bis);
            const double w = std::max(as[i].width, prev->width);
            segs.push_back({as[i].a - bis * (1.5 * w), as[i].a + bis * (1.5 * w)});
        }
        if (access == "double") {
            // The two sides along the middle line, past its ends too (corridor ends inside the end units are not cut).
            for (const AxisSeg& s : as) {
                const Line& L = lines[size_t(s.line)];
                segs.push_back({s.a - s.u * (s.first ? L.e0 + p.wall : 0), s.b + s.u * (s.last ? L.e1 + p.wall : 0)});
            }
        }
        unitLabel = [as, lines, access](const Pt& q) {
            double best = 1e300;
            const AxisSeg* near = nullptr;
            for (const AxisSeg& s : as) {
                double t = 0;
                const double d = urban::distToSegment(q, s.a, s.b, &t);
                if (d < best - 1e-12) best = d, near = &s;
            }
            if (!near) return 1;
            const Line& L = lines[size_t(near->line)];
            double t = (q - near->a) * near->u;
            if (!near->first) t = std::max(t, 0.0);
            if (!near->last) t = std::min(t, near->L);
            const double s = near->s0 + t;
            const int k = int(std::upper_bound(L.cuts.begin(), L.cuts.end(), s) - L.cuts.begin());
            int sideOf = (q - near->a) * near->n >= 0 ? 1 : 0;
            if (access == "single") sideOf = 0;
            else if (!L.closed && L.n >= 3 && (k == 0 || k == L.n - 1)) sideOf = 0;  // full-depth end units
            return L.base + 2 * k + sideOf;
        };
    }
    for (const Ring& r : corridorRects) addRing(r, segs);

    // Label the faces and dissolve; tiny leftovers join the corridor, small units their largest unit neighbour.
    urban::Arrangement arr(segs, eps);
    std::vector<int> label(size_t(arr.faceCount()), -1);
    for (int f = 0; f < arr.faceCount(); ++f) {
        const Pt& q = arr.faceInside(f);
        if (!inner.contains(q) || inCore(q)) continue;
        bool corr = false;
        for (const Ring& r : corridorRects)
            if (urban::inRing(r, q)) corr = true;
        label[size_t(f)] = corr ? 0 : unitLabel(q);
    }
    auto areas = [&]() {
        std::vector<double> a(size_t(labels), 0);
        for (int f = 0; f < arr.faceCount(); ++f)
            if (label[size_t(f)] >= 0) a[size_t(label[size_t(f)])] += arr.faceArea(f);
        return a;
    };
    for (int pass = 0; pass < 3; ++pass) {
        const auto a = areas();
        const auto adj = arr.adjacency(label, labels);
        std::vector<int> to(static_cast<size_t>(labels));
        for (int k = 0; k < labels; ++k) to[size_t(k)] = k;
        bool changed = false;
        for (int k = 1; k < labels; ++k) {
            if (!(a[size_t(k)] > 0)) continue;
            if (a[size_t(k)] < 6 * m * m) {
                to[size_t(k)] = 0, changed = true;  // a scrap by a core: part of the lobby
                continue;
            }
            if (a[size_t(k)] >= 0.45 * target) continue;
            // Into the smallest neighbour it shares a wall of at least a metre with (else the longest wall): corner
            // pieces even out the units either side instead of making one of them large.
            int bestN = -1;
            double bestL = 0, bestA = 1e300;
            for (const auto& [j, l] : adj[size_t(k)]) {
                if (j <= 0 || j == k || !(a[size_t(j)] > 0) || to[size_t(j)] != j) continue;
                const bool wall = l >= 1.0 * m;
                const bool better = bestN < 0 || (wall && (bestL < 1.0 * m || a[size_t(j)] < bestA)) || (!wall && bestL < 1.0 * m && l > bestL);
                if (better) bestL = l, bestA = a[size_t(j)], bestN = j;
            }
            if (bestN > 0) to[size_t(k)] = bestN, changed = true;
        }
        if (!changed) break;
        for (int& l : label)
            if (l >= 0) l = to[size_t(l)];
    }
    // Units cut off from the corridor (no shared edge) join the neighbour that has one, when there is one.
    {
        const auto adj = arr.adjacency(label, labels);
        const auto a = areas();
        std::vector<bool> reaches(size_t(labels), false);
        for (const auto& [j, l] : adj[0])
            if (l >= 0.9 * m) reaches[size_t(j)] = true;
        for (int k = 1; k < labels; ++k) {
            if (!(a[size_t(k)] > 0) || reaches[size_t(k)]) continue;
            int bestN = -1;
            double bestL = 0;
            for (const auto& [j, l] : adj[size_t(k)])
                if (j > 0 && reaches[size_t(j)] && l > bestL) bestL = l, bestN = j;
            if (bestN > 0)
                for (int& l : label)
                    if (l == k) l = bestN;
        }
    }
    const auto regions = arr.dissolve(label, labels);
    for (const Region& g : regions[0]) {
        out.corridor.push_back(g);
        out.corridorArea += g.area();
    }
    for (int k = 1; k < labels; ++k)
        for (const Region& g : regions[size_t(k)]) {
            if (!(g.area() > 1e-9 * m * m)) continue;
            if (g.area() >= 1.0 * m * m) out.units.push_back(g);
            else out.corridor.push_back(g), out.corridorArea += g.area();  // a sliver left at a bend: part of the corridor
        }
    // Units in reading order: by angle round the middle for towers, else along x then y.
    {
        const Pt c = ob.c;
        std::vector<std::pair<double, size_t>> key;
        for (size_t i = 0; i < out.units.size(); ++i) {
            const Pt q = urban::centroid(out.units[i].outer);
            const double k = access == "point" ? std::fmod(std::atan2(q.y - c.y, q.x - c.x) + 3 * ON_PI, 2 * ON_PI) : (q - c) * ob.u * 1e3 + (q - c) * ON_2dVector(-ob.u.y, ob.u.x);
            key.push_back({k, i});
        }
        std::sort(key.begin(), key.end());
        std::vector<Region> sorted;
        for (const auto& [k, i] : key) sorted.push_back(out.units[i]);
        out.units = std::move(sorted);
    }
    // The inner walls: every edge between two different rooms (units, corridor), joined end to end along each line; a
    // door gap in the longest stretch between each unit and the corridor.
    {
        // The final label of each face is that of its region; walls between labels >= 0.
        struct Run {
            Pt a, b;
            int la, lb;
        };
        std::vector<Run> runs;
        for (int h = 0; h < arr.halfEdgeCount(); h += 2) {
            const int fa = arr.faceOf(h), fb = arr.faceOf(h ^ 1);
            const int la = fa >= 0 ? label[size_t(fa)] : -1, lb = fb >= 0 ? label[size_t(fb)] : -1;
            if (la < 0 || lb < 0 || la == lb) continue;
            runs.push_back({arr.from(h), arr.to(h), std::min(la, lb), std::max(la, lb)});
        }
        // Join collinear runs of the same pair sharing an end.
        bool joined = true;
        while (joined) {
            joined = false;
            for (size_t i = 0; i < runs.size() && !joined; ++i)
                for (size_t j = i + 1; j < runs.size() && !joined; ++j) {
                    Run& x = runs[i];
                    const Run& y = runs[j];
                    if (x.la != y.la || x.lb != y.lb) continue;
                    const ON_2dVector dx = x.b - x.a, dy = y.b - y.a;
                    const double lx = len(dx), ly = len(dy);
                    if (!(lx > 0) || !(ly > 0) || std::fabs(dx.x * dy.y - dx.y * dy.x) > 1e-6 * lx * ly) continue;
                    Pt ends[4] = {x.a, x.b, y.a, y.b};
                    bool touch = false;
                    for (int s = 0; s < 2; ++s)
                        for (int t = 2; t < 4; ++t)
                            if (len(ends[s] - ends[t]) < 10 * eps) touch = true;
                    if (!touch) continue;
                    const ON_2dVector u = dx / lx;
                    double lo = 0, hi = lx;
                    for (const Pt& e : ends) lo = std::min(lo, (e - x.a) * u), hi = std::max(hi, (e - x.a) * u);
                    const Pt a0 = x.a;
                    x.a = a0 + u * lo, x.b = a0 + u * hi;
                    runs.erase(runs.begin() + long(j));
                    joined = true;
                }
        }
        std::map<int, size_t> doorRun;  // unit -> its longest run on the corridor
        for (size_t i = 0; i < runs.size(); ++i) {
            if (runs[i].la != 0) continue;
            const double l = len(runs[i].b - runs[i].a);
            const auto it = doorRun.find(runs[i].lb);
            if (l >= 1.4 * m && (it == doorRun.end() || l > len(runs[it->second].b - runs[it->second].a))) doorRun[runs[i].lb] = i;
        }
        for (size_t i = 0; i < runs.size(); ++i) {
            const Run& r = runs[i];
            Wall w{r.a, r.b, r.la == 0, false};
            const auto it = doorRun.find(r.lb);
            if (r.la == 0 && it != doorRun.end() && it->second == i) {
                // A 1 m door near the end of the run nearest the core (or its middle).
                const double l = len(r.b - r.a);
                const ON_2dVector u = (r.b - r.a) / l;
                double mid = 0.5 * l;
                if (!cores.empty()) {
                    double bd = 1e300;
                    for (const Core& c : cores)
                        for (double t : {0.15 * l + 0.6 * m, 0.85 * l - 0.6 * m}) {
                            const double d = len(r.a + u * t - c.c);
                            if (d < bd) bd = d, mid = t;
                        }
                }
                mid = std::clamp(mid, 0.6 * m, l - 0.6 * m);
                out.walls.push_back({r.a, r.a + u * (mid - 0.5 * m), true, true});
                out.walls.push_back({r.a + u * (mid + 0.5 * m), r.b, true, true});
                continue;
            }
            out.walls.push_back(w);
        }
    }
    out.ok = !out.units.empty();
    if (!out.ok) out.notes.push_back("no units fit on the plan");
    return out;
}

}  // namespace dn::arch::building::units
