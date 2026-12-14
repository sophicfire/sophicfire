// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72F: a building as a complex of cells, faces and openings, and the graph's questions (SpaceGraph.h).
#include "core/SpaceGraph.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <queue>
#include <set>

namespace dn::space {

namespace {

namespace ur = dn::urban;

constexpr double kInf = std::numeric_limits<double>::infinity();

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

double len(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
double dist2d(const ON_3dPoint& a, const ON_3dPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Outer counterclockwise, holes clockwise, repeated end points dropped.
void orient(Region& g)
{
    auto tidy = [](Ring& r) {
        if (r.size() > 1 && r.front().DistanceTo(r.back()) < 1e-12) r.pop_back();
    };
    tidy(g.outer);
    if (ur::signedArea(g.outer) < 0) std::reverse(g.outer.begin(), g.outer.end());
    for (Ring& h : g.holes) {
        tidy(h);
        if (ur::signedArea(h) > 0) std::reverse(h.begin(), h.end());
    }
}

bool inPlan(const std::vector<Region>& plan, const Pt& p)
{
    for (const Region& g : plan)
        if (g.contains(p)) return true;
    return false;
}

double planArea(const std::vector<Region>& plan)
{
    double a = 0;
    for (const Region& g : plan) a += g.area();
    return a;
}

ON_BoundingBox planBox(const std::vector<Region>& plan)
{
    ON_BoundingBox b;
    for (const Region& g : plan)
        for (const Pt& p : g.outer) b.Set(ON_3dPoint(p.x, p.y, 0), true);
    return b;
}

// Do two plan boxes meet (within `pad`)? (ON_BoundingBox::Intersection would clip the box it is called on.)
bool planBoxesMeet(const ON_BoundingBox& a, const ON_BoundingBox& b, double pad)
{
    return a.m_min.x <= b.m_max.x + pad && b.m_min.x <= a.m_max.x + pad && a.m_min.y <= b.m_max.y + pad && b.m_min.y <= a.m_max.y + pad;
}

double distToPlanEdge(const std::vector<Region>& plan, const Pt& p)
{
    double d = kInf;
    for (const Region& g : plan) {
        d = std::min(d, ur::distToRing(g.outer, p));
        for (const Ring& h : g.holes) d = std::min(d, ur::distToRing(h, p));
    }
    return d;
}

// A point well inside the plan: its largest region's centroid when inside, else the grid point farthest from its edges.
Pt insidePoint(const std::vector<Region>& plan)
{
    if (plan.empty()) return Pt(0, 0);
    const Region* big = &plan[0];
    for (const Region& g : plan)
        if (g.area() > big->area()) big = &g;
    const Pt c = ur::centroid(big->outer);
    const std::vector<Region> one{*big};
    ON_BoundingBox b = planBox(one);
    const double size = std::max(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
    if (big->contains(c) && distToPlanEdge(one, c) > 0.15 * std::min(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y)) return c;
    Pt best = c;
    double bestD = big->contains(c) ? distToPlanEdge(one, c) : -1;
    const int n = 24;
    for (int i = 1; i < n; ++i)
        for (int j = 1; j < n; ++j) {
            const Pt p(b.m_min.x + (b.m_max.x - b.m_min.x) * i / n, b.m_min.y + (b.m_max.y - b.m_min.y) * j / n);
            if (!big->contains(p)) continue;
            const double d = distToPlanEdge(one, p);
            if (d > bestD + 1e-9 * size) bestD = d, best = p;
        }
    return best;
}

struct Edge {
    Pt a, b;
    ON_2dVector u, n;  // along (unit), outward (unit)
    double L = 0;
    int region = 0;
};

std::vector<Edge> edgesOf(const std::vector<Region>& plan)
{
    std::vector<Edge> es;
    for (size_t r = 0; r < plan.size(); ++r) {
        auto add = [&](const Ring& ring) {
            for (size_t i = 0; i < ring.size(); ++i) {
                Edge e;
                e.a = ring[i], e.b = ring[(i + 1) % ring.size()];
                const ON_2dVector d = e.b - e.a;
                e.L = len(d);
                if (!(e.L > 1e-9)) continue;
                e.u = d / e.L;
                e.n = ON_2dVector(e.u.y, -e.u.x);  // the right of a counterclockwise outer ring (and of a clockwise hole): outward
                e.region = int(r);
                es.push_back(e);
            }
        };
        add(plan[r].outer);
        for (const Ring& h : plan[r].holes) add(h);
    }
    return es;
}

// The parts of [0, L] no interval covers, longer than `least`.
std::vector<std::pair<double, double>> uncovered(std::vector<std::pair<double, double>> iv, double L, double least)
{
    std::sort(iv.begin(), iv.end());
    std::vector<std::pair<double, double>> out;
    double at = 0;
    for (auto [s0, s1] : iv) {
        if (s0 > at + least) out.push_back({at, std::min(s0, L)});
        at = std::max(at, s1);
        if (at >= L) break;
    }
    if (L - at > least) out.push_back({at, L});
    return out;
}

bool circulationWord(const std::string& s)
{
    static const char* words[] = {"corridor", "hall", "lobby", "passage", "landing", "gallery", "stair", "core", "circulation", "foyer", "entry",
                                  "\xe8\xb5\xb0\xe5\xbb\x8a" /*走廊*/, "\xe9\x97\xa8\xe5\x8e\x85" /*门厅*/, "\xe5\xa4\xa7\xe5\xa0\x82" /*大堂*/,
                                  "\xe8\xbf\x87\xe9\x81\x93" /*过道*/, "\xe6\xa5\xbc\xe6\xa2\xaf" /*楼梯*/};
    const std::string l = lower(s);
    for (const char* w : words)
        if (l.find(w) != std::string::npos) return true;
    return false;
}

double r2(double v) { return std::round(v * 100) / 100; }
double r1(double v) { return std::round(v * 10) / 10; }

json::Value num(double v) { return json::Value::number(v); }
json::Value str(const std::string& s) { return json::Value::string(s); }

}  // namespace

const char* openingWord(OpeningKind k)
{
    switch (k) {
    case OpeningKind::Door: return "door";
    case OpeningKind::Window: return "window";
    case OpeningKind::Stair: return "stair";
    case OpeningKind::Open: return "open";
    }
    return "door";
}

bool readOpeningKind(const std::string& text, OpeningKind& out)
{
    const std::string l = lower(text);
    if (l == "door" || l == "exit" || l == "entrance") out = OpeningKind::Door;
    else if (l == "window" || l == "glass") out = OpeningKind::Window;
    else if (l == "stair" || l == "stairs" || l == "lift" || l == "elevator" || l == "ramp") out = OpeningKind::Stair;
    else if (l == "open" || l == "opening" || l == "passage" || l == "void") out = OpeningKind::Open;
    else return false;
    return true;
}

std::string Face::word() const
{
    if (!level) return b < 0 ? "outside wall" : "wall";
    if (b >= 0) return "slab";
    return above ? "roof" : "ground";
}

// ---------------------------------------------------------------------------------------------------------- build

Graph build(const std::vector<CellIn>& cellsIn, const std::vector<OpeningIn>& openingsIn, const Options& o)
{
    Graph G;
    G.mm = o.mm > 0 ? o.mm : 1;
    const double mm = G.mm;
    const double gap = o.gap > 0 ? o.gap : 500 * mm;
    const double least = o.minShared > 0 ? o.minShared : 300 * mm;
    const double eps = 1e-3 * mm;

    // ---- cells
    for (const CellIn& ci : cellsIn) {
        Cell c;
        c.index = int(G.cells.size());
        c.name = ci.name.empty() ? "Cell " + std::to_string(c.index + 1) : ci.name;
        c.function = ci.function, c.kind = ci.kind;
        c.plan = ci.plan;
        for (Region& g : c.plan) orient(g);
        std::erase_if(c.plan, [](const Region& g) { return g.outer.size() < 3 || !(g.area() > 0); });
        if (c.plan.empty()) {
            G.notes.push_back(c.name + ": no plan, left out");
            continue;
        }
        c.z0 = ci.z0, c.z1 = std::max(ci.z1, ci.z0);
        c.area = ci.area >= 0 ? ci.area : planArea(c.plan);
        const Pt p = insidePoint(c.plan);
        c.centre = ON_3dPoint(p.x, p.y, c.z0);
        c.source = ci.source;
        c.level = ci.level;
        c.circulation = circulationWord(c.kind) || circulationWord(c.name) || circulationWord(c.function);
        G.cells.push_back(std::move(c));
    }
    const int N = int(G.cells.size());
    // Duplicate names get a number.
    {
        std::map<std::string, int> seen;
        for (Cell& c : G.cells)
            if (++seen[lower(c.name)] > 1) c.name += " (" + std::to_string(seen[lower(c.name)]) + ")";
    }

    // ---- levels: given, or floors within half a metre together
    {
        const bool given = N > 0 && std::all_of(G.cells.begin(), G.cells.end(), [](const Cell& c) { return c.level >= 0; });
        std::vector<std::pair<double, int>> keys;  // (key, cell)
        for (const Cell& c : G.cells) keys.push_back({given ? double(c.level) : c.z0, c.index});
        std::sort(keys.begin(), keys.end());
        const double tolZ = given ? 0.5 : 500 * mm;
        double last = -kInf;
        for (auto [k, i] : keys) {
            if (G.levels.empty() || k - last > tolZ) {
                Level L;
                L.index = int(G.levels.size());
                L.z = G.cells[size_t(i)].z0;
                G.levels.push_back(L);
            }
            last = k;
            Level& L = G.levels.back();
            L.z = std::min(L.z, G.cells[size_t(i)].z0);
            L.cells.push_back(i);
            G.cells[size_t(i)].level = L.index;
        }
    }

    // ---- walls: plan edges of two cells on one line, facing each other, a wall's thickness apart at most
    auto edges = std::vector<std::vector<Edge>>(size_t(N));
    auto boxes = std::vector<ON_BoundingBox>(size_t(N));
    for (int i = 0; i < N; ++i) {
        edges[size_t(i)] = edgesOf(G.cells[size_t(i)].plan);
        boxes[size_t(i)] = planBox(G.cells[size_t(i)].plan);
    }
    // Per cell and edge: the intervals other cells (and the cell's own other regions) cover.
    auto covered = std::vector<std::vector<std::vector<std::pair<double, double>>>>(size_t(N));
    for (int i = 0; i < N; ++i) covered[size_t(i)].resize(edges[size_t(i)].size());
    auto zOverlap = [&](const Cell& a, const Cell& b) {
        const double ov = std::min(a.z1, b.z1) - std::max(a.z0, b.z0);
        const double h = std::min(a.z1 - a.z0, b.z1 - b.z0);
        return ov > std::max(0.25 * h, 1e-9) ? ov : 0.0;
    };
    auto faceOn = [&](int i, int j, size_t ei, size_t fj, bool record) {
        const Edge& e = edges[size_t(i)][ei];
        const Edge& f = edges[size_t(j)][fj];
        const double cr = e.u.x * f.u.y - e.u.y * f.u.x;
        if (std::fabs(cr) > 0.035 || e.n * f.n > -0.99) return false;
        const double da = (f.a - e.a) * e.n, db = (f.b - e.a) * e.n;
        if (da < -eps || db < -eps || da > gap + eps || db > gap + eps) return false;
        double s0 = (f.a - e.a) * e.u, s1 = (f.b - e.a) * e.u;
        if (s0 > s1) std::swap(s0, s1);
        const double lo = std::max(0.0, s0), hi = std::min(e.L, s1);
        if (hi - lo < (record ? least : eps)) return false;
        covered[size_t(i)][ei].push_back({lo, hi});
        // On f, the same stretch.
        double t0 = (e.a + e.u * lo - f.a) * f.u, t1 = (e.a + e.u * hi - f.a) * f.u;
        if (t0 > t1) std::swap(t0, t1);
        covered[size_t(j)][fj].push_back({std::max(0.0, t0), std::min(f.L, t1)});
        if (!record) return true;
        const Cell& A = G.cells[size_t(i)];
        const Cell& B = G.cells[size_t(j)];
        const double d = 0.5 * (da + db);
        Face F;
        F.a = i, F.b = j;
        F.p0 = e.a + e.u * lo + e.n * (0.5 * d);
        F.p1 = e.a + e.u * hi + e.n * (0.5 * d);
        F.z0 = std::max(A.z0, B.z0), F.z1 = std::min(A.z1, B.z1);
        F.area = (hi - lo) * (F.z1 - F.z0);
        F.mid = ON_3dPoint(0.5 * (F.p0.x + F.p1.x), 0.5 * (F.p0.y + F.p1.y), 0.5 * (F.z0 + F.z1));
        G.faces.push_back(F);
        return true;
    };
    for (int i = 0; i < N; ++i) {
        // A cell's own regions side by side cover each other (a plan cut in pieces is not walled inside).
        for (size_t ei = 0; ei < edges[size_t(i)].size(); ++ei)
            for (size_t fj = 0; fj < edges[size_t(i)].size(); ++fj)
                if (edges[size_t(i)][ei].region != edges[size_t(i)][fj].region) {
                    const Edge& e = edges[size_t(i)][ei];
                    const Edge& f = edges[size_t(i)][fj];
                    const double cr = e.u.x * f.u.y - e.u.y * f.u.x;
                    if (std::fabs(cr) > 0.035 || e.n * f.n > -0.99) continue;
                    const double da = (f.a - e.a) * e.n, db = (f.b - e.a) * e.n;
                    if (std::fabs(da) > eps * 10 || std::fabs(db) > eps * 10) continue;
                    double s0 = (f.a - e.a) * e.u, s1 = (f.b - e.a) * e.u;
                    if (s0 > s1) std::swap(s0, s1);
                    if (std::min(e.L, s1) > std::max(0.0, s0)) covered[size_t(i)][ei].push_back({std::max(0.0, s0), std::min(e.L, s1)});
                }
        for (int j = i + 1; j < N; ++j) {
            const Cell& A = G.cells[size_t(i)];
            const Cell& B = G.cells[size_t(j)];
            if (zOverlap(A, B) <= 0) continue;
            ON_BoundingBox bi = boxes[size_t(i)];
            bi.m_min -= ON_3dVector(gap + eps, gap + eps, 1), bi.m_max += ON_3dVector(gap + eps, gap + eps, 1);
            if (!planBoxesMeet(bi, boxes[size_t(j)], 0)) continue;
            for (size_t ei = 0; ei < edges[size_t(i)].size(); ++ei)
                for (size_t fj = 0; fj < edges[size_t(j)].size(); ++fj) faceOn(i, j, ei, fj, true);
        }
    }
    // Outside walls: what of each edge nothing covers.
    for (int i = 0; i < N; ++i) {
        Cell& C = G.cells[size_t(i)];
        for (size_t ei = 0; ei < edges[size_t(i)].size(); ++ei) {
            const Edge& e = edges[size_t(i)][ei];
            for (auto [lo, hi] : uncovered(covered[size_t(i)][ei], e.L, least)) {
                Face F;
                F.a = i, F.b = -1;
                F.p0 = e.a + e.u * lo, F.p1 = e.a + e.u * hi;
                F.z0 = C.z0, F.z1 = C.z1;
                F.area = (hi - lo) * (C.z1 - C.z0);
                F.mid = ON_3dPoint(0.5 * (F.p0.x + F.p1.x), 0.5 * (F.p0.y + F.p1.y), 0.5 * (F.z0 + F.z1));
                C.outsideWall += hi - lo;
                G.faces.push_back(F);
            }
        }
    }

    // ---- slabs: a cell's top under another's floor (within a slab's thickness), where their plans overlap
    const double slabTol = std::max(gap, 600 * mm);
    std::vector<double> coveredAbove(size_t(N), 0), coveredBelow(size_t(N), 0);
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < N; ++j) {
            if (i == j) continue;
            const Cell& A = G.cells[size_t(i)];  // below
            const Cell& B = G.cells[size_t(j)];  // above
            const double dz = B.z0 - A.z1;
            if (dz < -eps * 10 || dz > slabTol) continue;
            if (B.z0 <= A.z0 + eps) continue;
            if (!planBoxesMeet(boxes[size_t(i)], boxes[size_t(j)], 0)) continue;
            std::vector<ur::Seg> segs;
            for (const Region& g : A.plan) ur::addSegments(g, segs);
            for (const Region& g : B.plan) ur::addSegments(g, segs);
            const std::vector<Region> both = ur::regionWhere(segs, eps, [&](const Pt& p) { return inPlan(A.plan, p) && inPlan(B.plan, p); });
            const double ar = planArea(both);
            if (ar < least * least) continue;
            coveredAbove[size_t(i)] += ar, coveredBelow[size_t(j)] += ar;
            Face F;
            F.a = i, F.b = j, F.level = true;
            F.area = ar;
            F.z0 = F.z1 = 0.5 * (A.z1 + B.z0);
            const Pt c = insidePoint(both);
            F.mid = ON_3dPoint(c.x, c.y, F.z0);
            G.faces.push_back(F);
        }
    for (int i = 0; i < N; ++i) {
        const Cell& C = G.cells[size_t(i)];
        const double top = C.area - coveredAbove[size_t(i)], bottom = C.area - coveredBelow[size_t(i)];
        if (top > least * least) {
            Face F;
            F.a = i, F.b = -1, F.level = true, F.above = true, F.area = top, F.z0 = F.z1 = C.z1;
            F.mid = ON_3dPoint(C.centre.x, C.centre.y, C.z1);
            G.faces.push_back(F);
        }
        if (bottom > least * least) {
            Face F;
            F.a = i, F.b = -1, F.level = true, F.area = bottom, F.z0 = F.z1 = C.z0;
            F.mid = ON_3dPoint(C.centre.x, C.centre.y, C.z0);
            G.faces.push_back(F);
        }
    }
    for (size_t f = 0; f < G.faces.size(); ++f) {
        G.cells[size_t(G.faces[f].a)].faces.push_back(int(f));
        if (G.faces[f].b >= 0) G.cells[size_t(G.faces[f].b)].faces.push_back(int(f));
    }

    // ---- openings
    auto planDist = [](const Face& F, const ON_3dPoint& p) { return ur::distToSegment(Pt(p.x, p.y), F.p0, F.p1); };
    auto bestFace = [&](int a, int b, const ON_3dPoint& at, bool level) {
        int best = -1;
        double bestV = kInf;
        for (size_t f = 0; f < G.faces.size(); ++f) {
            const Face& F = G.faces[f];
            if (F.level != level) continue;
            const bool match = (F.a == a && F.b == b) || (F.a == b && F.b == a);
            if (!match) continue;
            double v;
            if (at.IsValid()) v = level ? dist2d(F.mid, at) : planDist(F, at);
            else v = -F.area;  // the largest
            if (v < bestV) bestV = v, best = int(f);
        }
        return best;
    };
    // The cell a point stands in: its floor at most 300 mm above the point, the point under its top; the highest floor.
    auto cellAt = [&](const ON_3dPoint& p) {
        int best = -1;
        for (const Cell& c : G.cells)
            if (p.z >= c.z0 - 300 * mm && p.z < c.z1 - eps && inPlan(c.plan, Pt(p.x, p.y))) {
                const Cell* b = best >= 0 ? &G.cells[size_t(best)] : nullptr;
                if (!b || c.z0 > b->z0 + eps || (std::fabs(c.z0 - b->z0) <= eps && c.area < b->area)) best = c.index;
            }
        return best;
    };
    int unplaced = 0;
    bool givenWay = false;
    for (const OpeningIn& oi : openingsIn) {
        if (oi.kind != OpeningKind::Window) givenWay = true;
        Opening op;
        op.kind = oi.kind, op.width = oi.width, op.walk = oi.walk, op.source = oi.source, op.name = oi.name;
        op.at = oi.at, op.to = oi.to;
        op.assumed = oi.name.rfind("assumed", 0) == 0;
        int a = oi.a, b = oi.b;
        const bool atSet = oi.at.IsValid();
        if (oi.kind == OpeningKind::Stair) {
            if (a < -1 && atSet) a = cellAt(oi.at);
            if (b < -1 && oi.to.IsValid()) b = cellAt(oi.to);
            if (a < 0 || b < 0 || a == b || a >= N || b >= N) {
                ++unplaced;
                continue;
            }
            const Cell& A = G.cells[size_t(a)];
            const Cell& B = G.cells[size_t(b)];
            if (!atSet) op.at = A.centre;
            if (!op.to.IsValid()) op.to = B.centre;
            if (!(op.walk > 0)) op.walk = std::max(dist2d(op.at, op.to), 2.0 * std::fabs(B.z0 - A.z0));
            op.face = bestFace(a, b, ON_3dPoint::UnsetPoint, true);
        } else if (a >= -1 && b >= -1 && (a >= 0 || b >= 0)) {
            if (a < 0) std::swap(a, b);
            if (a >= N || b >= N) {
                ++unplaced;
                continue;
            }
            op.face = bestFace(a, b, atSet ? oi.at : ON_3dPoint::UnsetPoint, false);
            if (!atSet) {
                if (op.face < 0) {
                    if (!oi.ifShared) ++unplaced;
                    continue;
                }
                const Face& F = G.faces[size_t(op.face)];
                Pt p = 0.5 * (F.p0 + F.p1);
                if (b < 0) {
                    // A door out: the outside wall of `a` nearest the hint, else its longest looking south.
                    double bestV = kInf;
                    for (size_t f = 0; f < G.faces.size(); ++f) {
                        const Face& E = G.faces[f];
                        if (E.level || E.a != a || E.b != -1) continue;
                        const ON_2dVector d = E.p1 - E.p0;
                        const double L = len(d);
                        if (L < 1200 * mm) continue;
                        const ON_2dVector n(d.y / L, -d.x / L);
                        double v;
                        if (oi.to.IsValid()) v = ur::distToSegment(Pt(oi.to.x, oi.to.y), E.p0, E.p1);
                        else v = -L * (n.y < -0.7 ? 4 : n.y < 0.1 ? 2 : 1);
                        if (v < bestV) bestV = v, op.face = int(f), p = 0.5 * (E.p0 + E.p1);
                    }
                    if (oi.to.IsValid() && op.face >= 0) {
                        const Face& E = G.faces[size_t(op.face)];
                        double t = 0;
                        ur::distToSegment(Pt(oi.to.x, oi.to.y), E.p0, E.p1, &t);
                        p = E.p0 + (E.p1 - E.p0) * std::clamp(t, 0.15, 0.85);
                    }
                }
                op.at = ON_3dPoint(p.x, p.y, G.cells[size_t(a)].z0);
            }
            if (!op.to.IsValid()) op.to = op.at;
        } else {
            // Found by where it is: the nearest wall (a window or a door in it).
            if (!atSet) {
                ++unplaced;
                continue;
            }
            double bestV = kInf;
            for (size_t f = 0; f < G.faces.size(); ++f) {
                const Face& F = G.faces[f];
                if (F.level || oi.at.z < F.z0 - 300 * mm || oi.at.z > F.z1 + eps) continue;
                const double d = planDist(F, oi.at);
                // An outside wall is preferred for a window, by a hair.
                const double v = d - (oi.kind == OpeningKind::Window && F.b < 0 ? 1e-3 * mm : 0);
                if (d <= 0.5 * gap + 400 * mm && v < bestV) bestV = v, op.face = int(f);
            }
            if (op.face < 0) {
                ++unplaced;
                continue;
            }
            a = G.faces[size_t(op.face)].a, b = G.faces[size_t(op.face)].b;
            op.to = op.at;
        }
        op.a = a, op.b = b;
        G.openings.push_back(op);
    }
    if (unplaced) G.notes.push_back(std::to_string(unplaced) + " openings were on no face between cells and are left out");

    // ---- open plan: no way given, so side by side and stacked cells are open to each other
    const std::string op = lower(o.openPlan);
    G.openPlan = op == "yes" || op == "true" || op == "on" || ((op == "auto" || op.empty()) && !givenWay && N > 1);
    if (G.openPlan) {
        int open = 0, up = 0;
        std::set<std::pair<int, int>> done;
        for (size_t f = 0; f < G.faces.size(); ++f) {
            const Face& F = G.faces[f];
            if (F.b < 0) continue;
            const std::pair<int, int> key{std::min(F.a, F.b), std::max(F.a, F.b)};
            if (done.count(key)) continue;
            bool has = false;
            for (const Opening& x : G.openings)
                if (x.kind != OpeningKind::Window && x.b >= 0 && std::min(x.a, x.b) == key.first && std::max(x.a, x.b) == key.second) has = true;
            if (has) continue;
            done.insert(key);
            Opening x;
            x.kind = F.level ? OpeningKind::Stair : OpeningKind::Open;
            x.face = int(f), x.a = F.a, x.b = F.b, x.assumed = true, x.name = F.level ? "assumed stair" : "assumed open side";
            if (F.level) {
                x.at = ON_3dPoint(F.mid.x, F.mid.y, G.cells[size_t(F.a)].z0);
                x.to = ON_3dPoint(F.mid.x, F.mid.y, G.cells[size_t(F.b)].z0);
                x.walk = 2.0 * std::fabs(x.to.z - x.at.z);
                ++up;
            } else {
                x.at = ON_3dPoint(F.mid.x, F.mid.y, std::max(G.cells[size_t(F.a)].z0, G.cells[size_t(F.b)].z0));
                x.to = x.at;
                ++open;
            }
            x.width = F.level ? 0 : ON_2dVector(F.p1 - F.p0).Length();
            G.openings.push_back(x);
        }
        G.notes.push_back("no doors or stairs given: cells side by side are taken as open to each other (" + std::to_string(open) +
                          ") and stacked ones as joined by a stair (" + std::to_string(up) + "); open_plan=no to leave them shut");
    }

    // ---- entrances
    for (const std::string& name : o.entrances) {
        std::string why;
        const int c = G.find(name, &why);
        if (c >= 0) G.entranceCells.push_back(c);
        else G.notes.push_back("entrance " + name + ": " + why);
    }
    bool anyOut = false;
    for (const Opening& x : G.openings)
        if ((x.kind == OpeningKind::Door || x.kind == OpeningKind::Open) && x.b < 0) anyOut = true;
    if (!anyOut && G.entranceCells.empty() && N > 0 && !G.levels.empty()) {
        // No way in given: the largest cell on the lowest level with an outside wall, a door in its longest south wall.
        int best = -1;
        for (int i : G.levels[0].cells)
            if (G.cells[size_t(i)].outsideWall > 0 && (best < 0 || G.cells[size_t(i)].area > G.cells[size_t(best)].area)) best = i;
        if (best >= 0) {
            // Placed as a door out is placed above: its longest wall looking south.
            double bestV = kInf;
            int face = -1;
            Pt p;
            for (size_t f = 0; f < G.faces.size(); ++f) {
                const Face& E = G.faces[f];
                if (E.level || E.a != best || E.b != -1) continue;
                const ON_2dVector d = E.p1 - E.p0;
                const double L = len(d);
                if (L < 1e-9) continue;
                const ON_2dVector n(d.y / L, -d.x / L);
                const double v = -L * (n.y < -0.7 ? 4 : n.y < 0.1 ? 2 : 1);
                if (v < bestV) bestV = v, face = int(f), p = 0.5 * (E.p0 + E.p1);
            }
            if (face >= 0) {
                Opening x;
                x.kind = OpeningKind::Door, x.face = face, x.a = best, x.b = -1, x.assumed = true, x.name = "assumed entrance";
                x.at = x.to = ON_3dPoint(p.x, p.y, G.cells[size_t(best)].z0);
                x.width = 1200 * mm;
                G.openings.push_back(x);
                G.notes.push_back("no door out given: an entrance is taken in " + G.cells[size_t(best)].name + "'s longest south-looking wall");
            }
        }
    }

    for (size_t k = 0; k < G.openings.size(); ++k) {
        Opening& x = G.openings[k];
        Cell& A = G.cells[size_t(x.a)];
        A.openings.push_back(int(k));
        if (x.b >= 0) G.cells[size_t(x.b)].openings.push_back(int(k));
        if (x.face >= 0) G.faces[size_t(x.face)].openings.push_back(int(k));
        if (x.b < 0) {
            if (x.kind == OpeningKind::Window) ++A.windows;
            else ++A.doorsOut;
        }
    }
    return G;
}

// ---------------------------------------------------------------------------------------------------------- queries

int Graph::find(const std::string& name, std::string* why) const
{
    const std::string l = lower(name);
    for (const Cell& c : cells)
        if (lower(c.name) == l) return c.index;
    for (const Cell& c : cells)
        if (lower(c.name) == "room " + l || lower(c.name) == l + " 1f") return c.index;
    int found = -1, count = 0;
    for (const Cell& c : cells)
        if (lower(c.name).find(l) != std::string::npos) found = c.index, ++count;
    if (count == 1) return found;
    if (why) {
        if (count == 0) *why = "no cell is called " + name;
        else {
            std::string names;
            int k = 0;
            for (const Cell& c : cells)
                if (lower(c.name).find(l) != std::string::npos && k++ < 6) names += (names.empty() ? "" : ", ") + c.name;
            *why = std::to_string(count) + " cells have " + name + " in their names (" + names + (count > 6 ? " ..." : "") + "); say which";
        }
    }
    return -1;
}

std::vector<int> Graph::beside(int c) const
{
    std::set<int> s;
    for (const Face& f : faces)
        if (!f.level && f.b >= 0 && (f.a == c || f.b == c)) s.insert(f.a == c ? f.b : f.a);
    return {s.begin(), s.end()};
}

std::vector<int> Graph::stacked(int c) const
{
    std::set<int> s;
    for (const Face& f : faces)
        if (f.level && f.b >= 0 && (f.a == c || f.b == c)) s.insert(f.a == c ? f.b : f.a);
    return {s.begin(), s.end()};
}

std::vector<int> Graph::connected(int c) const
{
    std::set<int> s;
    for (const Opening& x : openings)
        if (x.kind != OpeningKind::Window && x.b >= 0 && (x.a == c || x.b == c)) s.insert(x.a == c ? x.b : x.a);
    return {s.begin(), s.end()};
}

std::vector<int> Graph::entrances() const
{
    std::vector<int> out;
    for (size_t k = 0; k < openings.size(); ++k) {
        const Opening& x = openings[k];
        if ((x.kind == OpeningKind::Door || x.kind == OpeningKind::Open) && x.b < 0) {
            if (!entranceCells.empty() && std::find(entranceCells.begin(), entranceCells.end(), x.a) == entranceCells.end()) continue;
            out.push_back(int(k));
        }
    }
    return out;
}

namespace {

// Walking: states are (opening, the cell stood in after passing it). Dijkstra from the starts.
struct Walk {
    const Graph& g;
    std::vector<std::vector<int>> passable;  // per cell, its openings one walks through
    std::map<std::pair<int, int>, double> dist;
    std::map<std::pair<int, int>, std::pair<int, int>> prev;
    std::vector<std::pair<int, int>> startStates;
    std::vector<double> startCell;           // a cell started in at its centre: 0 there (from a cell)
    int fromCell = -1;

    explicit Walk(const Graph& graph) : g(graph), passable(graph.cells.size())
    {
        for (size_t k = 0; k < g.openings.size(); ++k) {
            const Opening& x = g.openings[k];
            if (x.kind == OpeningKind::Window) continue;
            passable[size_t(x.a)].push_back(int(k));
            if (x.b >= 0) passable[size_t(x.b)].push_back(int(k));
        }
    }
    ON_3dPoint pointIn(int k, int cell) const
    {
        const Opening& x = g.openings[size_t(k)];
        if (x.kind == OpeningKind::Stair && cell == x.b) return x.to;
        return x.at;
    }
    int other(int k, int cell) const
    {
        const Opening& x = g.openings[size_t(k)];
        return cell == x.a ? x.b : x.a;
    }
    double cost(int k) const
    {
        const Opening& x = g.openings[size_t(k)];
        return x.kind == OpeningKind::Stair ? x.walk : 0;
    }
    void run()
    {
        using Q = std::pair<double, std::pair<int, int>>;
        std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
        auto push = [&](std::pair<int, int> s, double d, std::pair<int, int> from) {
            auto it = dist.find(s);
            if (it != dist.end() && it->second <= d) return;
            dist[s] = d;
            prev[s] = from;
            q.push({d, s});
        };
        for (const auto& s : startStates) push(s, 0, {-1, -1});
        if (fromCell >= 0) {
            const ON_3dPoint c = g.cells[size_t(fromCell)].centre;
            for (int k : passable[size_t(fromCell)]) {
                const int to = other(k, fromCell);
                if (to < 0) continue;
                push({k, to}, dist2d(c, pointIn(k, fromCell)) + cost(k), {-1, fromCell});
            }
        }
        while (!q.empty()) {
            auto [d, s] = q.top();
            q.pop();
            if (dist[s] < d) continue;
            const auto [k, cell] = s;
            const ON_3dPoint p = pointIn(k, cell);
            for (int k2 : passable[size_t(cell)]) {
                if (k2 == k) continue;
                const int to = other(k2, cell);
                if (to < 0) continue;  // back out
                push({k2, to}, d + dist2d(p, pointIn(k2, cell)) + cost(k2), s);
            }
        }
    }
    // The best way to the cell's centre: (walk, the last state); walk infinite when not reached.
    std::pair<double, std::pair<int, int>> to(int cell) const
    {
        if (cell == fromCell) return {0, {-1, -1}};
        double best = kInf;
        std::pair<int, int> bs{-1, -1};
        const ON_3dPoint c = g.cells[size_t(cell)].centre;
        for (const auto& [s, d] : dist)
            if (s.second == cell) {
                const double v = d + dist2d(pointIn(s.first, cell), c);
                if (v < best) best = v, bs = s;
            }
        return {best, bs};
    }
};

void startsOf(const Graph& g, Walk& w, int from)
{
    if (from >= 0) {
        w.fromCell = from;
        return;
    }
    for (int k : g.entrances()) w.startStates.push_back({k, g.openings[size_t(k)].a});
    if (w.startStates.empty())
        for (int c : g.entranceCells) w.fromCell = c;  // a named entrance without a door out: start in it
}

}  // namespace

Route Graph::route(int from, int to) const
{
    Route r;
    if (to < 0 || to >= int(cells.size())) {
        r.why = "no such cell";
        return r;
    }
    Walk w(*this);
    startsOf(*this, w, from);
    if (w.startStates.empty() && w.fromCell < 0) {
        r.why = "no way in: no door to the outside (give entrance=, or doors)";
        return r;
    }
    w.run();
    const auto [d, last] = w.to(to);
    if (!(d < kInf)) {
        r.why = cells[size_t(to)].name + " is not reached" + (from >= 0 ? " from " + cells[size_t(from)].name : std::string(" from the entrance"));
        return r;
    }
    r.ok = true;
    r.length = d;
    std::vector<std::pair<int, int>> chain;
    for (auto s = last; s.first >= 0;) {
        chain.push_back(s);
        auto it = w.prev.find(s);
        if (it == w.prev.end()) break;
        s = it->second;
    }
    std::reverse(chain.begin(), chain.end());
    if (w.fromCell >= 0) {
        r.cells.push_back(w.fromCell);
        r.path.push_back(cells[size_t(w.fromCell)].centre);
    }
    for (size_t i = 0; i < chain.size(); ++i) {
        const auto [k, cell] = chain[i];
        const Opening& x = openings[size_t(k)];
        const int before = x.a == cell ? x.b : x.a;
        r.openings.push_back(k);
        r.path.push_back(w.pointIn(k, before < 0 ? cell : before));
        if (x.kind == OpeningKind::Stair) r.path.push_back(w.pointIn(k, cell));
        r.cells.push_back(cell);
    }
    if (r.cells.empty()) r.cells.push_back(to);
    r.path.push_back(cells[size_t(to)].centre);
    return r;
}

std::vector<double> Graph::walks() const
{
    std::vector<double> out(cells.size(), -1);
    Walk w(*this);
    startsOf(*this, w, -1);
    if (w.startStates.empty() && w.fromCell < 0) return out;
    w.run();
    for (size_t c = 0; c < cells.size(); ++c) {
        const double d = w.to(int(c)).first;
        if (d < kInf) out[c] = d;
    }
    return out;
}

std::vector<int> Graph::noWindow() const
{
    std::vector<int> out;
    for (const Cell& c : cells)
        if (c.windows == 0) out.push_back(c.index);
    return out;
}

CirculationReading Graph::circulation(int level) const
{
    CirculationReading R;
    R.level = level;
    if (level < 0 || level >= int(levels.size())) {
        R.why = "no level " + std::to_string(level);
        return R;
    }
    for (int c : levels[size_t(level)].cells) {
        const Cell& C = cells[size_t(c)];
        if (!C.circulation) continue;
        R.cells.push_back(c);
        R.area += C.area;
        // Its openings' points (where one walks in and out), joined by the shortest tree.
        std::vector<ON_3dPoint> pts;
        for (int k : C.openings) {
            const Opening& x = openings[size_t(k)];
            if (x.kind == OpeningKind::Window) continue;
            pts.push_back(x.kind == OpeningKind::Stair && x.b == c ? x.to : x.at);
        }
        if (pts.size() < 2) {
            // One way in: as long as it is (its plan's long side).
            std::vector<Pt> all;
            for (const Region& g : C.plan)
                for (const Pt& p : g.outer) all.push_back(p);
            ur::Obb b = ur::orientedBox(all);
            if (b.hv > b.hu) b.u = ON_2dVector(-b.u.y, b.u.x), std::swap(b.hu, b.hv);
            R.length += 2 * b.hu;
            R.lines.push_back({ON_3dPoint(b.c.x - b.u.x * b.hu, b.c.y - b.u.y * b.hu, C.z0), ON_3dPoint(b.c.x + b.u.x * b.hu, b.c.y + b.u.y * b.hu, C.z0)});
            continue;
        }
        // A long, narrow cell (a corridor): one walks along its middle line, so the length is the stretch of that line
        // between the farthest ways in, not a zigzag from door to door across it.
        {
            std::vector<Pt> all;
            for (const Region& g : C.plan)
                for (const Pt& p : g.outer) all.push_back(p);
            ur::Obb b = ur::orientedBox(all);
            if (b.hv > b.hu) b.u = ON_2dVector(-b.u.y, b.u.x), std::swap(b.hu, b.hv);
            if (b.hu > 2.5 * b.hv) {
                double lo = kInf, hi = -kInf;
                for (const ON_3dPoint& p : pts) {
                    const double t = (p.x - b.c.x) * b.u.x + (p.y - b.c.y) * b.u.y;
                    lo = std::min(lo, t), hi = std::max(hi, t);
                }
                lo = std::max(lo, -b.hu), hi = std::min(hi, b.hu);
                if (hi > lo) {
                    R.length += hi - lo;
                    R.lines.push_back({ON_3dPoint(b.c.x + b.u.x * lo, b.c.y + b.u.y * lo, C.z0), ON_3dPoint(b.c.x + b.u.x * hi, b.c.y + b.u.y * hi, C.z0)});
                }
                continue;
            }
        }
        std::vector<char> in(pts.size(), 0);
        std::vector<double> best(pts.size(), kInf);
        std::vector<int> from(pts.size(), -1);
        best[0] = 0;
        for (size_t it = 0; it < pts.size(); ++it) {
            int u = -1;
            for (size_t i = 0; i < pts.size(); ++i)
                if (!in[i] && (u < 0 || best[i] < best[size_t(u)])) u = int(i);
            in[size_t(u)] = 1;
            if (from[size_t(u)] >= 0) {
                R.length += best[size_t(u)];
                ON_3dPoint a = pts[size_t(from[size_t(u)])], b = pts[size_t(u)];
                a.z = b.z = C.z0;
                R.lines.push_back({a, b});
            }
            for (size_t i = 0; i < pts.size(); ++i) {
                const double d = dist2d(pts[size_t(u)], pts[i]);
                if (!in[i] && d < best[i]) best[i] = d, from[i] = u;
            }
        }
    }
    if (R.cells.empty()) R.why = "no corridor, hall, lobby or core on this level";
    return R;
}

// ---------------------------------------------------------------------------------------------------------- 45C pieces

namespace {

const ON_Brep* brepOf(const ON_Geometry& g, std::unique_ptr<ON_Brep>& keep)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g)) return b;
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) {
        keep.reset(e->BrepForm());
        return keep.get();
    }
    return nullptr;
}

