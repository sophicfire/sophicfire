// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72G (docs/commands/batch72_node_ecosystem.md, 72G 网格工艺和结构网): the mesh craft and structural net nodes. The
// work is in MeshCraft.h and StructNets.h; this file reads the inputs and hands the results on. Added with addKindSource.
//
//   Mesh:      mesh.butterfly, mesh.crystallise, mesh.facet, mesh.hair, mesh.pores, mesh.weave, mesh.unfold,
//              mesh.planarize, mesh.lattice_between, mesh.shortest_path, mesh.geodesic_rays
//   Structure: struct.reciprocal, struct.chebyshev, struct.stress_lines (members with batch 52's sections)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "core/MoreIntersect.h"
#include "core/StructureLayout.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/MeshCraft.h"
#include "core/nodes/StructNets.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace cr = dn::nodes::craft;
namespace nt = dn::nodes::nets;
namespace st = dn::structure;

constexpr double kMaxFaces = 2.0e6;

std::string fmt(double x)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.4g", x);
    return b;
}

// A mesh from a mesh, SubD or surface input (surfaces meshed at the model's tolerance, their seams welded).
bool meshIn(RunArgs& a, size_t i, PolyMesh& pm, std::string& error, const char* name = "Mesh")
{
    const Data& d = a.in[i];
    std::shared_ptr<const ON_Geometry> g = d.empty() ? nullptr : (d[0].asGeometry() ? *d[0].asGeometry() : nullptr);
    if (g) {
        if (auto m = dn::meshOfObject(g)) {
            // Welded: a mesh made in pieces (a torus's seam) is one skin, so strands, rings and pits run on over it.
            pm = weldPoints(polyFromMesh(*m), std::max(tolerance(a.ctx) * 1e-3, 1e-9));
        } else {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(d, keep);
            if (b) {
                const double tol = tolerance(a.ctx);
                if (auto m2 = dn::meshOfBrep(*b, tol)) pm = weldPoints(polyFromMesh(*m2), std::max(tol, 1e-9));
            }
        }
    }
    if (pm.f.empty()) {
        error = tr("%1 takes a mesh, SubD or surface.", std::string(name));
        return false;
    }
    if (pm.parent.size() != pm.f.size()) pm.resetParents();
    return true;
}

const ON_BrepFace* faceIn(RunArgs& a, size_t i, std::shared_ptr<const ON_Brep>& keep, const ON_3dPoint* near, std::string& error)
{
    const ON_Brep* b = brepOf(a.in[i], keep);
    if (!b || b->m_F.Count() == 0) {
        error = tr("Surface takes a surface (the first face of a polysurface, or the one nearest Start).");
        return nullptr;
    }
    int best = 0;
    if (near && b->m_F.Count() > 1) {
        double bd = ON_DBL_MAX;
        for (int f = 0; f < b->m_F.Count(); ++f) {
            const ON_Surface* s = b->m_F[f].SurfaceOf();
            if (!s) continue;
            double u = 0, v = 0;
            const double d = dn::nearestOnSurface(*s, *near, u, v);
            if (d < bd) bd = d, best = f;
        }
    }
    return &b->m_F[best];
}

Value meshValue(const PolyMesh& pm) { return geometry(new ON_Mesh(meshFromPoly(pm))); }
Value meshValue(ON_Mesh m) { return geometry(new ON_Mesh(std::move(m))); }
Value curveValue(const ON_Polyline& p) { return geometry(std::make_unique<ON_PolylineCurve>(p)); }

void parentsOut(Data& out, const PolyMesh& pm)
{
    for (int p : pm.parent) out.push_back(Value::integer(p));
}

std::vector<double> numbersIn(const Data& d)
{
    std::vector<double> v;
    for (const Value& x : d)
        if (const auto c = convert(x, Type::Number); c && c->asNumber()) v.push_back(*c->asNumber());
    return v;
}

std::vector<ON_3dPoint> pointsIn(const Data& d)
{
    std::vector<ON_3dPoint> out;
    for (const Value& v : d) {
        if (const ON_3dPoint* p = v.asPoint()) {
            out.push_back(*p);
            continue;
        }
        const ON_Geometry* g = geometryOf(v);
        if (const ON_Point* p = ON_Point::Cast(g)) out.push_back(p->point);
        else if (const ON_Curve* c = ON_Curve::Cast(g)) {
            const ON_Interval dom = c->Domain();
            const int n = c->IsLinear() ? 24 : 96;
            for (int i = 0; i <= n; ++i) out.push_back(c->PointAt(dom.ParameterAt(double(i) / n)));
        } else if (const ON_PointCloud* pc = ON_PointCloud::Cast(g)) {
            for (int i = 0; i < pc->m_P.Count(); ++i) out.push_back(pc->m_P[i]);
        }
    }
    return out;
}

bool positive(double x, const char* what, std::string& error)
{
    if (std::isfinite(x) && x > 0) return true;
    error = tr("%1 must be more than 0.", std::string(what));
    return false;
}

// Batch 52's sections, to pick from.
Port sectionPort(const char* fallback)
{
    Port p = in("Section", Type::Text, text(fallback));
    p.choices = [] {
        std::vector<std::pair<std::string, std::string>> out;
        for (const char* k : {"round_tube", "square_tube", "rect_tube", "i_beam", "timber_rect", "timber_lath", "concrete_rect", "plate", "cable"}) {
            const st::Section* s = st::sectionNamed(k);
            out.push_back({k, s ? std::string(k) + "  " + s->labelZh : std::string(k)});
        }
        return out;
    };
    return p;
}

