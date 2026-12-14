// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SplitBrep.h"
#include "core/Interrupt.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

using CurvePtr = std::unique_ptr<ON_Curve>;

ON_3dPoint flat(const ON_2dPoint& p) { return ON_3dPoint(p.x, p.y, 0); }
ON_2dPoint uvOf(const ON_3dPoint& p) { return ON_2dPoint(p.x, p.y); }

// A piece of a face's boundary, or of a curve across the face, in (u, v) and in space.
struct Piece {
    CurvePtr uv, xyz;  // xyz is null for a singular trim (a pole)
    bool cut = false;  // across the face (walked both ways) rather than boundary (walked one way)
    ON_Surface::ISO iso = ON_Surface::not_iso;
    int edge = -1;     // the input's edge a boundary piece runs along
};

struct Node {
    ON_2dPoint uv;
    ON_3dPoint p;
};

// One way along a piece, from node to node.
struct Half {
    int piece = -1;
    bool reversed = false;
    int from = -1, to = -1;
    double leave = 0, arrive = 0;  // angles in (u, v): leaving `from`, and looking back from `to`
    bool used = false;
};

double angleTowards(const ON_2dPoint& a, const ON_2dPoint& b) { return std::atan2(b.y - a.y, b.x - a.x); }

// Points along a piece the way a half walks it (without its last point), for areas and inside tests.
void sampleHalf(const Piece& pc, bool reversed, std::vector<ON_2dPoint>& out)
{
    const ON_Interval d = pc.uv->Domain();
    const int n = 24;
    for (int i = 0; i < n; ++i) {
        const double f = double(i) / n;
        out.push_back(uvOf(pc.uv->PointAt(d.ParameterAt(reversed ? 1 - f : f))));
    }
}

double signedArea(const std::vector<ON_2dPoint>& poly)
{
    double a = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const ON_2dPoint& p = poly[i];
        const ON_2dPoint& q = poly[(i + 1) % poly.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

bool insidePoly(const ON_2dPoint& q, const std::vector<ON_2dPoint>& poly)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > q.y) != (poly[j].y > q.y) &&
            q.x < (poly[j].x - poly[i].x) * (q.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
            in = !in;
    return in;
}

// Whether a curve on the face only runs along the face's boundary (it divides nothing).
bool alongBoundary(const ON_Curve& c, const std::vector<Piece>& boundary, double tol)
{
    for (int i = 1; i <= 7; ++i) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 8.0));
        bool near = false;
        for (const Piece& b : boundary)
            if (b.xyz && p.DistanceTo(b.xyz->PointAt(closestParameter(*b.xyz, p))) <= 2 * tol) {
                near = true;
                break;
            }
        if (!near) return false;
    }
    return true;
}

// Splits a piece at the given (u, v) parameters of its trim, keeping (u, v) and space in step.
std::vector<Piece> splitPiece(Piece pc, std::vector<double> ts, const ON_Surface& s)
{
    std::vector<Piece> out;
    std::sort(ts.begin(), ts.end());
    for (double t : ts) {
        const ON_Interval d = pc.uv->Domain();
        if (t <= d.Min() + 1e-9 * d.Length() || t >= d.Max() - 1e-9 * d.Length()) continue;
        ON_Curve *l = nullptr, *r = nullptr;
        if (!pc.uv->Split(t, l, r)) {
            delete l;
            delete r;
            continue;
        }
        Piece a, b;
        a.uv.reset(l);
        b.uv.reset(r);
        a.iso = b.iso = pc.iso;
        a.edge = b.edge = pc.edge;
        if (pc.xyz) {
            const ON_2dPoint q = uvOf(a.uv->PointAtEnd());
            const ON_3dPoint p = s.PointAt(q.x, q.y);
            const double t3 = closestParameter(*pc.xyz, p);
            ON_Curve *l3 = nullptr, *r3 = nullptr;
            const ON_Interval d3 = pc.xyz->Domain();
            if (t3 <= d3.Min() || t3 >= d3.Max() || !pc.xyz->Split(t3, l3, r3)) {
                delete l3;
                delete r3;
                // Cannot split the edge here: keep the piece whole.
                continue;
            }
            a.xyz.reset(l3);
            b.xyz.reset(r3);
        }
        out.push_back(std::move(a));
        pc = std::move(b);
    }
    out.push_back(std::move(pc));
    return out;
}