void loopPoints(const ON_Brep& b, const ON_BrepLoop& L, Ring& out)
{
    for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
        const ON_BrepTrim& t = b.m_T[L.m_ti[ti]];
        const ON_BrepEdge* e = t.Edge();
        if (!e) continue;
        const ON_Curve* c = e->EdgeCurveOf();
        if (!c) continue;
        const ON_Interval d = e->Domain();
        const bool rev = t.m_bRev3d;
        const int n = c->IsLinear() ? 1 : 16;
        for (int i = 0; i < n; ++i) {
            const double s = double(i) / n;
            const ON_3dPoint p = e->PointAt(d.ParameterAt(rev ? 1 - s : s));
            out.push_back(Pt(p.x, p.y));
        }
    }
}

}  // namespace

std::vector<Region> planAtFoot(const ON_Geometry& g, double tol, double& z0, double& z1)
{
    std::vector<Region> out;
    ON_BoundingBox bb;
    g.GetBoundingBox(bb, false);
    z0 = bb.m_min.z, z1 = bb.m_max.z;
    std::unique_ptr<ON_Brep> keep;
    if (const ON_Brep* b = brepOf(g, keep)) {
        const double ztol = std::max(tol * 10, 1e-6 * (bb.m_max - bb.m_min).Length());
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const ON_BrepFace& f = b->m_F[fi];
            ON_Plane pl;
            if (!f.IsPlanar(&pl, ztol)) continue;
            ON_3dVector n = pl.zaxis;
            if (f.m_bRev) n = -n;
            if (n.z > -0.99) continue;
            ON_BoundingBox fb = f.BoundingBox();
            if (fb.m_max.z - bb.m_min.z > ztol) continue;
            Region r;
            for (int li = 0; li < f.m_li.Count(); ++li) {
                const ON_BrepLoop& L = b->m_L[f.m_li[li]];
                Ring ring;
                loopPoints(*b, L, ring);
                if (ring.size() < 3) continue;
                ring = ur::simplify(ring, ztol);
                if (L.m_type == ON_BrepLoop::outer) r.outer = ring;
                else r.holes.push_back(ring);
            }
            if (r.outer.size() < 3) continue;
            orient(r);
            if (r.area() > ztol * ztol) out.push_back(std::move(r));
        }
    }
    if (out.empty() && bb.IsValid()) {
        Region r;
        r.outer = {Pt(bb.m_min.x, bb.m_min.y), Pt(bb.m_max.x, bb.m_min.y), Pt(bb.m_max.x, bb.m_max.y), Pt(bb.m_min.x, bb.m_max.y)};
        if (r.area() > 0) out.push_back(std::move(r));
    }
    return out;
}

