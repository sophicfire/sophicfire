// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card LIKE (docs/commands/likeness.md): silhouettes per view, landmarks and the measuring as a whole. See Likeness.h.
// Lines are in LikenessLines.cpp, turns in LikenessTurns.cpp.
#include "core/Likeness.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/FlowForms.h"
#include "core/History.h"
#include "core/ImageSilhouette.h"
#include "core/MeshSubDParts.h"
#include "core/ObjectInfo.h"
#include "core/QuadRemesh.h"
#include "core/SectionCage.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[48];
    const double a = std::abs(v);
    std::snprintf(b, sizeof b, a >= 100 ? "%.0f" : a >= 1 ? "%.3g" : "%.2g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}
std::string pct(double share)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.1f %%", 100 * share);
    return b;
}
char axisChar(int a) { return char('x' + a); }

bool isLandmarkName(const std::string& n) { return n.rfind("landmark:", 0) == 0 || n.rfind("landmark.ref:", 0) == 0; }

// ---- a view: which world axes are u (to the right) and v (up), with signs.
struct ViewAxes {
    std::string name;
    int u = 0, v = 2;
    double su = 1, sv = 1;
    int depth = 1;
    bool ok = true;
};

ViewAxes viewAxes(const std::string& name0, int L)
{
    std::string n;
    for (char c : name0) n += char(std::tolower(static_cast<unsigned char>(c)));
    const int A = L == 0 ? 1 : 0;
    ViewAxes a;
    a.name = n;
    auto set = [&](int u, double su, int v, double sv) {
        a.u = u, a.su = su, a.v = v, a.sv = sv;
        a.depth = 3 - u - v;
    };
    // Card CAGEFIX (1): a tall subject (a column, a tower, a vase: the length up z): the side view is Rhino's Front (x
    // to the right, z up), the front view its Right (y, z), the top view the plan (x, y).
    const bool tall = L == 2;
    if (n == "side") tall ? set(0, 1, 2, 1) : set(L, 1, 2, 1);
    else if (n == "top" || n == "plan") tall ? set(0, 1, 1, 1) : set(L, 1, A, 1);
    else if (n == "front") tall ? set(1, 1, 2, 1) : set(A, 1, 2, 1);
    else if (n == "rear" || n == "back_end") tall ? set(1, -1, 2, 1) : set(A, -1, 2, 1);
    else if (n == "front_view" || n == "elevation_front") set(0, 1, 2, 1);
    else if (n == "right") set(1, 1, 2, 1);
    else if (n == "left") set(1, -1, 2, 1);
    else if (n == "back") set(0, -1, 2, 1);
    else if (n == "bottom") set(0, 1, 1, -1);
    else a.ok = false;
    // Rhino's viewport names: Front looks along +y (x right), Top down (x right, y up).
    if (name0 == "Front") set(0, 1, 2, 1), a.ok = true;
    if (name0 == "Top") set(0, 1, 1, 1), a.ok = true;
    if (name0 == "Right") set(1, 1, 2, 1), a.ok = true;
    if (name0 == "Left") set(1, -1, 2, 1), a.ok = true;
    if (name0 == "Back") set(0, -1, 2, 1), a.ok = true;
    if (name0 == "Bottom") set(0, 1, 1, -1), a.ok = true;
    if (a.ok) a.name = name0 == "Front" || name0 == "Top" || name0 == "Right" || name0 == "Left" || name0 == "Back" || name0 == "Bottom" ? name0 : n;
    return a;
}

std::string axisWord(int axis, double sign) { return std::string(sign < 0 ? "-" : "") + axisChar(axis); }

struct Tri2 {
    ON_2dPoint a, b, c;
};

void addSoupTris(TriSoup& s, const ON_Mesh& m)
{
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        s.tris.push_back({ON_3dPoint(m.Vertex(F.vi[0])), ON_3dPoint(m.Vertex(F.vi[1])), ON_3dPoint(m.Vertex(F.vi[2]))});
        if (F.IsQuad()) s.tris.push_back({ON_3dPoint(m.Vertex(F.vi[0])), ON_3dPoint(m.Vertex(F.vi[2])), ON_3dPoint(m.Vertex(F.vi[3]))});
    }
}

}  // namespace

TriSoup triSoupOf(const Document& doc, const std::vector<ObjectId>& ids, int want)
{
    TriSoup s;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        if (const auto* sd = ON_SubD::Cast(o->geometry.get())) {
            ON_SubD d(*sd);
            const int f0 = std::max(1, int(sd->FaceCount()));
            int levels = 1;
            while (levels < 4 && f0 * (1 << (2 * levels)) < want) ++levels;
            if (!d.GlobalSubdivide(unsigned(levels))) continue;
            ON_SubDFaceIterator fit(d);
            for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
                const unsigned c = f->EdgeCount();
                if (c < 3) continue;
                std::vector<ON_3dPoint> p;
                for (unsigned i = 0; i < c; ++i) p.push_back(f->Vertex(i)->SurfacePoint());
                for (unsigned i = 1; i + 1 < c; ++i) s.tris.push_back({p[0], p[i], p[i + 1]});
            }
        } else if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
            addSoupTris(s, *m);
        } else if (!ON_Curve::Cast(o->geometry.get()) && !ON_Point::Cast(o->geometry.get())) {
            const ON_Mesh m2 = meshForRemesh(*o->geometry);
            addSoupTris(s, m2);
        }
    }
    for (const auto& t : s.tris)
        for (const auto& p : t) s.box.Set(p, s.box.IsValid());
    return s;
}

namespace {

// ---- profiles of a mask: for each column the top and bottom pixel rows (-1: empty), for each row the first and last
// columns.
struct Profiles {
    std::vector<int> top, bottom, start, end;
};
Profiles profilesOf(const std::vector<unsigned char>& m, int w, int h)
{
    Profiles p;
    p.top.assign(size_t(w), -1), p.bottom.assign(size_t(w), -1), p.start.assign(size_t(h), -1), p.end.assign(size_t(h), -1);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            if (!m[size_t(j) * size_t(w) + size_t(i)]) continue;
            if (p.top[size_t(i)] < 0) p.top[size_t(i)] = j;
            p.bottom[size_t(i)] = j;
            if (p.start[size_t(j)] < 0) p.start[size_t(j)] = i;
            p.end[size_t(j)] = i;
        }
    return p;
}