// The parameter of a boundary piece's trim whose point on the surface is nearest p (or NaN if none is
// within dist).
double trimParameterNear(const Piece& pc, const ON_Surface& s, const ON_3dPoint& p, double dist)
{
    const ON_Interval d = pc.uv->Domain();
    auto at = [&](double t) {
        const ON_3dPoint q = pc.uv->PointAt(t);
        return s.PointAt(q.x, q.y).DistanceTo(p);
    };
    const int n = 64;
    int best = 0;
    double bestD = 1e300;
    for (int i = 0; i <= n; ++i)
        if (const double e = at(d.ParameterAt(double(i) / n)); e < bestD) bestD = e, best = i;
    double lo = d.ParameterAt(double(std::max(0, best - 1)) / n), hi = d.ParameterAt(double(std::min(n, best + 1)) / n);
    for (int k = 0; k < 60; ++k) {
        const double m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3;
        if (at(m1) < at(m2)) hi = m2;
        else lo = m1;
    }
    const double t = 0.5 * (lo + hi);
    return at(t) <= dist ? t : std::nan("");
}

// The pieces of one face, cut along the curves on it, as loops of halves; then built as faces.
struct FaceSplit {
    std::vector<Piece> pieces;
    std::vector<Node> nodes;
    std::vector<Half> halves;
};

// Card 59E-1 (a sphere cut by a plane failed, at radius 1000 and up): near in (u, v) is measured in each direction
// against that direction's own length. Against their sum, a sphere's v (its arc length, 31416 at radius 10000) made the
// whole of its u (the angle, 6.28) "near": the cut's two ends on the seam, at u 0 and 2 pi (one point in space), became
// one node and the face could not be walked round.
int nodeFor(std::vector<Node>& nodes, const ON_2dPoint& uv, const ON_3dPoint& p, double tol, double lenU, double lenV)
{
    for (size_t i = 0; i < nodes.size(); ++i) {
        const double du = std::abs(nodes[i].uv.x - uv.x), dv = std::abs(nodes[i].uv.y - uv.y);
        if ((du <= 1e-9 * lenU && dv <= 1e-9 * lenV) || (du <= 0.01 * lenU && dv <= 0.01 * lenV && nodes[i].p.DistanceTo(p) <= 10 * tol))
            return int(i);
    }
    nodes.push_back({uv, p});
    return int(nodes.size()) - 1;
}

}  // namespace