void fromPieces(const std::vector<PieceIn>& pieces, double m, double wall, std::vector<CellIn>& cells, std::vector<OpeningIn>& openings,
                std::vector<std::string>& notes)
{
    const double tol = 1e-4 * m;
    const double eps = 1e-4 * m;
    struct StoreyAcc {
        std::vector<Region> floor;
        double z0 = 0, z1 = 0;
        std::string function;
        std::vector<int> units, cores;
        bool has = false;
    };
    std::map<int, StoreyAcc> storeys;
    std::vector<const PieceIn*> glass, stairs, canopies;
    for (const PieceIn& p : pieces) {
        if (!p.geometry) continue;
        const std::string part = lower(p.part);
        if (part == "glass") glass.push_back(&p);
        else if (part == "stair") stairs.push_back(&p);
        else if (part == "canopy") canopies.push_back(&p);
        if (part != "floor" && part != "unit" && part != "core") continue;
        if (part == "core" && lower(p.kind) == "overrun") continue;  // the lift and stair penthouse on the roof
        double z0 = 0, z1 = 0;
        std::vector<Region> plan = planAtFoot(*p.geometry, tol, z0, z1);
        if (plan.empty()) continue;
        StoreyAcc& S = storeys[p.storey];
        if (part == "floor") {
            for (Region& g : plan) S.floor.push_back(std::move(g));
            S.z0 = S.has ? std::min(S.z0, z0) : z0;
            S.z1 = S.has ? std::max(S.z1, z1) : z1;
            S.function = p.function;
            S.has = true;
            continue;
        }
        if (part == "unit") {
            CellIn c;
            c.name = "Unit " + (p.unit.empty() ? std::to_string(p.storey + 1) + "xx" : p.unit);
            c.function = p.function.empty() ? "residential" : p.function, c.kind = "unit";
            c.level = p.storey, c.plan = std::move(plan), c.z0 = z0, c.z1 = z1, c.source = p.source;
            S.units.push_back(int(cells.size()));
            cells.push_back(std::move(c));
        } else {
            // One core piece holds every core of the storey: each its own cell.
            int k = 0;
            for (Region& g : plan) {
                g.holes.clear();  // its shafts are its space (the piece is the walls round them)
                CellIn c;
                c.name = "Core " + std::to_string(++k) + " " + std::to_string(p.storey + 1) + "F";
                c.function = "core", c.kind = "core";
                c.level = p.storey, c.plan = {std::move(g)}, c.z0 = z0, c.z1 = z1, c.source = p.source;
                S.cores.push_back(int(cells.size()));
                cells.push_back(std::move(c));
            }
        }
    }
    if (storeys.empty()) return;
    const bool anyUnits = std::any_of(storeys.begin(), storeys.end(), [](const auto& s) { return !s.second.units.empty(); });
    std::map<int, std::vector<int>> circ;  // storey -> circulation (or the storey's own) cells
    for (auto& [s, S] : storeys) {
        if (!S.has) continue;
        // The floor inside the outer walls, less the flats and cores.
        std::vector<Region> inside;
        for (const Region& g : S.floor) {
            if (wall > 0) {
                std::vector<Region> in = ur::inset(g, wall, eps);
                inside.insert(inside.end(), in.begin(), in.end());
            } else inside.push_back(g);
        }
        std::vector<ur::Seg> segs;
        for (const Region& g : inside) ur::addSegments(g, segs);
        std::vector<const std::vector<Region>*> out;
        for (int u : S.units) out.push_back(&cells[size_t(u)].plan);
        for (int c : S.cores) out.push_back(&cells[size_t(c)].plan);
        for (const auto* pl : out)
            for (const Region& g : *pl) ur::addSegments(g, segs);
        std::vector<Region> rest = ur::regionWhere(segs, eps, [&](const Pt& p) {
            if (!inPlan(inside, p)) return false;
            for (const auto* pl : out)
                if (inPlan(*pl, p)) return false;
            return true;
        });
        // Slivers (a wall's thickness left between a flat and the facade) are no room.
        std::erase_if(rest, [&](const Region& g) {
            double per = 0;
            for (size_t i = 0; i < g.outer.size(); ++i) per += g.outer[i].DistanceTo(g.outer[(i + 1) % g.outer.size()]);
            return g.area() < 2.0 * m * m || g.area() / std::max(per, 1e-9) < 0.25 * m;
        });
        const bool units = !S.units.empty();
        const bool lobby = !units && anyUnits && S.function == "residential";
        int k = 0;
        for (Region& g : rest) {
            CellIn c;
            const std::string F = std::to_string(s + 1) + "F";
            if (units) c.name = "Corridor " + F, c.kind = "corridor", c.function = "circulation";
            else if (lobby) c.name = "Lobby " + F, c.kind = "lobby", c.function = "circulation";
            else c.name = F + " " + (S.function.empty() ? std::string("floor") : S.function), c.kind = "storey", c.function = S.function;
            if (rest.size() > 1) c.name += " " + std::string(1, char('a' + std::min(k, 25)));
            ++k;
            c.level = s, c.plan = {std::move(g)}, c.z0 = S.z0, c.z1 = S.z1;
            circ[s].push_back(int(cells.size()));
            cells.push_back(std::move(c));
        }
        // Doors: every flat and core to the corridor, lobby or floor it touches (45C leaves a door in each corridor wall).
        for (int c : circ[s]) {
            for (int u : S.units) {
                OpeningIn d;
                d.kind = OpeningKind::Door, d.a = u, d.b = c, d.at = ON_3dPoint::UnsetPoint, d.width = 0.9 * m, d.name = "assumed door", d.ifShared = true;
                openings.push_back(d);
            }
            for (int co : S.cores) {
                OpeningIn d;
                d.kind = OpeningKind::Door, d.a = co, d.b = c, d.at = ON_3dPoint::UnsetPoint, d.width = 1.0 * m, d.name = "assumed door", d.ifShared = true;
                openings.push_back(d);
            }
        }
    }
    // Cores storey to storey: their stairs (and lifts).
    int joined = 0;
    for (auto& [s, S] : storeys) {
        auto up = storeys.find(s + 1);
        if (up == storeys.end()) continue;
        for (int a : S.cores)
            for (int b : up->second.cores) {
                const Pt pa = insidePoint(cells[size_t(a)].plan);
                if (!inPlan(cells[size_t(b)].plan, pa)) continue;
                OpeningIn st;
                st.kind = OpeningKind::Stair, st.a = a, st.b = b, st.name = "core stair";
                st.at = ON_3dPoint(pa.x, pa.y, cells[size_t(a)].z0);
                st.to = ON_3dPoint(pa.x, pa.y, cells[size_t(b)].z0);
                st.walk = 2.0 * std::fabs(cells[size_t(b)].z0 - cells[size_t(a)].z0);
                openings.push_back(st);
                ++joined;
            }
    }
    if (!storeys.empty() && joined == 0 && storeys.size() > 1) notes.push_back("no cores found to join the storeys: the upper storeys are not reached");
    // The way in: on the lowest storey, from its circulation (or its floor), by the canopy if there is one.
    {
        const int s0 = storeys.begin()->first;
        if (!circ[s0].empty()) {
            int best = circ[s0][0];
            for (int c : circ[s0])
                if (planArea(cells[size_t(c)].plan) > planArea(cells[size_t(best)].plan)) best = c;
            OpeningIn d;
            d.kind = OpeningKind::Door, d.a = best, d.b = -1, d.at = ON_3dPoint::UnsetPoint, d.width = 1.8 * m, d.name = "assumed entrance";
            if (!canopies.empty()) {
                ON_BoundingBox cb;
                canopies[0]->geometry->GetBoundingBox(cb, false);
                d.to = cb.Center();
            }
            openings.push_back(d);
        }
    }
    // Windows: each pane of glass on the wall nearest it.
    for (const PieceIn* p : glass) {
        std::unique_ptr<ON_Brep> keep;
        const ON_Brep* b = brepOf(*p->geometry, keep);
        if (!b) continue;
        // Panes are the brep's pieces (faces joined by edges).
        const int nf = b->m_F.Count();
        std::vector<int> parent(static_cast<size_t>(nf));
        for (int i = 0; i < nf; ++i) parent[size_t(i)] = i;
        std::function<int(int)> root = [&](int i) { return parent[size_t(i)] == i ? i : parent[size_t(i)] = root(parent[size_t(i)]); };
        for (int ei = 0; ei < b->m_E.Count(); ++ei) {
            const ON_BrepEdge& e = b->m_E[ei];
            int first = -1;
            for (int t = 0; t < e.m_ti.Count(); ++t) {
                const int f = b->m_T[e.m_ti[t]].FaceIndexOf();
                if (f < 0) continue;
                if (first < 0) first = f;
                else parent[size_t(root(f))] = root(first);
            }
        }
        std::map<int, ON_BoundingBox> panes;
        for (int i = 0; i < nf; ++i) panes[root(i)].Union(b->m_F[i].BoundingBox());
        for (const auto& [r, box] : panes) {
            if (box.m_max.z - box.m_min.z < 0.3 * m) continue;
            OpeningIn w;
            w.kind = OpeningKind::Window;
            const ON_3dPoint c = box.Center();
            w.at = ON_3dPoint(c.x, c.y, box.m_min.z);
            w.width = std::max(box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y);
            w.height = box.m_max.z - box.m_min.z;
            w.source = p->source;
            openings.push_back(w);
        }
    }
    (void)stairs;
}