// The lines as members of batch 52 (structure::memberMesh): the section's shape, `depth` deep, up along the normals.
Value membersOf(const std::vector<nt::NetLine>& lines, const std::string& section, double depth)
{
    std::vector<st::Member> ms;
    const st::Section* s = st::sectionNamed(section);
    for (const auto& l : lines) {
        st::Member m;
        m.line = l.line;
        m.up = l.up;
        m.section = s ? section : "rect_tube";
        m.depth = depth;
        m.width = depth * (s ? s->width : 1);
        m.what = "net member";
        ms.push_back(std::move(m));
    }
    return meshValue(st::memberMesh(ms));
}

bool sectionIn(const Data& d, std::string& section, std::string& error)
{
    section = words(d);
    if (section.empty()) section = "rect_tube";
    if (!st::sectionNamed(section)) {
        error = tr("Section is one of round_tube, square_tube, rect_tube, i_beam, timber_rect, timber_lath, concrete_rect, plate, cable.");
        return false;
    }
    return true;
}

ON_Color patchColour(int i)
{
    static const ON_Color c[] = {ON_Color(230, 159, 0), ON_Color(86, 180, 233), ON_Color(0, 158, 115), ON_Color(240, 228, 66),
                                 ON_Color(0, 114, 178), ON_Color(213, 94, 0),  ON_Color(204, 121, 167), ON_Color(150, 150, 150)};
    return c[i % 8];
}

void describe(const char* key, const char* text) { addKindDescription(key, text); }

NodeKind meshKind(const char* key, const char* name) { return kind(key, name, "Mesh"); }