SplitResult splitFaces(const ON_Brep& in, const std::vector<FaceCurve>& curves, double tol,
                       const std::vector<std::pair<int, ON_3dPoint>>& extraEdgePoints)
{
    SplitResult result;
    auto out = std::make_unique<ON_Brep>();
    std::vector<int> surfaceOf(size_t(in.m_F.Count()), -1);
    // First every face's boundary and cuts, and where cuts end on edges: an edge cut on one face is
    // split at the same point on the face across it too (else the pieces' edges would not match up,
    // e.g. where a cut runs along one face's boundary and so divides only the other).
    struct Work {
        std::vector<Piece> boundary, cuts;
        std::vector<std::vector<double>> splitAt;  // per boundary piece: trim parameters
    };
    std::vector<Work> work(size_t(in.m_F.Count()));
    std::vector<std::vector<ON_3dPoint>> edgePoints(size_t(in.m_E.Count()));
    for (int fi = 0; fi < in.m_F.Count(); ++fi) {
        const ON_BrepFace& face = in.m_F[fi];
        const ON_Surface* s = face.SurfaceOf();
        if (!s) continue;
        Work& w = work[size_t(fi)];
        // The boundary, trim by trim, each with its edge running the same way.
        std::vector<Piece>& boundary = w.boundary;
        for (int li = 0; li < face.LoopCount(); ++li) {
            const ON_BrepLoop* loop = face.Loop(li);
            for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
                const ON_BrepTrim* t = loop->Trim(ti);
                if (!t) continue;
                Piece pc;
                pc.uv.reset(t->DuplicateCurve());
                pc.iso = t->m_iso;
                if (const ON_BrepEdge* e = t->Edge()) {
                    pc.xyz.reset(e->DuplicateCurve());
                    if (t->m_bRev3d) pc.xyz->Reverse();
                    pc.edge = e->m_edge_index;
                }
                if (pc.uv) boundary.push_back(std::move(pc));
            }
        }
        // The curves across this face (and those along its boundary, which only mark points on it).
        std::vector<Piece> along;
        for (const FaceCurve& fc : curves) {
            if (fc.face != fi || !fc.uv || !fc.curve) continue;
            Piece pc;
            pc.uv.reset(fc.uv->DuplicateCurve());
            pc.xyz.reset(fc.curve->DuplicateCurve());
            pc.cut = true;
            (alongBoundary(*fc.curve, boundary, tol) ? along : w.cuts).push_back(std::move(pc));
        }
        // Where cuts end on the boundary: split the boundary there and move the cut's ends onto it.
        w.splitAt.assign(boundary.size(), {});
        auto endsOnBoundary = [&](Piece& c, bool move) {
            if (c.uv->IsClosed()) return;
            for (int end = 0; end < 2; ++end) {
                const ON_2dPoint q = uvOf(end ? c.uv->PointAtEnd() : c.uv->PointAtStart());
                const ON_3dPoint p = end ? c.xyz->PointAtEnd() : c.xyz->PointAtStart();
                int best = -1;
                double bestD = 1e300, bestT = 0;
                for (size_t bi = 0; bi < boundary.size(); ++bi) {
                    const Piece& b = boundary[bi];
                    if (!b.xyz) continue;
                    const double t = closestParameter(*b.uv, flat(q));
                    const ON_2dPoint bq = uvOf(b.uv->PointAt(t));
                    if (s->PointAt(bq.x, bq.y).DistanceTo(p) > 10 * tol) continue;
                    const double d = bq.DistanceTo(q);
                    if (d < bestD) bestD = d, best = int(bi), bestT = t;
                }
                if (best < 0) continue;  // ends inside the face (meets another cut there)
                const Piece& b = boundary[size_t(best)];
                const ON_2dPoint bq = uvOf(b.uv->PointAt(bestT));
                ON_3dPoint bp = s->PointAt(bq.x, bq.y);
                if (b.xyz) bp = b.xyz->PointAt(closestParameter(*b.xyz, bp));
                w.splitAt[size_t(best)].push_back(bestT);
                if (b.edge >= 0) edgePoints[size_t(b.edge)].push_back(bp);
                if (!move) continue;
                if (end) {
                    c.uv->SetEndPoint(flat(bq));
                    c.xyz->SetEndPoint(bp);
                } else {
                    c.uv->SetStartPoint(flat(bq));
                    c.xyz->SetStartPoint(bp);
                }
            }
        };
        for (Piece& c : w.cuts) endsOnBoundary(c, true);
        for (Piece& c : along) endsOnBoundary(c, false);
    }
    for (const auto& [ei, p] : extraEdgePoints)
        if (ei >= 0 && ei < in.m_E.Count()) edgePoints[size_t(ei)].push_back(p);
    // Points marked on an edge from either side split it on both.
    for (int fi = 0; fi < in.m_F.Count(); ++fi) {
        const ON_Surface* s = in.m_F[fi].SurfaceOf();
        if (!s) continue;
        Work& w = work[size_t(fi)];
        for (size_t bi = 0; bi < w.boundary.size(); ++bi) {
            const Piece& b = w.boundary[bi];
            // Points within tolerance of each other, or of the piece's own ends, are one point (the
            // first, from a cut across the face, wins): else a sliver of the edge between them would be
            // left over (its ends then merge, and the loops round the face cannot be walked).
            const ON_3dPoint q0 = b.uv->PointAtStart(), q1 = b.uv->PointAtEnd();
            const ON_3dPoint e0 = s->PointAt(q0.x, q0.y), e1 = s->PointAt(q1.x, q1.y);
            std::vector<double> kept;
            for (double t : w.splitAt[bi]) {
                const ON_3dPoint q = b.uv->PointAt(t);
                const ON_3dPoint p = s->PointAt(q.x, q.y);
                bool near = p.DistanceTo(e0) <= 10 * tol || p.DistanceTo(e1) <= 10 * tol;
                for (double k : kept) {
                    const ON_3dPoint r = b.uv->PointAt(k);
                    near = near || s->PointAt(r.x, r.y).DistanceTo(p) <= 10 * tol;
                }
                if (!near) kept.push_back(t);
            }
            w.splitAt[bi] = std::move(kept);
            if (b.edge < 0) continue;
            for (const ON_3dPoint& p : edgePoints[size_t(b.edge)]) {
                const double t = trimParameterNear(b, *s, p, 10 * tol);
                if (std::isnan(t)) continue;
                bool known = p.DistanceTo(e0) <= 10 * tol || p.DistanceTo(e1) <= 10 * tol;
                for (double k : w.splitAt[bi]) {
                    const ON_3dPoint q = b.uv->PointAt(k);
                    known = known || s->PointAt(q.x, q.y).DistanceTo(p) <= 10 * tol;
                }
                if (!known) w.splitAt[bi].push_back(t);
            }
        }
    }
    for (int fi = 0; fi < in.m_F.Count(); ++fi) {
        if (interrupted()) return result;  // card N-G1 (docs/commands/node_editor_gh.md): a node's limits hold in here too
        const ON_BrepFace& face = in.m_F[fi];
        const ON_Surface* s = face.SurfaceOf();
        if (!s) continue;
        const double span = s->Domain(0).Length() + s->Domain(1).Length();
        std::vector<Piece>& boundary = work[size_t(fi)].boundary;
        std::vector<Piece>& cuts = work[size_t(fi)].cuts;
        std::vector<std::vector<double>>& splitAt = work[size_t(fi)].splitAt;
        FaceSplit fs;
        for (size_t bi = 0; bi < boundary.size(); ++bi)
            for (Piece& p : splitPiece(std::move(boundary[bi]), splitAt[bi], *s)) fs.pieces.push_back(std::move(p));
        // Boundary pieces' ends become nodes first, so cut ends snap onto them.
        auto ends = [&](Piece& pc, int& a, int& b) {
            const ON_2dPoint q0 = uvOf(pc.uv->PointAtStart()), q1 = uvOf(pc.uv->PointAtEnd());
            const ON_3dPoint p0 = pc.xyz ? pc.xyz->PointAtStart() : s->PointAt(q0.x, q0.y);
            const ON_3dPoint p1 = pc.xyz ? pc.xyz->PointAtEnd() : s->PointAt(q1.x, q1.y);
            a = nodeFor(fs.nodes, q0, p0, tol, s->Domain(0).Length(), s->Domain(1).Length());
            b = nodeFor(fs.nodes, q1, p1, tol, s->Domain(0).Length(), s->Domain(1).Length());
        };
        std::vector<std::pair<int, int>> pieceNodes;
        for (Piece& pc : fs.pieces) {
            int a, b;
            ends(pc, a, b);
            pieceNodes.push_back({a, b});
        }
        for (Piece& c : cuts) {
            int a, b;
            ends(c, a, b);
            // Card 77S: a cut no longer than the nodes' reach, both its ends one node (the first 0.005 of a ring traced
            // twice, beside a seam between two patches), divides nothing: its crumb and the hole round it were joined to
            // the wrong edges later, and the whole Boolean failed on it.
            if (a == b && c.xyz->BoundingBox().Diagonal().Length() <= 10 * tol) continue;
            // Ends exactly on their nodes (where several cuts meet inside the face, or on the boundary).
            if (!c.uv->IsClosed()) {
                c.uv->SetStartPoint(flat(fs.nodes[size_t(a)].uv));
                c.uv->SetEndPoint(flat(fs.nodes[size_t(b)].uv));
                c.xyz->SetStartPoint(fs.nodes[size_t(a)].p);
                c.xyz->SetEndPoint(fs.nodes[size_t(b)].p);
            }
            pieceNodes.push_back({a, b});
            fs.pieces.push_back(std::move(c));
        }
        // Halves, with the directions they leave and arrive in.
        for (size_t pi = 0; pi < fs.pieces.size(); ++pi) {
            const Piece& pc = fs.pieces[pi];
            const ON_Interval d = pc.uv->Domain();
            const ON_2dPoint q0 = uvOf(pc.uv->PointAtStart()), q1 = uvOf(pc.uv->PointAtEnd());
            const ON_2dPoint n0 = uvOf(pc.uv->PointAt(d.ParameterAt(0.002)));
            const ON_2dPoint n1 = uvOf(pc.uv->PointAt(d.ParameterAt(0.998)));
            Half h;
            h.piece = int(pi);
            h.from = pieceNodes[pi].first;
            h.to = pieceNodes[pi].second;
            h.leave = angleTowards(q0, n0);
            h.arrive = angleTowards(q1, n1);
            fs.halves.push_back(h);
            if (pc.cut) {
                Half r = h;
                r.reversed = true;
                std::swap(r.from, r.to);
                std::swap(r.leave, r.arrive);
                fs.halves.push_back(r);
            }
        }
        // Walk loops: at each node take the sharpest left turn (the first way out clockwise from the way
        // back), which keeps the face piece on the left.
        struct Cycle {
            std::vector<int> halves;
            std::vector<ON_2dPoint> poly;
            double area = 0;
        };
        std::vector<Cycle> cycles;
        for (size_t h0 = 0; h0 < fs.halves.size(); ++h0) {
            if (fs.halves[h0].used) continue;
            Cycle cy;
            int h = int(h0);
            bool ok = false;
            for (size_t guard = 0; guard <= fs.halves.size(); ++guard) {
                fs.halves[size_t(h)].used = true;
                cy.halves.push_back(h);
                const Half& cur = fs.halves[size_t(h)];
                int next = -1;
                double bestTurn = 1e300;
                for (size_t k = 0; k < fs.halves.size(); ++k) {
                    const Half& o = fs.halves[k];
                    if (o.from != cur.to) continue;
                    if (o.piece == cur.piece && o.reversed != cur.reversed) continue;  // straight back
                    double turn = cur.arrive - o.leave;
                    while (turn <= 1e-12) turn += 2 * ON_PI;
                    while (turn > 2 * ON_PI + 1e-12) turn -= 2 * ON_PI;
                    if (turn < bestTurn) bestTurn = turn, next = int(k);
                }
                if (next < 0) break;
                if (next == int(h0)) {
                    ok = true;
                    break;
                }
                if (fs.halves[size_t(next)].used) break;
                h = next;
            }
            if (!ok) {
                ++result.openWalks;
                continue;
            }
            for (int hh : cy.halves) sampleHalf(fs.pieces[size_t(fs.halves[size_t(hh)].piece)], fs.halves[size_t(hh)].reversed, cy.poly);
            cy.area = signedArea(cy.poly);
            cycles.push_back(std::move(cy));
        }
        // Counterclockwise loops bound pieces; clockwise ones are holes of the smallest piece around them.
        std::vector<size_t> outers;
        for (size_t i = 0; i < cycles.size(); ++i)
            if (cycles[i].area > 0) outers.push_back(i);
        std::vector<std::vector<size_t>> holesOf(cycles.size());
        for (size_t i = 0; i < cycles.size(); ++i) {
            if (cycles[i].area >= 0) continue;
            // A point just outside the hole: off one of its points (which lie on the true curves), to the
            // left of the way it runs (the side of the piece it belongs to).
            const auto& poly = cycles[i].poly;
            const size_t k = poly.size() / 2;
            ON_2dVector d = poly[(k + 1) % poly.size()] - poly[(k + poly.size() - 1) % poly.size()];
            d.Unitize();
            const ON_2dPoint q = poly[k] + 1e-7 * span * ON_2dVector(-d.y, d.x);
            size_t best = cycles.size();
            for (size_t o : outers)
                if (insidePoly(q, cycles[o].poly) && (best == cycles.size() || cycles[o].area < cycles[best].area)) best = o;
            if (best < cycles.size()) holesOf[best].push_back(i);
        }
        if (outers.empty()) continue;
        if (surfaceOf[size_t(fi)] < 0) surfaceOf[size_t(fi)] = out->AddSurface(s->DuplicateSurface());
        for (size_t o : outers) {
            ON_BrepFace& nf = out->NewFace(surfaceOf[size_t(fi)]);
            nf.m_bRev = face.m_bRev;
            const int nfi = nf.m_face_index;
            std::vector<size_t> loops{o};
            loops.insert(loops.end(), holesOf[o].begin(), holesOf[o].end());
            for (size_t li = 0; li < loops.size(); ++li) {
                ON_BrepLoop& loop = out->NewLoop(li == 0 ? ON_BrepLoop::outer : ON_BrepLoop::inner, out->m_F[nfi]);
                const int loopIndex = loop.m_loop_index;
                const Cycle& cy = cycles[loops[li]];
                std::vector<int> vtx;
                for (int hh : cy.halves) vtx.push_back(out->NewVertex(fs.nodes[size_t(fs.halves[size_t(hh)].from)].p, tol).m_vertex_index);
                for (size_t k = 0; k < cy.halves.size(); ++k) {
                    const Half& h = fs.halves[size_t(cy.halves[k])];
                    const Piece& pc = fs.pieces[size_t(h.piece)];
                    ON_Curve* c2 = pc.uv->DuplicateCurve();
                    if (h.reversed) c2->Reverse();
                    const int c2i = out->AddTrimCurve(c2);
                    if (!pc.xyz) {
                        out->NewSingularTrim(out->m_V[vtx[k]], out->m_L[loopIndex], pc.iso, c2i);
                        continue;
                    }
                    ON_Curve* c3 = pc.xyz->DuplicateCurve();
                    if (h.reversed) c3->Reverse();
                    const int c3i = out->AddEdgeCurve(c3);
                    ON_BrepEdge& e = out->NewEdge(out->m_V[vtx[k]], out->m_V[vtx[(k + 1) % vtx.size()]], c3i, nullptr, tol);
                    ON_BrepTrim& t = out->NewTrim(e, false, out->m_L[loopIndex], c2i);
                    t.m_tolerance[0] = t.m_tolerance[1] = 0.0;
                }
            }
            result.fromFace.push_back(fi);
        }
    }
    weld(*out, tol);
    out->SetTrimIsoFlags();
    out->SetTrimTypeFlags();
    for (int i = 0; i < out->m_E.Count(); ++i) out->m_E[i].m_tolerance = tol;
    for (int i = 0; i < out->m_V.Count(); ++i) out->m_V[i].m_tolerance = tol;
    result.brep = std::move(out);
    return result;
}

}  // namespace dn
