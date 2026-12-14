// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72E (docs/commands/batch72_node_ecosystem.md, 72E 折纸和可展结构): the Origami nodes. Patterns (Miura-ori,
// Yoshimura, Waterbomb, Diagonal Grid), Crease Mesh (mountain and valley chosen, the checks), Fold (a fold amount from
// flat to folded, with the 72D goals solver), and the making: Thick Panels, Crease Hinges, Unfold Drawing (its panels
// go on to Lay Out Flat). The work is in Origami.h; this file reads the inputs. Added with addKindSource (a new
// category, Origami).
#include <algorithm>
#include <cmath>

#include "core/SubD.h"
#include "core/Tr.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Origami.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace og = dn::nodes::origami;
namespace ph = dn::nodes::physics;

using Choices = std::vector<std::pair<std::string, std::string>>;

const ON_Color kMountain(214, 60, 50), kValley(40, 110, 220), kFacet(150, 150, 150), kOutline(30, 30, 30), kTab(200, 150, 40);

Value lineValue(const ON_Line& l, const ON_Color& c)
{
    auto g = std::make_unique<ON_LineCurve>(l);
    display::setColour(*g, c);
    return geometry(std::move(g));
}

Value polylineValue(const ON_Polyline& pl, const ON_Color& c)
{
    auto g = std::make_unique<ON_PolylineCurve>(pl);
    display::setColour(*g, c);
    return geometry(std::move(g));
}

std::vector<ON_Line> linesIn(const Data& d)
{
    std::vector<ON_Line> out;
    for (const Value& v : d) {
        const ON_Geometry* g = geometryOf(v);
        const ON_Curve* c = ON_Curve::Cast(g);
        if (!c) continue;
        ON_Polyline pl;
        if (c->IsPolyline(&pl) >= 2) {
            for (int i = 0; i + 1 < pl.Count(); ++i) out.push_back(ON_Line(pl[i], pl[i + 1]));
        } else
            out.push_back(ON_Line(c->PointAtStart(), c->PointAtEnd()));
    }
    return out;
}

std::shared_ptr<const ON_Mesh> meshIn(const Data& d)
{
    if (d.empty()) return nullptr;
    const auto* g = d[0].asGeometry();
    if (!g || !*g) return nullptr;
    auto m = dn::meshOfObject(*g);
    if (m) return m;
    std::shared_ptr<const ON_Brep> keep;
    if (const ON_Brep* b = brepOf(d, keep)) {
        // A flat surface or polysurface: its faces as panels (a quad per face when it has four corners).
        auto out = std::make_shared<ON_Mesh>();
        for (int f = 0; f < b->m_F.Count(); ++f) {
            const ON_BrepLoop* loop = b->m_F[f].OuterLoop();
            if (!loop) return nullptr;
            std::vector<ON_3dPoint> corner;
            for (int t = 0; t < loop->m_ti.Count(); ++t) {
                const ON_BrepTrim& tr = b->m_T[loop->m_ti[t]];
                if (tr.m_vi[0] >= 0) corner.push_back(b->m_V[tr.m_vi[0]].point);
            }
            if (corner.size() < 3 || corner.size() > 4) return nullptr;
            const int base = out->m_V.Count();
            for (const ON_3dPoint& p : corner) out->SetVertex(out->m_V.Count(), p);
            if (corner.size() == 3) out->SetTriangle(out->m_F.Count(), base, base + 1, base + 2);
            else out->SetQuad(out->m_F.Count(), base, base + 1, base + 2, base + 3);
        }
        out->CombineIdenticalVertices();
        out->ComputeFaceNormals();
        return out;
    }
    return nullptr;
}

// The Mesh, Mountain, Valley, Facets and Flip inputs from `first` on.
bool readPattern(RunArgs& a, size_t first, og::Pattern& p, std::string& error)
{
    auto m = meshIn(a.in[first]);
    if (!m || m->m_F.Count() == 0) return error = tr("Mesh takes a crease pattern (a flat mesh: its faces the panels) or a folded mesh."), false;
    std::string why;
    if (!og::makePattern(*m, linesIn(a.in[first + 1]), linesIn(a.in[first + 2]), linesIn(a.in[first + 3]), yes(a.in[first + 4]), tolerance(a.ctx), p, why))
        return error = tr("The mesh cannot be a crease pattern: %1.", why), false;
    for (const std::string& w : p.warnings) a.warnings.push_back(w);
    return true;
}

