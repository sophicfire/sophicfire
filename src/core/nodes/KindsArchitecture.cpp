// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45A (docs/commands/procedural_architecture.md): the Architecture category's first nodes.
//
//  - Straight Skeleton (arch.skeleton): the weighted straight skeleton of closed outlines (holes inside), its lines,
//    the face each edge sweeps (lifted: time as height) and the event heights.
//  - Roof (arch.roof): hip, gable, shed, hip-and-gable (歇山), half-hip, flat-top (盝顶) and mansard roofs over any plan,
//    a closed solid whose faces carry kind, pitch, downhill, aspect, area and edge, with groups slope / gable / flat /
//    fascia / soffit / roof; plus its ridge, hip, valley and eave lines.
//  - Offset Outline (arch.offset): outlines offset in or out with holes, mitred (through the skeleton) or round.
//  - Middle Lines (arch.medial): the skeleton's middle lines, for corridors and road centre lines.
//
// Outlines are closed planar curves (polylines as they are, other curves divided); the plane is the first curve's,
// turned to face up. Lengths are in the model's unit; the roof's Overhang and Fascia left at -1 are 0.5 m and 0.2 m in
// the model's unit (so a plan drawn to size gets real eaves by default).
#include <algorithm>
#include <cmath>

#include "core/Document.h"
#include "core/Meshing.h"
#include "core/Offset.h"
#include "core/ThroughPoints.h"
#include "core/Tr.h"
#include "core/arch/Roof.h"
#include "core/arch/StraightSkeleton.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/StyleInput.h"  // card 49A

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;
namespace skel = dn::arch::skel;
namespace roof = dn::arch::roof;

constexpr const char* kCat = "Architecture";

// The outlines' plane and their loops in it.
struct Outline {
    ON_Plane plane = ON_Plane::World_xy;
    std::vector<std::vector<ON_2dPoint>> loops;
    std::vector<const ON_Curve*> curves;  // the curve of each loop
};

bool readOutline(const Data& d, double tol, Outline& o, std::string& error, std::vector<std::string>& warnings)
{
    bool havePlane = false;
    int skipped = 0;
    for (const Value& v : d) {
        const ON_Curve* c = ON_Curve::Cast(geometryOf(v));
        if (!c) {
            ++skipped;
            continue;
        }
        if (!c->IsClosed()) {
            ++skipped;
            continue;
        }
        std::vector<ON_3dPoint> pts;
        bool closed = false;
        if (!polylineVertices(*c, pts, closed)) {
            // Divided: at least 64 pieces, more for long curves.
            const ON_Interval dom = c->Domain();
            const int n = 64;
            for (int i = 0; i < n; ++i) pts.push_back(c->PointAt(dom.ParameterAt(double(i) / n)));
        }
        if (pts.size() < 3) {
            ++skipped;
            continue;
        }
        if (!havePlane) {
            ON_Plane pl;
            if (!c->IsPlanar(&pl, std::max(tol, 1e-9))) {
                error = tr("The outline does not lie in a plane.");
                return false;
            }
            if (pl.zaxis.z < 0 || (std::fabs(pl.zaxis.z) < 1e-12 && pl.zaxis.y < 0)) pl.Flip();
            // Level outlines keep the world's x and y (so plan directions stay as drawn).
            if (std::fabs(pl.zaxis.z - 1) < 1e-12) pl = ON_Plane(ON_3dPoint(0, 0, pl.origin.z), ON_3dVector::XAxis, ON_3dVector::YAxis);
            o.plane = pl;
            havePlane = true;
        }
        std::vector<ON_2dPoint> loop;
        for (const auto& p : pts) {
            double s = 0, t = 0;
            o.plane.ClosestPointTo(p, &s, &t);
            if (std::fabs(o.plane.DistanceTo(p)) > std::max(tol, 1e-9) * 10) {
                error = tr("The outlines do not lie in one plane.");
                return false;
            }
            loop.push_back(ON_2dPoint(s, t));
        }
        o.loops.push_back(loop);
        o.curves.push_back(c);
    }
    if (skipped) warnings.push_back(tr("%1 items that are not closed curves were skipped.", std::to_string(skipped)));
    if (o.loops.empty()) {
        error = tr("Outline takes closed planar curves (holes inside the outline).");
        return false;
    }
    return true;
}

ON_3dPoint at(const Outline& o, const ON_2dPoint& p, double h = 0) { return o.plane.PointAt(p.x, p.y, h); }