// Named places a gap can fall on: regions given, named loops, cage stations.
struct Namer {
    struct Loop {
        std::string name;
        std::vector<ON_3dPoint> pts;
    };
    std::vector<Loop> loops;
    struct Cage {
        ObjectId id = 0;
        CageSpec spec;
    };
    std::vector<Cage> cages;
    const LikenessRequest* req = nullptr;
};

Namer namerOf(const Document& doc, const LikenessRequest& req)
{
    Namer n;
    n.req = &req;
    for (ObjectId id : req.ours) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        if (const auto* sd = ON_SubD::Cast(o->geometry.get())) {
            bool any = false;
            for (const auto& kv : o->userStrings) any = any || kv.first.rfind("cage.loop.", 0) == 0;
            if (any) {
                const SubDNumbering num = subdNumbering(*sd);
                for (const auto& [k, v] : o->userStrings) {
                    if (k.rfind("cage.loop.", 0) != 0) continue;
                    Namer::Loop L;
                    L.name = k.substr(10);
                    std::string cur;
                    for (char c : v + ",") {
                        if (c == ',') {
                            if (!cur.empty()) {
                                const int e = std::atoi(cur.c_str());
                                if (e >= 0 && e < int(num.edges.size())) {
                                    const auto& pr = num.edges[size_t(e)];
                                    L.pts.push_back(0.5 * (num.net.pts[size_t(pr.first)] + num.net.pts[size_t(pr.second)]));
                                }
                            }
                            cur.clear();
                        } else {
                            cur += c;
                        }
                    }
                    if (!L.pts.empty()) n.loops.push_back(std::move(L));
                }
            }
        }
        if (const HistoryRecord* r = historyOf(*o); r && r->command == "SectionCage") {
            Namer::Cage c;
            c.id = id;
            std::string why;
            if (cageFromRecord(*r, c.spec, why) && !c.spec.stations.empty()) n.cages.push_back(std::move(c));
        }
    }
    return n;
}

double coord(const ON_3dPoint& p, int axis, double sign) { return sign * p[axis]; }