std::vector<NodeKind> craftKinds()
{
    std::vector<NodeKind> ks;
    // ---------------------------------------------------------------- part 1: subdivision and ornament
    {
        NodeKind k = meshKind("mesh.butterfly", "Butterfly Subdivision");
        k.inputs = {in("Mesh", Type::Geometry), in("Level", Type::Integer, integer(1))};
        k.outputs = {out("Mesh", Type::Geometry), out("Parents", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            const long long level = integerOf(a.in[1]);
            if (level < 0 || level > 6) return error = tr("Level must be 0 to %1.", 6), false;
            double tris = 0;
            for (const auto& f : pm.f) tris += double(f.size()) - 2;
            if (tris * std::pow(4.0, double(level)) > kMaxFaces)
                return error = tr("Level %1 would make about %2 faces (at most %3): use a lower level.", int(level), (long long)(tris * std::pow(4.0, double(level))), (long long)kMaxFaces), false;
            const PolyMesh r = cr::butterfly(pm, int(level));
            a.out[0].push_back(meshValue(r));
            parentsOut(a.out[1], r);
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "Smooths a mesh into triangles that still pass through every point it had (Butterfly, interpolating): each level four times the faces; faces not triangles are cut into triangles first"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.crystallise", "Crystallise");
        k.inputs = {in("Mesh", Type::Geometry), in("Height", Type::Number, num(1)), in("Inset", Type::Number, num(0.25)),
                    in("Tip", Type::Number, num(0.6)), in("Randomness", Type::Number, num(0.5)), in("Seed", Type::Integer, integer(1)),
                    maybe(whole("Heights", Type::Number))};
        k.outputs = {out("Mesh", Type::Geometry), out("Parents", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            if (pm.f.size() > 200000) return error = tr("The mesh has %1 faces: Crystallise takes at most %2.", (long long)pm.f.size(), 200000), false;
            cr::CrystalOptions o;
            o.height = number(a.in[1]), o.inset = number(a.in[2]), o.tip = number(a.in[3]), o.randomness = number(a.in[4]);
            o.seed = integerOf(a.in[5]);
            if (!finite(o.height, error) || !finite(o.inset, error) || !finite(o.tip, error) || !finite(o.randomness, error)) return false;
            if (o.inset < 0 || o.inset >= 1) return error = tr("Inset must be 0 to less than 1 (a share of the way to the face's centre)."), false;
            std::vector<double> hs = numbersIn(a.in[6]);
            if (hs.empty()) hs = {o.height};
            int bare = 0;
            const PolyMesh r = cr::crystallise(pm, hs, o, &bare);
            a.out[0].push_back(meshValue(r));
            parentsOut(a.out[1], r);
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "A crystal on each face: a foot ring Inset in from its corners, a prism of the face's shape tapering up Height (Heights: one per face) and a pointed Tip (a share of the height); Randomness varies heights and tips and leaves some faces bare, by Seed"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.facet", "Chisel Facets");
        k.inputs = {in("Mesh", Type::Geometry), in("Size", Type::Number, num(1)), in("Depth", Type::Number, num(1)), in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Mesh", Type::Geometry), out("Facets", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            const double size = number(a.in[1]), depth = number(a.in[2]);
            if (!positive(size, "Size", error) || !finite(depth, error)) return false;
            int seeds = 0, levels = 0;
            const PolyMesh r = cr::facet(pm, size, depth, integerOf(a.in[3]), &seeds, &levels);
            if (cr::meanEdge(r) > size / 2.5)
                a.warnings.push_back(tr("The mesh could only be refined so far (%1 faces): the facets are coarse. A larger Size gives crisper facets.", (long long)r.f.size()));
            a.out[0].push_back(meshValue(r));
            a.out[1].push_back(Value::integer(seeds));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "A chiselled or hammered finish: flat facets about Size across, each the surface's tangent plane at a seed, the mesh moved onto the nearest of them (refined first so the facets have points to be flat with); Depth 0..1 blends from the mesh to full facets"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.hair", "Hair");
        k.inputs = {in("Mesh", Type::Geometry), in("Count", Type::Integer, integer(500)), in("Length", Type::Number, num(1)),
                    in("Gravity", Type::Number, num(0.3)), in("Curl", Type::Number, num(0)), in("Randomness", Type::Number, num(0.3)),
                    in("Thickness", Type::Number, num(0)), in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Curves", Type::Geometry), out("Mesh", Type::Geometry)};
        k.outputs[0].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            cr::HairOptions o;
            const long long count = integerOf(a.in[1]);
            if (count < 1 || count > 200000) return error = tr("Count must be 1 to %1.", 200000), false;
            o.count = int(count);
            o.length = number(a.in[2]), o.gravity = number(a.in[3]), o.curl = number(a.in[4]), o.randomness = number(a.in[5]);
            o.seed = integerOf(a.in[7]);
            if (!positive(o.length, "Length", error) || !finite(o.gravity, error) || !finite(o.curl, error) || !finite(o.randomness, error)) return false;
            const double thick = number(a.in[6]);
            const auto strands = cr::hair(pm, o);
            ON_Mesh solid;
            for (const auto& s : strands) {
                a.out[0].push_back(curveValue(s));
                if (thick > 0) {
                    // Tapering to a point.
                    std::vector<double> sc;
                    for (int i = 0; i < s.Count(); ++i) sc.push_back(1.0 - 0.9 * double(i) / std::max(1, s.Count() - 1));
                    cr::sweep(solid, s, {}, cr::roundProfile(thick / 2, 5), false, sc);
                }
            }
            if (solid.m_F.Count()) {
                solid.ComputeFaceNormals();
                solid.ComputeVertexNormals();
                a.out[1].push_back(meshValue(std::move(solid)));
            }
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "Strands grown from the surface: Count of them spread by area, Length long, out along the normal, drooping by Gravity (0 straight out, 1 hanging) and turning Curl times; Thickness above 0 gives them as tapering tubes too"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.pores", "Pores");
        k.inputs = {in("Mesh", Type::Geometry), in("Radius", Type::Number, num(0.1)), in("Depth", Type::Number, num(0.05)),
                    in("Spacing", Type::Number, num(0.3)), in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Mesh", Type::Geometry), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            const double r = number(a.in[1]), d = number(a.in[2]), s = number(a.in[3]);
            if (!positive(r, "Radius", error) || !finite(d, error) || !positive(s, "Spacing", error)) return false;
            int count = 0, levels = 0;
            const PolyMesh m = cr::pores(pm, r, d, s, integerOf(a.in[4]), &count, &levels);
            if (cr::meanEdge(m) > r / 1.5)
                a.warnings.push_back(tr("The mesh could only be refined so far (%1 faces): the pores are coarse. A larger Radius gives rounder pores.", (long long)m.f.size()));
            a.out[0].push_back(meshValue(m));
            a.out[1].push_back(Value::integer(count));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "Round pits Radius across and Depth deep (negative: bumps) at random places about Spacing apart, by Seed: skin, coral, a stippled finish; the mesh is refined first so each pit has points to sink"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.weave", "Weave");
        Port style = in("Style", Type::Text, text("Continuous"));
        style.choices = [] {
            return std::vector<std::pair<std::string, std::string>>{{"Continuous", "Continuous"}, {"Chain", "Chain"}, {"Thatch", "Thatch"}};
        };
        k.inputs = {in("Mesh", Type::Geometry), style, in("Width", Type::Number, num(0)), in("Thickness", Type::Number, num(0)),
                    in("Crossing Lift", Type::Number, num(0)), in("Straws", Type::Integer, integer(12)), in("Length", Type::Number, num(0)),
                    in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Strands", Type::Geometry), out("Mesh", Type::Geometry), out("Strand Family", Type::Integer)};
        k.outputs[0].list = k.outputs[2].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            std::string s = words(a.in[1]);
            for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
            cr::WeaveOptions o;
            if (s == "continuous" || s.empty()) o.style = cr::WeaveStyle::Continuous;
            else if (s == "chain" || s == "chain link" || s == "chainlink") o.style = cr::WeaveStyle::Chain;
            else if (s == "thatch") o.style = cr::WeaveStyle::Thatch;
            else return error = tr("Style is Continuous, Chain or Thatch."), false;
            o.width = number(a.in[2]), o.thickness = number(a.in[3]), o.lift = number(a.in[4]);
            o.straws = int(std::clamp<long long>(integerOf(a.in[5]), 1, 400));
            o.length = number(a.in[6]);
            o.seed = integerOf(a.in[7]);
            if (!finite(o.width, error) || !finite(o.thickness, error) || !finite(o.lift, error) || !finite(o.length, error)) return false;
            const double many = o.style == cr::WeaveStyle::Thatch ? double(pm.f.size()) * o.straws : double(pm.f.size()) * 3;
            if (many > 300000) return error = tr("That would make about %1 strands (at most %2): use a coarser mesh or fewer straws.", (long long)many, 300000), false;
            const cr::WeaveResult r = cr::weave(pm, o);
            if (r.strands.empty()) {
                error = o.style == cr::WeaveStyle::Continuous ? tr("Continuous weaving needs quads (Quadrangulate or Quad Remesh the mesh first).")
                                                              : tr("Nothing to weave on this mesh.");
                return false;
            }
            if (r.clashes) a.warnings.push_back(tr("%1 faces could not alternate over and under (an odd ring of quads round a point).", r.clashes));
            if (r.stopped) a.warnings.push_back(tr("%1 strands stop at faces that are not quads.", r.stopped));
            for (size_t i = 0; i < r.strands.size(); ++i) {
                a.out[0].push_back(curveValue(r.strands[i]));
                a.out[2].push_back(Value::integer(r.family[i]));
            }
            if (r.solid.m_F.Count()) a.out[1].push_back(meshValue(r.solid));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "Weaving over a mesh. Continuous: ribbons Width wide and Thickness thick through the middles of each quad's opposite sides, two ways, over and under each other by Crossing Lift, closing where they come round. Chain: chain mail, a ring in each face and a standing ring across each inner edge linking the two. Thatch: Straws a face, Length long, laid down the slope and overlapping. 0 takes a size from the mesh"));
        ks.push_back(std::move(k));
    }
    // ---------------------------------------------------------------- part 3: unfolding for making
    {
        NodeKind k = meshKind("mesh.unfold", "Unfold for Making");
        k.inputs = {in("Mesh", Type::Geometry),      in("Max Angle", Type::Number, num(25)), in("Max Faces", Type::Integer, integer(0)),
                    maybe(whole("Weights", Type::Number)), in("Tab Width", Type::Number, num(0)),   in("Spacing", Type::Number, num(0)),
                    in("Sheet Width", Type::Number, num(0))};
        k.outputs = {out("Flat Pieces", Type::Geometry), out("Cuts", Type::Geometry),    out("Mountain Folds", Type::Geometry), out("Valley Folds", Type::Geometry),
                     out("Tabs", Type::Geometry),   out("Labels", Type::Geometry),  out("Patches", Type::Geometry),        out("Piece of Face", Type::Integer),
                     out("Report", Type::Text)};
        for (int i = 0; i < 8; ++i) k.outputs[size_t(i)].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            if (pm.f.size() > 50000) return error = tr("The mesh has %1 faces: Unfold for Making takes at most %2 (reduce it first).", (long long)pm.f.size(), 50000), false;
            cr::UnfoldOptions o;
            o.maxAngle = number(a.in[1]);
            o.maxFaces = int(std::max<long long>(0, integerOf(a.in[2])));
            o.weights = numbersIn(a.in[3]);
            o.tab = number(a.in[4]), o.spacing = number(a.in[5]), o.sheetWidth = number(a.in[6]);
            if (!finite(o.maxAngle, error) || !finite(o.tab, error) || !finite(o.spacing, error) || !finite(o.sheetWidth, error)) return false;
            if (o.maxAngle <= 0) return error = tr("Max Angle must be more than 0 degrees."), false;
            if (!o.weights.empty()) {
                double lo = ON_DBL_MAX, hi = -ON_DBL_MAX;
                for (double w : o.weights) lo = std::min(lo, w), hi = std::max(hi, w);
                o.weightScale = hi > lo ? 90.0 / (hi - lo) : 1;  // the whole range of weights counts as a right angle
            }
            const auto t0 = std::chrono::steady_clock::now();
            const cr::UnfoldResult r = cr::unfold(pm, o);
            if (r.pieces.empty()) return error = r.why.empty() ? tr("The mesh could not be unfolded.") : tr(r.why.c_str()), false;
            double stretch = 0;
            for (size_t p = 0; p < r.pieces.size(); ++p) {
                const auto& pc = r.pieces[p];
                a.out[0].push_back(meshValue(pc.flat));
                for (const auto& l : pc.outline) a.out[1].push_back(curveValue(l));
                for (size_t i = 0; i < pc.folds.size(); ++i)
                    a.out[pc.mountain[i] ? 2 : 3].push_back(geometry(std::make_unique<ON_LineCurve>(pc.folds[i])));
                for (const auto& l : pc.tabs) a.out[4].push_back(curveValue(l));
                for (const auto& [at, label] : pc.labels) {
                    auto d = std::make_unique<ON_TextDot>();
                    d->SetCenterPoint(at);
                    d->SetPrimaryText(ON_wString(label.c_str()));
                    a.out[5].push_back(geometry(std::move(d)));
                }
                PolyMesh patch;
                patch.v = pm.v;
                for (int f : pc.faces) patch.f.push_back(pm.f[size_t(f)]);
                patch.resetParents();
                patch.compact();
                auto m = std::make_unique<ON_Mesh>(meshFromPoly(patch));
                display::setColour(*m, patchColour(int(p)));
                a.out[6].push_back(geometry(std::move(m)));
                stretch = std::max(stretch, pc.stretch);
            }
            for (int p : r.pieceOf) a.out[7].push_back(Value::integer(p));
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            a.out[8].push_back(Value::text(tr("%1 pieces, %2 cut edges numbered on both sides (%3 without a tab: glue them edge to edge), %4 faces moved to other pieces so none overlaps itself, largest opening inside a piece %5; %6 ms.",
                                              (long long)r.pieces.size(), r.cuts, r.tabless, r.overlaps, fmt(stretch), fmt(ms))));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "Splits a mesh into pieces that each unfold flat in one piece (grown from the flattest places, a face joining across its least folded edge while it turns at most Max Angle from the piece's first face, Max Faces is not passed and nothing overlaps; Weights, one per face, keep faces of like weight together), unfolded without stretching, glue tabs Tab Width wide on one side of each cut edge and the same number on both sides, laid out in rows Spacing apart. Cuts are what is cut (for Lay Out Flat or Make Ready's Cut), the folds for scoring, Patches the pieces coloured on the mesh"));
        ks.push_back(std::move(k));
    }
    // ---------------------------------------------------------------- part 4: n-gons and lattices
    {
        NodeKind k = meshKind("mesh.planarize", "Planarize Faces");
        k.inputs = {in("Mesh", Type::Geometry), in("Iterations", Type::Integer, integer(500)), in("Closeness", Type::Number, num(0.02)),
                    in("Fix Borders", Type::Boolean, boolean(false)), in("Tolerance", Type::Number, num(0))};
        k.outputs = {out("Mesh", Type::Geometry), out("Worst", Type::Number), out("Planarity", Type::Number), out("Iterations", Type::Integer)};
        k.outputs[2].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            const long long it = integerOf(a.in[1]);
            if (it < 0 || it > 100000) return error = tr("Iterations must be 0 to %1.", 100000), false;
            const double close = number(a.in[2]);
            double tol = number(a.in[4]);
            if (!finite(close, error) || !finite(tol, error)) return false;
            if (tol <= 0) tol = std::max(tolerance(a.ctx) * 0.1, 1e-9);
            cr::PlanarizeReport rep;
            const PolyMesh r = cr::planarize(pm, int(it), close, yes(a.in[3]), tol, &rep);
            a.out[0].push_back(meshValue(r));
            a.out[1].push_back(Value::number(rep.worst));
            for (double d : rep.perFace) a.out[2].push_back(Value::number(d));
            a.out[3].push_back(Value::integer(rep.iterations));
            if (rep.worst > tol) a.warnings.push_back(tr("Faces are flat to %1 after %2 iterations (from %3); more iterations or less Closeness flatten them further.", fmt(rep.worst), rep.iterations, fmt(rep.worstBefore)));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "Makes every face flat, whatever its number of corners (the hexagons of a dual mesh, say): each round every face's best plane is found and its corners put on it, each point going to the average, pulled back towards where it was by Closeness; Fix Borders keeps the open edges' points. Worst and Planarity are the largest distance of a corner from its face's plane"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.lattice_between", "Lattice Between");
        Port pat = in("Pattern", Type::Text, text("Crossed"));
        pat.choices = [] {
            return std::vector<std::pair<std::string, std::string>>{{"Vertical", "Vertical"}, {"Crossed", "Crossed"}, {"Pyramid", "Pyramid"}, {"Octet", "Octet"}};
        };
        k.inputs = {in("Mesh A", Type::Geometry), in("Mesh B", Type::Geometry), in("Cell Layers", Type::Integer, integer(1)), pat, in("Radius", Type::Number, num(0))};
        k.outputs = {out("Struts", Type::Geometry), out("Nodes", Type::Point), out("Mesh", Type::Geometry)};
        k.outputs[0].list = k.outputs[1].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh A, B;
            if (!meshIn(a, 0, A, error, "Mesh A") || !meshIn(a, 1, B, error, "Mesh B")) return false;
            const long long layers = integerOf(a.in[2]);
            if (layers < 1 || layers > 64) return error = tr("Cell Layers must be 1 to %1.", 64), false;
            std::string s = words(a.in[3]);
            for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
            cr::LatticePattern p;
            if (s == "vertical") p = cr::LatticePattern::Vertical;
            else if (s == "cross" || s == "crossed" || s.empty()) p = cr::LatticePattern::Cross;
            else if (s == "pyramid") p = cr::LatticePattern::Pyramid;
            else if (s == "octet") p = cr::LatticePattern::Octet;
            else return error = tr("Pattern is Vertical, Crossed, Pyramid or Octet."), false;
            const double r = number(a.in[4]);
            if (!finite(r, error)) return false;
            if (double(A.v.size()) * double(layers) > 400000) return error = tr("That would make more than %1 nodes: use fewer layers or a coarser mesh.", 400000), false;
            const cr::LatticeResult res = cr::latticeBetween(A, B, int(layers), p, std::max(0.0, r));
            if (!res.matched) a.warnings.push_back(tr("Mesh B does not have Mesh A's points: each point of A is tied to B's nearest point."));
            for (const ON_Line& l : res.struts) a.out[0].push_back(geometry(std::make_unique<ON_LineCurve>(l)));
            for (const ON_3dPoint& q : res.nodes) a.out[1].push_back(Value::point(q));
            if (res.solid.m_F.Count()) a.out[2].push_back(meshValue(res.solid));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "A lattice in the space between two meshes (a skin and its inner skin): Cell Layers of cells through the thickness, each a face's shape; Vertical: edges and posts; Crossed: an X in each side; Pyramid: the face's centre half way up tied to its corners above and below; Octet: both. Meshes with the same points pair point by point, others by nearest point; Radius above 0 gives the struts as tubes with balls at the nodes"));
        ks.push_back(std::move(k));
    }
    // ---------------------------------------------------------------- paths on meshes
    {
        NodeKind k = meshKind("mesh.shortest_path", "Shortest Path on Mesh");
        k.inputs = {in("Mesh", Type::Geometry), in("Start", Type::Point, point(0, 0, 0)), in("End", Type::Point, point(1, 1, 0))};
        k.outputs = {out("Path", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            if (pm.f.size() > 400000) return error = tr("The mesh has %1 faces: Shortest Path on Mesh takes at most %2.", (long long)pm.f.size(), 400000), false;
            const nt::PathResult r = nt::shortestPath(pm, pointOf(a.in[1]), pointOf(a.in[2]));
            if (!r.ok) return error = tr(r.why.c_str()), false;
            a.out[0].push_back(curveValue(r.path.line));
            a.out[1].push_back(Value::number(r.length));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "The shortest path along the surface of a mesh between the places nearest Start and End (a geodesic: straight across each face), as a polyline, and its length. For a surface, Geodesic does the same"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.geodesic_rays", "Straightest Geodesics");
        k.inputs = {in("Mesh", Type::Geometry), whole("Points", Type::Point), maybe(whole("Directions", Type::Vector)), in("Length", Type::Number, num(10))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.outputs[0].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            const std::vector<ON_3dPoint> pts = pointsIn(a.in[1]);
            if (pts.empty()) return error = tr("Points takes the points the geodesics start from."), false;
            std::vector<ON_3dVector> dirs;
            for (const Value& v : a.in[2])
                if (const ON_3dVector* d = v.asVector()) dirs.push_back(*d);
            if (dirs.empty()) dirs.push_back(ON_3dVector::XAxis);
            const double L = number(a.in[3]);
            if (!positive(L, "Length", error)) return false;
            if (pts.size() > 5000) return error = tr("At most %1 points.", 5000), false;
            for (const auto& l : nt::geodesicRays(pm, pts, dirs, L)) a.out[0].push_back(curveValue(l.line));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "Geodesics that go straight on over a mesh: from the place nearest each point, along its direction (Directions: one per point or one for all, laid on the face), straight across each face and on over each edge as if the faces were unfolded flat, Length long or to an open edge; laths of a geodesic grid shell"));
        ks.push_back(std::move(k));
    }
    // ---------------------------------------------------------------- part 2: structural nets
    {
        NodeKind k = kind("struct.reciprocal", "Reciprocal Frame", "Structure");
        k.inputs = {in("Mesh", Type::Geometry), in("Engagement", Type::Number, num(0.2)), in("Diameter", Type::Number, num(0)),
                    in("Clockwise", Type::Boolean, boolean(false)), sectionPort("round_tube")};
        k.outputs = {out("Bar Lines", Type::Geometry), out("Contacts", Type::Point), out("Members", Type::Geometry), out("Fans", Type::Integer)};
        k.outputs[0].list = k.outputs[1].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshIn(a, 0, pm, error)) return false;
            if (pm.f.size() > 100000) return error = tr("The mesh has %1 faces: Reciprocal Frame takes at most %2.", (long long)pm.f.size(), 100000), false;
            const double eng = number(a.in[1]);
            double dia = number(a.in[2]);
            if (!finite(eng, error) || !finite(dia, error)) return false;
            if (eng <= 0 || eng > 0.45) return error = tr("Engagement must be more than 0 and at most 0.45 (a share of the next bar's length)."), false;
            if (dia <= 0) dia = 0.06 * cr::meanEdge(pm);
            std::string section;
            if (!sectionIn(a.in[4], section, error)) return false;
            const nt::ReciprocalResult r = nt::reciprocal(pm, eng, dia, yes(a.in[3]));
            for (const auto& b : r.bars) a.out[0].push_back(curveValue(b.line));
            for (const auto& c : r.contacts) a.out[1].push_back(Value::point(c));
            a.out[2].push_back(membersOf(r.bars, section, dia));
            a.out[3].push_back(Value::integer(r.fans));
            if (r.moved > 1e-3 * dia) a.warnings.push_back(tr("The bars did not settle (the last round still moved them %1): a smaller Engagement settles sooner.", fmt(r.moved)));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "A reciprocal frame (a nexorade) on a mesh: each edge a bar, and round each point the bars rest on one another in turn, each end on the next bar at Engagement of its length from the point, Diameter above it so they touch (0: from the mesh); Clockwise turns the fans the other way. Members are the bars as batch 52's Section; Contacts where they bear"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("struct.chebyshev", "Chebyshev Net", "Structure");
        k.inputs = {in("Surface", Type::Geometry), in("Start", Type::Point, point(0, 0, 0)), in("Angle", Type::Number, num(45)),
                    in("Between", Type::Number, num(90)), in("Length", Type::Number, num(1)), in("Count", Type::Integer, integer(40)),
                    sectionPort("timber_lath"), in("Depth", Type::Number, num(0))};
        k.outputs = {out("Warps", Type::Geometry), out("Wefts", Type::Geometry), out("Nodes", Type::Point), out("Mesh", Type::Geometry),
                     out("Members", Type::Geometry), out("Min Angle", Type::Number), out("Max Angle", Type::Number)};
        k.outputs[0].list = k.outputs[1].list = k.outputs[2].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_3dPoint start = pointOf(a.in[1]);
            const ON_BrepFace* f = faceIn(a, 0, keep, &start, error);
            if (!f) return false;
            nt::ChebyshevOptions o;
            o.start = start;
            o.angle = number(a.in[2]), o.between = number(a.in[3]), o.length = number(a.in[4]);
            const long long count = integerOf(a.in[5]);
            if (!finite(o.angle, error) || !finite(o.between, error) || !positive(o.length, "Length", error)) return false;
            if (count < 1 || count > 400) return error = tr("Count must be 1 to %1.", 400), false;
            if (o.between <= 1 || o.between >= 179) return error = tr("Between must be more than 1 and less than 179 degrees."), false;
            o.count = int(count);
            std::string section;
            if (!sectionIn(a.in[6], section, error)) return false;
            double depth = number(a.in[7]);
            if (!finite(depth, error)) return false;
            if (depth <= 0) depth = 0.08 * o.length;
            const auto t0 = std::chrono::steady_clock::now();
            const nt::ChebyshevResult r = nt::chebyshev(*f, o);
            if (!r.why.empty()) return error = tr(r.why.c_str()), false;
            if (r.mesh.f.empty()) return error = tr("The net found no cell on the surface: a shorter Length or another Start."), false;
            for (const auto& l : r.warps) a.out[0].push_back(curveValue(l.line));
            for (const auto& l : r.wefts) a.out[1].push_back(curveValue(l.line));
            for (const auto& q : r.nodes) a.out[2].push_back(Value::point(q));
            a.out[3].push_back(meshValue(r.mesh));
            std::vector<nt::NetLine> all = r.warps;
            all.insert(all.end(), r.wefts.begin(), r.wefts.end());
            a.out[4].push_back(membersOf(all, section, depth));
            a.out[5].push_back(Value::number(r.minAngle));
            a.out[6].push_back(Value::number(r.maxAngle));
            if (r.minAngle < 25) a.warnings.push_back(tr("The net shears down to %1 degrees between bars: woven or lath nets lock up below about 25-30; another Angle or Start spreads it more evenly.", fmt(r.minAngle)));
            (void)t0;
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "A Chebyshev net on a surface: every bar Length long, the net of a woven or lath grid shell (it shears, so its angles change). From Start, two lines of bars at Angle from the surface's u direction and Between each other, then each further node where circles round its two known neighbours meet on the surface, Count steps each way at most. Members are the laths as batch 52's Section, Depth deep; Min Angle and Max Angle the shear"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("struct.stress_lines", "Stress Lines", "Structure");
        k.inputs = {in("Surface", Type::Geometry), maybe(whole("Supports", Type::Geometry)), in("Spacing", Type::Number, num(0)),
                    in("Resolution", Type::Integer, integer(64)), sectionPort("plate"), in("Depth", Type::Number, num(0))};
        k.outputs = {out("First Lines", Type::Geometry), out("Second Lines", Type::Geometry), out("Members", Type::Geometry)};
        k.outputs[0].list = k.outputs[1].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, nullptr, error);
            if (!f) return false;
            nt::StressOptions o;
            o.supports = pointsIn(a.in[1]);
            o.spacing = number(a.in[2]);
            const long long res = integerOf(a.in[3]);
            if (!finite(o.spacing, error)) return false;
            if (res < 8 || res > 256) return error = tr("Resolution must be 8 to %1.", 256), false;
            o.resolution = int(res);
            std::string section;
            if (!sectionIn(a.in[4], section, error)) return false;
            double depth = number(a.in[5]);
            if (!finite(depth, error)) return false;
            const nt::StressResult r = nt::stressLines(*f, o);
            if (!r.why.empty()) return error = tr(r.why.c_str()), false;
            for (const auto& l : r.first) a.out[0].push_back(curveValue(l.line));
            for (const auto& l : r.second) a.out[1].push_back(curveValue(l.line));
            if (depth <= 0) {
                double len = 0;
                int n = 0;
                for (const auto& l : r.first) len += l.line.Length(), ++n;
                depth = n ? 0.04 * len / n : 0.1;
            }
            std::vector<nt::NetLine> all = r.first;
            all.insert(all.end(), r.second.begin(), r.second.end());
            // Ribs hang under the slab: their depth turned against the surface's normal.
            for (auto& l : all)
                for (auto& u : l.up) u = -u;
            a.out[2].push_back(membersOf(all, section, depth));
            return true;
        };
        describe(k.key.c_str(), QT_TRANSLATE_NOOP("DNURBS", "Lines along the principal bending directions of a slab under an even load (the way Nervi's ribs run), held at Supports (points or curves; none: along all its edges): a fast approximation from the plate's deflection on a grid of Resolution, lines about Spacing apart (0: an eighth of its size). Members are ribs as batch 52's Section (plate: hanging under the slab), Depth deep. For the look and the layout of ribs, not an analysis"));
        ks.push_back(std::move(k));
    }
    return ks;
}

