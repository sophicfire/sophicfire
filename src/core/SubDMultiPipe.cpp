// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDMultiPipe.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <cmath>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <tuple>

#include "core/CurveMath.h"
#include "core/SubD.h"
#include "core/SubDNet.h"

namespace dn {

namespace {

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

ON_3dVector across(const ON_3dVector& t, const ON_3dVector& like)
{
    for (const ON_3dVector& c : {like, ON_3dVector::ZAxis, ON_3dVector::XAxis, ON_3dVector::YAxis}) {
        ON_3dVector v = c - (c * t) * t;
        if (v.Length() > 1e-6) return unit(v);
    }
    return ON_3dVector::XAxis;
}

double signedAngle(const ON_3dVector& from, const ON_3dVector& to, const ON_3dVector& axis)
{
    return std::atan2(ON_CrossProduct(from, to) * axis, from * to);
}

ON_3dVector tangentAt(const ON_Curve& c, double t)
{
    ON_3dVector v = c.TangentAt(t);
    if (v.Length() < 1e-12) v = c.PointAt(std::min(c.Domain().Max(), t + 1e-6)) - c.PointAt(std::max(c.Domain().Min(), t - 1e-6));
    return unit(v);
}

// The direction across the path carried from one place to the next without turning about the path (double reflection).
ON_3dVector carry(const ON_3dPoint& x0, const ON_3dVector& t0, const ON_3dVector& r0, const ON_3dPoint& x1, const ON_3dVector& t1)
{
    const ON_3dVector v1 = x1 - x0;
    const double c1 = v1 * v1;
    ON_3dVector rL = r0, tL = t0;
    if (c1 > 1e-24) {
        rL = r0 - (2.0 / c1) * (v1 * r0) * v1;
        tL = t0 - (2.0 / c1) * (v1 * t0) * v1;
    }
    const ON_3dVector v2 = t1 - tL;
    const double c2 = v2 * v2;
    return across(t1, c2 > 1e-24 ? rL - (2.0 / c2) * (v2 * rL) * v2 : rL);
}

struct Piece {
    std::shared_ptr<ON_Curve> c;
    int a = -1, b = -1;  // nodes at its start and end
    bool loop = false;   // a closed curve meeting nothing
    bool straight = false;
    double length = 0;
};

// A ring round a piece where it leaves a node (or at a free end): its points (net indices) turning anticlockwise about
// `t`, the direction into the piece.
struct Ring {
    std::vector<int> pts;
    ON_3dPoint centre;
    ON_3dVector t, u;  // u: towards point 0
    double along = 0;  // how far from the node along the piece
};

// A flat joint built as a fork (no ring of its own): for one branch, the points its first ring is joined to.
struct Fork {
    // From the crotch to the centre over (under) the node, towards the next and the previous branch (about `up`): the
    // first point is in the crotch, the last the centre; as many edges as the ring has from its top to the crotch side.
    std::vector<int> upNext, downNext, upPrev, downPrev;
    ON_3dVector up;
};

std::vector<ON_3dPoint> ringPoints(const ON_3dPoint& c, const ON_3dVector& t, const ON_3dVector& u, double r, int N)
{
    const ON_3dVector v = ON_CrossProduct(t, u);
    std::vector<ON_3dPoint> out;
    for (int j = 0; j < N; ++j) {
        const double a = 2 * ON_PI * j / N;
        out.push_back(c + r * (std::cos(a) * u + std::sin(a) * v));
    }
    return out;
}

int addPoints(SubDNet& net, const std::vector<ON_3dPoint>& pts, std::vector<int>& idx)
{
    idx.clear();
    for (const ON_3dPoint& p : pts) {
        idx.push_back(int(net.pts.size()));
        net.pts.push_back(p);
    }
    return int(idx.size());
}

// Card 39Z: how far a rounded free end's ring has to sit out past the curve's end so the smooth tip lands on the end.
// A round cap is one face over the end ring; the smooth surface's tip lies inside the ring's plane (about the ring's
// radius in: the chair test's feet stood 12 above the floor with radius 10). The tip is a fixed blend of the control
// points near it, so it moves along with the ring by a fixed share: measured once on a short straight tube with the same
// sides, spacing to the next ring and fitting (the tip with the ring where it is, and moved out by r), the shift that
// puts it on the end follows. Returned as a share of the ring's radius.
double roundCapShift(int N, bool fit, double spacingOverR, double nextOverR)
{
    static std::mutex guard;
    static std::map<std::tuple<int, bool, int, int>, double> known;
    const std::lock_guard<std::mutex> hold(guard);
    // The spacing and the next ring's radius in steps of about 2 % (the shift grows with the spacing: a far next ring
    // pulls the tip in further).
    const auto key = std::make_tuple(N, fit, int(std::lround(std::log(std::clamp(spacingOverR, 0.05, 2000.0)) * 50)),
                                     int(std::lround(std::log(std::clamp(nextOverR, 0.05, 20.0)) * 50)));
    if (const auto it = known.find(key); it != known.end()) return it->second;
    const double sq = std::exp(std::get<2>(key) / 50.0), q = std::exp(std::get<3>(key) / 50.0);
    auto tipWith = [&](double shift) -> std::optional<double> {
        SubDNet net;
        std::vector<std::vector<int>> rings;
        const double zs[] = {shift, -sq, -2 * sq, -3 * sq, -4 * sq};
        for (size_t i = 0; i < std::size(zs); ++i) {
            std::vector<int> idx;
            addPoints(net, ringPoints(ON_3dPoint(0, 0, zs[i]), ON_3dVector::ZAxis, ON_3dVector::XAxis, i == 0 ? 1.0 : q, N), idx);
            rings.push_back(idx);
        }
        for (size_t i = 0; i + 1 < rings.size(); ++i)
            for (int j = 0; j < N; ++j)
                net.faces.push_back({rings[i][size_t(j)], rings[i + 1][size_t(j)], rings[i + 1][size_t((j + 1) % N)], rings[i][size_t((j + 1) % N)]});
        net.faces.push_back(rings.front());
        std::vector<int> back = rings.back();
        std::reverse(back.begin(), back.end());
        net.faces.push_back(back);
        // Faces outward (the tube's faces above run so; the top face seen from +z anticlockwise).
        const std::vector<char> fitted(net.pts.size(), 1);
        auto sd = subdOfNetFitted(net, fit, nullptr, &fitted);
        if (!sd) return std::nullopt;
        // The tip: the top of the smooth surface (its mesh, finely; the top end is the highest place).
        const ON_Mesh m = subdSurfaceMesh(*sd, 4);
        if (m.m_V.Count() == 0) return std::nullopt;
        double top = -ON_DBL_MAX;
        for (int i = 0; i < m.m_V.Count(); ++i) top = std::max(top, double(m.m_V[i].z));
        return top;
    };
    double shift = 0;
    const auto t0 = tipWith(0), t1 = tipWith(1);
    if (t0 && t1 && *t1 - *t0 > 1e-6) shift = std::clamp(-*t0 / (*t1 - *t0), -3.0, 3.0);
    known[key] = shift;
    return shift;
}

}  // namespace

std::vector<std::vector<int>> convexHullFaces(const std::vector<ON_3dPoint>& p, double eps)
{
    std::vector<std::vector<int>> faces;
    std::set<std::vector<int>> seen;
    const int n = int(p.size());
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            for (int k = j + 1; k < n; ++k) {
                ON_3dVector nrm = ON_CrossProduct(p[size_t(j)] - p[size_t(i)], p[size_t(k)] - p[size_t(i)]);
                const double len = nrm.Length();
                if (len < eps * eps) continue;
                nrm = nrm / len;
                const double off = nrm * ON_3dVector(p[size_t(i)]);
                bool pos = false, neg = false;
                std::vector<int> on;
                for (int m = 0; m < n && !(pos && neg); ++m) {
                    const double s = nrm * ON_3dVector(p[size_t(m)]) - off;
                    if (s > eps) pos = true;
                    else if (s < -eps) neg = true;
                    else on.push_back(m);
                }
                if (pos && neg) continue;
                if (!pos && !neg) return {};  // all on one plane
                if (pos) nrm = -nrm;
                if (!seen.insert(on).second) continue;
                ON_3dVector cen(0, 0, 0);
                for (int m : on) cen += ON_3dVector(p[size_t(m)]);
                cen = cen / double(on.size());
                const ON_3dVector e1 = across(nrm, ON_3dVector(p[size_t(on[0])]) - cen);
                const ON_3dVector e2 = ON_CrossProduct(nrm, e1);
                std::vector<std::pair<double, int>> byAngle;
                for (int m : on) {
                    const ON_3dVector d = ON_3dVector(p[size_t(m)]) - cen;
                    byAngle.push_back({std::atan2(d * e2, d * e1), m});
                }
                std::sort(byAngle.begin(), byAngle.end());
                std::vector<int> f;
                for (const auto& [a, m] : byAngle) f.push_back(m);
                faces.push_back(std::move(f));
            }
    return faces;
}

MultiPipeMade multiPipe(const std::vector<const ON_Curve*>& curves, const MultiPipeOptions& o)
{
    MultiPipeMade made;
    const int N = std::clamp(o.sides, 3, 16);
    const double meet = std::max(o.tol, 1e-6);
    const double controlWiden = 6.0 / (4.0 + 2.0 * std::cos(2 * ON_PI / N));  // limit radius of a ring is 1/widen of it
    const double widen = o.fit ? 1.0 : controlWiden;
    const double jointWiden = controlWiden;  // joints are never fitted (below), so always widened

    // 1. The curves, polylines cut at their corners.
    std::vector<std::shared_ptr<ON_Curve>> base;
    for (const ON_Curve* c : curves) {
        if (!c) continue;
        ON_SimpleArray<ON_3dPoint> pl;
        if (c->IsPolyline(&pl) >= 3) {
            for (int i = 0; i + 1 < pl.Count(); ++i)
                if (pl[i].DistanceTo(pl[i + 1]) > meet) base.push_back(std::make_shared<ON_LineCurve>(pl[i], pl[i + 1]));
            continue;
        }
        if (arcLength(*c, c->Domain().Min(), c->Domain().Max()) > meet) base.push_back(std::shared_ptr<ON_Curve>(c->DuplicateCurve()));
    }
    // A curve lying along one taken already (the same line twice, as a copy left in place makes) is left out: it meets
    // that one all along, so it would be cut at every sample and its pipe would lie in the other's (修正 2026-11-24, the
    // user: a row of nodes along one strut, and "cannot be joined").
    {
        auto along = [&](const ON_Curve& c, const ON_Curve& on) {
            for (int k = 0; k <= 8; ++k) {
                const ON_3dPoint q = c.PointAt(c.Domain().ParameterAt(k / 8.0));
                if (on.PointAt(closestParameter(on, q)).DistanceTo(q) > meet) return false;
            }
            return true;
        };
        std::vector<std::shared_ptr<ON_Curve>> kept;
        for (auto& c : base) {
            bool dup = false;
            for (const auto& k : kept) {
                const bool sameEnds = (c->PointAtStart().DistanceTo(k->PointAtStart()) <= meet && c->PointAtEnd().DistanceTo(k->PointAtEnd()) <= meet) ||
                                      (c->PointAtStart().DistanceTo(k->PointAtEnd()) <= meet && c->PointAtEnd().DistanceTo(k->PointAtStart()) <= meet);
                if (sameEnds && along(*c, *k) && along(*k, *c)) {
                    dup = true;
                    break;
                }
            }
            if (dup) ++made.onAnother;
            else kept.push_back(std::move(c));
        }
        base = std::move(kept);
    }
    if (base.empty()) {
        made.error = "Select lines or curves.";
        return made;
    }

    // 2. Where they meet: each cut there (not at its own ends).
    std::vector<std::vector<double>> cuts(base.size());
    auto inside = [&](const ON_Curve& c, double t) {
        return c.PointAt(t).DistanceTo(c.PointAtStart()) > meet && c.PointAt(t).DistanceTo(c.PointAtEnd()) > meet;
    };
    // Each curve's box (grown by the tolerance) first: only curves whose boxes touch are intersected (every pair was, and
    // a Voronoi net of 559 lines took a third of a second: the user, 2026-12-07, MultiPipe after a Live Solver).
    std::vector<ON_BoundingBox> boxes;
    for (const auto& c : base) {
        ON_BoundingBox bb;
        c->GetTightBoundingBox(bb);
        bb.m_min -= ON_3dVector(meet, meet, meet);
        bb.m_max += ON_3dVector(meet, meet, meet);
        boxes.push_back(bb);
    }
    for (size_t i = 0; i < base.size(); ++i)
        for (size_t j = i + 1; j < base.size(); ++j)
            for (const CurveHit& h : boxes[i].IsDisjoint(boxes[j]) ? std::vector<CurveHit>{} : intersectCurves(*base[i], *base[j], meet)) {
                if (inside(*base[i], h.ta)) cuts[i].push_back(h.ta);
                if (inside(*base[j], h.tb)) cuts[j].push_back(h.tb);
            }

    // 3. Pieces between the cuts.
    std::vector<Piece> pieces;
    auto addPiece = [&](std::shared_ptr<ON_Curve> c) {
        Piece p;
        p.c = std::move(c);
        p.straight = p.c->IsLinear(meet * 0.1);
        p.length = arcLength(*p.c, p.c->Domain().Min(), p.c->Domain().Max());
        pieces.push_back(std::move(p));
    };
    for (size_t i = 0; i < base.size(); ++i) {
        const ON_Curve& c = *base[i];
        auto& t = cuts[i];
        std::sort(t.begin(), t.end());
        std::vector<double> ts;
        for (double v : t)
            if (ts.empty() || c.PointAt(v).DistanceTo(c.PointAt(ts.back())) > meet) ts.push_back(v);
        const ON_Interval dom = c.Domain();
        auto part = [&](double a, double b) {
            std::shared_ptr<ON_Curve> d(c.DuplicateCurve());
            d->Trim(ON_Interval(a, b));
            return d;
        };
        if (c.IsClosed()) {
            if (ts.empty()) {
                addPiece(base[i]);
                pieces.back().loop = true;
                continue;
            }
            for (size_t k = 0; k + 1 < ts.size(); ++k) addPiece(part(ts[k], ts[k + 1]));
            // Round the seam: from the last cut to the end and on from the start to the first cut.
            auto wrap = std::make_shared<ON_PolyCurve>();
            if (ts.back() < dom.Max() && c.PointAt(ts.back()).DistanceTo(c.PointAtEnd()) > meet * 0.01)
                wrap->Append(part(ts.back(), dom.Max())->DuplicateCurve());
            if (ts.front() > dom.Min() && c.PointAtStart().DistanceTo(c.PointAt(ts.front())) > meet * 0.01)
                wrap->Append(part(dom.Min(), ts.front())->DuplicateCurve());
            if (wrap->Count() > 0) addPiece(wrap);
            continue;
        }
        double from = dom.Min();
        for (double v : ts) {
            addPiece(part(from, v));
            from = v;
        }
        addPiece(part(from, dom.Max()));
    }

    // 4. Nodes: the pieces' ends, those at one place joined.
    auto nodeAt = [&](const ON_3dPoint& p) {
        for (size_t k = 0; k < made.nodes.size(); ++k)
            if (made.nodes[k].DistanceTo(p) <= meet) return int(k);
        made.nodes.push_back(p);
        made.degree.push_back(0);
        return int(made.nodes.size() - 1);
    };
    struct Branch {
        int piece, end;  // end 0: the piece's start, 1: its end
        ON_3dVector t;   // from the node into the piece
    };
    std::vector<std::vector<Branch>> branches;
    for (size_t k = 0; k < pieces.size(); ++k) {
        Piece& p = pieces[k];
        if (p.loop) continue;
        p.a = nodeAt(p.c->PointAtStart());
        p.b = nodeAt(p.c->PointAtEnd());
        branches.resize(made.nodes.size());
        branches[size_t(p.a)].push_back({int(k), 0, tangentAt(*p.c, p.c->Domain().Min())});
        branches[size_t(p.b)].push_back({int(k), 1, -tangentAt(*p.c, p.c->Domain().Max())});
    }
    branches.resize(made.nodes.size());
    for (size_t k = 0; k < made.nodes.size(); ++k) made.degree[k] = int(branches[k].size());

    // Radii.
    std::vector<double> radius(made.nodes.size(), o.radius);
    for (const auto& [at, r] : o.nodeRadii)
        for (size_t k = 0; k < made.nodes.size(); ++k)
            if (made.nodes[k].DistanceTo(at) <= std::max(meet * 10, 1e-6) && r > 0) radius[k] = r;
    if (!(o.radius > 0)) {
        made.error = "The radius must be more than 0.";
        return made;
    }

    SubDNet net;
    std::vector<char> fitted;  // per net point: fitted (tube rings) or left a control point (joints)
    // Faces of the tubes with the middle of their two rings (to turn the net to face outward at the end).
    std::vector<std::pair<int, ON_3dPoint>> tubeFaces;
    // Rings at the nodes, by (piece, end).
    std::map<std::pair<int, int>, Ring> rings;
    // Fork joints, by (piece, end).
    std::map<std::pair<int, int>, Fork> forks;

    // 5. The joints.
    for (size_t k = 0; k < made.nodes.size(); ++k) {
        const auto& br = branches[k];
        if (br.size() < 2) continue;
        const ON_3dPoint c = made.nodes[k];
        double rr = radius[k] * jointWiden;
        // Two pieces at a bend (not too sharp): one ring at the node in the plane halfway between them (a mitre), shared by
        // both tubes, so the bend is one smooth tube whose lines run straight through (the user, 2026-12-07: a bend made
        // as a fork bunched its structure lines; other modelers' bends look like one pipe turning).
        if (br.size() == 2 && br[0].t * br[1].t < std::cos(ON_PI * 25 / 180)) {
            const ON_3dVector m = unit(br[0].t - br[1].t);  // through the node, towards piece 0
            ON_3dVector bendUp = ON_CrossProduct(br[0].t, br[1].t);
            bendUp = bendUp.Length() > 1e-6 ? unit(bendUp) : across(m, ON_3dVector::ZAxis);
            const ON_3dVector side = ON_CrossProduct(m, bendUp);  // in the bend's plane, across the pipe
            // Wider in the bend's plane, as a mitred pipe is (at most four times, for a sharp bend).
            const double opening = std::acos(std::clamp(br[0].t * br[1].t, -1.0, 1.0));
            const double stretch = std::min(4.0, 1.0 / std::max(std::sin(opening / 2), 0.25));
            std::vector<int> idx;
            for (int j = 0; j < N; ++j) {
                const double a = 2 * ON_PI * j / N;
                idx.push_back(int(net.pts.size()));
                net.pts.push_back(c + rr * std::cos(a) * bendUp + stretch * rr * std::sin(a) * side);
            }
            fitted.resize(net.pts.size(), 0);  // as a joint: a control point, so the bend rounds smoothly
            for (int i = 0; i < 2; ++i) {
                Ring r;
                // Anticlockwise about the way into each piece: piece 1 enters the other way, so its points run back.
                for (int j = 0; j < N; ++j) r.pts.push_back(i == 0 ? idx[size_t(j)] : idx[size_t((N - j) % N)]);
                r.centre = c;
                r.t = br[size_t(i)].t;
                r.u = bendUp;
                r.along = 0;
                rings[{br[size_t(i)].piece, br[size_t(i)].end}] = r;
            }
            continue;
        }
        // The node's own "up": across the plane the pieces lie in, or the way most of them go.
        ON_3dVector up = ON_3dVector::ZAxis;
        double best = 0.1;
        for (size_t i = 0; i < br.size(); ++i)
            for (size_t j = i + 1; j < br.size(); ++j) {
                const ON_3dVector x = ON_CrossProduct(br[i].t, br[j].t);
                if (x.Length() > best) best = x.Length(), up = unit(x);
            }
        bool flat = true;
        ON_3dVector sum(0, 0, 0);
        for (const Branch& b : br) {
            flat = flat && std::abs(b.t * up) < 0.05;
            sum += b.t;
        }
        if (!flat && sum.Length() > 0.1) up = unit(sum);
        // One way for every node (up the world Z, else along X, Y), so a piece between two forks is not turned over.
        if (flat) {
            const double sz = up * ON_3dVector::ZAxis, sx = up * ON_3dVector::XAxis, sy = up * ON_3dVector::YAxis;
            if (sz < -1e-9 || (std::abs(sz) <= 1e-9 && (sx < -1e-9 || (std::abs(sx) <= 1e-9 && sy < 0)))) up = -up;
        }
        // One distance out for all the node's rings, as its smallest angle needs, within the shortest piece's room (rings
        // at different distances made joints whose faces did not join the tubes edge to edge).
        double smallest = ON_PI;
        for (size_t i = 0; i < br.size(); ++i)
            for (size_t j = i + 1; j < br.size(); ++j) smallest = std::min(smallest, std::acos(std::clamp(br[i].t * br[j].t, -1.0, 1.0)));
        double want = rr * std::max(1.0, 1.25 / std::tan(std::max(smallest, 1e-3) / 2));
        double room = ON_DBL_MAX;
        for (const Branch& b : br) room = std::min(room, 0.45 * pieces[size_t(b.piece)].length);
        std::vector<double> dOwn(br.size()), roomOwn(br.size(), room);
        auto place = [&] {
            for (size_t i = 0; i < br.size(); ++i) dOwn[i] = std::min(want, roomOwn[i]);
        };
        place();
        bool done = false;
        // A flat joint of square rings (the usual case): built as a fork, not a hull (the user, 2026-11-15: a Y at the
        // node, as other modelers make it, not a triangle). A centre point on top and one underneath, each joined to every
        // ring's top (bottom) point and to one point in each crotch. All quads.
        if (flat && N >= 4 && N % 2 == 0) {
            // No ring of its own: the centres and crotch points are joined straight to the first ring of each piece
            // (placed along the piece below), so the fork spreads over the piece, wide and smooth (the user, 2026-11-15:
            // as other modelers make it).
            std::vector<size_t> order(br.size());
            for (size_t i = 0; i < order.size(); ++i) order[i] = i;
            const ON_3dVector ref = across(up, br[0].t);
            const ON_3dVector ref2 = ON_CrossProduct(up, ref);
            auto angleOf = [&](size_t i) { return std::atan2(br[i].t * ref2, br[i].t * ref); };
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return angleOf(a) < angleOf(b); });
            const int top = int(net.pts.size());
            net.pts.push_back(c + rr * up);
            const int bottom = int(net.pts.size());
            net.pts.push_back(c - rr * up);
            // In each crotch, where the two pipes' sides meet: one point half way up when the ring has a point right at
            // its side (4, 8 points), else one level with the ring's last point above the side and one with its first
            // below (6 points), joined by an upright edge. From there a line of points up to the centre (down to the
            // centre underneath), as many edges as the ring has from its top to that point, so the fork is quads.
            const int a = N % 4 == 0 ? N / 4 : (N - 2) / 4;                   // ring edges from the top to the crotch side
            const double h = N % 4 == 0 ? 0.0 : rr * std::cos(2 * ON_PI * a / N);  // height of the last point above the side
            const size_t kb = order.size();
            std::vector<std::vector<int>> lineUp(kb), lineDown(kb);
            for (size_t m = 0; m < kb; ++m) {
                const ON_3dVector ta = br[order[m]].t, tb = br[order[(m + 1) % kb]].t;
                double gap = std::atan2(ON_CrossProduct(ta, tb) * up, ta * tb);
                if (gap <= 0) gap += 2 * ON_PI;
                ON_3dVector bis = ta;
                bis.Rotate(gap / 2, up);
                const double w = gap >= ON_PI ? rr : rr / std::max(std::sin(gap / 2), 1e-3);
                const ON_3dPoint x = c + w * unit(bis);
                const int xu = int(net.pts.size());
                net.pts.push_back(x + h * up);
                const int xd = h > 0 ? int(net.pts.size()) : xu;
                if (h > 0) net.pts.push_back(x - h * up);
                lineUp[m] = {xu};
                lineDown[m] = {xd};
                for (int i = 1; i < a; ++i) {
                    const double f = double(i) / a;
                    lineUp[m].push_back(int(net.pts.size()));
                    net.pts.push_back(x + h * up + f * ((c + rr * up) - (x + h * up)));
                    lineDown[m].push_back(int(net.pts.size()));
                    net.pts.push_back(x - h * up + f * ((c - rr * up) - (x - h * up)));
                }
                lineUp[m].push_back(top);
                lineDown[m].push_back(bottom);
            }
            fitted.resize(net.pts.size(), 0);  // joints stay control points (below)
            for (size_t m = 0; m < kb; ++m) {
                Fork f;
                f.upNext = lineUp[m];
                f.downNext = lineDown[m];
                f.upPrev = lineUp[(m + kb - 1) % kb];
                f.downPrev = lineDown[(m + kb - 1) % kb];
                f.up = up;
                forks[{br[order[m]].piece, br[order[m]].end}] = f;
            }
            continue;
        }
        // A joint in space, all quads (the user, 2026-12-07: the hull's triangles made our joints' structure lines unlike
        // other modelers', whose joints are all four-sided). Which pieces are neighbours comes from the convex hull of
        // their directions: each hull face is a pit between its pieces (one point, out along the face's normal, as the
        // fork's centres over and under a flat joint), each hull edge a crotch between two pieces (one point between
        // them). Round each piece, pits and crotches take turns in a loop; the piece's first ring is joined to that loop
        // by quads (one per ring side, and fans of quads taking up the loop's extra points). Every pit-crotch side is in
        // two loops, so the loops' bands meet edge to edge and cover the joint.
        if (N % 2 == 0 && br.size() >= 3) {
            const size_t d = br.size();
            std::vector<ON_3dPoint> dirs;
            for (const Branch& b : br) dirs.push_back(ON_3dPoint(b.t));
            std::vector<std::vector<int>> hf = convexHullFaces(dirs, 1e-9);
            if (hf.empty()) {
                // The directions' tips on one plane (not through the node: that is the flat fork): two faces, its sides.
                ON_3dVector n(0, 0, 0);
                for (size_t i = 0; i < d && n.Length() < 1e-9; ++i)
                    for (size_t j = i + 1; j < d && n.Length() < 1e-9; ++j) {
                        const ON_3dVector x = ON_CrossProduct(dirs[i] - dirs[0], dirs[j] - dirs[0]);
                        if (x.Length() > 1e-9) n = unit(x);
                    }
                ON_3dVector cen(0, 0, 0);
                for (const auto& q : dirs) cen += ON_3dVector(q);
                cen = cen / double(d);
                if (n.Length() > 0.5 && cen * n < 0) n = -n;
                const ON_3dVector e1 = across(n, ON_3dVector(dirs[0]) - cen), e2 = ON_CrossProduct(n, e1);
                std::vector<std::pair<double, int>> byAngle;
                for (size_t i = 0; i < d; ++i) {
                    const ON_3dVector v = ON_3dVector(dirs[i]) - cen;
                    byAngle.push_back({std::atan2(v * e2, v * e1), int(i)});
                }
                std::sort(byAngle.begin(), byAngle.end());
                std::vector<int> f;
                for (const auto& [a, i] : byAngle) f.push_back(i);
                if (n.Length() > 0.5) hf = {f, std::vector<int>(f.rbegin(), f.rend())};
            }
            // Each face's outward normal (Newell's, the loops turn anticlockwise seen from outside).
            std::vector<ON_3dVector> fn;
            for (const auto& f : hf) {
                ON_3dVector n(0, 0, 0);
                for (size_t k = 0; k < f.size(); ++k) {
                    const ON_3dPoint &a = dirs[size_t(f[k])], &b = dirs[size_t(f[(k + 1) % f.size()])];
                    n += ON_3dVector((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y));
                }
                fn.push_back(unit(n));
            }
            // Round each piece: its faces in turn (face f, then the face across the edge from the piece to f's next).
            std::vector<std::vector<int>> chain(d);  // faces round each piece
            std::vector<std::vector<int>> nextOf(d);  // the neighbour after the piece in each of those faces
            bool ok = !hf.empty();
            for (size_t i = 0; i < d && ok; ++i) {
                std::map<int, std::pair<int, int>> byPrev;  // prev neighbour -> (face, next neighbour)
                for (size_t f = 0; f < hf.size(); ++f)
                    for (size_t k = 0; k < hf[f].size(); ++k)
                        if (hf[f][k] == int(i)) {
                            const int prev = hf[f][(k + hf[f].size() - 1) % hf[f].size()], next = hf[f][(k + 1) % hf[f].size()];
                            byPrev[prev] = {int(f), next};
                        }
                if (byPrev.size() < 2) {
                    ok = false;
                    break;
                }
                int at = byPrev.begin()->first;
                for (size_t step = 0; step < byPrev.size(); ++step) {
                    const auto it = byPrev.find(at);
                    if (it == byPrev.end()) {
                        ok = false;
                        break;
                    }
                    chain[i].push_back(it->second.first);
                    nextOf[i].push_back(it->second.second);
                    at = it->second.second;  // the face across the edge (i, next) has next before i
                }
                ok = ok && at == byPrev.begin()->first;
            }
            if (ok) {
                const double D = std::min(want, room);
                // Pits: over each face, a radius out from the node.
                std::vector<int> pit;
                for (size_t f = 0; f < hf.size(); ++f) {
                    pit.push_back(int(net.pts.size()));
                    net.pts.push_back(c + rr * fn[f]);
                }
                // Crotches: between the two pieces of each hull edge.
                std::map<std::pair<int, int>, int> crotch;
                auto crotchOf = [&](int a, int b, int f1) {
                    const std::pair<int, int> key{std::min(a, b), std::max(a, b)};
                    if (auto it = crotch.find(key); it != crotch.end()) return it->second;
                    const ON_3dVector ta = br[size_t(a)].t, tb = br[size_t(b)].t;
                    const double gap = std::acos(std::clamp(ta * tb, -1.0, 1.0));
                    ON_3dVector bis = ta + tb;
                    if (bis.Length() < 1e-6) bis = fn[size_t(f1)];
                    const double w = gap >= ON_PI * 0.999 ? rr : rr / std::max(std::sin(gap / 2), 0.2);
                    const int id = int(net.pts.size());
                    net.pts.push_back(c + w * unit(bis));
                    crotch[key] = id;
                    return id;
                };
                // Best: every piece's loop exactly as many points as its ring, and the loop is the tube's first ring (no
                // faces of the joint's own: the tubes meet edge to edge round the node). A loop is the piece's pits and,
                // between two of them, a crotch only where the piece has too few pits: crotches kept where both pieces
                // of the edge want one.
                // The hull's edges, each with its two faces.
                std::map<std::pair<int, int>, std::vector<int>> edgeFaces;
                for (size_t a = 0; a < d; ++a)
                    for (size_t m = 0; m < chain[a].size(); ++m) {
                        const int b = nextOf[a][m];
                        auto& v = edgeFaces[{std::min(int(a), b), std::max(int(a), b)}];
                        if (std::find(v.begin(), v.end(), chain[a][m]) == v.end()) v.push_back(chain[a][m]);
                    }
                std::vector<std::pair<int, int>> edges;
                for (const auto& [e, fs] : edgeFaces) edges.push_back(e);
                // Each edge: -1 its two faces made one (one pit, the edge gone), 0 as it is, +1 a crotch on it. Wanted:
                // every piece's loop (its faces' pits, and the crotches round it) as many points as its ring.
                std::vector<int> op(edges.size(), 0), want4(d), left(d, 0);
                for (size_t a = 0; a < d; ++a) want4[a] = N - int(chain[a].size());
                for (const auto& [a, b] : edges) ++left[size_t(a)], ++left[size_t(b)];
                std::vector<int> faceOf(hf.size());
                auto root = [&](int f) {
                    while (faceOf[size_t(f)] != f) f = faceOf[size_t(f)];
                    return f;
                };
                long tries = 0;
                std::function<bool(size_t)> search = [&](size_t e) -> bool {
                    if (++tries > 200000) return false;
                    if (e == edges.size()) {
                        for (size_t a = 0; a < d; ++a)
                            if (want4[a] != 0) return false;
                        // Faces made one must stay a disc: no edge merging a face with itself.
                        for (size_t f = 0; f < hf.size(); ++f) faceOf[f] = int(f);
                        for (size_t k = 0; k < edges.size(); ++k) {
                            if (op[k] >= 0) continue;
                            const auto& fs = edgeFaces[edges[k]];
                            if (fs.size() != 2) return false;
                            const int r1 = root(fs[0]), r2 = root(fs[1]);
                            if (r1 == r2) return false;
                            faceOf[size_t(r1)] = r2;
                        }
                        return true;
                    }
                    const auto [a, b] = edges[e];
                    --left[size_t(a)], --left[size_t(b)];
                    // Faces nearly on one plane are merged first, else plain, else a crotch.
                    const auto& fs = edgeFaces[edges[e]];
                    const bool flatPair = fs.size() == 2 && fn[size_t(fs[0])] * fn[size_t(fs[1])] > 0.7;
                    const int order[3] = {flatPair ? -1 : 0, flatPair ? 0 : 1, flatPair ? 1 : -1};
                    for (int v : order) {
                        want4[size_t(a)] -= v, want4[size_t(b)] -= v;
                        op[e] = v;
                        if (std::abs(want4[size_t(a)]) <= left[size_t(a)] && std::abs(want4[size_t(b)]) <= left[size_t(b)] && search(e + 1)) return true;
                        want4[size_t(a)] += v, want4[size_t(b)] += v;
                    }
                    op[e] = 0;
                    ++left[size_t(a)], ++left[size_t(b)];
                    return false;
                };
                const bool direct = search(0);
                if (direct) {
                    std::map<std::pair<int, int>, int> opOf;
                    for (size_t k = 0; k < edges.size(); ++k) opOf[edges[k]] = op[k];
                    // One pit per merged face, along the average of its faces' normals, some radii out: the loops are the
                    // tubes' first rings, so the pits set how wide the web between the struts is (2.2 radii looks like a
                    // broad web tapering into each strut; less and the struts leave the node thin). Short struts (under
                    // about twenty radii) get less, or the web would swell the whole strut.
                    const double pitOut = std::min(2.2 * rr, std::max(rr, 0.25 * room));
                    std::map<int, ON_3dVector> sumN;
                    for (size_t f = 0; f < hf.size(); ++f) sumN[root(int(f))] += fn[f];
                    std::map<int, int> mergedPit;
                    for (const auto& [r, n] : sumN) {
                        mergedPit[r] = int(net.pts.size());
                        net.pts.push_back(c + pitOut * unit(n));
                    }
                    for (size_t i = 0; i < d; ++i) {
                        std::vector<int> L;
                        const size_t k = chain[i].size();
                        // Start just after a kept edge (or a crotch), so a merged face's run is not split at the start.
                        size_t start = 0;
                        for (size_t m = 0; m < k; ++m) {
                            const int j0 = nextOf[i][(m + k - 1) % k];
                            if (opOf[{std::min(int(i), j0), std::max(int(i), j0)}] >= 0) {
                                start = m;
                                break;
                            }
                        }
                        for (size_t step = 0; step < k; ++step) {
                            const size_t m = (start + step) % k;
                            const int p = mergedPit[root(chain[i][m])];
                            if (L.empty() || L.back() != p) L.push_back(p);
                            const int j = nextOf[i][m];
                            if (opOf[{std::min(int(i), j), std::max(int(i), j)}] > 0) L.push_back(crotchOf(int(i), j, chain[i][m]));
                        }
                        const ON_3dVector t = br[i].t;
                        double turn = 0;
                        ON_3dVector mid(0, 0, 0);
                        for (size_t m = 0; m < L.size(); ++m) {
                            turn += ON_CrossProduct(net.pts[size_t(L[m])] - c, net.pts[size_t(L[(m + 1) % L.size()])] - c) * t;
                            mid += ON_3dVector(net.pts[size_t(L[m])]);
                        }
                        if (turn < 0) std::reverse(L.begin(), L.end());
                        const ON_3dPoint centre = ON_3dPoint(mid / double(L.size()));
                        Ring ring;
                        ring.pts = L;
                        ring.along = std::max(meet * 2, (centre - c) * t);
                        ring.centre = c + ring.along * t;
                        ring.t = t;
                        ring.u = across(t, net.pts[size_t(L[0])] - ring.centre);
                        rings[{br[i].piece, br[i].end}] = ring;
                    }
                    fitted.resize(net.pts.size(), 0);  // a joint: control points, so it rounds smoothly
                    continue;
                }
                size_t kmin = d * 4;
                for (const auto& ch : chain) kmin = std::min(kmin, ch.size());
                const int sub = std::max(1, int(std::ceil(double(N) / double(2 * kmin))));
                // Points between a pit and a crotch (when the loops need more than the ring has), shared by both loops.
                std::map<std::pair<int, int>, std::vector<int>> between;
                auto side = [&](int p, int q) {  // inner points from p to q
                    const bool pFirst = p < q;
                    const std::pair<int, int> key{std::min(p, q), std::max(p, q)};
                    auto it = between.find(key);
                    if (it == between.end()) {
                        std::vector<int> v;
                        const ON_3dPoint a = net.pts[size_t(key.first)], b = net.pts[size_t(key.second)];
                        for (int m = 1; m < sub; ++m) {
                            v.push_back(int(net.pts.size()));
                            net.pts.push_back(a + (double(m) / sub) * (b - a));
                        }
                        it = between.emplace(key, v).first;
                    }
                    std::vector<int> v = it->second;
                    if (!pFirst) std::reverse(v.begin(), v.end());
                    return v;
                };
                std::vector<std::vector<int>> loops(d);
                for (size_t i = 0; i < d; ++i) {
                    std::vector<int>& L = loops[i];
                    for (size_t m = 0; m < chain[i].size(); ++m) {
                        const int f = chain[i][m];
                        const int p = pit[size_t(f)];
                        const int q = crotchOf(int(i), nextOf[i][m], f);
                        const int pn = pit[size_t(chain[i][(m + 1) % chain[i].size()])];
                        L.push_back(p);
                        for (int v : side(p, q)) L.push_back(v);
                        L.push_back(q);
                        for (int v : side(q, pn)) L.push_back(v);
                    }
                    // Anticlockwise about the way into the piece, as its ring.
                    double turn = 0;
                    for (size_t m = 0; m < L.size(); ++m)
                        turn += ON_CrossProduct(net.pts[size_t(L[m])] - c, net.pts[size_t(L[(m + 1) % L.size()])] - c) * br[i].t;
                    if (turn < 0) std::reverse(L.begin(), L.end());
                }
                // Each piece's ring, and its band of quads to its loop.
                for (size_t i = 0; i < d; ++i) {
                    const std::vector<int>& L = loops[i];
                    const int M = int(L.size());
                    const ON_3dVector t = br[i].t, u = across(t, up);
                    std::vector<int> R;
                    addPoints(net, ringPoints(c + D * t, t, u, rr, N), R);
                    const int extra = (M - N) / 2;  // fans of quads
                    std::vector<int> fans(size_t(N), extra / N);
                    for (int j = 0; j < extra % N; ++j) fans[size_t(j)] += 1;
                    // The turn of the loop against the ring that lines them up best.
                    double best = ON_DBL_MAX;
                    int bestOff = 0, bestRot = 0;
                    for (int rot = 0; rot < N; ++rot)
                        for (int off = 0; off < M; ++off) {
                            double cost = 0;
                            int at = off;
                            for (int j = 0; j < N; ++j) {
                                const ON_3dPoint& r = net.pts[size_t(R[size_t(j)])];
                                const int f = fans[size_t((j + rot) % N)];
                                cost += r.DistanceTo(net.pts[size_t(L[size_t(at % M)])]) + r.DistanceTo(net.pts[size_t(L[size_t((at + 2 * f) % M)])]);
                                at += 2 * f + 1;
                            }
                            if (cost < best) best = cost, bestOff = off, bestRot = rot;
                        }
                    int at = bestOff;
                    for (int j = 0; j < N; ++j) {
                        const int r = R[size_t(j)], rn = R[size_t((j + 1) % N)];
                        const int f = fans[size_t((j + bestRot) % N)];
                        for (int k = 0; k < f; ++k, at += 2)
                            net.faces.push_back({r, L[size_t((at + 2) % M)], L[size_t((at + 1) % M)], L[size_t(at % M)]});
                        net.faces.push_back({r, rn, L[size_t((at + 1) % M)], L[size_t(at % M)]});
                        at += 1;
                    }
                    Ring ring;
                    ring.pts = R;
                    ring.centre = c + D * t;
                    ring.t = t;
                    ring.u = u;
                    ring.along = D;
                    rings[{br[i].piece, br[i].end}] = ring;
                }
                fitted.resize(net.pts.size(), 0);  // a joint: control points, so it rounds smoothly
                continue;
            }
            // Pieces the hull does not go round (directions in one line, a piece inside the others' hull): the hull below.
        }
        // Where the pieces cannot hold rings that wide apart (short pieces at a small angle: the pipes would overlap), the
        // joint is made thinner, as little as it takes, rather than no pipe at all (修正 2026-11-24, the user: only
        // Radius 1 worked); the pieces taper to it and the answer says where.
        const double rrAsked = rr;
        for (int thinner = 0; thinner < 8 && !done; ++thinner) {
        if (thinner > 0) {
            rr *= 0.8;
            want = std::max(rr, rr * std::max(1.0, 1.25 / std::tan(std::max(smallest, 1e-3) / 2)));
            place();
        }
        for (int attempt = 0; attempt < 6 && !done; ++attempt) {
            std::vector<ON_3dPoint> pts;
            std::vector<std::vector<int>> local;
            for (size_t bi = 0; bi < br.size(); ++bi) {
                const Branch& b = br[bi];
                const ON_3dVector u = across(b.t, up);
                std::vector<int> idx;
                for (const ON_3dPoint& q : ringPoints(c + dOwn[bi] * b.t, b.t, u, rr, N)) {
                    idx.push_back(int(pts.size()));
                    pts.push_back(q);
                }
                local.push_back(idx);
            }
            const auto hull = convexHullFaces(pts, 1e-7 * (*std::max_element(dOwn.begin(), dOwn.end()) + rr));
            std::set<std::vector<int>> ringSets;
            for (auto idx : local) {
                std::sort(idx.begin(), idx.end());
                ringSets.insert(idx);
            }
            std::vector<std::vector<int>> joint;
            std::set<int> used;
            int ringFaces = 0;
            for (const auto& f : hull) {
                std::vector<int> s = f;
                std::sort(s.begin(), s.end());
                if (ringSets.count(s)) {
                    ++ringFaces;
                    continue;
                }
                joint.push_back(f);
                used.insert(f.begin(), f.end());
            }
            if (ringFaces == int(br.size()) && int(used.size()) == int(pts.size())) {
                const int offset = int(net.pts.size());
                net.pts.insert(net.pts.end(), pts.begin(), pts.end());
                // The joint's rings stay control points: fitted, the smooth surface is pulled through every point of the
                // hull and folds in the crotch where pieces meet at a small angle (the user, 2026-11-15).
                fitted.resize(net.pts.size(), 0);
                for (auto f : joint) {
                    for (int& v : f) v += offset;
                    net.faces.push_back(f);
                }
                for (size_t i = 0; i < br.size(); ++i) {
                    Ring r;
                    for (int v : local[i]) r.pts.push_back(v + offset);
                    r.centre = c + dOwn[i] * br[i].t;
                    r.t = br[i].t;
                    r.u = across(br[i].t, up);
                    r.along = dOwn[i];
                    rings[{br[i].piece, br[i].end}] = r;
                }
                done = true;
            } else if (*std::max_element(roomOwn.begin(), roomOwn.end()) > want) {
                want *= 1.3;
                place();
            } else {
                break;
            }
        }
        }
        if (done && rr < rrAsked * 0.999) {
            radius[k] = rr / jointWiden;  // the pieces' tubes taper to the joint
            made.thinned.push_back({c, radius[k]});
        }
        if (!done) {
            // Left unjoined: the pieces end there as free ends, and the rest is made (the user, 2026-12-07: one bad joint
            // and nothing at all was made). The answer says where.
            made.unjoined.push_back(c);
            continue;
        }
    }

    auto quads = [&](const std::vector<int>& r0, const std::vector<int>& r1, const ON_3dPoint& mid) {
        const size_t n = r0.size();
        for (size_t j = 0; j < n; ++j) {
            net.faces.push_back({r0[j], r0[(j + 1) % n], r1[(j + 1) % n], r1[j]});
            tubeFaces.push_back({int(net.faces.size() - 1), mid});
        }
    };
    // A free end: `ring` round the end, `out` the way away from the piece.
    auto capEnd = [&](const std::vector<int>& ring, const ON_3dPoint& c, const ON_3dVector& out, double rr) {
        if (o.cap == SubDEnd::Flat) {
            net.faces.push_back(ring);
            for (size_t j = 0; j < ring.size(); ++j) net.creases.insert(SubDNet::key(ring[j], ring[(j + 1) % ring.size()]));
        } else if (o.cap == SubDEnd::Round) {
            // One smooth face over the end ring: the end comes to a rounded tip (the user, 2026-11-15: as other
            // modelers make it).
            net.faces.push_back(ring);
            (void)c, (void)out, (void)rr;
        }
    };

    // 6. The tubes.
    for (size_t k = 0; k < pieces.size(); ++k) {
        const Piece& p = pieces[k];
        const ON_Curve& c = *p.c;
        const ON_Interval dom = c.Domain();
        if (p.loop) {
            const double rr = o.radius * widen;
            const int segs = std::clamp(o.strutSegments + 1, 3, 128);  // a ring needs at least three spans round
            std::vector<double> lengths;
            for (int i = 0; i <= segs; ++i) lengths.push_back(p.length * i / segs);
            const auto ts = parametersAtLengths(c, lengths);
            std::vector<ON_3dPoint> at;
            std::vector<ON_3dVector> tan, u;
            for (double t : ts) at.push_back(c.PointAt(t)), tan.push_back(tangentAt(c, t));
            u.push_back(across(tan[0], ON_3dVector::ZAxis));
            for (int i = 1; i <= segs; ++i) u.push_back(carry(at[size_t(i - 1)], tan[size_t(i - 1)], u.back(), at[size_t(i)], tan[size_t(i)]));
            const double delta = 2 * ON_PI / N;
            const double phi = signedAngle(u[size_t(segs)], u[0], tan[0]);
            const int shift = int(std::lround(phi / delta));
            const double rest = phi - shift * delta;
            std::vector<std::vector<int>> rs(static_cast<size_t>(segs));
            for (int i = 0; i < segs; ++i) {
                ON_3dVector ui = u[size_t(i)];
                ui.Rotate(rest * i / segs, tan[size_t(i)]);
                addPoints(net, ringPoints(at[size_t(i)], tan[size_t(i)], ui, rr, N), rs[size_t(i)]);
            }
            for (int i = 0; i + 1 < segs; ++i) quads(rs[size_t(i)], rs[size_t(i + 1)], 0.5 * (at[size_t(i)] + at[size_t(i + 1)]));
            std::vector<int> first(static_cast<size_t>(N));
            for (int j = 0; j < N; ++j) first[size_t(j)] = rs[0][size_t(((j - shift) % N + N) % N)];
            quads(rs[size_t(segs - 1)], first, 0.5 * (at[size_t(segs - 1)] + at[0]));
            continue;
        }
        const double ra = radius[size_t(p.a)] * widen, rb = radius[size_t(p.b)] * widen;
        const auto sIt = rings.find({int(k), 0}), eIt = rings.find({int(k), 1});
        const auto fA = forks.find({int(k), 0}), fB = forks.find({int(k), 1});
        const bool hubA = sIt != rings.end(), hubB = eIt != rings.end();
        const bool forkA = fA != forks.end(), forkB = fB != forks.end();
        const double l0 = hubA ? sIt->second.along : 0, l1 = p.length - (hubB ? eIt->second.along : 0);
        if (l1 - l0 <= meet) {
            // Too short for the joints at its ends: left out, the rest made (the user, 2026-12-07); its rings at the joints
            // are capped so the joints stay closed.
            made.skipped.push_back(c.PointAt(dom.Mid()));
            if (hubA) net.faces.push_back(sIt->second.pts);
            if (hubB) net.faces.push_back(eIt->second.pts);
            continue;
        }
        // Rings along the piece: one at each end that has its own (a hull joint's, or a free end's), and between them as
        // many as StrutSegments asks, evenly spaced; next to a fork one more (a fork has no ring of its own), so with 0 a
        // piece between two forks has one ring, in its middle (the user, 2026-11-15: as other modelers make it).
        const int between = std::clamp(o.strutSegments, 0, 64) + (forkA || forkB ? 1 : 0);
        std::vector<double> lengths;
        const bool ownA = !forkA, ownB = !forkB;  // ends with a ring of their own
        if (ownA && !hubA) lengths.push_back(0);
        for (int i = 0; i < between; ++i) lengths.push_back(l0 + (l1 - l0) * (i + 1) / (between + 1));
        if (ownB && !hubB) lengths.push_back(p.length);
        const auto ts = parametersAtLengths(c, lengths);
        std::vector<ON_3dPoint> at;
        std::vector<ON_3dVector> tan;
        std::vector<double> along;
        if (hubA) at.push_back(sIt->second.centre), tan.push_back(sIt->second.t), along.push_back(l0);
        for (size_t i = 0; i < ts.size(); ++i) at.push_back(c.PointAt(ts[i])), tan.push_back(tangentAt(c, ts[i])), along.push_back(lengths[i]);
        if (hubB) at.push_back(eIt->second.centre), tan.push_back(-eIt->second.t), along.push_back(l1);
        if (at.empty()) {
            made.skipped.push_back(c.PointAt(dom.Mid()));
            continue;
        }
        // Card 39Z: a rounded free end's ring set out past the curve's end, so the smooth tip is on the end (it was about
        // a radius short: the chair's feet stood above the floor).
        if (o.cap == SubDEnd::Round && at.size() >= 2) {
            // The next ring's radius (as the rings below taper from ra to rb; a joint's ring is the joint's).
            auto radiusAt = [&](size_t i) {
                if (i == 0 && hubA) return sIt->second.pts.empty() ? ra : net.pts[size_t(sIt->second.pts[0])].DistanceTo(sIt->second.centre);
                if (i == at.size() - 1 && hubB) return eIt->second.pts.empty() ? rb : net.pts[size_t(eIt->second.pts[0])].DistanceTo(eIt->second.centre);
                return ra + (rb - ra) * std::clamp(along[i] / p.length, 0.0, 1.0);
            };
            if (!hubA && !forkA && ra > 0)
                at.front() = at.front() - ra * roundCapShift(N, o.fit, at.front().DistanceTo(at[1]) / ra, radiusAt(1) / ra) * tan.front();
            if (!hubB && !forkB && rb > 0) {
                const size_t e = at.size() - 1;
                at[e] = at[e] + rb * roundCapShift(N, o.fit, at[e].DistanceTo(at[e - 1]) / rb, radiusAt(e - 1) / rb) * tan[e];
            }
        }
        // Each ring's direction across: carried along without needless twist, starting from the joint's (or the node's
        // up); the twist left at the far end (to meet a joint's ring, or a fork's up) spread evenly.
        std::vector<ON_3dVector> u;
        u.push_back(hubA ? sIt->second.u : across(tan[0], forkA ? fA->second.up : ON_3dVector::ZAxis));
        for (size_t i = 1; i < at.size(); ++i) u.push_back(carry(at[i - 1], tan[i - 1], u[i - 1], at[i], tan[i]));
        const double delta = 2 * ON_PI / N;
        double rest = 0;
        int shift = 0;
        if (hubB || forkB) {
            const ON_3dVector want = hubB ? eIt->second.u : across(tan.back(), fB->second.up);
            const double phi = signedAngle(u.back(), want, tan.back());
            // A fork finds the ring's points by where they lie, so any quarter turn will do there too.
            shift = int(std::lround(phi / delta));
            rest = phi - shift * delta;
            if (!hubB) shift = 0;
        }
        std::vector<std::vector<int>> rs;
        const size_t last = at.size() - 1;
        for (size_t i = 0; i < at.size(); ++i) {
            if (i == 0 && hubA) {
                rs.push_back(sIt->second.pts);
                continue;
            }
            if (i == last && hubB) {
                const Ring& e = eIt->second;
                std::vector<int> endRing;
                for (int j = 0; j < N; ++j) {
                    const int back = ((j - shift) % N + N) % N;  // in the ring turned the other way round
                    endRing.push_back(e.pts[size_t((N - back) % N)]);
                }
                rs.push_back(endRing);
                continue;
            }
            const double f = last > 0 ? double(i) / double(last) : 0.0;
            ON_3dVector ui = u[i];
            ui.Rotate(rest * f, tan[i]);
            const double r = ra + (rb - ra) * std::clamp(along[i] / p.length, 0.0, 1.0);
            std::vector<int> idx;
            addPoints(net, ringPoints(at[i], tan[i], ui, r, N), idx);
            rs.push_back(idx);
        }
        for (size_t i = 0; i + 1 < rs.size(); ++i) quads(rs[i], rs[i + 1], 0.5 * (at[i] + at[i + 1]));
        // A fork joined to the ring next to it: the ring's top, bottom and sides found by where they lie.
        auto joinFork = [&](const Fork& f, const std::vector<int>& R, const ON_3dPoint& centre, const ON_3dVector& into) {
            const int n = int(R.size());
            int top = 0;
            for (int j = 1; j < n; ++j)
                if ((net.pts[size_t(R[size_t(j)])] - centre) * f.up > (net.pts[size_t(R[size_t(top)])] - centre) * f.up) top = j;
            const ON_3dVector towardsNext = ON_CrossProduct(f.up, into);
            const int a1 = (top + 1) % n, a3 = (top + n - 1) % n;
            const int dirNext = (net.pts[size_t(R[size_t(a1)])] - centre) * towardsNext >
                                        (net.pts[size_t(R[size_t(a3)])] - centre) * towardsNext
                                    ? 1
                                    : -1;
            const int half = n / 2;
            // One side of the ring: its points from the top round to the bottom, the fork's lines on that side.
            auto side = [&](int dir, const std::vector<int>& lu, const std::vector<int>& ld) {
                std::vector<int> arc;
                for (int i = 0; i <= half; ++i) arc.push_back(R[size_t(((top + dir * i) % n + n) % n)]);
                const int a = int(lu.size()) - 1;
                for (int i = 0; i < a; ++i) net.faces.push_back({lu[size_t(i)], lu[size_t(i + 1)], arc[size_t(a - i - 1)], arc[size_t(a - i)]});
                for (int i = 0; i < a; ++i)
                    net.faces.push_back({ld[size_t(i)], ld[size_t(i + 1)], arc[size_t(half - a + i + 1)], arc[size_t(half - a + i)]});
                if (lu[0] != ld[0]) net.faces.push_back({arc[size_t(a)], lu[0], ld[0], arc[size_t(a + 1)]});
            };
            side(dirNext, f.upNext, f.downNext);
            side(-dirNext, f.upPrev, f.downPrev);
        };
        if (forkA) joinFork(fA->second, rs.front(), at.front(), tan.front());
        if (forkB) joinFork(fB->second, rs.back(), at.back(), -tan.back());
        if (!hubA && !forkA) capEnd(rs.front(), at.front(), -tan.front(), ra);
        if (!hubB && !forkB) capEnd(rs.back(), at.back(), tan.back(), rb);
    }

    // 7. All faces turned one way, outward.
    orientFaces(net);
    double out = 0;
    for (const auto& [f, mid] : tubeFaces) out += net.normal(f) * (net.center(f) - mid);
    if (out < 0)
        for (auto& f : net.faces) std::reverse(f.begin(), f.end());
    // Nothing but joints (every piece left out): not a pipe, so said, as when nothing is made at all.
    if (net.faces.empty() || (!pieces.empty() && made.skipped.size() >= pieces.size())) {
        made.error = "The pipe could not be made: every piece is too short, or meets the others at too small an angle, for the radius.";
        return made;
    }
    fitted.resize(net.pts.size(), 1);  // everything after the joints: tube rings and caps
    made.subd = subdOfNetFitted(net, o.fit, &made.error, &fitted);
    if (!made.subd && made.error.empty()) made.error = "The pipe could not be made.";
    return made;
}

}  // namespace dn