void nameGap(const Namer& n, const ViewAxes& va, LikenessGap& g, double size)
{
    std::vector<std::string> words;
    for (const auto& r : n.req->regions) {
        if (!r.box.IsValid()) continue;
        double u0 = coord(r.box.m_min, va.u, va.su), u1 = coord(r.box.m_max, va.u, va.su);
        double v0 = coord(r.box.m_min, va.v, va.sv), v1 = coord(r.box.m_max, va.v, va.sv);
        if (u0 > u1) std::swap(u0, u1);
        if (v0 > v1) std::swap(v0, v1);
        if (g.where.x >= u0 && g.where.x <= u1 && g.where.y >= v0 - 0.03 * size && g.where.y <= v1 + 0.03 * size) words.push_back("region " + r.name);
    }
    double best = 0.06 * size;
    std::string loop;
    for (const auto& L : n.loops)
        for (const auto& p : L.pts) {
            const double d = std::hypot(coord(p, va.u, va.su) - g.where.x, coord(p, va.v, va.sv) - g.where.y);
            if (d < best) best = d, loop = L.name;
        }
    if (!loop.empty()) words.push_back("near loop " + loop);
    for (const auto& c : n.cages) {
        const int ax = c.spec.axis;
        const bool alongU = ax == va.u, alongV = ax == va.v;
        if (ax == va.depth && g.hint.empty()) {
            // looking down the cage's axis: the gap is in the sections' shape. The section point nearest the gap (a half
            // cage's points mirrored too), and the stations where it reaches out furthest (they draw this outline).
            int bj = -1;
            double bd = 1e300;
            std::vector<std::pair<double, int>> reach;
            for (size_t i = 0; i < c.spec.stations.size(); ++i)
                for (size_t j = 0; j < c.spec.stations[i].size(); ++j) {
                    const ON_3dPoint& p = c.spec.stations[i][j];
                    for (double m : {1.0, -1.0}) {
                        const double pu = va.su * p[va.u] * (va.u == cageAcross(ax) ? m : 1.0), pv = va.sv * p[va.v];
                        const double d = std::hypot(pu - g.where.x, pv - g.where.y);
                        if (d < bd) bd = d, bj = int(j);
                    }
                }
            if (bj >= 0) {
                for (size_t i = 0; i < c.spec.stations.size(); ++i)
                    if (size_t(bj) < c.spec.stations[i].size()) {
                        const ON_3dPoint& p = c.spec.stations[i][size_t(bj)];
                        reach.push_back({std::abs(p[cageAcross(ax)]) + std::abs(p[cageUp(ax)]), int(i)});
                    }
                std::sort(reach.rbegin(), reach.rend());
                std::string list;
                for (size_t k = 0; k < reach.size() && k < 3; ++k) list += (k ? ", s" : "s") + std::to_string(reach[k].second);
                const bool vUp = va.v == cageUp(ax);
                const bool topBottom = g.edge == "top" || g.edge == "bottom";
                const bool outward = g.over ? false : true;
                words.push_back("section point p" + std::to_string(bj));
                g.hint = "the sections' point p" + std::to_string(bj) + " (stations " + list + " reach out furthest there): move it " +
                         num(g.maxGap) + " " + (outward ? "out" : "in") + " (" +
                         (topBottom ? (vUp ? "up/down" : "across") : (vUp ? "across" : "up/down")) + ") with SectionCage Id=" +
                         std::to_string(c.id) + " Station=N Points=... on those stations, or FormHandle there; then check again";
            }
            continue;
        }
        if (!alongU && !alongV) continue;
        const double s = alongU ? va.su : va.sv;
        const double place = alongU ? g.at : g.at;
        // the station nearest the gap's largest point
        int bi = -1;
        double bd = 1e300;
        for (size_t i = 0; i < c.spec.stations.size(); ++i) {
            if (c.spec.stations[i].empty()) continue;
            const double at = s * c.spec.stations[i][0][ax];
            const double d = std::abs(at - place);
            if (d < bd) bd = d, bi = int(i);
        }
        if (bi < 0) continue;
        const bool endsEdge = g.edge == "start" || g.edge == "end";
        if (endsEdge && alongU) {  // an end's gap belongs to the end station on that side
            double best = g.edge == "start" ? 1e300 : -1e300;
            for (size_t i = 0; i < c.spec.stations.size(); ++i) {
                if (c.spec.stations[i].empty()) continue;
                const double at = s * c.spec.stations[i][0][ax];
                if (g.edge == "start" ? at < best : at > best) best = at, bi = int(i);
            }
        }
        const double stAt = c.spec.stations[size_t(bi)][0][ax];
        if (alongU && !endsEdge) {
            words.push_back("station s" + std::to_string(bi) + " (" + std::string(1, axisChar(ax)) + "=" + num(stAt) + ")");
            // which point of that station draws this edge: the highest (top), lowest (bottom) along v
            const auto& pts = c.spec.stations[size_t(bi)];
            // across a mirrored cage (points on one side) both edges are drawn by the widest point
            const bool across = va.v == cageAcross(ax);
            int pj = 0;
            for (size_t j = 0; j < pts.size(); ++j) {
                const double vj = across ? std::abs(pts[j][va.v]) : va.sv * pts[j][va.v];
                const double vb = across ? std::abs(pts[size_t(pj)][va.v]) : va.sv * pts[size_t(pj)][va.v];
                if (across || g.edge == "top" ? vj > vb : vj < vb) pj = int(j);
            }
            const double d = g.over ? -g.maxGap : g.maxGap;  // what to move it by along v (in v's sense)
            const bool vUp = va.v == cageUp(ax);
            const std::string sign = across ? (g.over ? "nearer the middle by " : "further out by ")
                                            : std::string(d * va.sv * (g.edge == "top" ? 1 : -1) > 0 ? "+" : "-") + num(std::abs(d)) + " along " +
                                                  std::string(1, axisChar(va.v));
            g.hint = "station s" + std::to_string(bi) + " point p" + std::to_string(pj) + ": move it " + num(std::abs(d)) + " " +
                     (g.over ? "in" : "out") + " (" + (vUp ? "up/down" : "across") + ") with SectionCage Id=" + std::to_string(c.id) +
                     " Station=" + std::to_string(bi) + " Points=... (that point " + (across ? sign + num(std::abs(d)) : sign) +
                     "), or FormHandle there; then FitBase again";
        } else if (alongU && endsEdge && g.toShare - g.fromShare < 0.6) {
            // only part of the end's height (or width) differs: the end's profile, not where the end is. The stations
            // past where the reference ends at that height are the ones to reshape there.
            const double refEnd = g.where.x;  // the reference's end there, signed u
            std::string list;
            for (size_t i = 0; i < c.spec.stations.size(); ++i) {
                if (c.spec.stations[i].empty()) continue;
                const double at = s * c.spec.stations[i][0][ax];
                const bool past = g.edge == "start" ? at < refEnd : at > refEnd;
                if (past) list += (list.empty() ? "s" : ", s") + std::to_string(i);
            }
            const double v0 = va.sv * g.from, v1 = va.sv * g.to;
            const char vc = axisChar(va.v), uc = axisChar(ax);
            words.push_back("the " + std::string(g.edge == "start" ? "start" : "end") + " between " + std::string(1, vc) + " " +
                            num(std::min(v0, v1)) + ".." + num(std::max(v0, v1)));
            if (g.over)
                g.hint = "the reference ends at " + std::string(1, uc) + " " + num(va.su * refEnd) + " there (ours goes " + num(g.maxGap) +
                         " further): pull in the points of " + (list.empty() ? "the end station" : "station(s) " + list) + " that lie between " +
                         std::string(1, vc) + " " + num(std::min(v0, v1)) + " and " + num(std::max(v0, v1)) + " (SectionCage Id=" +
                         std::to_string(c.id) + " Station=N Points=...), or add a station at " + std::string(1, uc) + " " + num(va.su * refEnd) +
                         " shaped like the reference there; the end itself stays";
            else
                g.hint = "the reference reaches to " + std::string(1, uc) + " " + num(va.su * refEnd) + " there (" + num(g.maxGap) +
                         " further than ours): push out the end station's points between " + std::string(1, vc) + " " +
                         num(std::min(v0, v1)) + " and " + num(std::max(v0, v1)) + " (SectionCage Id=" + std::to_string(c.id) + " Station=" +
                         std::to_string(bi) + " Points=...), or FormHandle there";
        } else if (alongU && endsEdge && (bi == 0 || bi + 1 == int(c.spec.stations.size()))) {
            // the end station moved along the axis
            // by the gap's mean over the end (its largest is often a rounded corner's, not the end's)
            const double span = std::abs(g.to - g.from);
            const double by = span > 0 ? std::min(g.maxGap, g.area / span) : g.maxGap;
            const double want = stAt + (g.over ? -1 : 1) * (g.edge == "end" ? 1 : -1) * va.su * by;
            words.push_back("end station s" + std::to_string(bi));
            g.hint = "SectionCage Id=" + std::to_string(c.id) + " Station=" + std::to_string(bi) + " At=" + num(want) + " (the end station " +
                     (g.over ? "in" : "out") + " by " + num(by) + ", the gap's mean; " + num(g.maxGap) + " at most)";
        } else if (alongV && endsEdge) {
            // Card CAGEFIX (1): the cage's axis runs up the view (a column, a tower: stations up z): a side's gap at a
            // height belongs to the station there and to the point of it that draws that side.
            words.push_back("station s" + std::to_string(bi) + " (" + std::string(1, axisChar(ax)) + "=" + num(stAt) + ")");
            const auto& pts = c.spec.stations[size_t(bi)];
            const bool mirrored = !c.spec.closedLoops && va.u == cageAcross(ax);  // a half cage: both sides drawn by its widest point
            int pj = 0;
            for (size_t j = 0; j < pts.size(); ++j) {
                const double uj = mirrored ? std::abs(pts[j][va.u]) : va.su * pts[j][va.u];
                const double ub = mirrored ? std::abs(pts[size_t(pj)][va.u]) : va.su * pts[size_t(pj)][va.u];
                if (mirrored || g.edge == "end" ? uj > ub : uj < ub) pj = int(j);
            }
            const double sgn = (g.over ? -1 : 1) * (g.edge == "end" ? 1 : -1) * va.su;  // along u's axis, in model sense
            g.hint = "station s" + std::to_string(bi) + " point p" + std::to_string(pj) + ": move it " + num(g.maxGap) + " " + (g.over ? "in" : "out") +
                     " (" + (sgn > 0 ? "+" : "-") + std::string(1, axisChar(va.u)) + ") with SectionCage Id=" + std::to_string(c.id) + " Station=" +
                     std::to_string(bi) + " Point=" + std::to_string(pj) + " Move=... (or Scale= for the whole station), or FormHandle there; then check again";
        } else if (alongV) {
            // the upper or lower end: the end station on that side, moved along the axis by the gap's mean
            double best = g.edge == "top" ? -1e300 : 1e300;
            for (size_t i = 0; i < c.spec.stations.size(); ++i) {
                if (c.spec.stations[i].empty()) continue;
                const double at = s * c.spec.stations[i][0][ax];
                if (g.edge == "top" ? at > best : at < best) best = at, bi = int(i);
            }
            const double endAt = c.spec.stations[size_t(bi)][0][ax];
            const double span = std::abs(g.to - g.from);
            const double by = span > 0 ? std::min(g.maxGap, g.area / span) : g.maxGap;
            const double want = endAt + (g.over ? -1 : 1) * (g.edge == "top" ? 1 : -1) * va.sv * by;
            words.push_back("end station s" + std::to_string(bi));
            if (g.toShare - g.fromShare >= 0.6)
                g.hint = "SectionCage Id=" + std::to_string(c.id) + " Station=" + std::to_string(bi) + " At=" + num(want) + " (the end station " +
                         (g.over ? "in" : "out") + " by " + num(by) + ", the gap's mean; " + num(g.maxGap) + " at most)";
        }
    }
    std::string s;
    for (const auto& w : words) s += (s.empty() ? "" : ", ") + w;
    g.region = s;
}