Value polylineValue(const std::vector<ON_3dPoint>& pts, bool closed)
{
    ON_Polyline pl;
    for (const auto& p : pts) pl.Append(p);
    if (closed && !pts.empty()) pl.Append(pts.front());
    return geometry(std::make_unique<ON_PolylineCurve>(pl));
}

double metres(const EvalContext& ctx)
{
    return ctx.model ? ON::UnitScale(ON::LengthUnitSystem::Meters, ctx.model->units()) : 1.0;
}

std::vector<skel::Loop> loopsOf(const Outline& o)
{
    std::vector<skel::Loop> ls;
    for (const auto& l : o.loops) ls.push_back({l, {}});
    return ls;
}

std::vector<NodeKind> architectureKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("arch.skeleton", "Straight Skeleton", kCat);
        k.inputs = {whole("Outline", Type::Geometry), maybe(whole("Weights", Type::Number)), in("Height Limit", Type::Number, num(0))};
        Port lines = out("Lines", Type::Geometry), faces = out("Faces", Type::Geometry), heights = out("Heights", Type::Number), edges = out("Face Edge", Type::Integer);
        lines.list = faces.list = heights.list = edges.list = true;
        k.outputs = {lines, faces, heights, edges, out("Top", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            Outline o;
            if (!readOutline(a.in[0], tolerance(a.ctx), o, error, a.warnings)) return false;
            auto ls = loopsOf(o);
            // Weights: one per edge through all the loops in order (the last repeats); none: all 1.
            std::vector<double> w;
            for (const Value& v : a.in[1])
                if (const double* d = v.asNumber()) w.push_back(*d);
            size_t at0 = 0;
            for (auto& l : ls) {
                for (size_t i = 0; i < l.pts.size(); ++i)
                    l.speeds.push_back(w.empty() ? 1.0 : w[std::min(at0 + i, w.size() - 1)]);
                at0 += l.pts.size();
            }
            skel::Options opt;
            if (number(a.in[2]) > 0) opt.maxTime = number(a.in[2]);
            const skel::Result r = skel::compute(ls, opt);
            if (!r.ok) {
                error = tr("No skeleton: %1.", r.why);
                return false;
            }
            for (const auto& arc : r.arcs) {
                const auto& A = r.nodes[size_t(arc.a)];
                const auto& B = r.nodes[size_t(arc.b)];
                if (A.p.DistanceTo(B.p) <= 1e-12) continue;
                a.out[0].push_back(geometry(std::make_unique<ON_LineCurve>(at(o, A.p), at(o, B.p))));
            }
            for (const auto& f : r.faces) {
                std::vector<ON_3dPoint> p;
                for (int n : f.nodes) p.push_back(at(o, r.nodes[size_t(n)].p, r.nodes[size_t(n)].t));
                a.out[1].push_back(polylineValue(p, true));
                const auto& L = r.lines[size_t(f.line)];
                long long e = -1;
                if (!L.sources.empty()) {
                    e = L.sources.front().second;
                    for (int i = 0; i < L.sources.front().first; ++i) e += (long long)o.loops[size_t(i)].size();
                }
                a.out[3].push_back(Value::integer(e));
            }
            std::vector<double> hs;
            for (const auto& n : r.nodes)
                if (n.t > 1e-12) hs.push_back(n.t);
            std::sort(hs.begin(), hs.end());
            hs.erase(std::unique(hs.begin(), hs.end(), [](double x, double y) { return std::fabs(x - y) <= 1e-9 * std::max(1.0, std::fabs(y)); }), hs.end());
            for (double h : hs) a.out[2].push_back(Value::number(h));
            for (const auto& t : r.top) {
                std::vector<ON_3dPoint> p;
                for (int n : t) p.push_back(at(o, r.nodes[size_t(n)].p, r.nodes[size_t(n)].t));
                a.out[4].push_back(polylineValue(p, true));
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The straight skeleton of closed outlines (holes inside): every edge moves in at its weight (Weights, one per edge through the loops, 0 stands still), the corners' paths are the Lines, each edge's swept area a Face lifted by time, Heights the event times; Height Limit stops it and gives the Top left"));
        withLengths(k, {LengthMode::Model, {{"Height Limit"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("arch.roof", "Roof", kCat);
        k.inputs = {whole("Outline", Type::Geometry),
                    in("Type", Type::Text, text("hip")),
                    in("Pitch", Type::Number, num(30)),
                    in("Overhang", Type::Number, num(-1)),
                    in("Fascia", Type::Number, num(-1)),
                    in("Ridge Limit", Type::Number, num(0)),
                    maybe(whole("Gable Edges", Type::Integer)),
                    in("Lower Pitch", Type::Number, num(70)),
                    in("Break", Type::Number, num(-1))};
        Port ridges = out("Ridges", Type::Geometry), hips = out("Hips", Type::Geometry), valleys = out("Valleys", Type::Geometry), eaves = out("Eaves", Type::Geometry);
        ridges.list = hips.list = valleys.list = eaves.list = true;
        k.outputs = {out("Roof", Type::Geometry), ridges, hips, valleys, eaves, out("Height", Type::Number), out("Volume", Type::Number), out("Area", Type::Number),
                     out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            Outline o;
            const double tol = tolerance(a.ctx);
            if (!readOutline(a.in[0], tol, o, error, a.warnings)) return false;
            roof::Params p;
            if (!roof::typeFromName(words(a.in[1]), p.type)) {
                error = tr("Type is hip, gable, shed, hip-and-gable, half-hip, flat-top or mansard (not \"%1\").", words(a.in[1]));
                return false;
            }
            const double m = metres(a.ctx);
            p.pitch = number(a.in[2]);
            p.overhang = number(a.in[3]) < 0 ? 0.5 * m : number(a.in[3]);
            p.fascia = number(a.in[4]) < 0 ? 0.2 * m : number(a.in[4]);
            p.ridgeLimit = std::max(0.0, number(a.in[5]));
            for (const Value& v : a.in[6])
                if (const auto c = convert(v, Type::Integer)) p.gableEdges.push_back(int(*c->asInteger()));
            p.lowerPitch = number(a.in[7]);
            p.breakRatio = number(a.in[8]);
            p.wallTop = 0;
            if (const auto* style = styleNow()) {  // card 49A: the style's roof unless set on the node
                namespace as = dn::arch::style;
                const std::string t = as::text(*style, "roof", "type");
                if (!t.empty() && t != "flat" && !styleSetByHand("Type")) roof::typeFromName(t, p.type);
                if (!styleSetByHand("Pitch")) p.pitch = as::number(*style, "roof", "pitch", p.pitch);
                if (const double o = as::number(*style, "roof", "overhang", -1); o >= 0 && !styleSetByHand("Overhang")) p.overhang = o * m;
                if (const double f = as::number(*style, "roof", "fascia", -1); f >= 0 && !styleSetByHand("Fascia")) p.fascia = f * m;
            }
            if (!(p.pitch >= 1 && p.pitch <= 85)) {
                error = tr("Pitch is between 1 and 85 degrees.");
                return false;
            }
            const roof::Result r = roof::build(o.loops, p, tol);
            if (!r.ok) {
                error = tr("No roof: %1.", r.why);
                return false;
            }
            for (const auto& w : r.warnings) a.warnings.push_back(w);
            // The solid into the outline's plane, its faces described.
            ON_Xform x;
            x.ChangeBasis(o.plane, ON_Plane::World_xy);
            auto b = std::make_unique<ON_Brep>(*r.solid);
            b->Transform(x);
            const size_t nf = size_t(b->m_F.Count());
            auto kindC = makeColumn("kind", Domain::Face, AType::Text, nf);
            auto pitchC = makeColumn("pitch", Domain::Face, AType::Number, nf);
            auto downC = makeColumn("downhill", Domain::Face, AType::Vector, nf);
            auto aspectC = makeColumn("aspect", Domain::Face, AType::Number, nf);
            auto areaC = makeColumn("area", Domain::Face, AType::Number, nf);
            auto edgeC = makeColumn("edge", Domain::Face, AType::Integer, nf);
            auto gRoof = makeColumn("roof", Domain::Face, AType::Flag, nf);
            const roof::FaceKind kinds[] = {roof::FaceKind::Slope, roof::FaceKind::Gable, roof::FaceKind::Flat, roof::FaceKind::Fascia, roof::FaceKind::Soffit};
            std::vector<std::shared_ptr<Column>> groups;
            for (auto fk : kinds) groups.push_back(makeColumn(roof::faceKindName(fk), Domain::Face, AType::Flag, nf));
            double slopeArea = 0;
            for (size_t i = 0; i < nf && i < r.faceOfBrepFace.size(); ++i) {
                const int fi = r.faceOfBrepFace[i];
                if (fi < 0) continue;
                const roof::Face& f = r.faces[size_t(fi)];
                kindC->txt[i] = roof::faceKindName(f.kind);
                pitchC->num[i] = f.pitch;
                ON_3dVector d = f.downhill;
                d.Transform(x);
                downC->vec[i] = d;
                // Aspect: the way the face looks, degrees clockwise from north (+y); -1 for flat and soffit faces.
                ON_3dVector look = f.kind == roof::FaceKind::Slope ? f.downhill : f.normal;
                look.z = 0;
                aspectC->num[i] = look.Length() > 1e-9 ? std::fmod(std::atan2(look.x, look.y) * 180 / ON_PI + 360, 360) : -1;
                areaC->num[i] = f.area;
                edgeC->ints[i] = f.edge;
                const bool isRoof = f.kind == roof::FaceKind::Slope || f.kind == roof::FaceKind::Flat;
                gRoof->flag[i] = isRoof;
                if (isRoof) slopeArea += f.area;
                groups[size_t(int(f.kind))]->flag[i] = 1;
            }
            auto attrs = std::make_shared<Attributes>();
            attrs->columns = {kindC, pitchC, downC, aspectC, areaC, edgeC, gRoof};
            for (auto& g : groups) attrs->columns.push_back(g);
            a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(b.release()), attrs)));
            // The same faces as a mesh (each face cut into triangles that carry its values): for analyses per roof face.
            {
                auto mesh = std::make_unique<ON_Mesh>();
                std::vector<size_t> faceOfTri;
                for (size_t fi = 0; fi < r.faces.size(); ++fi) {
                    const roof::Face& f = r.faces[fi];
                    ON_Plane pl(f.outer.front(), f.normal);
                    auto uv = [&](const ON_3dPoint& q) {
                        double s = 0, t = 0;
                        pl.ClosestPointTo(q, &s, &t);
                        return ON_2dPoint(s, t);
                    };
                    std::vector<ON_2dPoint> outer;
                    for (const auto& q : f.outer) outer.push_back(uv(q));
                    std::vector<std::vector<ON_2dPoint>> holes;
                    for (const auto& h : f.holes) {
                        holes.emplace_back();
                        for (const auto& q : h) holes.back().push_back(uv(q));
                    }
                    std::vector<ON_2dPoint> used;
                    const auto tris = triangulatePolygon(outer, holes, used);
                    const int base = mesh->m_V.Count();
                    for (const auto& q : used) {
                        ON_3dPoint w = pl.PointAt(q.x, q.y);
                        w.Transform(x);
                        mesh->m_V.Append(ON_3fPoint(w));
                    }
                    for (const auto& t : tris) {
                        mesh->SetTriangle(mesh->m_F.Count(), base + t[0], base + t[1], base + t[2]);
                        faceOfTri.push_back(fi);
                    }
                }
                mesh->ComputeFaceNormals();
                mesh->ComputeVertexNormals();
                const size_t nt = faceOfTri.size();
                auto mattrs = std::make_shared<Attributes>();
                // Each brep face's column row, by the Face it is, copied onto its triangles.
                std::vector<int> rowOfFace(r.faces.size(), -1);
                for (size_t i = 0; i < r.faceOfBrepFace.size(); ++i)
                    if (r.faceOfBrepFace[i] >= 0) rowOfFace[size_t(r.faceOfBrepFace[i])] = int(i);
                for (const auto& c : attrs->columns) {
                    auto mc = makeColumn(c->name, Domain::Face, c->type, nt);
                    for (size_t t = 0; t < nt; ++t) {
                        const int row = rowOfFace[faceOfTri[t]];
                        if (row >= 0) mc->copyFrom(t, *c, size_t(row));
                    }
                    mattrs->columns.push_back(mc);
                }
                if (nt) a.out[8].push_back(Value::geometry(withAttributes(GeomPtr(mesh.release()), mattrs)));
            }
            auto lines = [&](const std::vector<ON_Line>& ls, size_t port) {
                for (ON_Line l : ls) {
                    l.Transform(x);
                    a.out[port].push_back(geometry(std::make_unique<ON_LineCurve>(l)));
                }
            };
            lines(r.ridges, 1), lines(r.hips, 2), lines(r.valleys, 3), lines(r.eaves, 4);
            a.out[5].push_back(Value::number(r.topZ - r.eaveZ));
            a.out[6].push_back(Value::number(r.volume));
            a.out[7].push_back(Value::number(slopeArea));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A roof over closed outlines (courtyards inside): Type hip, gable, shed, hip-and-gable, half-hip, flat-top or mansard; Pitch in degrees; Overhang and Fascia (-1: 0.5 m and 0.2 m) and Ridge Limit in model units; a closed solid whose faces carry kind, pitch, downhill, aspect, area and edge and the groups roof, slope, gable, flat, fascia and soffit"));
        withLengths(k, {LengthMode::Model, {{"Overhang"}, {"Fascia"}, {"Ridge Limit"}}});  // card 46A
        withStyleInput(k);  // card 49A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("arch.offset", "Offset Outline", kCat);
        k.inputs = {whole("Outline", Type::Geometry), in("Distance", Type::Number, num(1)), in("Round", Type::Boolean, boolean(false))};
        Port c = out("Curves", Type::Geometry);
        c.list = true;
        k.outputs = {c};
        k.run = [](RunArgs& a, std::string& error) {
            Outline o;
            const double tol = tolerance(a.ctx);
            if (!readOutline(a.in[0], tol, o, error, a.warnings)) return false;
            const double d = number(a.in[1]);
            if (!finite(d, error)) return false;
            if (yes(a.in[2])) {
                // Round: each loop by the curve offset (outer loops out, holes in for a positive distance).
                const auto depth = skel::nestingDepth(loopsOf(o));
                for (size_t i = 0; i < o.loops.size(); ++i) {
                    ON_Polyline pl;
                    for (const auto& p : o.loops[i]) pl.Append(at(o, p));
                    pl.Append(pl[0]);
                    ON_PolylineCurve pc(pl);
                    const bool ccw = skel::signedArea(o.loops[i]) > 0;
                    // offsetCurve: positive distances go to the left of the curve's direction.
                    const bool outer = depth[i] % 2 == 0;
                    const double s = (outer == ccw) ? -d : d;
                    OffsetResult r = offsetCurve(pc, o.plane, s, OffsetCorner::Round, tol);
                    for (auto& c : r.curves) a.out[0].push_back(geometry(std::move(c)));
                }
                if (a.out[0].empty()) {
                    error = tr("Nothing is left of the offset.");
                    return false;
                }
                return true;
            }
            std::string why;
            const auto out = skel::offsetMitred(loopsOf(o), d, &why);
            if (out.empty()) {
                error = why.empty() ? tr("Nothing is left of the offset.") : tr("No offset: %1.", why);
                return false;
            }
            for (const auto& l : out) {
                std::vector<ON_3dPoint> p;
                for (const auto& q : l.pts) p.push_back(at(o, q));
                a.out[0].push_back(polylineValue(p, true));
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Closed outlines (holes inside) offset by Distance, out for positive and in for negative: mitred corners through the straight skeleton (loops split and merge as they should), or Round"));
        withLengths(k, {LengthMode::Model, {{"Distance"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("arch.medial", "Middle Lines", kCat);
        k.inputs = {whole("Outline", Type::Geometry), in("Extend Ends", Type::Boolean, boolean(true)), in("Prune", Type::Number, num(0))};
        Port l = out("Lines", Type::Geometry), w = out("Widths", Type::Number);
        l.list = w.list = true;
        k.outputs = {l, w};
        k.run = [](RunArgs& a, std::string& error) {
            Outline o;
            if (!readOutline(a.in[0], tolerance(a.ctx), o, error, a.warnings)) return false;
            std::string why;
            const auto ax = skel::medialAxis(loopsOf(o), yes(a.in[1]), std::max(0.0, number(a.in[2])), &why);
            if (ax.empty()) {
                error = why.empty() ? tr("The outline has no middle lines.") : tr("No middle lines: %1.", why);
                return false;
            }
            for (const auto& line : ax) {
                std::vector<ON_3dPoint> p;
                for (const auto& q : line.pts) p.push_back(at(o, q));
                a.out[0].push_back(polylineValue(p, false));
                double wsum = 0;
                for (double x : line.width) wsum += x;
                a.out[1].push_back(Value::number(line.width.empty() ? 0 : wsum / double(line.width.size())));
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The middle lines of closed outlines (corridors, roads): the straight skeleton without its branches to the corners, joined into polylines, Extend Ends carrying dead ends to the outline, Prune dropping side branches shorter than it; Widths the mean width along each"));
        withLengths(k, {LengthMode::Model, {{"Prune"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool architectureKindsAdded = addKindSource([] { return architectureKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
