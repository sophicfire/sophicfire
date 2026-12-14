// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Surface utility nodes (docs/commands/surface_intersect_nodes.md; batch 24 card J): joining polysurfaces, capping
// holes, picking edges (by direction, faces, length, straightness, points, convexity, closedness), copying and
// re-making trims, isotrims, offsets (exact and loose), reversing, transposing and flipping surfaces, frames on a
// grid, untrimming, merging flat faces and rounding edges. The geometry is the core's (SurfaceTools.h, OffsetSrf.h,
// MergeFaces.h, SolidKernel.h ...).
#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/MergeFaces.h"
#include "core/OffsetSrf.h"
#include "core/SolidKernel.h"
#include "core/SolidOrientation.h"  // card HSNODE: Offset Surface's Solid
#include "core/SurfaceTools.h"
#include "core/Tr.h"
#include "core/nodes/KindsSrfShared.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib::srfx {

namespace {

const char* const kPolysurface = QT_TRANSLATE_NOOP("DNURBS", "Polysurface takes a surface or polysurface.");

// The edges picked by `keep`, as curves and their indices.
template <typename Keep>
bool pickEdges(RunArgs& a, std::string& error, Keep keep)
{
    std::shared_ptr<const ON_Brep> hold;
    const ON_Brep* b = brepIn(a.in[0], hold, error, tr(kPolysurface));
    if (!b) return false;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        if (!keep(*b, i)) continue;
        if (ON_Curve* c = b->m_E[i].DuplicateCurve()) a.out[0].push_back(geometry(c));
        a.out[1].push_back(Value::integer(i));
    }
    return true;
}

NodeKind edgeKind(const char* key, const char* name)
{
    NodeKind k = kind(key, name, "Surface");
    k.outputs = {out("Edges", Type::Geometry), out("Indices", Type::Integer)};
    return k;
}

// How the faces meet along an edge, seen from outside: 1 convex (a ridge), -1 concave (a valley), 0 flat, 2 mixed;
// 3 for an edge without two faces.
int edgeBend(const ON_Brep& b, int ei)
{
    const ON_BrepEdge& e = b.m_E[ei];
    if (e.m_ti.Count() != 2) return 3;
    const ON_BrepTrim& t0 = b.m_T[e.m_ti[0]];
    const ON_BrepTrim& t1 = b.m_T[e.m_ti[1]];
    const ON_BrepFace* f0 = t0.Face();
    const ON_BrepFace* f1 = t1.Face();
    if (!f0 || !f1) return 3;
    int convex = 0, concave = 0;
    for (double s : {0.2, 0.5, 0.8}) {
        // Into face 0 from the edge: the face lies left of its trim, so step left of the trim in (u, v).
        const double tt = t0.Domain().ParameterAt(s);
        ON_3dPoint uv;
        ON_3dVector d;
        if (!t0.EvTangent(tt, uv, d)) continue;
        const ON_3dVector left(-d.y, d.x, 0);
        const double step = 1e-4 * std::max(f0->Domain(0).Length(), f0->Domain(1).Length());
        const ON_3dPoint on = f0->PointAt(uv.x, uv.y);
        const ON_3dVector into = f0->PointAt(uv.x + step * left.x, uv.y + step * left.y) - on;
        // Face 1's outward normal at the same point.
        double u1, v1;
        nearestOnSurface(*f1, on, u1, v1);
        ON_3dVector n1 = f1->NormalAt(u1, v1);
        if (f1->m_bRev) n1 = -n1;
        const double dot = ON_3dVector(into).UnitVector() * n1;
        if (dot < -1e-3) ++convex;
        else if (dot > 1e-3) ++concave;
    }
    if (convex && concave) return 2;
    return convex ? 1 : concave ? -1 : 0;
}

// Card NODEGAP: the smallest radius of curvature over a surface (sampled 40 x 40), the bend an offset cannot pass
// without folding over; ON_DBL_MAX when it is flat.
double tightestBend(const ON_Surface& s)
{
    double kmax = 0;
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    const int n = 40;
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n; ++j) {
            ON_3dPoint P;
            ON_3dVector Du, Dv, Duu, Duv, Dvv;
            if (!s.Ev2Der(du.ParameterAt(double(i) / n), dv.ParameterAt(double(j) / n), P, Du, Dv, Duu, Duv, Dvv)) continue;
            ON_3dVector N = ON_CrossProduct(Du, Dv);
            if (!N.Unitize()) continue;
            double gauss = 0, mean = 0, k1 = 0, k2 = 0;
            ON_3dVector K1, K2;
            if (!ON_EvPrincipalCurvatures(Du, Dv, Duu, Duv, Dvv, N, &gauss, &mean, &k1, &k2, K1, K2)) continue;
            kmax = std::max({kmax, std::abs(k1), std::abs(k2)});
        }
    return kmax > 0 ? 1 / kmax : ON_DBL_MAX;
}