// Runs of a signed difference along an edge (values at samples spaced `step`, NaN: not measured) beyond `th`.
std::vector<LikenessGap> runsOf(const std::vector<double>& d, const std::vector<double>& pos, const std::vector<ON_2dPoint>& refPt, double step,
                                double th, const std::string& edge)
{
    std::vector<LikenessGap> out;
    const int n = int(d.size());
    int i = 0;
    while (i < n) {
        if (!std::isfinite(d[size_t(i)]) || std::abs(d[size_t(i)]) <= th) {
            ++i;
            continue;
        }
        const bool over = d[size_t(i)] > 0;
        int j = i, last = i, quiet = 0;
        while (j < n) {
            const double x = d[size_t(j)];
            if (std::isfinite(x) && std::abs(x) > th && (x > 0) == over) last = j, quiet = 0;
            else if (++quiet > 2) break;
            ++j;
        }
        LikenessGap g;
        g.edge = edge;
        g.over = over;
        g.from = pos[size_t(i)] - 0.5 * step;
        g.to = pos[size_t(last)] + 0.5 * step;
        for (int k = i; k <= last; ++k) {
            const double x = d[size_t(k)];
            if (!std::isfinite(x) || (x > 0) != over) continue;
            g.area += std::abs(x) * step;
            if (std::abs(x) > g.maxGap) g.maxGap = std::abs(x), g.at = pos[size_t(k)], g.where = refPt[size_t(k)];
        }
        out.push_back(g);
        i = last + 1;
    }
    return out;
}