// ---------------------------------------------------------------------------------------------------------- answers

namespace {

json::Value names(const Graph& g, const std::vector<int>& cells)
{
    json::Value a = json::Value::array();
    for (int c : cells) a.push(str(g.cells[size_t(c)].name));
    return a;
}

json::Value pointJ(const ON_3dPoint& p)
{
    json::Value a = json::Value::array();
    a.push(num(r2(p.x))), a.push(num(r2(p.y))), a.push(num(r2(p.z)));
    return a;
}

json::Value ringJ(const Ring& r)
{
    json::Value a = json::Value::array();
    for (const Pt& p : r) {
        json::Value q = json::Value::array();
        q.push(num(r2(p.x))), q.push(num(r2(p.y)));
        a.push(std::move(q));
    }
    return a;
}

Ring ringOf(const json::Value* v)
{
    Ring r;
    if (!v || !v->isArray()) return r;
    for (const json::Value& q : v->items)
        if (q.isArray() && q.items.size() >= 2) r.push_back(Pt(q.items[0].n, q.items[1].n));
    return r;
}

ON_3dPoint pointOf(const json::Value* v)
{
    if (!v || !v->isArray() || v->items.size() < 3) return ON_3dPoint::UnsetPoint;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items[2].n);
}

json::Value planJ(const std::vector<Region>& plan)
{
    json::Value a = json::Value::array();
    for (const Region& g : plan) {
        json::Value r = json::Value::object();
        r.set("outer", ringJ(g.outer));
        if (!g.holes.empty()) {
            json::Value hs = json::Value::array();
            for (const Ring& h : g.holes) hs.push(ringJ(h));
            r.set("holes", std::move(hs));
        }
        a.push(std::move(r));
    }
    return a;
}

}  // namespace