std::vector<NodeKind> utilKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("sf.join", "Join Polysurfaces", "Surface");
        k.inputs = {whole("Polysurfaces", Type::Geometry)};
        k.outputs = {out("Polysurfaces", Type::Geometry), out("Closed", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Brep>> keep;
            const auto bs = brepsIn(a.in[0], keep);
            if (bs.empty()) {
                error = tr("Polysurfaces takes surfaces or polysurfaces.");
                return false;
            }
            JoinBrepsResult j = joinBreps(bs, tolerance(a.ctx));
            std::vector<char> used(bs.size(), 0);
            for (size_t r = 0; r < j.breps.size(); ++r) {
                for (int i : j.used[r]) used[size_t(i)] = 1;
                if (j.breps[r]->IsSolid()) finishSolid(*j.breps[r]);
                a.out[1].push_back(Value::boolean(j.breps[r]->IsSolid()));
                a.out[0].push_back(geometry(std::move(j.breps[r])));
            }
            // The ones that joined nothing come out as they are.
            for (size_t i = 0; i < bs.size(); ++i)
                if (!used[i]) {
                    a.out[0].push_back(geometry(std::make_unique<ON_Brep>(*bs[i])));
                    a.out[1].push_back(Value::boolean(bs[i]->IsSolid()));
                }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Surfaces and polysurfaces joined where their edges meet, and whether each is closed")));
    }
    {
        NodeKind k = kind("sf.cap", "Cap Holes", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry)};
        k.outputs = {out("Polysurface", Type::Geometry), out("Caps", Type::Integer), out("Solid", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr(kPolysurface));
            if (!b) return false;
            CapResult r = capPlanarHoles(*b, tolerance(a.ctx));
            if (r.nonPlanar && a.item == 0) a.warnings.push_back(tr("Some openings are not flat: they are left open."));
            std::unique_ptr<ON_Brep> res = r.brep ? std::move(r.brep) : std::make_unique<ON_Brep>(*b);
            a.out[2].push_back(Value::boolean(res->IsSolid()));
            a.out[0].push_back(geometry(std::move(res)));
            a.out[1].push_back(Value::integer(r.capped));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Flat openings of a polysurface closed with flat faces; how many, and whether it is now a solid")));
    }
    {
        NodeKind k = edgeKind("sf.edges_direction", "Edges by Direction");
        k.inputs = {in("Polysurface", Type::Geometry), whole("Directions", Type::Vector, vector(0, 0, 1)), in("Reflex", Type::Boolean, boolean(true)),
                    in("Angle", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dVector> dirs;
            for (const Value& v : a.in[1])
                if (const ON_3dVector* d = v.asVector(); d && d->Length() > 0) dirs.push_back(ON_3dVector(*d).UnitVector());
            const bool reflex = yes(a.in[2]);
            const double cosMax = std::cos(number(a.in[3]) * ON_PI / 180.0);
            // An edge's direction is from its start to its end; Reflex also takes edges running the other way.
            return pickEdges(a, error, [&](const ON_Brep& b, int i) {
                ON_3dVector e = b.m_E[i].PointAtEnd() - b.m_E[i].PointAtStart();
                if (e.Length() <= ON_ZERO_TOLERANCE) return false;
                e.Unitize();
                for (const ON_3dVector& d : dirs) {
                    const double c = e * d;
                    if (c >= cosMax || (reflex && -c >= cosMax)) return true;
                }
                return false;
            });
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The edges running along any of some directions, within Angle degrees")));
    }
    {
        NodeKind k = edgeKind("sf.edges_faces", "Edges by Faces");
        k.inputs = {in("Polysurface", Type::Geometry), whole("Points", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> pts = pointsIn(a.in[1]);
            std::shared_ptr<const ON_Brep> hold;
            const ON_Brep* b = brepIn(a.in[0], hold, error, tr(kPolysurface));
            if (!b) return false;
            // The face nearest each point; then every edge round those faces.
            std::vector<char> face(size_t(b->m_F.Count()), 0);
            for (const ON_3dPoint& p : pts) {
                int best = -1;
                double bestD = ON_DBL_MAX;
                for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                    double u, v;
                    const double d = nearestOnSurface(b->m_F[fi], p, u, v);
                    if (d < bestD && insideTrims(trimPolygons(b->m_F[fi]), ON_2dPoint(u, v))) bestD = d, best = fi;
                }
                if (best >= 0) face[size_t(best)] = 1;
            }
            return pickEdges(a, error, [&](const ON_Brep& br, int i) {
                for (int q = 0; q < br.m_E[i].m_ti.Count(); ++q)
                    if (const int fi = br.m_T[br.m_E[i].m_ti[q]].FaceIndexOf(); fi >= 0 && face[size_t(fi)]) return true;
                return false;
            });
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The edges round the faces nearest some points")));
    }
    {
        NodeKind k = edgeKind("sf.edges_length", "Edges by Length");
        k.inputs = {in("Polysurface", Type::Geometry), in("Min", Type::Number, num(0)), in("Max", Type::Number, num(1e9))};
        k.run = [](RunArgs& a, std::string& error) {
            const double lo = number(a.in[1]), hi = number(a.in[2]);
            return pickEdges(a, error, [&](const ON_Brep& b, int i) {
                double len = 0;
                len = arcLength(b.m_E[i], b.m_E[i].Domain()[0], b.m_E[i].Domain()[1]);
                return len >= lo && len <= hi;
            });
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The edges whose length is between Min and Max")));
    }
    {
        NodeKind k = edgeKind("sf.edges_linearity", "Edges by Straightness");
        k.inputs = {in("Polysurface", Type::Geometry), in("Min", Type::Number, num(0.99)), in("Max", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            const double lo = number(a.in[1]), hi = number(a.in[2]);
            // Straightness: the distance between the ends over the length (1 for a line, 0 for a closed loop).
            return pickEdges(a, error, [&](const ON_Brep& b, int i) {
                double len = 0;
                len = arcLength(b.m_E[i], b.m_E[i].Domain()[0], b.m_E[i].Domain()[1]);
                const double s = len > 0 ? b.m_E[i].PointAtStart().DistanceTo(b.m_E[i].PointAtEnd()) / len : 0;
                return s >= lo - 1e-9 && s <= hi + 1e-9;
            });
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The edges whose straightness (end-to-end distance over length) is between Min and Max")));
    }
    {
        NodeKind k = edgeKind("sf.edges_points", "Edges by Points");
        k.inputs = {in("Polysurface", Type::Geometry), whole("Points", Type::Point), in("Valence", Type::Integer, integer(1)),
                    in("Tolerance", Type::Number, num(0.001))};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> pts = pointsIn(a.in[1]);
            const long long need = integerOf(a.in[2]);
            const double tol = std::max(number(a.in[3]), 0.0);
            auto near = [&](const ON_3dPoint& p) {
                return std::any_of(pts.begin(), pts.end(), [&](const ON_3dPoint& q) { return q.DistanceTo(p) <= tol; });
            };
            // Valence 1: an end on a point is enough; 2: both ends.
            return pickEdges(a, error, [&](const ON_Brep& b, int i) {
                const int ends = int(near(b.m_E[i].PointAtStart())) + int(near(b.m_E[i].PointAtEnd()));
                return ends >= std::clamp<long long>(need, 1, 2);
            });
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The edges with one (Valence 1) or both (2) ends on some points")));
    }
    {
        NodeKind k = kind("sf.edges_convex", "Convex Edges", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry)};
        k.outputs = {out("Convex", Type::Integer), out("Concave", Type::Integer), out("Mixed", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> hold;
            const ON_Brep* b = brepIn(a.in[0], hold, error, tr(kPolysurface));
            if (!b) return false;
            for (int i = 0; i < b->m_E.Count(); ++i) {
                const int bend = edgeBend(*b, i);
                if (bend == 1) a.out[0].push_back(Value::integer(i));
                else if (bend == -1) a.out[1].push_back(Value::integer(i));
                else if (bend == 2) a.out[2].push_back(Value::integer(i));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The indices of a polysurface's ridge edges, valley edges and edges that change between them")));
    }
    {
        NodeKind k = kind("sf.edges_closed", "Closed Edges", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry)};
        k.outputs = {out("Closed", Type::Geometry), out("Closed Indices", Type::Integer), out("Open", Type::Geometry), out("Open Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> hold;
            const ON_Brep* b = brepIn(a.in[0], hold, error, tr(kPolysurface));
            if (!b) return false;
            for (int i = 0; i < b->m_E.Count(); ++i) {
                const size_t o = b->m_E[i].IsClosed() ? 0 : 2;
                if (ON_Curve* c = b->m_E[i].DuplicateCurve()) a.out[o].push_back(geometry(c));
                a.out[o + 1].push_back(Value::integer(i));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A polysurface's edges that close on themselves, and the others")));
    }
    {
        NodeKind k = kind("sf.copy_trim", "Copy Trim", "Surface");
        k.inputs = {in("Source", Type::Geometry), in("Target", Type::Geometry)};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> k1, k2;
            const ON_Brep* src = brepIn(a.in[0], k1, error, tr("Source takes a surface."));
            const ON_Brep* dst = src ? brepIn(a.in[1], k2, error, tr("Target takes a surface.")) : nullptr;
            if (!dst) return false;
            // The source's trims laid on the target at the same fractions of its domain.
            std::unique_ptr<ON_Brep> face(src->DuplicateFace(0, false));
            const ON_Surface* ts = dst->m_F[0].SurfaceOf();
            if (!face || !ts) {
                error = tr("The trims could not be copied.");
                return false;
            }
            const ON_Interval su = face->m_F[0].Domain(0), sv = face->m_F[0].Domain(1);
            const ON_Interval tu = ts->Domain(0), tv = ts->Domain(1);
            auto map = [&](double u, double v) { return ON_2dPoint(tu.ParameterAt(su.NormalizedParameterAt(u)), tv.ParameterAt(sv.NormalizedParameterAt(v))); };
            std::unique_ptr<ON_Brep> r = replaceSurfaceRemapped(*face, std::unique_ptr<ON_Surface>(ts->DuplicateSurface()), map, tolerance(a.ctx));
            if (!r) {
                error = tr("The trims could not be copied.");
                return false;
            }
            a.out[0].push_back(geometry(std::move(r)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A target surface trimmed as the source is, at the same fractions of its U and V")));
    }
    {
        NodeKind k = kind("sf.retrim", "Retrim", "Surface");
        k.inputs = {in("Source", Type::Geometry), in("Target", Type::Geometry)};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> k1, k2;
            const ON_Brep* src = brepIn(a.in[0], k1, error, tr("Source takes a surface."));
            const ON_Brep* dst = src ? brepIn(a.in[1], k2, error, tr("Target takes a surface.")) : nullptr;
            if (!dst) return false;
            // The source's edges pulled onto the target, which is cut along them; the part nearest the source stays.
            std::vector<std::unique_ptr<ON_Curve>> edges;
            std::vector<const ON_Curve*> cs;
            for (int i = 0; i < src->m_E.Count(); ++i)
                if (ON_Curve* c = src->m_E[i].DuplicateCurve()) cs.push_back(c), edges.emplace_back(c);
            bool cut = false;
            std::string warning;
            ON_3dPoint inside = pointInside(src->m_F[0]);
            ON_3dPoint onTarget;
            double u, v;
            nearestOnSurface(dst->m_F[0], inside, u, v);
            onTarget = dst->m_F[0].PointAt(u, v);
            auto parts = splitWithCurves(*dst, cs, tolerance(a.ctx), true, cut, warning, onTarget);
            if (!cut && a.item == 0) {
                a.warnings.push_back(tr("The source's edges do not cut the target: it is left whole."));
                if (!warning.empty()) a.warnings.push_back(tr(warning.c_str()));
            }
            for (auto& p : parts) a.out[0].push_back(geometry(std::move(p)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A target surface trimmed by the source's edges pulled onto it, keeping the part under the source")));
    }
    {
        NodeKind k = kind("sf.isotrim", "Isotrim", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U Start", Type::Number, num(0)), in("U End", Type::Number, num(0.5)),
                    in("V Start", Type::Number, num(0)), in("V End", Type::Number, num(0.5))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, error);
            if (!f) return false;
            ON_Interval nu(number(a.in[1]), number(a.in[2])), nv(number(a.in[3]), number(a.in[4]));
            nu.MakeIncreasing();
            nv.MakeIncreasing();
            nu.Intersection(ON_Interval(0, 1));
            nv.Intersection(ON_Interval(0, 1));
            if (nu.Length() <= 1e-9 || nv.Length() <= 1e-9) {
                error = tr("The ranges must be inside 0 to 1 and not empty.");
                return false;
            }
            // The part of the untrimmed surface between the (normalized) parameters.
            std::unique_ptr<ON_Surface> s(f->DuplicateSurface());
            const ON_Interval du = s->Domain(0), dv = s->Domain(1);
            if (!s->Trim(0, ON_Interval(du.ParameterAt(nu[0]), du.ParameterAt(nu[1]))) || !s->Trim(1, ON_Interval(dv.ParameterAt(nv[0]), dv.ParameterAt(nv[1])))) {
                error = tr("The surface could not be cut there.");
                return false;
            }
            std::unique_ptr<ON_Brep> b(s->BrepForm());
            if (b && f->m_bRev) b->Flip();
            a.out[0].push_back(geometry(std::move(b)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The part of a surface between U and V ranges (0 to 1), its trims ignored")));
    }
    {
        NodeKind k = kind("sf.offset", "Offset Surface", "Surface");
        // Card HSNODE (docs/commands/hard_surface_nodes.md): Solid and Both Sides, as OffsetSrf's options, after the old
        // inputs so saved graphs keep theirs. Card NODEGAP: Fit Distance, for a surface bending tighter than Distance.
        k.inputs = {in("Surface", Type::Geometry), in("Distance", Type::Number, num(1)), in("Solid", Type::Boolean, boolean(false)),
                    in("Both Sides", Type::Boolean, boolean(false)), in("Fit Distance", Type::Boolean, boolean(false))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Surface takes a surface."));
            if (!b) return false;
            const double d = number(a.in[1]), tol = tolerance(a.ctx);
            const bool solid = a.in.size() > 2 && yes(a.in[2]), both = a.in.size() > 3 && yes(a.in[3]), fit = a.in.size() > 4 && yes(a.in[4]);
            if (solid && std::abs(d) <= tol) {
                error = tr("Distance must not be zero for a solid.");
                return false;
            }
            // Each face on its own, along the side it shows.
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                std::unique_ptr<ON_Brep> face(b->DuplicateFace(fi, false));
                auto attempt = [&](double dist, std::string& why, bool loose = false) {
                    std::vector<std::unique_ptr<ON_Brep>> made;
                    if (face && solid) {
                        // The solid between the face and its offset (Both Sides: between the offsets either side), normals out.
                        const double d1 = both ? -std::abs(dist) : std::min(0.0, dist), d2 = both ? std::abs(dist) : std::max(0.0, dist);
                        if (auto r = loose ? offsetSolidLoose(*face, d1, d2, tol, why) : offsetSolid(*face, d1, d2, tol, why)) {
                            orientSolidOutward(*r);
                            made.push_back(std::move(r));
                        }
                    } else if (face) {
                        for (double k2 : both ? std::vector<double>{dist, -dist} : std::vector<double>{dist}) {
                            auto r = loose ? offsetFaceLoose(*face, k2, tol, why) : offsetFace(*face, k2, tol, why);
                            if (!r) {
                                made.clear();
                                break;
                            }
                            made.push_back(std::move(r));
                        }
                    }
                    return made;
                };
                std::string why;
                std::vector<std::unique_ptr<ON_Brep>> made = attempt(d, why);
                // Card NODEGAP: a surface bending tighter than Distance folds over. Its tightest bend radius is said, and
                // Fit Distance offsets this face by a little less than that instead (a warning says by how much).
                const bool folds = made.empty() && why.find("bend radius") != std::string::npos;
                const double bend = folds && face && face->m_F.Count() > 0 ? tightestBend(*face->m_F[0].SurfaceOf()) : 0;
                if (folds && fit && face && face->m_F.Count() == 1) {
                    // Card 77I (batch58_plan 58K/58L, wd-5's twisted fin ring): first the whole Distance loosely (each
                    // control point moved along its normal: a twisted band stays a band of straight lines and does not
                    // fold, though it is not an exact offset), so the ring gets the thickness asked for.
                    std::string why2;
                    made = attempt(d, why2, true);
                    if (!made.empty())
                        a.warnings.push_back(tr("Face %1 bends tighter (radius %2) than Distance %3: it is offset loosely instead (its control points "
                                                "moved %3 along their normals; not an exact offset where it bends that tight).",
                                                fi, toText(Value::number(bend)), toText(Value::number(std::abs(d)))));
                }
                if (made.empty() && folds && fit && bend > 2 * tol && bend < ON_DBL_MAX) {
                    // Then a little less than the bend; the bend is sampled, so less again while it still folds.
                    for (double k : {0.9, 0.6, 0.4, 0.25}) {
                        const double capped = std::copysign(k * bend, d);
                        std::string why2;
                        made = attempt(capped, why2);
                        if (made.empty()) continue;
                        a.warnings.push_back(tr("Face %1 bends tighter (radius %2) than Distance %3: it is offset by %4 instead.", fi,
                                                toText(Value::number(bend)), toText(Value::number(std::abs(d))), toText(Value::number(std::abs(capped)))));
                        break;
                    }
                }
                if (made.empty()) {
                    std::string reason = why.empty() ? tr("The surface could not be offset.") : tr(why.c_str());
                    if (folds && bend > 0 && bend < ON_DBL_MAX)
                        reason += " " + tr("Its tightest bend radius is about %1: give Distance below that, turn on Fit Distance (offset by a little "
                                           "less than the bend; a single surface is first offset loosely by the whole Distance), or mesh the surface and give it a thickness with Thicken Mesh.",
                                           toText(Value::number(bend)));
                    error = b->m_F.Count() > 1 ? tr("Face %1: %2", fi, reason) : reason;
                    return false;
                }
                for (auto& r : made) a.out[0].push_back(geometry(std::move(r)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Each face of a surface moved Distance along its normal, trims kept; Solid: the solid between the face and its offset (Both Sides: Distance either side); Fit Distance: a surface bending tighter than Distance is offset loosely by the whole Distance (control points moved along their normals), else by a little less than its bend")));
    }
    {
        NodeKind k = kind("sf.offset_loose", "Offset Surface Loose", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("Distance", Type::Number, num(1))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, error);
            if (!f) return false;
            ON_NurbsSurface n;
            if (!f->GetNurbForm(n)) {
                error = tr("The surface has no NURBS form.");
                return false;
            }
            // Each control point moved along the normal at its Greville point: same structure, close to the offset.
            const double d = number(a.in[1]) * (f->m_bRev ? -1 : 1);
            ON_NurbsSurface moved(n);
            for (int i = 0; i < n.CVCount(0); ++i)
                for (int j = 0; j < n.CVCount(1); ++j) {
                    ON_3dPoint p;
                    n.GetCV(i, j, p);
                    const ON_3dVector nn = n.NormalAt(n.GrevilleAbcissa(0, i), n.GrevilleAbcissa(1, j));
                    moved.SetCV(i, j, p + d * nn);
                }
            std::unique_ptr<ON_Brep> b(moved.BrepForm());
            if (b && f->m_bRev) b->Flip();
            a.out[0].push_back(geometry(std::move(b)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface's control points moved Distance along its normals: the same structure, near the offset")));
    }
    {
        NodeKind k = kind("sf.reverse", "Reverse Surface", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U", Type::Boolean, boolean(true)), in("V", Type::Boolean, boolean(false)),
                    in("Normal", Type::Boolean, boolean(false))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Surface takes a surface."));
            if (!b) return false;
            auto r = std::make_unique<ON_Brep>(*b);
            for (int fi = 0; fi < r->m_F.Count(); ++fi) {
                if (yes(a.in[1])) r->m_F[fi].Reverse(0);
                if (yes(a.in[2])) r->m_F[fi].Reverse(1);
            }
            // Reversing one direction turns the normal over; Normal turns it (back) too.
            if (yes(a.in[3])) r->Flip();
            a.out[0].push_back(geometry(std::move(r)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface with its U and / or V direction reversed, and its normal turned over when asked")));
    }
    {
        NodeKind k = kind("sf.transpose", "Transpose Surface", "Surface");
        k.inputs = {in("Surface", Type::Geometry)};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Surface takes a surface."));
            if (!b) return false;
            auto r = std::make_unique<ON_Brep>(*b);
            for (int fi = 0; fi < r->m_F.Count(); ++fi) r->m_F[fi].Transpose();
            a.out[0].push_back(geometry(std::move(r)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface with its U and V swapped")));
    }
    {
        NodeKind k = kind("sf.flip", "Flip Surface", "Surface");
        k.inputs = {in("Surface", Type::Geometry), maybe(in("Guide", Type::Point))};
        k.outputs = {out("Surface", Type::Geometry), out("Flipped", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Surface takes a surface."));
            if (!b) return false;
            auto r = std::make_unique<ON_Brep>(*b);
            bool flip = true;
            if (!a.in[1].empty()) {
                // With a guide point: turned so the normal at the nearest point faces the guide.
                const ON_3dPoint g = pointOf(a.in[1]);
                double best = ON_DBL_MAX, bu = 0, bv = 0;
                int bf = 0;
                for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                    double u, v;
                    const double d = nearestOnSurface(b->m_F[fi], g, u, v);
                    if (d < best) best = d, bu = u, bv = v, bf = fi;
                }
                const ON_Plane fr = faceFrame(b->m_F[bf], bu, bv);
                flip = (g - fr.origin) * fr.zaxis < 0;
            }
            if (flip) r->Flip();
            a.out[0].push_back(geometry(std::move(r)));
            a.out[1].push_back(Value::boolean(flip));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface's normal turned over; with a guide point, only when it faces away from the guide")));
    }
    {
        NodeKind k = kind("sf.frames", "Surface Frames", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U Count", Type::Integer, integer(10)), in("V Count", Type::Integer, integer(10))};
        k.outputs = {out("Frames", Type::Plane), out("U", Type::Number), out("V", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, error);
            if (!f) return false;
            const long long nu = integerOf(a.in[1]), nv = integerOf(a.in[2]);
            if (nu < 1 || nv < 1 || (nu + 1) * (nv + 1) > 1000000) {
                error = tr("U Count and V Count must be 1 or more, at most a million points in all.");
                return false;
            }
            // As Divide Surface: (U Count + 1) x (V Count + 1), a branch per U column (N-B); a graph saved before version 3
            // keeps the old order, u running fastest in one list.
            const bool rows = a.joinRuns;
            for (long long jj = 0; jj <= (rows ? nv : nu); ++jj)
                for (long long ii = 0; ii <= (rows ? nu : nv); ++ii) {
                    const long long i = rows ? ii : jj, j = rows ? jj : ii;
                    const double s = double(i) / double(nu), t = double(j) / double(nv);
                    double u, v;
                    ownUV(*f, s, t, u, v);
                    a.out[0].push_back(Value::plane(faceFrame(*f, u, v)));
                    a.out[1].push_back(Value::number(s));
                    a.out[2].push_back(Value::number(t));
                }
            if (!rows)
                for (size_t o = 0; o < 3; ++o) a.group(o, std::vector<size_t>(size_t(nu + 1), size_t(nv + 1)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A grid of frames on a surface: X along U, Z along its normal")));
    }
    {
        NodeKind k = kind("sf.untrim", "Untrim", "Surface");
        k.inputs = {in("Surface", Type::Geometry)};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Surface takes a surface."));
            if (!b) return false;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                std::unique_ptr<ON_Surface> s(b->m_F[fi].DuplicateSurface());
                std::unique_ptr<ON_Brep> r(s ? s->BrepForm() : nullptr);
                if (!r) continue;
                if (b->m_F[fi].m_bRev) r->Flip();
                a.out[0].push_back(geometry(std::move(r)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Each face's whole surface, its trims taken off")));
    }
    {
        NodeKind k = kind("sf.merge_faces", "Merge Faces", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry)};
        k.outputs = {out("Polysurface", Type::Geometry), out("Before", Type::Integer), out("After", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr(kPolysurface));
            if (!b) return false;
            MergeFacesResult r = mergeCoplanarFaces(*b, tolerance(a.ctx));
            std::unique_ptr<ON_Brep> res = r.brep ? std::move(r.brep) : std::make_unique<ON_Brep>(*b);
            a.out[1].push_back(Value::integer(b->m_F.Count()));
            a.out[2].push_back(Value::integer(res->m_F.Count()));
            a.out[0].push_back(geometry(std::move(res)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Neighbouring faces of a polysurface that lie in one plane merged into one")));
    }
    {
        NodeKind k = kind("sf.fillet_edges", "Fillet Edges", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry), maybe(whole("Edges", Type::Integer)), in("Radius", Type::Number, num(1)),
                    in("Chamfer", Type::Boolean, boolean(false))};
        k.outputs = {out("Polysurface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr(kPolysurface));
            if (!b) return false;
            std::vector<int> edges;
            for (const Value& v : a.in[1])
                if (const long long* i = v.asInteger(); i && *i >= 0 && *i < b->m_E.Count()) edges.push_back(int(*i));
            if (a.in[1].empty())  // none given: every edge between two faces
                for (int i = 0; i < b->m_E.Count(); ++i)
                    if (b->m_E[i].m_ti.Count() == 2) edges.push_back(i);
            const double r = number(a.in[2]);
            if (edges.empty() || r <= ON_ZERO_TOLERANCE) {
                error = tr("Give edges between two faces and a radius more than zero.");
                return false;
            }
            EdgeRoundResult res = roundEdges(*b, edges, r, yes(a.in[3]), tolerance(a.ctx));
            if (!res.brep) {
                error = res.why.empty() ? tr("The edges could not be rounded.") : tr(res.why[0].c_str());
                return false;
            }
            if (!res.failed.empty()) a.warnings.push_back(tr("Some edges could not be rounded."));
            a.out[0].push_back(geometry(std::move(res.brep)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A polysurface's edges (all when none are given) rounded or chamfered by Radius")));
    }
    return ks;
}

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Join Polysurfaces"), QT_TRANSLATE_NOOP("DNURBS", "Cap Holes"), QT_TRANSLATE_NOOP("DNURBS", "Edges by Direction"),
    QT_TRANSLATE_NOOP("DNURBS", "Edges by Faces"), QT_TRANSLATE_NOOP("DNURBS", "Edges by Length"), QT_TRANSLATE_NOOP("DNURBS", "Edges by Straightness"),
    QT_TRANSLATE_NOOP("DNURBS", "Edges by Points"), QT_TRANSLATE_NOOP("DNURBS", "Convex Edges"), QT_TRANSLATE_NOOP("DNURBS", "Closed Edges"),
    QT_TRANSLATE_NOOP("DNURBS", "Copy Trim"), QT_TRANSLATE_NOOP("DNURBS", "Retrim"), QT_TRANSLATE_NOOP("DNURBS", "Isotrim"),
    QT_TRANSLATE_NOOP("DNURBS", "Offset Surface"), QT_TRANSLATE_NOOP("DNURBS", "Offset Surface Loose"), QT_TRANSLATE_NOOP("DNURBS", "Reverse Surface"),
    QT_TRANSLATE_NOOP("DNURBS", "Transpose Surface"), QT_TRANSLATE_NOOP("DNURBS", "Flip Surface"), QT_TRANSLATE_NOOP("DNURBS", "Surface Frames"),
    QT_TRANSLATE_NOOP("DNURBS", "Untrim"), QT_TRANSLATE_NOOP("DNURBS", "Merge Faces"), QT_TRANSLATE_NOOP("DNURBS", "Fillet Edges"),
    // Ports.
    QT_TRANSLATE_NOOP("DNURBS", "Polysurfaces"), QT_TRANSLATE_NOOP("DNURBS", "Closed"), QT_TRANSLATE_NOOP("DNURBS", "Caps"),
    QT_TRANSLATE_NOOP("DNURBS", "Edges"), QT_TRANSLATE_NOOP("DNURBS", "Indices"), QT_TRANSLATE_NOOP("DNURBS", "Directions"),
    QT_TRANSLATE_NOOP("DNURBS", "Reflex"), QT_TRANSLATE_NOOP("DNURBS", "Angle"), QT_TRANSLATE_NOOP("DNURBS", "Valence"),
    QT_TRANSLATE_NOOP("DNURBS", "Tolerance"), QT_TRANSLATE_NOOP("DNURBS", "Convex"), QT_TRANSLATE_NOOP("DNURBS", "Concave"),
    QT_TRANSLATE_NOOP("DNURBS", "Mixed"), QT_TRANSLATE_NOOP("DNURBS", "Closed Indices"), QT_TRANSLATE_NOOP("DNURBS", "Open"),
    QT_TRANSLATE_NOOP("DNURBS", "Open Indices"), QT_TRANSLATE_NOOP("DNURBS", "Source"), QT_TRANSLATE_NOOP("DNURBS", "Target"),
    QT_TRANSLATE_NOOP("DNURBS", "U Start"), QT_TRANSLATE_NOOP("DNURBS", "U End"), QT_TRANSLATE_NOOP("DNURBS", "V Start"),
    QT_TRANSLATE_NOOP("DNURBS", "V End"), QT_TRANSLATE_NOOP("DNURBS", "Distance"), QT_TRANSLATE_NOOP("DNURBS", "Normal"),
    QT_TRANSLATE_NOOP("DNURBS", "Guide"), QT_TRANSLATE_NOOP("DNURBS", "Flipped"), QT_TRANSLATE_NOOP("DNURBS", "Frames"),
    QT_TRANSLATE_NOOP("DNURBS", "Before"), QT_TRANSLATE_NOOP("DNURBS", "After"), QT_TRANSLATE_NOOP("DNURBS", "Chamfer"),
    QT_TRANSLATE_NOOP("DNURBS", "Solid"), QT_TRANSLATE_NOOP("DNURBS", "Both Sides"),  // card HSNODE: Offset Surface's
    QT_TRANSLATE_NOOP("DNURBS", "Fit Distance"),  // card NODEGAP: Offset Surface's
};

}  // namespace

// Made when the list of kinds is first used (NodeKinds.h, addKindSource).
[[maybe_unused]] const bool srfUtilAdded = addKindSource([] { return utilKinds(); });

}  // namespace dn::nodes::kindlib::srfx