void measureView(const LikenessRequest& req, const TriSoup& ours, const TriSoup* ref, const LikenessImage* img, const ViewAxes& va,
                 bool mirror, int halfAxis, const Namer& namer, LikenessView& V)
{
    V.name = va.name;
    V.uAxis = va.u, V.vAxis = va.v, V.uSign = va.su, V.vSign = va.sv;
    V.uWord = axisWord(va.u, va.su), V.vWord = axisWord(va.v, va.sv);
    auto uv = [&](const ON_3dPoint& p) { return ON_2dPoint(va.su * p[va.u], va.sv * p[va.v]); };
    const bool mirrorHere = mirror && halfAxis >= 0 && halfAxis != va.depth;
    V.mirrored = mirrorHere;
    auto ourTris = [&](auto&& f) {
        for (const auto& t : ours.tris) {
            f(uv(t[0]), uv(t[1]), uv(t[2]));
            if (mirrorHere) {
                std::array<ON_3dPoint, 3> m = t;
                for (auto& p : m) p[halfAxis] = -p[halfAxis];
                f(uv(m[0]), uv(m[1]), uv(m[2]));
            }
        }
    };
    // extents
    ON_BoundingBox ob, rb;
    ourTris([&](const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c) {
        for (const auto& p : {a, b, c}) ob.Set(ON_3dPoint(p.x, p.y, 0), ob.IsValid() ? 1 : 0);
    });
    std::vector<unsigned char> imgMask;
    ObjectMask om;
    if (ref) {
        V.refKind = "mesh";
        for (const auto& t : ref->tris)
            for (const auto& p : t) {
                const ON_2dPoint q = uv(p);
                rb.Set(ON_3dPoint(q.x, q.y, 0), rb.IsValid() ? 1 : 0);
            }
    } else if (img) {
        V.refKind = "image";
        V.refPath = img->path;
        const ON_3dVector n = img->plane.zaxis;
        ON_3dVector d(0, 0, 0);
        d[va.depth] = 1;
        if (std::abs(n * d) < 0.99) {
            V.why = "the image for " + va.name + " is not placed square to that view (its plane faces " + num(n.x) + ", " + num(n.y) + ", " + num(n.z) +
                    "): place it with reference_image op=place view=<the viewport looking along " + std::string(1, axisChar(va.depth)) + "> mode=plane";
            return;
        }
        // card CAGE5: a picture of a shaded wireframe (a base mesh) on a light backdrop: its cast shadow left out, the
        // cells between its lines kept
        ObjectMaskOptions mo;
        mo.shadows = true, mo.wireCells = true;
        om = objectMask(img->image, std::nullopt, mo);
        if (om.empty()) {
            V.why = "no object found on the image " + img->path + " (it needs a plain backdrop)";
            return;
        }
        // the object's pixels' box in model (u, v)
        for (int corner = 0; corner < 4; ++corner) {
            const double ix = (corner & 1) ? om.box.right : om.box.left, iy = (corner & 2) ? om.box.bottom : om.box.top;
            const ON_3dPoint P = img->plane.origin + (ix / img->image.width) * img->width * img->plane.xaxis +
                                 (1 - iy / img->image.height) * img->height * img->plane.yaxis;
            const ON_2dPoint q = uv(P);
            rb.Set(ON_3dPoint(q.x, q.y, 0), rb.IsValid() ? 1 : 0);
        }
    }
    if (!ob.IsValid() || !rb.IsValid()) {
        V.why = !ob.IsValid() ? "ours has no faces to draw" : "the reference has nothing in this view";
        return;
    }
    ON_BoundingBox all = ob;
    all.Union(rb);
    const double du = all.m_max.x - all.m_min.x, dv = all.m_max.y - all.m_min.y;
    const double grow = 0.04 * std::max(du, dv);
    const double u0 = all.m_min.x - grow, u1 = all.m_max.x + grow, v0 = all.m_min.y - grow, v1 = all.m_max.y + grow;
    const int res = std::clamp(req.resolution, 64, 2000);
    V.px = std::max(u1 - u0, v1 - v0) / res;
    V.w = std::max(8, int(std::ceil((u1 - u0) / V.px)));
    V.h = std::max(8, int(std::ceil((v1 - v0) / V.px)));
    V.u0 = u0, V.v1 = v1;
    V.oursMask.assign(size_t(V.w) * size_t(V.h), 0);
    V.refMask.assign(size_t(V.w) * size_t(V.h), 0);
    auto P = [&](const ON_2dPoint& p) { return V.toPixel(p.x, p.y); };
    ourTris([&](const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c) { fillMaskTriangle(V.oursMask, V.w, V.h, P(a), P(b), P(c)); });
    if (ref) {
        for (const auto& t : ref->tris) fillMaskTriangle(V.refMask, V.w, V.h, P(uv(t[0])), P(uv(t[1])), P(uv(t[2])));
    } else {
        const double depthAt = img->plane.origin[va.depth];
        for (int j = 0; j < V.h; ++j)
            for (int i = 0; i < V.w; ++i) {
                ON_3dPoint q(0, 0, 0);
                q[va.u] = va.su * (u0 + (i + 0.5) * V.px);
                q[va.v] = va.sv * (v1 - (j + 0.5) * V.px);
                q[va.depth] = depthAt;
                const ON_3dVector r = q - img->plane.origin;
                const double s = (r * img->plane.xaxis) / img->width, t = (r * img->plane.yaxis) / img->height;
                const int ix = int(std::floor(s * img->image.width)), iy = int(std::floor((1 - t) * img->image.height));
                if (om.at(ix, iy)) V.refMask[size_t(j) * size_t(V.w) + size_t(i)] = 1;
            }
    }
    // overlap
    long both = 0, onlyO = 0, onlyR = 0, refN = 0;
    for (size_t k = 0; k < V.oursMask.size(); ++k) {
        const bool o = V.oursMask[k], r = V.refMask[k];
        both += o && r, onlyO += o && !r, onlyR += r && !o, refN += r;
    }
    if (refN == 0) {
        V.why = "the reference covers nothing in this view";
        return;
    }
    const long uni = both + onlyO + onlyR;
    V.iou = uni ? double(both) / uni : 0;
    V.over = double(onlyO) / refN;
    V.under = double(onlyR) / refN;
    // extents from the masks
    const Profiles po = profilesOf(V.oursMask, V.w, V.h), pr = profilesOf(V.refMask, V.w, V.h);
    auto colU = [&](int i) { return u0 + (i + 0.5) * V.px; };
    auto rowV = [&](int j) { return v1 - (j + 0.5) * V.px; };
    auto extent = [&](const Profiles& p, double& a0, double& a1, double& b0, double& b1) {
        a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
        for (int i = 0; i < V.w; ++i)
            if (p.top[size_t(i)] >= 0) a0 = std::min(a0, colU(i)), a1 = std::max(a1, colU(i)), b1 = std::max(b1, rowV(p.top[size_t(i)])),
                                       b0 = std::min(b0, rowV(p.bottom[size_t(i)]));
    };
    extent(pr, V.refU0, V.refU1, V.refV0, V.refV1);
    extent(po, V.oursU0, V.oursU1, V.oursV0, V.oursV1);
    const double L = std::max(V.refU1 - V.refU0, V.px), H = std::max(V.refV1 - V.refV0, V.px);
    // gaps along the top and bottom (columns both cover) and at the ends (rows both cover)
    std::vector<LikenessGap> gaps;
    {
        std::vector<double> dt(size_t(V.w), NAN), db(size_t(V.w), NAN), pos(size_t(V.w));
        std::vector<ON_2dPoint> wt(size_t(V.w)), wb(size_t(V.w));
        for (int i = 0; i < V.w; ++i) {
            pos[size_t(i)] = colU(i);
            if (po.top[size_t(i)] < 0 || pr.top[size_t(i)] < 0) continue;
            dt[size_t(i)] = (pr.top[size_t(i)] - po.top[size_t(i)]) * V.px;       // + ours higher (over)
            db[size_t(i)] = (po.bottom[size_t(i)] - pr.bottom[size_t(i)]) * V.px; // + ours lower (over)
            wt[size_t(i)] = ON_2dPoint(colU(i), rowV(pr.top[size_t(i)]) + 0.5 * V.px);
            wb[size_t(i)] = ON_2dPoint(colU(i), rowV(pr.bottom[size_t(i)]) - 0.5 * V.px);
        }
        // Card GENERAL: a gap is how far the outline is from the other one, not straight up or across: where an outline
        // runs steep (a column's waist, a tower's flank) a column of pixels or a row reaches far before it meets the
        // other outline, though the outlines are a pixel or two apart. Each gap is cut to the distance from its
        // outline's pixel to the nearest pixel of the other mask.
        auto nearest = [&](const std::vector<unsigned char>& m, int i, int j, double limit) {
            const int r = std::min(120, int(std::ceil(limit / V.px)));  // farther than 120 pixels: the gap stands
            double best = limit;
            for (int dj = -r; dj <= r; ++dj) {
                const int jj = j + dj;
                if (jj < 0 || jj >= V.h) continue;
                for (int di = -r; di <= r; ++di) {
                    const int ii = i + di;
                    if (ii < 0 || ii >= V.w || !m[size_t(jj) * size_t(V.w) + size_t(ii)]) continue;
                    best = std::min(best, std::hypot(double(di), double(dj)) * V.px);
                }
            }
            return best;
        };
        auto cut = [&](std::vector<double>& d, auto oursPx, auto refPx) {
            for (size_t k = 0; k < d.size(); ++k) {
                const double x = d[k];
                if (!std::isfinite(x) || std::abs(x) <= 2 * V.px) continue;
                // over: ours' outline pixel from the reference's mask; under: the reference's from ours'
                const auto [i, j] = x > 0 ? oursPx(int(k)) : refPx(int(k));
                const double n = nearest(x > 0 ? V.refMask : V.oursMask, i, j, std::abs(x));
                d[k] = x > 0 ? n : -n;
            }
        };
        cut(dt, [&](int i) { return std::pair<int, int>(i, po.top[size_t(i)]); }, [&](int i) { return std::pair<int, int>(i, pr.top[size_t(i)]); });
        cut(db, [&](int i) { return std::pair<int, int>(i, po.bottom[size_t(i)]); }, [&](int i) { return std::pair<int, int>(i, pr.bottom[size_t(i)]); });
        const double th = std::max(1.5 * V.px, 0.005 * H);
        for (auto& g : runsOf(dt, pos, wt, V.px, th, "top")) gaps.push_back(g);
        // a half mirrored about the view's v = 0 line: the bottom is the top's mirror image
        const bool symmetricV = mirrorHere && halfAxis == va.v;
        if (!symmetricV)
            for (auto& g : runsOf(db, pos, wb, V.px, th, "bottom")) gaps.push_back(g);
        std::vector<double> ds(size_t(V.h), NAN), de(size_t(V.h), NAN), rpos(size_t(V.h));
        std::vector<ON_2dPoint> ws(size_t(V.h)), we(size_t(V.h));
        for (int j = 0; j < V.h; ++j) {
            rpos[size_t(j)] = rowV(j);
            if (po.start[size_t(j)] < 0 || pr.start[size_t(j)] < 0) continue;
            ds[size_t(j)] = (pr.start[size_t(j)] - po.start[size_t(j)]) * V.px;  // + ours reaches further (over)
            de[size_t(j)] = (po.end[size_t(j)] - pr.end[size_t(j)]) * V.px;
            ws[size_t(j)] = ON_2dPoint(colU(pr.start[size_t(j)]) - 0.5 * V.px, rowV(j));
            we[size_t(j)] = ON_2dPoint(colU(pr.end[size_t(j)]) + 0.5 * V.px, rowV(j));
        }
        cut(ds, [&](int j) { return std::pair<int, int>(po.start[size_t(j)], j); }, [&](int j) { return std::pair<int, int>(pr.start[size_t(j)], j); });
        cut(de, [&](int j) { return std::pair<int, int>(po.end[size_t(j)], j); }, [&](int j) { return std::pair<int, int>(pr.end[size_t(j)], j); });
        const double the = std::max(1.5 * V.px, 0.005 * L);
        for (auto& g : runsOf(ds, rpos, ws, V.px, the, "start")) gaps.push_back(g);
        for (auto& g : runsOf(de, rpos, we, V.px, the, "end")) gaps.push_back(g);
        // the parts of the reference's length ours does not reach at all (or reaches beyond) along top: whole columns
    }
    for (auto& g : gaps) {
        const bool alongU = g.edge == "top" || g.edge == "bottom";
        const double a = alongU ? V.refU0 : V.refV0, ext = alongU ? L : H;
        double f = (g.from - a) / ext, t = (g.to - a) / ext;
        if (f > t) std::swap(f, t);
        g.fromShare = f, g.toShare = t;
        g.share = g.maxGap / (alongU ? H : L);
        // a row runs from top to bottom: from > to in v
        if (!alongU && g.from > g.to) std::swap(g.from, g.to);
        nameGap(namer, va, g, std::max(L, H));
    }
    std::sort(gaps.begin(), gaps.end(), [](const LikenessGap& a, const LikenessGap& b) { return a.area > b.area; });
    if (gaps.size() > 6) gaps.resize(6);
    V.gaps = std::move(gaps);
    V.ok = true;
}