std::vector<std::string> summaryLines(const Graph& g)
{
    std::vector<std::string> L;
    int walls = 0, outside = 0, slabs = 0, doors = 0, windows = 0, stairs = 0, open = 0;
    for (const Face& f : g.faces) {
        if (f.level) slabs += f.b >= 0;
        else if (f.b >= 0) ++walls;
        else ++outside;
    }
    for (const Opening& x : g.openings)
        (x.kind == OpeningKind::Door ? doors : x.kind == OpeningKind::Window ? windows : x.kind == OpeningKind::Stair ? stairs : open)++;
    char t[400];
    std::snprintf(t, sizeof t, "%zu cells on %zu levels%s; faces: %d walls between cells, %d outside walls, %d slabs between cells; openings: %d doors, %d windows, %d stairs, %d open sides",
                  g.cells.size(), g.levels.size(), g.source.empty() ? "" : (" (from " + g.source + ")").c_str(), walls, outside, slabs, doors, windows, stairs, open);
    L.push_back(t);
    const std::vector<double> w = g.walks();
    int unreached = 0;
    for (double d : w) unreached += d < 0;
    const std::vector<int> nw = g.noWindow();
    int nwRooms = 0;
    for (int c : nw) nwRooms += !g.cells[size_t(c)].circulation;
    std::snprintf(t, sizeof t, "%zu ways in; %d cells not reached from them; %d rooms (and %zu corridors, halls, cores) without a window to the outside", g.entrances().size(),
                  unreached, nwRooms, nw.size() - size_t(nwRooms));
    L.push_back(t);
    for (const std::string& n : g.notes) L.push_back("note: " + n);
    return L;
}