std::vector<Port> patternInputs()
{
    return {in("Mesh", Type::Geometry), maybe(whole("Mountain", Type::Geometry)), maybe(whole("Valley", Type::Geometry)),
            maybe(whole("Facets", Type::Geometry)), in("Flip", Type::Boolean, boolean(false))};
}

bool creaseType(og::Type t) { return t == og::Type::Mountain || t == og::Type::Valley; }

// The pattern's lines by type, at `pts` (local) taken to the world by `x`.
void putLines(const og::Pattern& p, const std::vector<ON_3dPoint>& pts, const ON_Xform& x, Data& mountain, Data& valley, Data* facets)
{
    for (const og::Edge& e : p.edges) {
        if (e.right < 0) continue;
        const ON_Line l(x * pts[size_t(e.a)], x * pts[size_t(e.b)]);
        if (e.type == og::Type::Mountain) mountain.push_back(lineValue(l, kMountain));
        else if (e.type == og::Type::Valley) valley.push_back(lineValue(l, kValley));
        else if (facets) facets->push_back(lineValue(l, kFacet));
    }
}

// ---- the patterns
NodeKind patternKind(const char* key, const char* name, std::vector<Port> inputs, og::Sheet (*make)(const std::vector<Data>&, std::string&))
{
    NodeKind k = kind(key, name, "Origami");
    inputs.push_back(in("Plane", Type::Plane, plane(ON_Plane::World_xy)));
    k.inputs = std::move(inputs);
    k.outputs = {out("Mesh", Type::Geometry), out("Mountain", Type::Geometry), out("Valley", Type::Geometry), out("Facets", Type::Geometry)};
    for (size_t i = 1; i < 4; ++i) k.outputs[i].list = true;
    k.run = [make](RunArgs& a, std::string& error) {
        og::Sheet s = make(a.in, error);
        if (!error.empty()) return false;
        og::Pattern p;
        std::vector<ON_Line> facets = s.facet;
        facets.insert(facets.end(), s.panel.begin(), s.panel.end());
        std::string why;
        if (!og::makePattern(s.mesh, s.mountain, s.valley, facets, false, 1e-9, p, why)) return error = why, false;
        for (const std::string& w : p.warnings) a.warnings.push_back(w);
        ON_Xform x;
        x.Rotation(ON_Plane::World_xy, planeOf(a.in.back()));
        auto m = std::make_unique<ON_Mesh>(s.mesh);
        m->Transform(x);
        m->ComputeFaceNormals();
        m->ComputeVertexNormals();
        a.out[0].push_back(geometry(std::move(m)));
        putLines(p, p.pts, x * p.toWorld, a.out[1], a.out[2], &a.out[3]);
        return true;
    };
    return k;
}

bool countsOk(long long nx, long long ny, std::string& error)
{
    if (nx < 1 || ny < 1 || nx > 200 || ny > 200) return error = tr("Columns and Rows take whole numbers from 1 to 200."), false;
    return true;
}

bool sizesOk(std::initializer_list<double> s, std::string& error)
{
    for (double d : s)
        if (!std::isfinite(d) || d <= 0) return error = tr("The sizes must be more than 0."), false;
    return true;
}

og::Sheet makeMiura(const std::vector<Data>& in, std::string& error)
{
    const long long nx = integerOf(in[0]), ny = integerOf(in[1]);
    const double w = number(in[2]), h = number(in[3]), ang = number(in[4]);
    if (!countsOk(nx, ny, error) || !sizesOk({w, h}, error)) return {};
    if (!(ang > 1 && ang < 89.9)) return error = tr("Angle takes degrees between 1 and 89.9 (90 is a plain grid, which does not fold rigidly)."), og::Sheet{};
    return og::miura(int(nx), int(ny), w, h, ang * ON_PI / 180);
}

og::Sheet makeYoshimura(const std::vector<Data>& in, std::string& error)
{
    const long long nx = integerOf(in[0]), ny = integerOf(in[1]);
    const double w = number(in[2]), h = number(in[3]);
    if (!countsOk(nx, ny, error) || !sizesOk({w, h}, error)) return {};
    return og::yoshimura(int(nx), int(ny), w, h);
}