// Suggested landmarks of a view: extreme points and the reference outline's tight bends along the top, ours' nearest.
struct ViewMark {
    std::string name;
    ON_2dPoint ours, ref;
    bool hasOurs = false, hasRef = false;
};

std::vector<ViewMark> viewMarks(const LikenessView& V)
{
    std::vector<ViewMark> out;
    if (!V.ok) return out;
    const Profiles po = profilesOf(V.oursMask, V.w, V.h), pr = profilesOf(V.refMask, V.w, V.h);
    auto colU = [&](double i) { return V.u0 + (i + 0.5) * V.px; };
    auto rowV = [&](double j) { return V.v1 - (j + 0.5) * V.px; };
    auto extremes = [&](const Profiles& p, ON_2dPoint* e) {  // start, end, top, bottom
        int i0 = -1, i1 = -1, jt = -1, jb = -1;
        for (int i = 0; i < V.w; ++i)
            if (p.top[size_t(i)] >= 0) {
                if (i0 < 0) i0 = i;
                i1 = i;
            }
        for (int j = 0; j < V.h; ++j)
            if (p.start[size_t(j)] >= 0) {
                if (jt < 0) jt = j;
                jb = j;
            }
        if (i0 < 0 || jt < 0) return false;
        e[0] = ON_2dPoint(colU(i0) - 0.5 * V.px, rowV(0.5 * (p.top[size_t(i0)] + p.bottom[size_t(i0)])));
        e[1] = ON_2dPoint(colU(i1) + 0.5 * V.px, rowV(0.5 * (p.top[size_t(i1)] + p.bottom[size_t(i1)])));
        e[2] = ON_2dPoint(colU(0.5 * (p.start[size_t(jt)] + p.end[size_t(jt)])), rowV(jt) + 0.5 * V.px);
        e[3] = ON_2dPoint(colU(0.5 * (p.start[size_t(jb)] + p.end[size_t(jb)])), rowV(jb) - 0.5 * V.px);
        return true;
    };
    ON_2dPoint eo[4], er[4];
    const bool ho = extremes(po, eo), hr = extremes(pr, er);
    static const char* names[4] = {"start (-u end)", "end (+u end)", "highest point", "lowest point"};
    for (int k = 0; k < 4; ++k) {
        if (V.mirrored && V.vAxis != 2 && k == 3) continue;
        ViewMark m;
        m.name = V.name + " " + names[k];
        m.ours = eo[k], m.ref = er[k], m.hasOurs = ho, m.hasRef = hr;
        out.push_back(m);
    }
    // the top outline's bends: the turn of the profile over a short window
    auto bends = [&](const Profiles& p) {
        std::vector<std::pair<double, ON_2dPoint>> b;  // turn (deg), point
        std::vector<ON_2dPoint> line;
        for (int i = 0; i < V.w; ++i)
            if (p.top[size_t(i)] >= 0) line.emplace_back(colU(i), rowV(p.top[size_t(i)]) + 0.5 * V.px);
        if (line.size() < 12) return b;
        const int k = std::max(3, int(line.size() / 30));
        std::vector<double> turn(line.size(), 0);
        for (size_t i = size_t(k); i + size_t(k) < line.size(); ++i) {
            const ON_2dVector a = line[i] - line[i - size_t(k)], c = line[i + size_t(k)] - line[i];
            turn[i] = std::abs(std::atan2(a.x * c.y - a.y * c.x, a.x * c.x + a.y * c.y)) * 180 / ON_PI;
        }
        for (size_t i = size_t(k); i + size_t(k) < line.size(); ++i) {
            if (turn[i] < 20) continue;
            bool peak = true;
            for (size_t q = i - size_t(k); q <= i + size_t(k); ++q) peak = peak && (turn[q] < turn[i] || (turn[q] == turn[i] && q >= i));
            if (peak) b.emplace_back(turn[i], line[i]);
        }
        return b;
    };
    const auto rb = bends(pr), ob = bends(po);
    const double L = std::max(V.refU1 - V.refU0, V.px);
    int n = 0;
    for (const auto& [deg, p] : rb) {
        ViewMark m;
        m.name = V.name + " top bend at " + num(100 * (p.x - V.refU0) / L) + " % (" + num(deg) + " deg)";
        m.ref = p, m.hasRef = true;
        double bd = 0.1 * L;
        for (const auto& [d2, q] : ob)
            if (std::abs(q.x - p.x) < bd) bd = std::abs(q.x - p.x), m.ours = q, m.hasOurs = true;
        if (!m.hasOurs) {  // ours' top outline at the same place: no bend there
            const int i = int(std::floor((p.x - V.u0) / V.px));
            if (i >= 0 && i < V.w && po.top[size_t(i)] >= 0) m.ours = ON_2dPoint(p.x, rowV(po.top[size_t(i)]) + 0.5 * V.px), m.hasOurs = true, m.name += " (ours has no bend here)";
        }
        out.push_back(m);
        if (++n >= 6) break;
    }
    return out;
}

}  // namespace