json::Value answer(const Graph& g, const Ask& ask, std::string& error)
{
    const double M = 1000 * g.mm;  // model units in a metre
    const double M2 = M * M;
    const std::string q = lower(ask.query.empty() ? std::string("summary") : ask.query);
    static const std::set<std::string> known = {"summary", "adjacent", "connected", "route", "no_window", "circulation", "all", "cells"};
    if (!known.count(q)) {
        error = "query is one of summary, adjacent, connected, route, no_window, circulation, all (not " + ask.query + ")";
        return {};
    }
    json::Value A = json::Value::object();
    A.set("source", str(g.source));
    A.set("summary", str(summaryLines(g)[0]));
    json::Value levels = json::Value::array();
    for (const Level& L : g.levels) {
        json::Value l = json::Value::object();
        l.set("level", num(L.index)), l.set("z", num(r2(L.z))), l.set("cells", num(double(L.cells.size())));
        levels.push(std::move(l));
    }
    A.set("levels", std::move(levels));
    const std::vector<double> walk = g.walks();
    int room = -1;
    if (!ask.room.empty()) {
        std::string why;
        room = g.find(ask.room, &why);
        if (room < 0) {
            error = why;
            return {};
        }
    }
    int from = -1;
    if (!ask.from.empty() && lower(ask.from) != "entrance" && lower(ask.from) != "outside") {
        std::string why;
        from = g.find(ask.from, &why);
        if (from < 0) {
            error = "from: " + why;
            return {};
        }
    }
    auto cellRow = [&](int c, bool full) {
        const Cell& C = g.cells[size_t(c)];
        json::Value r = json::Value::object();
        r.set("name", str(C.name));
        if (!C.function.empty()) r.set("function", str(C.function));
        if (!C.kind.empty()) r.set("kind", str(C.kind));
        r.set("level", num(C.level));
        r.set("area_m2", num(r1(C.area / M2)));
        r.set("beside", names(g, g.beside(c)));
        if (full) {
            const auto st = g.stacked(c);
            if (!st.empty()) r.set("above_below", names(g, st));
        }
        r.set("connected", names(g, g.connected(c)));
        r.set("windows_out", num(C.windows));
        if (C.doorsOut) r.set("doors_out", num(C.doorsOut));
        r.set("walk_m", walk[size_t(c)] < 0 ? json::Value() : num(r1(walk[size_t(c)] / M)));
        if (C.source) r.set("id", num(double(C.source)));
        return r;
    };
    auto routeJ = [&](int to) {
        const Route rt = g.route(from, to);
        json::Value r = json::Value::object();
        r.set("to", str(g.cells[size_t(to)].name));
        r.set("from", str(from >= 0 ? g.cells[size_t(from)].name : std::string("entrance")));
        if (!rt.ok) {
            r.set("reached", json::Value::boolean(false));
            r.set("why", str(rt.why));
            return r;
        }
        r.set("reached", json::Value::boolean(true));
        r.set("length_m", num(r1(rt.length / M)));
        r.set("rooms", names(g, rt.cells));
        json::Value through = json::Value::array();
        for (int k : rt.openings) through.push(str(openingWord(g.openings[size_t(k)].kind)));
        r.set("through", std::move(through));
        json::Value path = json::Value::array();
        for (const ON_3dPoint& p : rt.path) path.push(pointJ(p));
        r.set("path", std::move(path));
        return r;
    };
    const bool all = q == "all";
    if (q == "summary" || all || q == "cells") {
        json::Value cs = json::Value::array();
        int n = 0;
        for (const Cell& C : g.cells) {
            if (room >= 0 && C.index != room) continue;
            if (n++ >= ask.limit) break;
            cs.push(cellRow(C.index, all || room >= 0));
        }
        A.set("cells", std::move(cs));
        if (int(g.cells.size()) > ask.limit && room < 0) A.set("cells_left_out", num(double(g.cells.size()) - ask.limit));
    }
    if (q == "adjacent" || q == "connected") {
        if (room < 0) {
            // Every pair.
            json::Value pairs = json::Value::array();
            std::set<std::pair<int, int>> seen;
            for (const Cell& C : g.cells)
                for (int o : q == "adjacent" ? g.beside(C.index) : g.connected(C.index))
                    if (seen.insert({std::min(C.index, o), std::max(C.index, o)}).second) {
                        json::Value p = json::Value::array();
                        p.push(str(g.cells[size_t(std::min(C.index, o))].name)), p.push(str(g.cells[size_t(std::max(C.index, o))].name));
                        pairs.push(std::move(p));
                    }
            A.set(q == "adjacent" ? "beside" : "connected", std::move(pairs));
            if (q == "adjacent") {
                json::Value st = json::Value::array();
                std::set<std::pair<int, int>> s2;
                for (const Cell& C : g.cells)
                    for (int o : g.stacked(C.index))
                        if (s2.insert({std::min(C.index, o), std::max(C.index, o)}).second) {
                            json::Value p = json::Value::array();
                            p.push(str(g.cells[size_t(std::min(C.index, o))].name)), p.push(str(g.cells[size_t(std::max(C.index, o))].name));
                            st.push(std::move(p));
                        }
                A.set("above_below", std::move(st));
            }
        } else {
            A.set("room", str(g.cells[size_t(room)].name));
            if (q == "adjacent") {
                A.set("beside", names(g, g.beside(room)));
                A.set("above_below", names(g, g.stacked(room)));
            } else {
                json::Value cs = json::Value::array();
                for (int k : g.cells[size_t(room)].openings) {
                    const Opening& x = g.openings[size_t(k)];
                    if (x.kind == OpeningKind::Window) continue;
                    json::Value r = json::Value::object();
                    const int o = x.a == room ? x.b : x.a;
                    r.set("to", str(o < 0 ? std::string("outside") : g.cells[size_t(o)].name));
                    r.set("through", str(openingWord(x.kind)));
                    if (x.assumed) r.set("assumed", json::Value::boolean(true));
                    cs.push(std::move(r));
                }
                A.set("connected", std::move(cs));
            }
        }
    }
    if (q == "route" || all) {
        if (room >= 0) A.set("route", routeJ(room));
        else if (q == "route") {
            // The farthest walk.
            int far = -1;
            for (size_t c = 0; c < walk.size(); ++c)
                if (walk[c] >= 0 && (far < 0 || walk[c] > walk[size_t(far)])) far = int(c);
            if (far < 0) {
                error = "no cell is reached from the entrance (no door to the outside?)";
                return {};
            }
            A.set("route", routeJ(far));
            A.set("note", str("room= not given: the route to the farthest cell"));
        }
        json::Value ins = json::Value::array();
        for (int k : g.entrances()) {
            const Opening& x = g.openings[size_t(k)];
            json::Value e = json::Value::object();
            e.set("into", str(g.cells[size_t(x.a)].name));
            e.set("at", pointJ(x.at));
            if (x.assumed) e.set("assumed", json::Value::boolean(true));
            ins.push(std::move(e));
        }
        A.set("entrances", std::move(ins));
        json::Value un = json::Value::array();
        for (size_t c = 0; c < walk.size(); ++c)
            if (walk[c] < 0) un.push(str(g.cells[c].name));
        A.set("not_reached", std::move(un));
    }
    if (q == "no_window" || all || q == "summary") {
        json::Value rooms = json::Value::array(), circ = json::Value::array();
        for (int c : g.noWindow()) (g.cells[size_t(c)].circulation ? circ : rooms).push(str(g.cells[size_t(c)].name));
        A.set("no_window_rooms", std::move(rooms));
        A.set("no_window_circulation", std::move(circ));
    }
    if (q == "circulation" || all || q == "summary") {
        json::Value cs = json::Value::array();
        for (const Level& L : g.levels) {
            if (ask.level >= 0 ? L.index != ask.level : (q == "summary" ? L.index != 0 : false)) continue;
            const CirculationReading R = g.circulation(L.index);
            json::Value r = json::Value::object();
            r.set("level", num(L.index));
            r.set("cells", names(g, R.cells));
            r.set("length_m", num(r1(R.length / M)));
            r.set("area_m2", num(r1(R.area / M2)));
            if (!R.why.empty()) r.set("why", str(R.why));
            if (ask.geometry) {
                json::Value ls = json::Value::array();
                for (const auto& l : R.lines) {
                    json::Value seg = json::Value::array();
                    for (const ON_3dPoint& p : l) seg.push(pointJ(p));
                    ls.push(std::move(seg));
                }
                r.set("lines", std::move(ls));
            }
            cs.push(std::move(r));
        }
        A.set("circulation", std::move(cs));
    }
    if (ask.geometry) {
        json::Value G = json::Value::object();
        json::Value cs = json::Value::array();
        for (const Cell& C : g.cells) {
            json::Value c = json::Value::object();
            c.set("name", str(C.name)), c.set("level", num(C.level)), c.set("z0", num(r2(C.z0))), c.set("z1", num(r2(C.z1)));
            c.set("centre", pointJ(C.centre));
            c.set("circulation", json::Value::boolean(C.circulation));
            if (!C.function.empty()) c.set("function", str(C.function));
            c.set("plan", planJ(C.plan));
            cs.push(std::move(c));
        }
        G.set("cells", std::move(cs));
        json::Value fs = json::Value::array();
        for (const Face& f : g.faces) {
            if (f.level) continue;
            json::Value x = json::Value::object();
            x.set("a", num(f.a)), x.set("b", num(f.b));
            json::Value line = json::Value::array();
            line.push(pointJ(ON_3dPoint(f.p0.x, f.p0.y, f.z0))), line.push(pointJ(ON_3dPoint(f.p1.x, f.p1.y, f.z0)));
            x.set("line", std::move(line));
            fs.push(std::move(x));
        }
        G.set("walls", std::move(fs));
        json::Value os = json::Value::array();
        for (const Opening& x : g.openings) {
            json::Value o = json::Value::object();
            o.set("kind", str(openingWord(x.kind))), o.set("a", num(x.a)), o.set("b", num(x.b)), o.set("at", pointJ(x.at));
            if (x.kind == OpeningKind::Stair) o.set("to", pointJ(x.to));
            if (x.assumed) o.set("assumed", json::Value::boolean(true));
            os.push(std::move(o));
        }
        G.set("openings", std::move(os));
        A.set("geometry", std::move(G));
    }
    if (!g.notes.empty()) {
        json::Value ns = json::Value::array();
        for (const std::string& n : g.notes) ns.push(str(n));
        A.set("notes", std::move(ns));
    }
    return A;
}