og::Sheet makeWaterbomb(const std::vector<Data>& in, std::string& error)
{
    const long long nx = integerOf(in[0]), ny = integerOf(in[1]);
    const double w = number(in[2]), h = number(in[3]);
    if (!countsOk(nx, ny, error) || !sizesOk({w, h}, error)) return {};
    return og::waterbomb(int(nx), int(ny), w, h);
}

og::Sheet makeDiagonalGrid(const std::vector<Data>& in, std::string& error)
{
    const long long n = integerOf(in[0]);
    const double size = number(in[1]);
    if (n < 1 || n > 100) return error = tr("Rings takes a whole number from 1 to 100."), og::Sheet{};
    if (!sizesOk({size}, error)) return {};
    return og::diagonalGrid(int(n), size);
}

void describe(const char* key, const char* text) { addKindDescription(key, text); }

std::vector<NodeKind> origamiKinds()
{
    std::vector<NodeKind> ks;
    ks.push_back(patternKind("fold.miura", "Miura-ori",
                             {in("Columns", Type::Integer, integer(6)), in("Rows", Type::Integer, integer(6)), in("Width", Type::Number, num(10)),
                              in("Height", Type::Number, num(10)), in("Angle", Type::Number, num(70))},
                             &makeMiura));
    describe("fold.miura", QT_TRANSLATE_NOOP("DNURBS", "A Miura-ori crease pattern: Columns × Rows parallelograms (sides Width along X and Height at Angle degrees), zigzag columns alternating mountain and valley; it folds rigidly in one motion (fold it with Fold)"));
    ks.push_back(patternKind("fold.yoshimura", "Yoshimura",
                             {in("Columns", Type::Integer, integer(8)), in("Rows", Type::Integer, integer(4)), in("Width", Type::Number, num(10)),
                              in("Height", Type::Number, num(8))},
                             &makeYoshimura));
    describe("fold.yoshimura", QT_TRANSLATE_NOOP("DNURBS", "A Yoshimura crease pattern: rows of triangles (Width wide, rows Height apart, every other row offset by half), the rows valley and the diagonals mountain: the diamond buckling of a cylinder (Fold with Wrap rolls it into a tube, a lampshade)"));
    ks.push_back(patternKind("fold.waterbomb", "Waterbomb",
                             {in("Columns", Type::Integer, integer(6)), in("Rows", Type::Integer, integer(6)), in("Width", Type::Number, num(10)),
                              in("Height", Type::Number, num(5))},
                             &makeWaterbomb));
    describe("fold.waterbomb", QT_TRANSLATE_NOOP("DNURBS", "A waterbomb tessellation: cells Width × Height, each with two valley diagonals and a mountain middle line (a waterbomb base), every other row offset by half; the lines between rows are chosen by Maekawa's rule"));
    ks.push_back(patternKind("fold.diagrid", "Diagonal Grid", {in("Rings", Type::Integer, integer(6)), in("Size", Type::Number, num(100))}, &makeDiagonalGrid));
    describe("fold.diagrid", QT_TRANSLATE_NOOP("DNURBS", "A diagonal grid (a pleated hypar): concentric squares alternating mountain and valley across a square of Size, its diagonals chosen by Maekawa's rule, each ring's trapezoids cut by a bendable facet: it folds into a saddle"));

    {
        NodeKind k = kind("fold.crease", "Crease Mesh", "Origami");
        k.inputs = patternInputs();
        k.inputs.push_back(in("Max Fold", Type::Number, num(180)));
        k.inputs.push_back(in("Plane", Type::Plane, plane(ON_Plane::World_xy)));
        k.outputs = {out("Mesh", Type::Geometry),        out("Mountain", Type::Geometry), out("Valley", Type::Geometry),     out("Facets", Type::Geometry),
                     out("Fold Angles", Type::Number),   out("Vertices", Type::Point),    out("Maekawa", Type::Integer),     out("Kawasaki", Type::Number),
                     out("Flat Foldable", Type::Boolean), out("Rigid", Type::Boolean)};
        for (size_t i = 1; i < 8; ++i) k.outputs[i].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            og::Pattern p;
            if (!readPattern(a, 0, p, error)) return false;
            // A flat pattern stays where it is; an unfolded one is laid on Plane.
            ON_Xform x = p.toWorld;
            if (p.fromFolded) {
                ON_BoundingBox b;
                for (const ON_3dPoint& q : p.pts) b.Set(q, true);
                ON_Xform to;
                to.Rotation(ON_Plane::World_xy, planeOf(a.in[6]));
                x = to * ON_Xform::TranslationTransformation(-b.m_min.x, -b.m_min.y, 0);
            }
            auto m = std::make_unique<ON_Mesh>();
            for (size_t v = 0; v < p.pts.size(); ++v) m->SetVertex(int(v), x * p.pts[v]);
            for (const auto& F : p.faces) {
                if (F.size() == 3) m->SetTriangle(m->m_F.Count(), F[0], F[1], F[2]);
                else if (F.size() == 4) m->SetQuad(m->m_F.Count(), F[0], F[1], F[2], F[3]);
            }
            m->ComputeFaceNormals();
            m->ComputeVertexNormals();
            a.out[0].push_back(geometry(std::move(m)));
            putLines(p, p.pts, x, a.out[1], a.out[2], &a.out[3]);
            const double maxFold = std::clamp(number(a.in[5]), 0.0, 180.0) * ON_PI / 180;
            const auto full = og::foldTargets(p, 1, maxFold);
            for (int pass : {1, -1})
                for (size_t e = 0; e < p.edges.size(); ++e)
                    if (p.edges[e].right >= 0 && creaseType(p.edges[e].type) && (p.edges[e].type == og::Type::Mountain) == (pass > 0))
                        a.out[4].push_back(Value::number(full[e] * 180 / ON_PI));
            bool flat = true, rigid = true;
            for (const og::VertexCheck& c : p.checks) {
                a.out[5].push_back(Value::point(x * p.pts[size_t(c.vertex)]));
                a.out[6].push_back(Value::integer(c.maekawa));
                a.out[7].push_back(Value::number(c.kawasaki * 180 / ON_PI));
                flat = flat && c.flatFoldable, rigid = rigid && c.rigid;
            }
            a.out[8].push_back(Value::boolean(flat));
            a.out[9].push_back(Value::boolean(rigid));
            return true;
        };
        describe("fold.crease", QT_TRANSLATE_NOOP("DNURBS", "A crease pattern read and checked: a flat mesh's edges along Mountain, Valley and Facets lines, the other inner edges chosen (Maekawa's rule; at a flat-foldable vertex of four the odd one out); a folded mesh's own folds, unfolded flat on Plane. Fold Angles at full fold (Max Fold for the largest), each inner vertex's Maekawa (mountains - valleys) and Kawasaki (degrees off)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("fold.fold", "Fold", "Origami");
        k.inputs = patternInputs();
        for (Port p : {in("Fold", Type::Number, num(0.5)), in("Max Fold", Type::Number, num(180)), in("Hinge", Type::Number, num(1)), in("Panel", Type::Number, num(10)),
                       in("Bend", Type::Number, num(0.2)), in("Iterations", Type::Integer, integer(2000)), in("Wrap", Type::Boolean, boolean(false)),
                       in("Fixed Face", Type::Integer, integer(-1))})
            k.inputs.push_back(p);
        k.outputs = {out("Folded", Type::Geometry), out("Mountain", Type::Geometry), out("Valley", Type::Geometry), out("Fold Angles", Type::Number),
                     out("Goals", Type::Geometry),  out("Residuals", Type::Text),    out("Stopped By", Type::Text),  out("Worst Hinge", Type::Number)};
        for (size_t i : {1, 2, 3, 4, 5}) k.outputs[i].list = true;
        k.outputs[4].aside = true;
        k.run = [](RunArgs& a, std::string& error) {
            og::Pattern p;
            if (!readPattern(a, 0, p, error)) return false;
            og::FoldSettings s;
            s.fold = number(a.in[5]);
            s.maxFold = std::clamp(number(a.in[6]), 0.0, 180.0) * ON_PI / 180;
            s.hinge = std::max(0.0, number(a.in[7]));
            s.panel = std::max(0.0, number(a.in[8]));
            s.bend = std::max(0.0, number(a.in[9]));
            const long long it = integerOf(a.in[10]);
            if (it < 1 || it > 1000000) return error = tr("Iterations takes a whole number from 1 to 1000000."), false;
            s.iterations = int(it);
            s.wrap = yes(a.in[11]);
            s.fixedFace = int(integerOf(a.in[12]));
            if (!std::isfinite(s.fold) || s.fold < 0 || s.fold > 1) return error = tr("Fold takes a number from 0 (flat) to 1 (folded)."), false;
            og::FoldResult r = og::fold(p, s);
            for (const std::string& w : r.warnings) a.warnings.push_back(w);
            if (!r.mesh) return error = tr("The pattern could not be folded."), false;
            if (r.stoppedBy == "diverged") a.warnings.push_back(tr("The fold flew apart: lower Hinge or Panel."));
            a.out[0].push_back(Value::geometry(r.mesh));
            for (const ON_Line& l : r.mountain) a.out[1].push_back(lineValue(l, kMountain));
            for (const ON_Line& l : r.valley) a.out[2].push_back(lineValue(l, kValley));
            for (int pass : {1, -1})
                for (size_t e = 0; e < p.edges.size(); ++e)
                    if (p.edges[e].right >= 0 && creaseType(p.edges[e].type) && (p.edges[e].type == og::Type::Mountain) == (pass > 0))
                        a.out[3].push_back(Value::number(r.angles[e] * 180 / ON_PI));
            for (const auto& g : r.goals) a.out[4].push_back(geometry(new ph::GoalObject(g)));
            for (const ph::Residual& x : r.residuals) {
                char line[160];
                std::snprintf(line, sizeof line, "%s: %d goals, max %.3g, mean %.3g", x.kind.c_str(), x.goals, x.max, x.mean);
                a.out[5].push_back(Value::text(line));
            }
            a.out[6].push_back(Value::text(r.stoppedBy + ": after " + std::to_string(r.iterations) + " iterations"));
            a.out[7].push_back(Value::number(r.worstHinge * 180 / ON_PI));
            return true;
        };
        describe("fold.fold", QT_TRANSLATE_NOOP("DNURBS", "Folds a crease pattern by Fold, from 0 (flat) to 1 (the largest crease at Max Fold degrees; a folded mesh: back to its own folds): the panels turned about their creases, then the goals solver (Hinge for the creases, Panel keeping panels flat and their size, Bend for facets) settles what does not close. Wrap rolls the sheet into a tube; Goals go on to a Solver or Live Solver with other goals"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("fold.thick", "Thick Panels", "Origami");
        k.inputs = {in("Mesh", Type::Geometry), maybe(whole("Mountain", Type::Geometry)), maybe(whole("Valley", Type::Geometry)),
                    in("Thickness", Type::Number, num(1)), in("Gap", Type::Number, num(0.5)), in("Side", Type::Text, text("Middle"))};
        k.inputs[5].choices = [] { return Choices{{"Middle", "Middle"}, {"Top", "Top"}, {"Bottom", "Bottom"}}; };
        k.outputs = {out("Panels", Type::Geometry)};
        k.outputs[0].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            auto m = meshIn(a.in[0]);
            if (!m || m->m_F.Count() == 0) return error = tr("Mesh takes a folded (or flat) mesh: its faces the panels."), false;
            const double t = number(a.in[3]), gap = number(a.in[4]);
            if (!std::isfinite(t) || t <= 0 || !std::isfinite(gap) || gap < 0) return error = tr("Thickness must be more than 0 and Gap 0 or more."), false;
            const std::string side = words(a.in[5]);
            const int s = side == "Top" ? 1 : side == "Bottom" ? -1 : 0;
            auto creases = linesIn(a.in[1]);
            const auto v = linesIn(a.in[2]);
            creases.insert(creases.end(), v.begin(), v.end());
            const double size = m->BoundingBox().Diagonal().Length();
            for (auto& panel : og::thickPanels(*m, creases, t, gap, s, std::max(tolerance(a.ctx), 1e-9 * size))) a.out[0].push_back(Value::geometry(panel));
            return true;
        };
        describe("fold.thick", QT_TRANSLATE_NOOP("DNURBS", "Each panel of a folded mesh a closed slab Thickness thick (Side: Middle, Top or Bottom of the face), set back Gap/2 from the creases (Mountain and Valley lines) so neighbours do not run into each other; the outline is left as it is"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("fold.hinge", "Crease Hinges", "Origami");
        k.inputs = {in("Mesh", Type::Geometry),         maybe(whole("Mountain", Type::Geometry)), maybe(whole("Valley", Type::Geometry)),
                    in("Style", Type::Text, text("Knuckles")), in("Size", Type::Number, num(1)),         in("Count", Type::Integer, integer(3)),
                    in("Gap", Type::Number, num(0.5)),  in("Angle", Type::Number, num(90)),         in("Thickness", Type::Number, num(2))};
        k.inputs[3].choices = [] { return Choices{{"Knuckles", "Knuckles"}, {"Grooves", "Grooves"}, {"Slots", "Slots"}}; };
        k.outputs = {out("Hinges", Type::Geometry)};
        k.outputs[0].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            const auto mo = linesIn(a.in[1]), va = linesIn(a.in[2]);
            std::vector<ON_Line> all = mo;
            all.insert(all.end(), va.begin(), va.end());
            if (all.empty()) return error = tr("Mountain and Valley take the crease lines."), false;
            const std::string style = words(a.in[3]);
            const double size = number(a.in[4]), gap = number(a.in[6]);
            const long long count = integerOf(a.in[5]);
            if (!std::isfinite(size) || size <= 0 || !std::isfinite(gap) || gap < 0) return error = tr("Size must be more than 0 and Gap 0 or more."), false;
            if (count < 1 || count > 100) return error = tr("Count takes a whole number from 1 to 100."), false;
            if (style == "Knuckles") {
                for (auto& m : og::knuckles(all, size, int(count), gap)) a.out[0].push_back(Value::geometry(m));
                return true;
            }
            // Grooves and slots are cut in the flat sheet: its plane gives the up side.
            auto m = meshIn(a.in[0]);
            if (!m || m->m_F.Count() == 0) return error = tr("Mesh takes the flat crease pattern (grooves and slots are cut in the flat sheet)."), false;
            std::vector<ON_3dPoint> pts;
            for (int i = 0; i < m->m_V.Count(); ++i) pts.push_back(ON_3dPoint(m->m_V[i]));
            ON_Plane pl = ph::fitPlane(pts.data(), pts.size());
            double off = 0;
            for (const ON_3dPoint& q : pts) off = std::max(off, std::fabs(pl.DistanceTo(q)));
            const double size0 = m->BoundingBox().Diagonal().Length();
            if (off > std::max(tolerance(a.ctx), 1e-9 * size0)) return error = tr("Grooves and slots are cut in the flat sheet: Mesh takes the flat crease pattern."), false;
            ON_3dVector up(0, 0, 0);
            for (int f = 0; f < m->m_F.Count(); ++f) {
                const ON_MeshFace& F = m->m_F[f];
                const ON_3dPoint p0(m->m_V[F.vi[0]]), p1(m->m_V[F.vi[1]]), p2(m->m_V[F.vi[2]]);
                up += ON_CrossProduct(p1 - p0, p2 - p0);
            }
            ON_3dVector n = pl.Normal();
            if (n * up < 0) n = -n;
            if (style == "Grooves") {
                const double t = number(a.in[8]), angle = number(a.in[7]);
                if (!std::isfinite(t) || t <= 0 || size >= t) return error = tr("Grooves need Thickness more than 0 and Size (the depth) less than Thickness."), false;
                if (!(angle > 0 && angle < 180)) return error = tr("Angle takes degrees between 0 and 180 (the fold the groove closes at)."), false;
                std::vector<int> sign(mo.size(), 1);
                sign.insert(sign.end(), va.size(), -1);
                for (auto& g : og::grooves(all, sign, n, t, size, angle * ON_PI / 180)) a.out[0].push_back(Value::geometry(g));
                return true;
            }
            if (style == "Slots") {
                for (const ON_Polyline& pl2 : og::slots(all, n, size, int(count), gap)) a.out[0].push_back(polylineValue(pl2, kOutline));
                return true;
            }
            return error = tr("Style takes Knuckles, Grooves or Slots."), false;
        };
        describe("fold.hinge", QT_TRANSLATE_NOOP("DNURBS", "Hinges for the creases: Knuckles (Count cylinders of diameter Size along each crease, Gap apart, for thick panels), Grooves (a V Size deep cut along each crease of a flat sheet Thickness thick, on the side that closes: valley from the top, mountain from the bottom, opening Angle degrees) or Slots (Count living-hinge slots Size wide with Gap bridges, to cut)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("fold.unfold", "Unfold Drawing", "Origami");
        k.inputs = patternInputs();
        for (Port p : {in("Tabs", Type::Text, text("None")), in("Tab Width", Type::Number, num(5)), in("Tab Angle", Type::Number, num(45)),
                       in("Plane", Type::Plane, plane(ON_Plane::World_xy))})
            k.inputs.push_back(p);
        k.inputs[5].choices = [] {
            return Choices{{"None", "None"}, {"Left", "Left"}, {"Right", "Right"}, {"Bottom", "Bottom"}, {"Top", "Top"}, {"All", "All"}};
        };
        k.outputs = {out("Outline", Type::Geometry), out("Mountain", Type::Geometry), out("Valley", Type::Geometry), out("Facets", Type::Geometry),
                     out("Tabs", Type::Geometry),    out("Panels", Type::Geometry)};
        for (size_t i = 1; i < 6; ++i) k.outputs[i].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            og::Pattern p;
            if (!readPattern(a, 0, p, error)) return false;
            const std::string tabs = words(a.in[5]);
            const double tw = number(a.in[6]), ta = number(a.in[7]);
            if (tabs != "None" && (!std::isfinite(tw) || tw <= 0 || !(ta > 0 && ta <= 90)))
                return error = tr("Tab Width must be more than 0 and Tab Angle between 0 and 90 degrees."), false;
            ON_BoundingBox b;
            for (const ON_3dPoint& q : p.pts) b.Set(q, true);
            ON_Xform to;
            to.Rotation(ON_Plane::World_xy, planeOf(a.in[8]));
            const ON_Xform x = to * ON_Xform::TranslationTransformation(-b.m_min.x, -b.m_min.y, 0);
            const std::vector<int> loop = p.boundaryLoop();
            ON_Polyline outline;
            for (int v : loop) outline.Append(x * p.pts[size_t(v)]);
            if (!loop.empty()) outline.Append(outline[0]);
            a.out[0].push_back(polylineValue(outline, kOutline));
            putLines(p, p.pts, x, a.out[1], a.out[2], &a.out[3]);
            // Glue tabs on the chosen sides (by which way each outline edge faces).
            if (tabs != "None")
                for (const og::Edge& e : p.edges) {
                    if (e.right >= 0) continue;
                    const ON_3dVector d = p.pts[size_t(e.b)] - p.pts[size_t(e.a)];
                    ON_3dVector o(d.y, -d.x, 0);
                    if (!o.Unitize()) continue;
                    const bool want = tabs == "All" || (tabs == "Left" && o.x < -0.7) || (tabs == "Right" && o.x > 0.7) || (tabs == "Bottom" && o.y < -0.7) ||
                                      (tabs == "Top" && o.y > 0.7);
                    if (!want) continue;
                    ON_Polyline t = og::glueTab(p.pts[size_t(e.a)], p.pts[size_t(e.b)], o, tw, ta * ON_PI / 180);
                    t.Transform(x);
                    a.out[4].push_back(polylineValue(t, kTab));
                }
            for (const auto& F : p.faces) {
                ON_Polyline pl;
                for (int v : F) pl.Append(x * p.pts[size_t(v)]);
                pl.Append(pl[0]);
                a.out[5].push_back(polylineValue(pl, kOutline));
            }
            return true;
        };
        describe("fold.unfold", QT_TRANSLATE_NOOP("DNURBS", "The drawing to cut and score: a crease pattern (or a folded mesh, unfolded) laid on Plane, its Outline, Mountain (red), Valley (blue) and Facets lines, glue Tabs on the chosen sides (Tab Width deep, ends at Tab Angle), and each panel's outline (Panels: for Lay Out Flat, to cut thick panels apart)"));
        ks.push_back(std::move(k));
    }
    return ks;
}

const bool added = addKindSource([] { return origamiKinds(); });

}  // namespace

// The words the Origami nodes' names, ports and choices use (for tools/i18n; the editor translates each).
const std::vector<std::string>& origamiWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Origami"),     QT_TRANSLATE_NOOP("DNURBS", "Miura-ori"),     QT_TRANSLATE_NOOP("DNURBS", "Yoshimura"),
        QT_TRANSLATE_NOOP("DNURBS", "Waterbomb"),   QT_TRANSLATE_NOOP("DNURBS", "Diagonal Grid"), QT_TRANSLATE_NOOP("DNURBS", "Crease Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Fold"),        QT_TRANSLATE_NOOP("DNURBS", "Thick Panels"),  QT_TRANSLATE_NOOP("DNURBS", "Crease Hinges"),
        QT_TRANSLATE_NOOP("DNURBS", "Unfold Drawing"), QT_TRANSLATE_NOOP("DNURBS", "Columns"),    QT_TRANSLATE_NOOP("DNURBS", "Rows"),
        QT_TRANSLATE_NOOP("DNURBS", "Width"),       QT_TRANSLATE_NOOP("DNURBS", "Height"),        QT_TRANSLATE_NOOP("DNURBS", "Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Rings"),       QT_TRANSLATE_NOOP("DNURBS", "Size"),          QT_TRANSLATE_NOOP("DNURBS", "Plane"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh"),        QT_TRANSLATE_NOOP("DNURBS", "Mountain"),      QT_TRANSLATE_NOOP("DNURBS", "Valley"),
        QT_TRANSLATE_NOOP("DNURBS", "Facets"),      QT_TRANSLATE_NOOP("DNURBS", "Flip"),          QT_TRANSLATE_NOOP("DNURBS", "Max Fold"),
        QT_TRANSLATE_NOOP("DNURBS", "Fold Angles"), QT_TRANSLATE_NOOP("DNURBS", "Vertices"),      QT_TRANSLATE_NOOP("DNURBS", "Maekawa"),
        QT_TRANSLATE_NOOP("DNURBS", "Kawasaki"),    QT_TRANSLATE_NOOP("DNURBS", "Flat Foldable"), QT_TRANSLATE_NOOP("DNURBS", "Rigid"),
        QT_TRANSLATE_NOOP("DNURBS", "Hinge"),       QT_TRANSLATE_NOOP("DNURBS", "Panel"),         QT_TRANSLATE_NOOP("DNURBS", "Bend"),
        QT_TRANSLATE_NOOP("DNURBS", "Iterations"),  QT_TRANSLATE_NOOP("DNURBS", "Wrap"),          QT_TRANSLATE_NOOP("DNURBS", "Fixed Face"),
        QT_TRANSLATE_NOOP("DNURBS", "Folded"),      QT_TRANSLATE_NOOP("DNURBS", "Goals"),         QT_TRANSLATE_NOOP("DNURBS", "Residuals"),
        QT_TRANSLATE_NOOP("DNURBS", "Stopped By"),  QT_TRANSLATE_NOOP("DNURBS", "Worst Hinge"),   QT_TRANSLATE_NOOP("DNURBS", "Thickness"),
        QT_TRANSLATE_NOOP("DNURBS", "Gap"),         QT_TRANSLATE_NOOP("DNURBS", "Side"),          QT_TRANSLATE_NOOP("DNURBS", "Panels"),
        QT_TRANSLATE_NOOP("DNURBS", "Style"),       QT_TRANSLATE_NOOP("DNURBS", "Count"),         QT_TRANSLATE_NOOP("DNURBS", "Hinges"),
        QT_TRANSLATE_NOOP("DNURBS", "Tabs"),        QT_TRANSLATE_NOOP("DNURBS", "Tab Width"),     QT_TRANSLATE_NOOP("DNURBS", "Tab Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Outline"),     QT_TRANSLATE_NOOP("DNURBS", "Middle"),        QT_TRANSLATE_NOOP("DNURBS", "Top"),
        QT_TRANSLATE_NOOP("DNURBS", "Bottom"),      QT_TRANSLATE_NOOP("DNURBS", "Knuckles"),      QT_TRANSLATE_NOOP("DNURBS", "Grooves"),
        QT_TRANSLATE_NOOP("DNURBS", "Slots"),       QT_TRANSLATE_NOOP("DNURBS", "None"),          QT_TRANSLATE_NOOP("DNURBS", "Left"),
        QT_TRANSLATE_NOOP("DNURBS", "Right"),       QT_TRANSLATE_NOOP("DNURBS", "All"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