LikenessResult measureLikeness(const Document& doc, const LikenessRequest& req0)
{
    LikenessResult R;
    LikenessRequest req = req0;
    // ours without landmark points
    {
        std::vector<ObjectId> keep;
        for (ObjectId id : req.ours)
            if (const Object* o = doc.find(id); o && !isLandmarkName(o->name)) keep.push_back(id);
        req.ours = keep;
    }
    if (req.ref.empty() && req.images.empty())
        for (const Object& o : doc.objects())
            if (o.reference && o.geometry && !isLandmarkName(o.name)) req.ref.push_back(o.id);
    if (req.ours.empty()) {
        R.why = "likeness: give ids=[ours] (the object to judge).";
        return R;
    }
    const TriSoup ours = triSoupOf(doc, req.ours);
    const TriSoup ref = triSoupOf(doc, req.ref);
    const bool haveRefMesh = !ref.tris.empty();
    if (!haveRefMesh && req.images.empty() && req.lines.empty()) {
        R.why = "likeness: no reference: give against=[the reference mesh or object] (or SetReference it), or images=[{\"view\": \"side\", ...}] "
                "for a reference image placed on a view's plane (reference_image op=place mode=plane).";
        return R;
    }
    ON_BoundingBox rbox = haveRefMesh ? ref.box : ours.box;
    if (!haveRefMesh) {
        // the images give the reference's extent: the object's box on each (card CAGE5: not the whole picture, whose
        // backdrop round the object would make the length axis and the sizes the image's), the placed rectangle when
        // no object is found on it
        ON_BoundingBox ib;
        for (const auto& im : req.images) {
            ObjectMaskOptions mo;
            mo.shadows = true, mo.wireCells = true;
            const ObjectMask om = objectMask(im.image, std::nullopt, mo);
            const bool found = !om.empty() && im.image.width > 0 && im.image.height > 0;
            const double l = found ? om.box.left / im.image.width : 0, r = found ? om.box.right / im.image.width : 1;
            const double t = found ? 1 - om.box.bottom / im.image.height : 0, b = found ? 1 - om.box.top / im.image.height : 1;
            for (double s : {l, r})
                for (double v : {t, b}) ib.Set(im.plane.origin + s * im.width * im.plane.xaxis + v * im.height * im.plane.yaxis, ib.IsValid());
        }
        if (ib.IsValid()) rbox = ib;
    }
    // the length axis: the reference's longest horizontal extent
    R.lengthAxis = req.lengthAxis >= 0 ? req.lengthAxis : (rbox.m_max.x - rbox.m_min.x >= rbox.m_max.y - rbox.m_min.y ? 0 : 1);
    const int L = R.lengthAxis, A = L == 0 ? 1 : 0;
    R.length = rbox.m_max[L] - rbox.m_min[L], R.width = rbox.m_max[A] - rbox.m_min[A], R.height = rbox.m_max.z - rbox.m_min.z;
    // half model: ours on one side of a world plane through 0 that the reference crosses
    R.halfAxis = req.halfAxis >= -1 ? req.halfAxis : -1;
    if (req.halfAxis == -2 && ours.box.IsValid() && rbox.IsValid()) {
        for (int a = 0; a < 2; ++a) {
            const double ext = rbox.m_max[a] - rbox.m_min[a];
            if (ext <= 0) continue;
            const bool refBoth = rbox.m_min[a] < -0.25 * ext && rbox.m_max[a] > 0.25 * ext;
            const bool oursOne = ours.box.m_min[a] >= -0.02 * ext && ours.box.m_max[a] > 0.2 * ext;
            if (refBoth && oursOne) {
                R.halfAxis = a;
                R.notes.push_back(std::string("ours is a half on ") + axisChar(a) + " >= 0 and the reference is whole: ours is mirrored across " + axisChar(a) +
                                  " = 0 in the views that see both halves (half=\"none\" to stop it)");
                break;
            }
        }
    }
    const Namer namer = namerOf(doc, req);
    // views
    std::vector<std::string> views = req.views;
    if (views.empty()) views = {"side", "top", "front"};
    if (req.silhouettes)
        for (const auto& vname : views) {
            ViewAxes va = viewAxes(vname, L);
            LikenessView V;
            V.name = vname;
            if (!va.ok) {
                V.why = "no view \"" + vname + "\" (side, top, front, rear, or Front, Back, Right, Left, Top, Bottom)";
                R.views.push_back(std::move(V));
                continue;
            }
            // Card CAGE5: the image for this view: its own name first, then one seen from the same side (front and
            // Front with the length along y, rear and Back), then any looking along the same axis (a rear image for
            // the front, mirrored). The first of the best kind, so a front and a rear image both given each go to
            // their own view.
            const LikenessImage* img = nullptr;
            int best = 0;
            for (const auto& im : req.images) {
                const ViewAxes ia = viewAxes(im.view, L);
                int score = 0;
                if (ia.ok && ia.name == va.name) score = 3;
                else if (ia.ok && ia.depth == va.depth && ia.u == va.u && ia.su == va.su) score = 2;
                else if (ia.ok && ia.depth == va.depth) score = 1;
                if (score > best) best = score, img = &im;
            }
            measureView(req, ours, haveRefMesh && !img ? &ref : nullptr, img, va, R.halfAxis >= 0, R.halfAxis, namer, V);
            if (!V.ok && V.why.empty()) V.why = "no reference for this view: give against= or an image placed for it";
            R.views.push_back(std::move(V));
        }
    // landmarks: placed points, given ones, suggested ones
    auto share = [&](const ON_3dVector& d, LandmarkDiff& m) {
        m.dLength = R.length > 0 ? d[L] / R.length : 0;
        m.dWidth = R.width > 0 ? d[A] / R.width : 0;
        m.dHeight = R.height > 0 ? d.z / R.height : 0;
        m.worst = std::max({std::abs(m.dLength), std::abs(m.dWidth), std::abs(m.dHeight)});
    };
    {
        std::map<std::string, LandmarkDiff> placed;
        for (const Object& o : doc.objects()) {
            const auto* pt = o.geometry ? ON_Point::Cast(o.geometry.get()) : nullptr;
            if (!pt || !isLandmarkName(o.name)) continue;
            const bool isRef = o.name.rfind("landmark.ref:", 0) == 0;
            const std::string n = o.name.substr(isRef ? 13 : 9);
            LandmarkDiff& m = placed[n];
            m.name = n, m.source = "placed";
            if (isRef) m.ref = pt->point, m.hasRef = true;
            else m.ours = pt->point, m.hasOurs = true;
        }
        for (const auto& g : req.marks) {
            LandmarkDiff& m = placed[g.name];
            m.name = g.name;
            if (m.source.empty()) m.source = "given";
            if (g.ours) m.ours = *g.ours, m.hasOurs = true;
            if (g.ref) m.ref = *g.ref, m.hasRef = true;
        }
        for (auto& [n, m] : placed) {
            if (m.hasOurs && m.hasRef) {
                share(m.ours - m.ref, m);
                m.text = m.name + ": ours is off by " + pct(m.dLength) + " of the length, " + pct(m.dWidth) + " of the width, " + pct(m.dHeight) +
                         " of the height (" + num((m.ours - m.ref).Length()) + ")";
            } else {
                m.text = m.name + ": only " + (m.hasOurs ? "ours" : "the reference's") + " is placed (name the other landmark" + (m.hasOurs ? ".ref:" : ":") + n + ")";
            }
            R.landmarks.push_back(m);
        }
    }
    if (req.landmarks)
        for (const auto& V : R.views) {
            const ViewAxes va = viewAxes(V.name, L);
            for (const auto& vm : viewMarks(V)) {
                LandmarkDiff m;
                m.name = vm.name, m.source = "suggested", m.view = V.name;
                m.hasOurs = vm.hasOurs, m.hasRef = vm.hasRef;
                auto to3 = [&](const ON_2dPoint& p) {
                    ON_3dPoint q(0, 0, 0);
                    q[va.u] = va.su * p.x, q[va.v] = va.sv * p.y;
                    q[va.depth] = 0.5 * (rbox.m_min[va.depth] + rbox.m_max[va.depth]);
                    return q;
                };
                if (m.hasOurs) m.ours = to3(vm.ours);
                if (m.hasRef) m.ref = to3(vm.ref);
                if (m.hasOurs && m.hasRef) {
                    share(m.ours - m.ref, m);
                    const double du = vm.ours.x - vm.ref.x, dv = vm.ours.y - vm.ref.y;
                    const double Lu = std::max(V.refU1 - V.refU0, V.px), Hv = std::max(V.refV1 - V.refV0, V.px);
                    m.text = m.name + ": ours " + (std::abs(du) / Lu < 0.002 ? std::string("in place") : num(std::abs(du)) + (du * 1 > 0 ? " toward +" : " toward -") + V.uWord +
                                                    " (" + pct(du / Lu) + ")") +
                             ", " + (std::abs(dv) / Hv < 0.002 ? std::string("level") : num(std::abs(dv)) + (dv > 0 ? " higher" : " lower") + " along " + V.vWord + " (" + pct(dv / Hv) + ")");
                    m.worst = std::max(std::abs(du) / Lu, std::abs(dv) / Hv);
                }
                R.landmarks.push_back(m);
            }
        }
    std::stable_sort(R.landmarks.begin(), R.landmarks.end(), [](const LandmarkDiff& a, const LandmarkDiff& b) { return a.worst > b.worst; });
    // lines and turns
    likenessLines(doc, req, R.views, L, R);
    if (req.turns) {
        if (!haveRefMesh) R.notes.push_back("turns need a reference mesh or object (against=): an image shows no turn radii");
        else likenessTurns(doc, req, ours, ref, R);
    }
    if (req.drawing) likenessDrawings(doc, req, ours, ref, R);  // card CAGE3
    return R;
}