json::Value toJson(const Graph& g)
{
    json::Value v = json::Value::object();
    v.set("space_graph", num(1));
    v.set("source", str(g.source)), v.set("mm", num(g.mm)), v.set("open_plan", json::Value::boolean(g.openPlan));
    json::Value cs = json::Value::array();
    for (const Cell& C : g.cells) {
        json::Value c = json::Value::object();
        c.set("name", str(C.name)), c.set("function", str(C.function)), c.set("kind", str(C.kind));
        c.set("level", num(C.level)), c.set("z0", num(C.z0)), c.set("z1", num(C.z1)), c.set("area", num(C.area));
        c.set("centre", pointJ(C.centre)), c.set("source", num(double(C.source)));
        c.set("outside_wall", num(C.outsideWall)), c.set("windows", num(C.windows)), c.set("doors_out", num(C.doorsOut));
        c.set("circulation", json::Value::boolean(C.circulation));
        c.set("plan", planJ(C.plan));
        cs.push(std::move(c));
    }
    v.set("cells", std::move(cs));
    json::Value fs = json::Value::array();
    for (const Face& f : g.faces) {
        json::Value x = json::Value::object();
        x.set("a", num(f.a)), x.set("b", num(f.b)), x.set("level", json::Value::boolean(f.level)), x.set("area", num(f.area));
        x.set("p", ringJ({f.p0, f.p1})), x.set("above", json::Value::boolean(f.above)), x.set("z0", num(f.z0)), x.set("z1", num(f.z1)), x.set("mid", pointJ(f.mid));
        fs.push(std::move(x));
    }
    v.set("faces", std::move(fs));
    json::Value os = json::Value::array();
    for (const Opening& x : g.openings) {
        json::Value o = json::Value::object();
        o.set("kind", str(openingWord(x.kind))), o.set("face", num(x.face)), o.set("a", num(x.a)), o.set("b", num(x.b));
        o.set("at", pointJ(x.at)), o.set("to", pointJ(x.to)), o.set("width", num(x.width)), o.set("walk", num(x.walk));
        o.set("source", num(double(x.source))), o.set("assumed", json::Value::boolean(x.assumed));
        if (!x.name.empty()) o.set("name", str(x.name));
        os.push(std::move(o));
    }
    v.set("openings", std::move(os));
    json::Value ent = json::Value::array();
    for (int c : g.entranceCells) ent.push(num(c));
    v.set("entrance_cells", std::move(ent));
    json::Value ns = json::Value::array();
    for (const std::string& n : g.notes) ns.push(str(n));
    v.set("notes", std::move(ns));
    return v;
}