const bool added = addKindSource([] { return craftKinds(); });

}  // namespace

// The words the 72G nodes' names and ports use (for tools/i18n; the editor translates each).
const std::vector<std::string>& meshCraftWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Butterfly Subdivision"), QT_TRANSLATE_NOOP("DNURBS", "Crystallise"),        QT_TRANSLATE_NOOP("DNURBS", "Chisel Facets"),
        QT_TRANSLATE_NOOP("DNURBS", "Hair"),                  QT_TRANSLATE_NOOP("DNURBS", "Pores"),              QT_TRANSLATE_NOOP("DNURBS", "Weave"),
        QT_TRANSLATE_NOOP("DNURBS", "Unfold for Making"),     QT_TRANSLATE_NOOP("DNURBS", "Planarize Faces"),    QT_TRANSLATE_NOOP("DNURBS", "Lattice Between"),
        QT_TRANSLATE_NOOP("DNURBS", "Shortest Path on Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Straightest Geodesics"), QT_TRANSLATE_NOOP("DNURBS", "Reciprocal Frame"),
        QT_TRANSLATE_NOOP("DNURBS", "Chebyshev Net"),         QT_TRANSLATE_NOOP("DNURBS", "Stress Lines"),       QT_TRANSLATE_NOOP("DNURBS", "Inset"),
        QT_TRANSLATE_NOOP("DNURBS", "Tip"),                   QT_TRANSLATE_NOOP("DNURBS", "Randomness"),         QT_TRANSLATE_NOOP("DNURBS", "Heights"),
        QT_TRANSLATE_NOOP("DNURBS", "Facets"),                QT_TRANSLATE_NOOP("DNURBS", "Gravity"),            QT_TRANSLATE_NOOP("DNURBS", "Curl"),
        QT_TRANSLATE_NOOP("DNURBS", "Thickness"),             QT_TRANSLATE_NOOP("DNURBS", "Crossing Lift"),               QT_TRANSLATE_NOOP("DNURBS", "Straws"),
        QT_TRANSLATE_NOOP("DNURBS", "Strands"),               QT_TRANSLATE_NOOP("DNURBS", "Strand Family"),             QT_TRANSLATE_NOOP("DNURBS", "Max Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Max Faces"),             QT_TRANSLATE_NOOP("DNURBS", "Weights"),            QT_TRANSLATE_NOOP("DNURBS", "Tab Width"),
        QT_TRANSLATE_NOOP("DNURBS", "Sheet Width"),           QT_TRANSLATE_NOOP("DNURBS", "Flat Pieces"),             QT_TRANSLATE_NOOP("DNURBS", "Cuts"),
        QT_TRANSLATE_NOOP("DNURBS", "Mountain Folds"),        QT_TRANSLATE_NOOP("DNURBS", "Valley Folds"),       QT_TRANSLATE_NOOP("DNURBS", "Tabs"),
        QT_TRANSLATE_NOOP("DNURBS", "Labels"),                QT_TRANSLATE_NOOP("DNURBS", "Patches"),            QT_TRANSLATE_NOOP("DNURBS", "Piece of Face"),
        QT_TRANSLATE_NOOP("DNURBS", "Closeness"),             QT_TRANSLATE_NOOP("DNURBS", "Fix Borders"),        QT_TRANSLATE_NOOP("DNURBS", "Worst"),
        QT_TRANSLATE_NOOP("DNURBS", "Planarity"),             QT_TRANSLATE_NOOP("DNURBS", "Mesh A"),             QT_TRANSLATE_NOOP("DNURBS", "Mesh B"),
        QT_TRANSLATE_NOOP("DNURBS", "Cell Layers"),                QT_TRANSLATE_NOOP("DNURBS", "Pattern"),            QT_TRANSLATE_NOOP("DNURBS", "Struts"),
        QT_TRANSLATE_NOOP("DNURBS", "Nodes"),                 QT_TRANSLATE_NOOP("DNURBS", "Path"),               QT_TRANSLATE_NOOP("DNURBS", "Directions"),
        QT_TRANSLATE_NOOP("DNURBS", "Engagement"),            QT_TRANSLATE_NOOP("DNURBS", "Diameter"),           QT_TRANSLATE_NOOP("DNURBS", "Clockwise"),
        QT_TRANSLATE_NOOP("DNURBS", "Section"),               QT_TRANSLATE_NOOP("DNURBS", "Bar Lines"),               QT_TRANSLATE_NOOP("DNURBS", "Contacts"),
        QT_TRANSLATE_NOOP("DNURBS", "Members"),               QT_TRANSLATE_NOOP("DNURBS", "Fans"),               QT_TRANSLATE_NOOP("DNURBS", "Between"),
        QT_TRANSLATE_NOOP("DNURBS", "Warps"),                 QT_TRANSLATE_NOOP("DNURBS", "Wefts"),              QT_TRANSLATE_NOOP("DNURBS", "Min Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Max Angle"),             QT_TRANSLATE_NOOP("DNURBS", "Resolution"),         QT_TRANSLATE_NOOP("DNURBS", "First Lines"),
        QT_TRANSLATE_NOOP("DNURBS", "Second Lines"),                QT_TRANSLATE_NOOP("DNURBS", "Depth"),              QT_TRANSLATE_NOOP("DNURBS", "Continuous"),
        QT_TRANSLATE_NOOP("DNURBS", "Chain"),                 QT_TRANSLATE_NOOP("DNURBS", "Thatch"),             QT_TRANSLATE_NOOP("DNURBS", "Vertical"),
        QT_TRANSLATE_NOOP("DNURBS", "Crossed"),                 QT_TRANSLATE_NOOP("DNURBS", "Pyramid"),            QT_TRANSLATE_NOOP("DNURBS", "Octet"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