std::string likenessSummary(const LikenessResult& r)
{
    if (!r.why.empty()) return r.why;
    std::string s;
    for (const auto& V : r.views) {
        if (!V.ok) continue;
        s += (s.empty() ? "" : "; ") + V.name + " IoU " + num(V.iou);
        if (!V.gaps.empty()) {
            const auto& g = V.gaps.front();
            s += " (largest gap: " + g.edge + " " + num(100 * g.fromShare) + "-" + num(100 * g.toShare) + " %, " + (g.over ? "ours over by " : "ours short by ") + num(g.maxGap) + ")";
        }
    }
    if (!r.landmarks.empty() && r.landmarks.front().worst > 0) s += (s.empty() ? "" : "; ") + std::string("worst landmark ") + r.landmarks.front().name + " " + pct(r.landmarks.front().worst);
    for (const auto& L : r.lines)
        if (L.ok) s += (s.empty() ? "" : "; ") + std::string("line ") + L.name + " evenness " + num(L.ours.evenness);
    int bad = 0;
    for (const auto& t : r.turnMatches) bad += t.status != "matched";
    if (!r.turnMatches.empty()) s += (s.empty() ? "" : "; ") + std::to_string(bad) + " of " + std::to_string(r.turnMatches.size()) + " reference turns off";
    return s;
}

}  // namespace dn