bool fromJson(const json::Value& v, Graph& g, std::string& why)
{
    g = Graph{};
    if (!v.isObject() || !v.get("space_graph")) {
        why = "not a space graph (give the Graph output of Space Graph)";
        return false;
    }
    g.source = v.str("source"), g.mm = v.num("mm", 1), g.openPlan = v.flag("open_plan");
    if (const json::Value* cs = v.get("cells"))
        for (const json::Value& c : cs->items) {
            Cell C;
            C.index = int(g.cells.size());
            C.name = c.str("name"), C.function = c.str("function"), C.kind = c.str("kind");
            C.level = int(c.num("level")), C.z0 = c.num("z0"), C.z1 = c.num("z1"), C.area = c.num("area");
            C.centre = pointOf(c.get("centre")), C.source = ObjectId(c.num("source"));
            C.outsideWall = c.num("outside_wall"), C.windows = int(c.num("windows")), C.doorsOut = int(c.num("doors_out"));
            C.circulation = c.flag("circulation");
            if (const json::Value* pl = c.get("plan"))
                for (const json::Value& r : pl->items) {
                    Region R;
                    R.outer = ringOf(r.get("outer"));
                    if (const json::Value* hs = r.get("holes"))
                        for (const json::Value& h : hs->items) R.holes.push_back(ringOf(&h));
                    C.plan.push_back(std::move(R));
                }
            g.cells.push_back(std::move(C));
        }
    const int N = int(g.cells.size());
    if (const json::Value* fs = v.get("faces"))
        for (const json::Value& x : fs->items) {
            Face F;
            F.a = int(x.num("a", -1)), F.b = int(x.num("b", -1)), F.level = x.flag("level"), F.above = x.flag("above"), F.area = x.num("area");
            const Ring p = ringOf(x.get("p"));
            if (p.size() == 2) F.p0 = p[0], F.p1 = p[1];
            F.z0 = x.num("z0"), F.z1 = x.num("z1"), F.mid = pointOf(x.get("mid"));
            if (F.a < 0 || F.a >= N || F.b >= N) continue;
            g.faces.push_back(F);
        }
    if (const json::Value* os = v.get("openings"))
        for (const json::Value& x : os->items) {
            Opening O;
            readOpeningKind(x.str("kind"), O.kind);
            O.face = int(x.num("face", -1)), O.a = int(x.num("a", -1)), O.b = int(x.num("b", -1));
            O.at = pointOf(x.get("at")), O.to = pointOf(x.get("to")), O.width = x.num("width"), O.walk = x.num("walk");
            O.source = ObjectId(x.num("source")), O.assumed = x.flag("assumed"), O.name = x.str("name");
            if (O.a < 0 || O.a >= N || O.b >= N || O.face >= int(g.faces.size())) continue;
            g.openings.push_back(O);
        }
    if (const json::Value* es = v.get("entrance_cells"))
        for (const json::Value& e : es->items)
            if (int(e.n) >= 0 && int(e.n) < N) g.entranceCells.push_back(int(e.n));
    if (const json::Value* ns = v.get("notes"))
        for (const json::Value& n : ns->items) g.notes.push_back(n.s);
    // Levels and the cells' lists of faces and openings again.
    int maxLevel = -1;
    for (const Cell& c : g.cells) maxLevel = std::max(maxLevel, c.level);
    g.levels.resize(size_t(maxLevel + 1));
    for (size_t l = 0; l < g.levels.size(); ++l) g.levels[l].index = int(l), g.levels[l].z = kInf;
    for (const Cell& c : g.cells)
        if (c.level >= 0) {
            g.levels[size_t(c.level)].cells.push_back(c.index);
            g.levels[size_t(c.level)].z = std::min(g.levels[size_t(c.level)].z, c.z0);
        }
    for (size_t f = 0; f < g.faces.size(); ++f) {
        g.cells[size_t(g.faces[f].a)].faces.push_back(int(f));
        if (g.faces[f].b >= 0) g.cells[size_t(g.faces[f].b)].faces.push_back(int(f));
    }
    for (size_t k = 0; k < g.openings.size(); ++k) {
        g.cells[size_t(g.openings[k].a)].openings.push_back(int(k));
        if (g.openings[k].b >= 0) g.cells[size_t(g.openings[k].b)].openings.push_back(int(k));
        if (g.openings[k].face >= 0) g.faces[size_t(g.openings[k].face)].openings.push_back(int(k));
    }
    return true;
}

}  // namespace dn::space
