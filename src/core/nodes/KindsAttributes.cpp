// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43A (docs/commands/nodes_attributes.md): nodes that set, read, move and smooth the values carried by a
// geometry's points, faces, corners and edges (attributes, Attributes.h), and that make, combine and use groups of them.
// Category "Attributes". Each node hands on the same geometry with new attribute columns (the others shared), except
// Delete by Group, Split by Group and the colour previews, which make new geometry.
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/MoreIntersect.h"
#include "core/SubDNet.h"
#include "core/Tr.h"
#include "core/nodes/AttrOps.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/ElementCode.h"
#include "core/nodes/Expression.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;

// ---- reading the geometry in
struct GIn {
    GeomPtr g;
    AttrPtr a;  // never null (empty when none)
};

bool geomIn(const Data& d, GIn& gi, std::string& error)
{
    const Value* v = d.empty() ? nullptr : &d[0];
    const auto* g = v ? v->asGeometry() : nullptr;
    if (!g || !*g) {
        error = tr("Geometry takes a mesh, SubD, surface, polysurface, curve or point cloud.");
        return false;
    }
    gi.g = *g;
    gi.a = attributesOf(*g);
    if (!gi.a) gi.a = std::make_shared<Attributes>();
    return true;
}

bool domainIn(const Data& d, Domain& dom, std::string& error)
{
    const std::string w = words(d);
    if (w.empty()) {
        dom = Domain::Point;
        return true;
    }
    const auto r = readDomain(w);
    if (!r) {
        error = tr("Domain is point, face, corner, edge or whole, not \"%1\".", w);
        return false;
    }
    dom = *r;
    return true;
}

bool hasIt(const GIn& gi, Domain d, size_t& n, std::string& error)
{
    n = elementCount(*gi.g, d);
    if (n == 0) {
        error = tr("This %1 has no %2 elements.", geometryKind(*gi.g), domainWord(d));
        return false;
    }
    return true;
}

void give(RunArgs& a, size_t out, const GIn& gi, AttrPtr attrs) { a.out[out].push_back(Value::geometry(withAttributes(gi.g, std::move(attrs)))); }

bool nameIn(const Data& d, std::string& name, std::string& error, const char* what = "Name")
{
    name = words(d);
    if (name.empty()) {
        error = tr("%1 is empty: give the attribute (or group) a name.", what);
        return false;
    }
    return true;
}

// A deterministic number in [0, 1) for (seed, element, k): the same on every thread and every run (43B runs elements
// in parallel).
double hash01(long long seed, size_t i, unsigned k) { return code::hash01(seed, i, k); }  // card 43B: shared with the element code

// ---- a column as numbers (components): number, integer, flag 1; vector 3; colour 4 (r, g, b, alpha 0..255)
int components(AType t) { return t == AType::Vector ? 3 : t == AType::Colour ? 4 : t == AType::Text ? 0 : 1; }

void getComp(const Column& c, size_t i, double* v)
{
    switch (c.type) {
    case AType::Number: v[0] = c.num[i]; break;
    case AType::Integer: v[0] = double(c.ints[i]); break;
    case AType::Flag: v[0] = c.flag[i] ? 1 : 0; break;
    case AType::Vector: v[0] = c.vec[i].x, v[1] = c.vec[i].y, v[2] = c.vec[i].z; break;
    case AType::Colour: v[0] = c.col[i].Red(), v[1] = c.col[i].Green(), v[2] = c.col[i].Blue(), v[3] = 255 - c.col[i].Alpha(); break;
    case AType::Text: break;
    }
}

void putComp(Column& c, size_t i, const double* v)
{
    auto byte = [](double x) { return int(std::clamp(std::lround(x), 0l, 255l)); };
    switch (c.type) {
    case AType::Number: c.num[i] = v[0]; break;
    case AType::Integer: c.ints[i] = (long long)std::llround(v[0]); break;
    case AType::Flag: c.flag[i] = v[0] >= 0.5 ? 1 : 0; break;
    case AType::Vector: c.vec[i] = ON_3dVector(v[0], v[1], v[2]); break;
    case AType::Colour: c.col[i] = ON_Color(byte(v[0]), byte(v[1]), byte(v[2]), 255 - byte(v[3])); break;
    case AType::Text: break;
    }
}

const char* kExprVarsHelp = QT_TRANSLATE_NOOP("DNURBS", "Variables: i (the element's number), n (how many), x y z (where it is), nx ny nz (its normal), "
                                                        "and the domain's attributes by name (a vector's as name_x, name_y, name_z; a group as 0 or 1)");

// Every element's value of an expression (number), or false with the error naming the element. Card 43B: compiled once
// and run on all cores (it was read once per element).
bool evalPerElement(const GIn& gi, Domain d, const std::string& text, std::vector<double>& out, std::string& error)
{
    return code::expressionPerElement(withAttributes(gi.g, gi.a), d, text, out, error);
}

// ---- moving values between domains
enum class Reduce { Mean, Sum, Min, Max };
std::optional<Reduce> readReduce(const std::string& w)
{
    std::string t = w;
    for (char& c : t) c = char(std::tolower((unsigned char)c));
    if (t.empty() || t == "mean" || t == "average" || t == "avg") return Reduce::Mean;
    if (t == "sum" || t == "total") return Reduce::Sum;
    if (t == "min" || t == "minimum" || t == "smallest") return Reduce::Min;
    if (t == "max" || t == "maximum" || t == "largest") return Reduce::Max;
    return std::nullopt;
}

// For each element of `to`, the elements of `from` it takes its value from.
std::vector<std::vector<int>> sourcesOf(const ON_Geometry& g, Domain from, Domain to)
{
    const size_t nTo = elementCount(g, to), nFrom = elementCount(g, from);
    std::vector<std::vector<int>> out(nTo);
    if (from == Domain::Detail) {
        for (auto& s : out) s = {0};
        return out;
    }
    if (to == Domain::Detail) {
        out.assign(1, {});
        for (size_t i = 0; i < nFrom; ++i) out[0].push_back(int(i));
        return out;
    }
    if (from == to) {
        for (size_t i = 0; i < nTo; ++i) out[i] = {int(i)};
        return out;
    }
    const auto facePts = elementPoints(g, Domain::Face);
    if (from == Domain::Face && to == Domain::Vertex) {
        size_t k = 0;
        for (size_t f = 0; f < facePts.size(); ++f)
            for (size_t c = 0; c < facePts[f].size() && k < nTo; ++c) out[k++] = {int(f)};
        return out;
    }
    if (from == Domain::Vertex && to == Domain::Face) {
        int k = 0;
        for (size_t f = 0; f < facePts.size() && f < nTo; ++f)
            for (size_t c = 0; c < facePts[f].size(); ++c) out[f].push_back(k++);
        return out;
    }
    if (from == Domain::Point) {
        const auto pts = elementPoints(g, to);
        for (size_t i = 0; i < nTo && i < pts.size(); ++i) out[i] = pts[i];
        return out;
    }
    if (to == Domain::Point) {
        const auto pts = elementPoints(g, from);
        for (size_t e = 0; e < pts.size(); ++e)
            for (int p : pts[e])
                if (p >= 0 && size_t(p) < nTo) out[size_t(p)].push_back(int(e));
        return out;
    }
    // Between faces, edges and corners otherwise: through the points they share.
    const auto viaPts = sourcesOf(g, from, Domain::Point);
    const auto toPts = elementPoints(g, to);
    for (size_t i = 0; i < nTo && i < toPts.size(); ++i) {
        std::set<int> s;
        for (int p : toPts[i])
            if (p >= 0 && size_t(p) < viaPts.size()) s.insert(viaPts[size_t(p)].begin(), viaPts[size_t(p)].end());
        out[i].assign(s.begin(), s.end());
    }
    return out;
}

std::shared_ptr<Column> promoteColumn(const ON_Geometry& g, const Column& src, Domain to, Reduce how, const std::string& name)
{
    const size_t n = elementCount(g, to);
    const AType t = src.type;
    auto c = makeColumn(name, to, t, n);
    const auto from = sourcesOf(g, src.domain, to);
    const int k = components(t);
    for (size_t i = 0; i < n && i < from.size(); ++i) {
        if (from[i].empty()) continue;
        if (k == 0) {  // text: the first
            c->copyFrom(i, src, size_t(from[i][0]));
            continue;
        }
        double acc[4] = {0, 0, 0, 0}, v[4];
        bool first = true;
        for (int j : from[i]) {
            if (j < 0 || size_t(j) >= src.size()) continue;
            getComp(src, size_t(j), v);
            for (int q = 0; q < k; ++q) {
                if (first) acc[q] = v[q];
                else if (how == Reduce::Min) acc[q] = std::min(acc[q], v[q]);
                else if (how == Reduce::Max) acc[q] = std::max(acc[q], v[q]);
                else acc[q] += v[q];
            }
            first = false;
        }
        if (how == Reduce::Mean)
            for (int q = 0; q < k; ++q) acc[q] /= double(from[i].size());
        putComp(*c, i, acc);
    }
    return c;
}

// ---- groups
std::vector<unsigned char> groupFlags(const GIn& gi, const std::string& name, Domain& d, std::string& error)
{
    const Column* c = gi.a->find(name);
    if (!c) {
        error = tr("There is no group \"%1\" on this geometry.", name);
        return {};
    }
    d = c->domain;
    if (c->type == AType::Flag) return c->flag;
    std::vector<unsigned char> f(c->size());
    for (size_t i = 0; i < f.size(); ++i) f[i] = c->numberAt(i) != 0 ? 1 : 0;
    return f;
}

AttrPtr withGroup(const GIn& gi, const std::string& name, Domain d, std::vector<unsigned char> flags)
{
    auto c = makeColumn(name, d, AType::Flag, 0);
    c->flag = std::move(flags);
    return gi.a->with(std::move(c));
}

long long countOf(const std::vector<unsigned char>& f) { return std::count_if(f.begin(), f.end(), [](unsigned char c) { return c != 0; }); }

// ---- new geometry keeping some elements (Delete by Group, Split by Group); attributes follow from the original by nearest
GeomPtr keepFaces(const ON_Geometry& g, const std::vector<unsigned char>& keepFace, std::string& error)
{
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) {
        auto out = std::make_shared<ON_Mesh>();
        std::vector<int> map(size_t(m->VertexCount()), -1);
        for (int f = 0; f < m->FaceCount(); ++f) {
            if (size_t(f) >= keepFace.size() || !keepFace[size_t(f)]) continue;
            ON_MeshFace F = m->m_F[f];
            for (int k = 0; k < 4; ++k) {
                int& to = map[size_t(F.vi[k])];
                if (to < 0) {
                    to = out->m_V.Count();
                    out->m_V.Append(m->m_V[F.vi[k]]);
                    if (m->HasVertexNormals()) out->m_N.Append(m->m_N[F.vi[k]]);
                    if (m->HasVertexColors()) out->m_C.Append(m->m_C[F.vi[k]]);
                }
                F.vi[k] = to;
            }
            out->m_F.Append(F);
        }
        if (out->m_N.Count() != out->m_V.Count()) out->m_N.Empty();
        if (out->m_C.Count() != out->m_V.Count()) out->m_C.Empty();
        if (!out->HasVertexNormals()) out->ComputeVertexNormals();
        out->ComputeFaceNormals();
        return out;
    }
    if (const ON_SubD* s = ON_SubD::Cast(&g)) {
        SubDNet net = subdNet(*s);
        std::vector<int> gone;
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (f >= keepFace.size() || !keepFace[f]) gone.push_back(int(f));
        deleteFaces(net, gone);
        net.compact();
        if (net.faces.empty()) return nullptr;
        std::string why;
        std::unique_ptr<ON_SubD> r = subdOfNet(net, s, &why);
        if (!r) {
            error = why.empty() ? tr("The SubD could not be made.") : why;
            return nullptr;
        }
        return GeomPtr(r.release());
    }
    std::unique_ptr<ON_Brep> owned;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b)
        if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) {
            owned.reset(e->BrepForm());
            b = owned.get();
        }
    if (b) {
        auto out = std::make_shared<ON_Brep>(*b);
        for (int f = out->m_F.Count() - 1; f >= 0; --f)
            if (size_t(f) >= keepFace.size() || !keepFace[size_t(f)]) out->DeleteFace(out->m_F[f], true);
        out->Compact();
        if (out->m_F.Count() == 0) return nullptr;
        return out;
    }
    error = tr("Only meshes, SubDs, surfaces and polysurfaces have faces to keep or delete.");
    return nullptr;
}

GeomPtr keepPoints(const ON_Geometry& g, const std::vector<unsigned char>& keepPt, std::string& error)
{
    if (const ON_PointCloud* pc = ON_PointCloud::Cast(&g)) {
        auto out = std::make_shared<ON_PointCloud>();
        for (int i = 0; i < pc->PointCount(); ++i)
            if (size_t(i) < keepPt.size() && keepPt[size_t(i)]) {
                out->AppendPoint(pc->m_P[i]);
                if (pc->HasPointColors()) out->m_C.Append(pc->m_C[i]);
                if (pc->HasPointNormals()) out->m_N.Append(pc->m_N[i]);  // card 44A: a scattered cloud's normals kept
            }
        if (out->m_C.Count() != out->m_P.Count()) out->m_C.Empty();
        if (out->m_N.Count() != out->m_P.Count()) out->m_N.Empty();
        return out;
    }
    // Faces lose any point not kept.
    const auto facePts = elementPoints(g, Domain::Face);
    if (facePts.empty()) {
        error = tr("Only point clouds, meshes, SubDs, surfaces and polysurfaces have points to keep or delete.");
        return nullptr;
    }
    std::vector<unsigned char> keepFace(facePts.size(), 1);
    for (size_t f = 0; f < facePts.size(); ++f)
        for (int p : facePts[f])
            if (p < 0 || size_t(p) >= keepPt.size() || !keepPt[size_t(p)]) keepFace[f] = 0;
    return keepFaces(g, keepFace, error);
}

GeomPtr keepElements(const GIn& gi, Domain d, const std::vector<unsigned char>& keep, std::string& error)
{
    GeomPtr r;
    if (d == Domain::Face) r = keepFaces(*gi.g, keep, error);
    else if (d == Domain::Point) r = keepPoints(*gi.g, keep, error);
    else {
        error = tr("Delete and Split take a point or face group.");
        return nullptr;
    }
    if (!r) return nullptr;
    bool near = false;
    std::vector<std::string> dropped;
    AttrPtr a = carry({gi.g}, size_t(-1), *r, near, dropped, false);
    return withAttributes(r, a ? a : std::make_shared<Attributes>());
}

// ---- coloured meshes for preview
std::shared_ptr<ON_Mesh> meshForColour(const ON_Geometry& g, std::vector<int>& faceOf, std::vector<int>& pointOf)
{
    // Each output vertex knows the face it belongs to (faces are not welded, so face colours stay flat) and the point it was.
    auto m = std::make_shared<ON_Mesh>();
    const ON_Brep* b = ON_Brep::Cast(&g);
    std::unique_ptr<ON_Brep> owned;
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) {
        owned.reset(e->BrepForm());
        b = owned.get();
    }
    if (b) {
        for (int f = 0; f < b->m_F.Count(); ++f) {
            std::unique_ptr<ON_Brep> one(b->DuplicateFace(f, false));
            if (!one) continue;
            std::unique_ptr<ON_Mesh> fm = meshOfBrep(*one, 0.01 * std::max(1.0, g.BoundingBox().Diagonal().Length() / 100));
            if (!fm) continue;
            const int base = m->m_V.Count();
            for (int i = 0; i < fm->m_V.Count(); ++i) {
                m->m_V.Append(fm->m_V[i]);
                faceOf.push_back(f);
                pointOf.push_back(-1);
            }
            for (int i = 0; i < fm->m_F.Count(); ++i) {
                ON_MeshFace F = fm->m_F[i];
                for (int k = 0; k < 4; ++k) F.vi[k] += base;
                m->m_F.Append(F);
            }
        }
    } else {
        const auto faces = elementPoints(g, Domain::Face);
        const auto pts = elementPositions(g, Domain::Point);
        for (size_t f = 0; f < faces.size(); ++f) {
            const auto& F = faces[f];
            if (F.size() < 3) continue;
            const int base = m->m_V.Count();
            for (int p : F) {
                m->m_V.Append(ON_3fPoint(pts[size_t(p)]));
                faceOf.push_back(int(f));
                pointOf.push_back(p);
            }
            if (F.size() == 4) {
                ON_MeshFace q;
                q.vi[0] = base, q.vi[1] = base + 1, q.vi[2] = base + 2, q.vi[3] = base + 3;
                m->m_F.Append(q);
            } else
                for (size_t k = 1; k + 1 < F.size(); ++k) {
                    ON_MeshFace t;
                    t.vi[0] = base, t.vi[1] = base + int(k), t.vi[2] = t.vi[3] = base + int(k) + 1;
                    m->m_F.Append(t);
                }
        }
    }
    if (m->m_F.Count() == 0) return nullptr;
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

ON_Color ramp(double t)
{
    // blue, cyan, green, yellow, red
    t = std::clamp(std::isfinite(t) ? t : 0.0, 0.0, 1.0);
    const double stops[5][3] = {{40, 70, 200}, {40, 180, 220}, {80, 190, 90}, {240, 210, 60}, {220, 60, 50}};
    const double s = t * 4;
    const int i = std::min(3, int(s));
    const double f = s - i;
    auto mix = [&](int k) { return int(std::lround(stops[i][k] + (stops[i + 1][k] - stops[i][k]) * f)); };
    return ON_Color(mix(0), mix(1), mix(2));
}

std::vector<NodeKind> attributeKinds()
{
    std::vector<NodeKind> ks;
    const char* cat = "Attributes";
    auto geomPort = [] { return in("Geometry", Type::Geometry); };
    auto domainPort = [](const char* d = "point") { return in("Domain", Type::Text, text(d)); };

    {
        NodeKind k = kind("attr.set", "Set Attribute", cat);
        k.inputs = {geomPort(), in("Name", Type::Text, text("value")), domainPort(), in("Type", Type::Text, text("number")),
                    maybe(whole("Values", Type::Any, num(0)))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            Domain d;
            std::string name;
            size_t n = 0;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error) || !domainIn(a.in[2], d, error) || !hasIt(gi, d, n, error)) return false;
            const auto t = readType(words(a.in[3]).empty() ? "number" : words(a.in[3]));
            if (!t) {
                error = tr("Type is number, integer, vector, text, colour or group, not \"%1\".", words(a.in[3]));
                return false;
            }
            auto c = makeColumn(name, d, *t, n);
            const Data& vals = a.in[4];
            size_t bad = 0;
            for (size_t i = 0; i < n && !vals.empty(); ++i) {
                const Value& v = vals[std::min(i, vals.size() - 1)];  // a shorter list repeats its last value
                if (!v.empty() && !c->set(i, v)) ++bad;
            }
            if (bad) a.warnings.push_back(tr("%1 values could not be read as %2 and were left at the default.", std::to_string(bad), typeWord(*t)));
            if (vals.size() > 1 && vals.size() != n)
                a.warnings.push_back(tr("%1 values for %2 %3 elements: %4", std::to_string(vals.size()), std::to_string(n), domainWord(d),
                                        vals.size() < n ? tr("the last value repeats") : tr("the extra values are not used")));
            give(a, 0, gi, gi.a->with(std::move(c)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Gives every point (face, corner, edge, or the whole) of the geometry a named value: one value for all, or a list, one per element (a list from the data tree written as an attribute)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.expr", "Attribute Expression", cat);
        k.inputs = {geomPort(), in("Name", Type::Text, text("value")), domainPort(), in("Type", Type::Text, text("number")),
                    in("Expression", Type::Text, text("z"))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            Domain d;
            std::string name;
            size_t n = 0;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error) || !domainIn(a.in[2], d, error) || !hasIt(gi, d, n, error)) return false;
            const auto t = readType(words(a.in[3]).empty() ? "number" : words(a.in[3]));
            if (!t || *t == AType::Text) {
                error = tr("Type is number, integer, vector, colour or group here, not \"%1\".", words(a.in[3]));
                return false;
            }
            // A vector or colour takes one expression per part, split at ';'.
            std::vector<std::string> parts = splitValues(words(a.in[4]));
            const int want = components(*t);
            if (parts.size() == 1)
                while (int(parts.size()) < want) parts.push_back(parts[0]);
            if (int(parts.size()) < want) {
                error = tr("A %1 takes %2 expressions, split by ';'.", typeWord(*t), std::to_string(want));
                return false;
            }
            if (*t == AType::Colour && parts.size() == 3) parts.push_back("255");
            std::vector<std::vector<double>> vals(static_cast<size_t>(want));
            for (int q = 0; q < want; ++q)
                if (!evalPerElement(gi, d, parts[size_t(q)], vals[size_t(q)], error)) return false;
            auto c = makeColumn(name, d, *t, n);
            for (size_t i = 0; i < n; ++i) {
                double v[4] = {0, 0, 0, 255};
                for (int q = 0; q < want; ++q) v[q] = vals[size_t(q)][i];
                if (*t == AType::Flag) v[0] = v[0] != 0 ? 1 : 0;
                putComp(*c, i, v);
            }
            give(a, 0, gi, gi.a->with(std::move(c)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Gives every element a value worked out from an expression of where it is, its normal, its number and its other attributes (a vector: three expressions split by ';')"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.get", "Get Attribute", cat);
        k.inputs = {geomPort(), in("Name", Type::Text, text("value"))};
        k.outputs = {out("Values", Type::Any), out("Domain", Type::Text), out("Count", Type::Integer)};
        k.outputs[0].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            std::string name;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error)) return false;
            const Column* c = gi.a->find(name);
            if (!c && (name == "P" || name == "N")) {
                // Card 43D: the points' positions (or normals) as a list, as Element Code reads P and N, when no attribute
                // has that name (in the scoring an AI asked for Name=P first to place windows at a point cloud's points).
                if (name == "P")
                    for (const ON_3dPoint& p : elementPositions(*gi.g, Domain::Point)) a.out[0].push_back(Value::point(p));
                else
                    for (const ON_3dVector& n : elementNormals(*gi.g, Domain::Point)) a.out[0].push_back(Value::vector(n));
                a.out[1].push_back(Value::text(domainWord(Domain::Point)));
                a.out[2].push_back(Value::integer((long long)a.out[0].size()));
                return true;
            }
            if (!c) {
                error = tr("There is no attribute \"%1\" on this geometry.", name);
                return false;
            }
            for (size_t i = 0; i < c->size(); ++i) a.out[0].push_back(c->value(i));
            a.out[1].push_back(Value::text(domainWord(c->domain)));
            a.out[2].push_back(Value::integer((long long)c->size()));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "An attribute's values as a list, one per element in order, for the data tree's nodes"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.names", "Attribute List", cat);
        k.inputs = {geomPort()};
        k.outputs = {out("Names", Type::Text), out("Domains", Type::Text), out("Types", Type::Text), out("Counts", Type::Integer)};
        for (auto& p : k.outputs) p.list = true;
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            if (!geomIn(a.in[0], gi, error)) return false;
            for (const ColumnPtr& c : gi.a->columns) {
                a.out[0].push_back(Value::text(c->name));
                a.out[1].push_back(Value::text(domainWord(c->domain)));
                a.out[2].push_back(Value::text(typeWord(c->type)));
                a.out[3].push_back(Value::integer(c->isGroup() ? countOf(c->flag) : (long long)c->size()));
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The attributes and groups a geometry carries: names, domains, types, and how many elements (a group: how many are in it)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.promote", "Move Attribute", cat);
        k.inputs = {geomPort(), in("Name", Type::Text, text("value")), domainPort("face"), in("Mode", Type::Text, text("mean")),
                    maybe(in("New Name", Type::Text))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            Domain to;
            std::string name;
            size_t n = 0;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error) || !domainIn(a.in[2], to, error) || !hasIt(gi, to, n, error)) return false;
            const Column* c = gi.a->find(name);
            if (!c) {
                error = tr("There is no attribute \"%1\" on this geometry.", name);
                return false;
            }
            const auto how = readReduce(words(a.in[3]));
            if (!how) {
                error = tr("Mode is mean, sum, min or max, not \"%1\".", words(a.in[3]));
                return false;
            }
            std::string newName = words(a.in[4]);
            if (newName.empty()) newName = name;
            auto col = promoteColumn(*gi.g, *c, to, *how, newName);
            AttrPtr attrs = gi.a;
            if (newName == name) attrs = gi.a->without(name);
            give(a, 0, gi, attrs->with(std::move(col)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Moves an attribute to another domain: points to faces, faces to points, anything to the whole and back, combining the values met by mean, sum, min or max"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.transfer", "Transfer Attribute", cat);
        k.inputs = {geomPort(), in("Source", Type::Geometry), maybe(in("Names", Type::Text))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi, src;
            if (!geomIn(a.in[0], gi, error) || !geomIn(a.in[1], src, error)) return false;
            std::vector<std::string> names;
            for (const std::string& s : splitValues(words(a.in[2])))
                for (size_t p = 0, q; p <= s.size(); p = q + 1) {
                    q = s.find(',', p);
                    if (q == std::string::npos) q = s.size();
                    std::string w = s.substr(p, q - p);
                    while (!w.empty() && w.front() == ' ') w.erase(0, 1);
                    while (!w.empty() && w.back() == ' ') w.pop_back();
                    if (!w.empty()) names.push_back(w);
                }
            AttrPtr from = src.a;
            if (!names.empty()) {
                auto pick = std::make_shared<Attributes>();
                for (const std::string& n : names)
                    if (ColumnPtr c = src.a->findPtr(n)) pick->columns.push_back(c);
                    else a.warnings.push_back(tr("The source has no attribute \"%1\".", n));
                from = pick;
            }
            if (from->empty()) {
                error = tr("The source carries no attributes to transfer.");
                return false;
            }
            bool near = false;
            std::vector<std::string> dropped;
            AttrPtr got = carry({withAttributes(src.g, from)}, size_t(-1), *gi.g, near, dropped, false);
            if (!dropped.empty()) a.warnings.push_back(tr("Not transferred (this geometry has no such elements): %1", dropped.front()));
            auto attrs = std::make_shared<Attributes>(*gi.a);
            if (got)
                for (const ColumnPtr& c : got->columns) attrs = attrs->with(c);
            give(a, 0, gi, attrs);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Takes attributes from another geometry: each element gets the value of the source's nearest element of its kind (Names: which ones, split by commas; empty: all)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.remap", "Remap Attribute", cat);
        k.inputs = {geomPort(), in("Name", Type::Text, text("value")), maybe(in("From Min", Type::Number)), maybe(in("From Max", Type::Number)),
                    in("To Min", Type::Number, num(0)), in("To Max", Type::Number, num(1)), in("Clamp", Type::Boolean, boolean(true)),
                    maybe(in("Curve", Type::Geometry))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            std::string name;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error)) return false;
            const Column* c = gi.a->find(name);
            if (!c) {
                error = tr("There is no attribute \"%1\" on this geometry.", name);
                return false;
            }
            const int k = components(c->type);
            if (k == 0 || c->type == AType::Flag) {
                error = tr("Remap takes a number, integer, vector or colour attribute.");
                return false;
            }
            double lo = ON_DBL_MAX, hi = -ON_DBL_MAX, v[4];
            for (size_t i = 0; i < c->size(); ++i) {
                getComp(*c, i, v);
                for (int q = 0; q < k; ++q) lo = std::min(lo, v[q]), hi = std::max(hi, v[q]);
            }
            if (!a.in[2].empty()) lo = number(a.in[2]);
            if (!a.in[3].empty()) hi = number(a.in[3]);
            const double t0 = number(a.in[4]), t1 = number(a.in[5]);
            const bool clamp = yes(a.in[6]);
            // A curve drawn over x 0..1 shapes the mapping: y at x (its bounding box taken as the unit square).
            std::vector<ON_3dPoint> shape;
            if (const ON_Curve* cv = ON_Curve::Cast(geometryOf(a.in[7]))) {
                const ON_Interval dom = cv->Domain();
                for (int i = 0; i <= 256; ++i) shape.push_back(cv->PointAt(dom.ParameterAt(i / 256.0)));
                ON_BoundingBox box = cv->BoundingBox();
                const double w = box.m_max.x - box.m_min.x, h = box.m_max.y - box.m_min.y;
                for (auto& p : shape) p = ON_3dPoint(w > 0 ? (p.x - box.m_min.x) / w : 0, h > 0 ? (p.y - box.m_min.y) / h : 0, 0);
                std::sort(shape.begin(), shape.end(), [](const ON_3dPoint& p, const ON_3dPoint& q) { return p.x < q.x; });
            }
            auto through = [&](double t) {
                if (shape.empty()) return t;
                if (t <= shape.front().x) return shape.front().y;
                if (t >= shape.back().x) return shape.back().y;
                const auto it = std::lower_bound(shape.begin(), shape.end(), t, [](const ON_3dPoint& p, double x) { return p.x < x; });
                const ON_3dPoint& q = *it;
                const ON_3dPoint& p = *(it - 1);
                return q.x > p.x ? p.y + (q.y - p.y) * (t - p.x) / (q.x - p.x) : q.y;
            };
            auto col = std::make_shared<Column>(*c);
            for (size_t i = 0; i < col->size(); ++i) {
                getComp(*col, i, v);
                for (int q = 0; q < k; ++q) {
                    double t = hi != lo ? (v[q] - lo) / (hi - lo) : 0;
                    if (clamp) t = std::clamp(t, 0.0, 1.0);
                    v[q] = t0 + (t1 - t0) * through(t);
                }
                putComp(*col, i, v);
            }
            give(a, 0, gi, gi.a->with(std::move(col)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Maps an attribute's values from one range to another (From left empty: its own smallest and largest), optionally through a curve drawn over 0..1"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.random", "Random Attribute", cat);
        k.inputs = {geomPort(), in("Name", Type::Text, text("random")), domainPort(), in("Type", Type::Text, text("number")),
                    in("Min", Type::Number, num(0)), in("Max", Type::Number, num(1)), in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            Domain d;
            std::string name;
            size_t n = 0;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error) || !domainIn(a.in[2], d, error) || !hasIt(gi, d, n, error)) return false;
            const auto t = readType(words(a.in[3]).empty() ? "number" : words(a.in[3]));
            if (!t || *t == AType::Text) {
                error = tr("Type is number, integer, vector, colour or group here, not \"%1\".", words(a.in[3]));
                return false;
            }
            const double lo = number(a.in[4]), hi = number(a.in[5]);
            const long long seed = integerOf(a.in[6]);
            auto c = makeColumn(name, d, *t, n);
            for (size_t i = 0; i < n; ++i) {
                double v[4];
                for (unsigned q = 0; q < 4; ++q) {
                    const double r = hash01(seed, i, q);
                    v[q] = *t == AType::Colour ? (q == 3 ? 255 : r * 255) : *t == AType::Flag ? (r < 0.5 ? 0 : 1) : lo + (hi - lo) * r;
                    if (*t == AType::Integer) v[q] = std::floor(lo + (hi - lo + 1) * r);
                }
                putComp(*c, i, v);
            }
            give(a, 0, gi, gi.a->with(std::move(c)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Gives every element a random value between Min and Max (the same Seed gives the same values)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.blur", "Smooth Attribute", cat);
        k.inputs = {geomPort(), in("Name", Type::Text, text("value")), in("Iterations", Type::Integer, integer(5)), in("Strength", Type::Number, num(0.5))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            std::string name;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error)) return false;
            const Column* c = gi.a->find(name);
            if (!c) {
                error = tr("There is no attribute \"%1\" on this geometry.", name);
                return false;
            }
            const int k = components(c->type);
            if (k == 0) {
                error = tr("Smooth takes a number, integer, vector, colour or group attribute.");
                return false;
            }
            const long long it = std::clamp(integerOf(a.in[2]), 0ll, 1000ll);
            const double s = std::clamp(number(a.in[3]), 0.0, 1.0);
            const auto nb = elementNeighbours(*gi.g, c->domain);
            const size_t n = c->size();
            std::vector<double> cur(n * size_t(k)), next(n * size_t(k));
            for (size_t i = 0; i < n; ++i) getComp(*c, i, &cur[i * size_t(k)]);
            for (long long r = 0; r < it; ++r) {
                for (size_t i = 0; i < n; ++i)
                    for (int q = 0; q < k; ++q) {
                        double m = 0;
                        const auto& N = i < nb.size() ? nb[i] : std::vector<int>{};
                        for (int j : N) m += cur[size_t(j) * size_t(k) + size_t(q)];
                        const double here = cur[i * size_t(k) + size_t(q)];
                        next[i * size_t(k) + size_t(q)] = N.empty() ? here : here + s * (m / double(N.size()) - here);
                    }
                std::swap(cur, next);
            }
            auto col = std::make_shared<Column>(*c);
            for (size_t i = 0; i < n; ++i) putComp(*col, i, &cur[i * size_t(k)]);
            give(a, 0, gi, gi.a->with(std::move(col)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Smooths an attribute over the geometry: each step moves every value toward the mean of its neighbours by Strength"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.remove", "Remove Attribute", cat);
        k.inputs = {geomPort(), maybe(in("Names", Type::Text))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            if (!geomIn(a.in[0], gi, error)) return false;
            const std::string w = words(a.in[1]);
            if (w.empty()) {
                give(a, 0, gi, std::make_shared<Attributes>());  // all gone (kept empty so nothing is carried back)
                return true;
            }
            AttrPtr attrs = gi.a;
            for (const std::string& part : splitValues(w))
                for (size_t p = 0, q; p <= part.size(); p = q + 1) {
                    q = part.find(',', p);
                    if (q == std::string::npos) q = part.size();
                    std::string nm = part.substr(p, q - p);
                    while (!nm.empty() && nm.front() == ' ') nm.erase(0, 1);
                    while (!nm.empty() && nm.back() == ' ') nm.pop_back();
                    if (!nm.empty()) attrs = attrs->without(nm);
                }
            give(a, 0, gi, attrs);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Takes attributes and groups off a geometry (Names split by commas; empty: all of them)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.colour", "Colour by Attribute", cat);
        k.inputs = {geomPort(), in("Name", Type::Text, text("value"))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            std::string name;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error)) return false;
            const Column* c = gi.a->find(name);
            if (!c || (c->domain != Domain::Point && c->domain != Domain::Face)) {
                error = c ? tr("Colour by Attribute takes a point or face attribute.") : tr("There is no attribute \"%1\" on this geometry.", name);
                return false;
            }
            // Card 44A: a point cloud's points coloured (a cloud with a colour per point; drawn as coloured dots).
            if (const auto* pc = ON_PointCloud::Cast(gi.g.get()); pc && c->domain == Domain::Point) {
                double lo = ON_DBL_MAX, hi = -ON_DBL_MAX;
                for (size_t i = 0; i < c->size(); ++i) lo = std::min(lo, c->numberAt(i)), hi = std::max(hi, c->numberAt(i));
                auto cloud = std::make_shared<ON_PointCloud>(*pc);
                cloud->m_C.SetCount(0);
                cloud->m_C.Reserve(pc->m_P.Count());
                for (int v = 0; v < pc->m_P.Count(); ++v)
                    cloud->m_C.Append(size_t(v) >= c->size() ? ON_Color(128, 128, 128)
                                                              : c->type == AType::Colour ? c->col[size_t(v)] : ramp(hi > lo ? (c->numberAt(size_t(v)) - lo) / (hi - lo) : 0.5));
                a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(cloud), gi.a)));
                return true;
            }
            std::vector<int> faceOf, pointOf;
            auto m = meshForColour(*gi.g, faceOf, pointOf);
            if (!m) {
                error = tr("Only meshes, SubDs, surfaces and polysurfaces can be coloured.");
                return false;
            }
            double lo = ON_DBL_MAX, hi = -ON_DBL_MAX;
            for (size_t i = 0; i < c->size(); ++i) lo = std::min(lo, c->numberAt(i)), hi = std::max(hi, c->numberAt(i));
            std::vector<ON_3dPoint> pts;
            std::unique_ptr<NearestPoints> near;
            if (c->domain == Domain::Point) near = std::make_unique<NearestPoints>(elementPositions(*gi.g, Domain::Point));
            m->m_C.SetCapacity(m->m_V.Count());
            for (int v = 0; v < m->m_V.Count(); ++v) {
                int e = c->domain == Domain::Face ? faceOf[size_t(v)] : pointOf[size_t(v)];
                if (e < 0 && near) e = near->nearest(ON_3dPoint(m->m_V[v]));
                ON_Color col(128, 128, 128);
                if (e >= 0 && size_t(e) < c->size())
                    col = c->type == AType::Colour ? c->col[size_t(e)] : ramp(hi > lo ? (c->numberAt(size_t(e)) - lo) / (hi - lo) : 0.5);
                m->m_C.Append(col);
            }
            a.out[0].push_back(Value::geometry(GeomPtr(m)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A preview mesh coloured by a point or face attribute: blue for its smallest values to red for its largest (a colour attribute: its own colours)"));
        ks.push_back(std::move(k));
    }

    // ---------------------------------------------------------------- groups
    auto groupKind = [&](const char* key, const char* name, std::vector<Port> extra, const char* domain,
                         std::function<bool(RunArgs&, const GIn&, Domain, size_t, std::vector<unsigned char>&, std::string&)> pick,
                         const char* description) {
        NodeKind k = kind(key, name, cat);
        k.inputs = {geomPort(), in("Group", Type::Text, text("group")), domainPort(domain)};
        for (Port& p : extra) k.inputs.push_back(std::move(p));
        k.outputs = {out("Geometry", Type::Geometry), out("Count", Type::Integer)};
        k.run = [pick](RunArgs& a, std::string& error) {
            GIn gi;
            Domain d;
            std::string name;
            size_t n = 0;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error, "Group") || !domainIn(a.in[2], d, error) || !hasIt(gi, d, n, error))
                return false;
            std::vector<unsigned char> f(n, 0);
            if (!pick(a, gi, d, n, f, error)) return false;
            const long long count = countOf(f);
            give(a, 0, gi, withGroup(gi, name, d, std::move(f)));
            a.out[1].push_back(Value::integer(count));
            return true;
        };
        addKindDescription(k.key, description);
        ks.push_back(std::move(k));
    };

    groupKind("group.normal", "Group by Normal", {in("Direction", Type::Vector, vector(0, 0, 1)), in("Angle", Type::Number, num(30))}, "face",
              [](RunArgs& a, const GIn& gi, Domain d, size_t n, std::vector<unsigned char>& f, std::string&) {
                  ON_3dVector dir = vectorOf(a.in[3]);
                  dir.Unitize();
                  const double cosA = std::cos(number(a.in[4]) * ON_PI / 180.0);
                  const auto nrm = elementNormals(*gi.g, d);
                  for (size_t i = 0; i < n && i < nrm.size(); ++i) f[i] = nrm[i].IsZero() ? 0 : (ON_DotProduct(nrm[i], dir) >= cosA - 1e-12 ? 1 : 0);
                  return true;
              },
              QT_TRANSLATE_NOOP("DNURBS", "A group of the elements whose normal is within Angle degrees of Direction (roofs: up, 30)"));
    groupKind("group.box", "Group by Box", {in("Box", Type::Geometry), in("Inside", Type::Boolean, boolean(true))}, "point",
              [](RunArgs& a, const GIn& gi, Domain d, size_t n, std::vector<unsigned char>& f, std::string& error) {
                  const ON_Geometry* b = geometryOf(a.in[3]);
                  if (!b) {
                      error = tr("Box takes a geometry (its bounding box is used).");
                      return false;
                  }
                  const ON_BoundingBox box = b->BoundingBox();
                  const bool inside = yes(a.in[4]);
                  const auto pos = elementPositions(*gi.g, d);
                  for (size_t i = 0; i < n && i < pos.size(); ++i) f[i] = box.IsPointIn(pos[i]) == inside ? 1 : 0;
                  return true;
              },
              QT_TRANSLATE_NOOP("DNURBS", "A group of the elements whose centre is inside (or outside) a geometry's bounding box"));
    groupKind("group.range", "Group by Range", {in("Attribute", Type::Text, text("value")), in("Min", Type::Number, num(0)), in("Max", Type::Number, num(1))}, "point",
              [](RunArgs& a, const GIn& gi, Domain d, size_t n, std::vector<unsigned char>& f, std::string& error) {
                  const std::string an = words(a.in[3]);
                  const Column* c = gi.a->find(an);
                  if (!c) {
                      error = tr("There is no attribute \"%1\" on this geometry.", an);
                      return false;
                  }
                  if (c->domain != d) {
                      error = tr("\"%1\" is on the %2 elements; set Domain to %2.", an, domainWord(c->domain));
                      return false;
                  }
                  const double lo = number(a.in[4]), hi = number(a.in[5]);
                  for (size_t i = 0; i < n && i < c->size(); ++i) {
                      const double v = c->numberAt(i);
                      f[i] = v >= lo && v <= hi ? 1 : 0;
                  }
                  return true;
              },
              QT_TRANSLATE_NOOP("DNURBS", "A group of the elements whose attribute is between Min and Max"));
    groupKind("group.expr", "Group by Expression", {in("Expression", Type::Text, text("z > 0"))}, "point",
              [](RunArgs& a, const GIn& gi, Domain d, size_t n, std::vector<unsigned char>& f, std::string& error) {
                  std::vector<double> v;
                  if (!evalPerElement(gi, d, words(a.in[3]), v, error)) return false;
                  for (size_t i = 0; i < n && i < v.size(); ++i) f[i] = v[i] != 0 && std::isfinite(v[i]) ? 1 : 0;
                  return true;
              },
              QT_TRANSLATE_NOOP("DNURBS", "A group of the elements for which an expression is true (not 0); the variables are Attribute Expression's"));
    groupKind("group.boundary", "Group Boundary", {}, "edge",
              [](RunArgs&, const GIn& gi, Domain d, size_t n, std::vector<unsigned char>& f, std::string&) {
                  const auto b = boundaryElements(*gi.g, d);
                  for (size_t i = 0; i < n && i < b.size(); ++i) f[i] = b[i];
                  return true;
              },
              QT_TRANSLATE_NOOP("DNURBS", "A group of the elements on an open edge of the geometry (edges with one face, their points, the faces along them)"));
    groupKind("group.random", "Group Random", {in("Ratio", Type::Number, num(0.5)), in("Seed", Type::Integer, integer(1))}, "face",
              [](RunArgs& a, const GIn&, Domain, size_t n, std::vector<unsigned char>& f, std::string&) {
                  const double r = std::clamp(number(a.in[3]), 0.0, 1.0);
                  const long long seed = integerOf(a.in[4]);
                  for (size_t i = 0; i < n; ++i) f[i] = hash01(seed, i, 7) < r ? 1 : 0;
                  return true;
              },
              QT_TRANSLATE_NOOP("DNURBS", "A group of about Ratio of the elements, picked at random (the same Seed picks the same)"));

    {
        NodeKind k = kind("group.combine", "Combine Groups", cat);
        k.inputs = {geomPort(), in("A", Type::Text, text("a")), in("B", Type::Text, text("b")), in("Operation", Type::Text, text("union")),
                    in("Result", Type::Text, text("group"))};
        k.outputs = {out("Geometry", Type::Geometry), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            std::string an, bn, rn;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], an, error, "A") || !nameIn(a.in[2], bn, error, "B") ||
                !nameIn(a.in[4], rn, error, "Result"))
                return false;
            Domain da, db;
            auto A = groupFlags(gi, an, da, error);
            if (!error.empty()) return false;
            auto B = groupFlags(gi, bn, db, error);
            if (!error.empty()) return false;
            if (da != db || A.size() != B.size()) {
                error = tr("\"%1\" is a %2 group and \"%3\" a %4 group: combine groups of one domain.", an, domainWord(da), bn, domainWord(db));
                return false;
            }
            std::string op = words(a.in[3]);
            for (char& c : op) c = char(std::tolower((unsigned char)c));
            for (size_t i = 0; i < A.size(); ++i) {
                const bool x = A[i], y = B[i];
                bool r;
                if (op == "union" || op == "or" || op.empty()) r = x || y;
                else if (op == "intersect" || op == "intersection" || op == "and") r = x && y;
                else if (op == "difference" || op == "subtract" || op == "minus") r = x && !y;
                else if (op == "xor" || op == "either") r = x != y;
                else {
                    error = tr("Operation is union, intersect, difference or xor, not \"%1\".", op);
                    return false;
                }
                A[i] = r ? 1 : 0;
            }
            const long long count = countOf(A);
            give(a, 0, gi, withGroup(gi, rn, da, std::move(A)));
            a.out[1].push_back(Value::integer(count));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Two groups of one domain combined into a group: union, intersect, difference (A not B) or xor"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("group.grow", "Grow Group", cat);
        k.inputs = {geomPort(), in("Group", Type::Text, text("group")), in("Steps", Type::Integer, integer(1)), maybe(in("Result", Type::Text))};
        k.outputs = {out("Geometry", Type::Geometry), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            std::string name;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error, "Group")) return false;
            Domain d;
            auto f = groupFlags(gi, name, d, error);
            if (!error.empty()) return false;
            const long long steps = std::clamp(integerOf(a.in[2]), -1000ll, 1000ll);
            const auto nb = elementNeighbours(*gi.g, d);
            for (long long s = 0; s < std::llabs(steps); ++s) {
                std::vector<unsigned char> g = f;
                for (size_t i = 0; i < f.size() && i < nb.size(); ++i) {
                    if (steps > 0 && f[i])
                        for (int j : nb[i]) g[size_t(j)] = 1;
                    if (steps < 0 && f[i])
                        for (int j : nb[i])
                            if (!f[size_t(j)]) {
                                g[i] = 0;
                                break;
                            }
                }
                f = std::move(g);
            }
            std::string rn = words(a.in[3]);
            if (rn.empty()) rn = name;
            const long long count = countOf(f);
            give(a, 0, gi, withGroup(gi, rn, d, std::move(f)));
            a.out[1].push_back(Value::integer(count));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A group grown by its neighbours Steps times (a negative Steps shrinks it from its edge)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("group.delete", "Delete by Group", cat);
        k.inputs = {geomPort(), in("Group", Type::Text, text("group")), in("Invert", Type::Boolean, boolean(false))};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            std::string name;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error, "Group")) return false;
            Domain d;
            auto f = groupFlags(gi, name, d, error);
            if (!error.empty()) return false;
            if (d == Domain::Vertex || d == Domain::Edge) {  // card 44B: corner and edge groups go with the faces they touch
                f = facesTouching(*gi.g, d, f);
                d = Domain::Face;
            }
            const bool invert = yes(a.in[2]);
            for (auto& x : f) x = (x != 0) == invert ? 1 : 0;  // kept: not in the group (or, inverted, in it)
            GeomPtr r = keepElements(gi, d, f, error);
            if (!r) {
                if (error.empty()) a.warnings.push_back(tr("Nothing is left."));
                return error.empty();
            }
            a.out[0].push_back(Value::geometry(r));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The geometry without the points or faces of a group (Invert: only them); attributes stay with the elements kept"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("group.split", "Split by Group", cat);
        k.inputs = {geomPort(), in("Group", Type::Text, text("group"))};
        k.outputs = {out("Inside", Type::Geometry), out("Outside", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            std::string name;
            if (!geomIn(a.in[0], gi, error) || !nameIn(a.in[1], name, error, "Group")) return false;
            Domain d;
            auto f = groupFlags(gi, name, d, error);
            if (!error.empty()) return false;
            if (d == Domain::Vertex || d == Domain::Edge) {  // card 44B
                f = facesTouching(*gi.g, d, f);
                d = Domain::Face;
            }
            std::vector<unsigned char> g(f.size());
            for (size_t i = 0; i < f.size(); ++i) g[i] = f[i] ? 0 : 1;
            GeomPtr in = keepElements(gi, d, f, error);
            if (!error.empty()) return false;
            GeomPtr outside = keepElements(gi, d, g, error);
            if (!error.empty()) return false;
            if (in) a.out[0].push_back(Value::geometry(in));
            if (outside) a.out[1].push_back(Value::geometry(outside));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The geometry cut in two by a point or face group: the part in the group and the rest, each keeping its attributes"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("group.colour", "Colour by Group", cat);
        k.inputs = {geomPort(), maybe(in("Groups", Type::Text))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            GIn gi;
            if (!geomIn(a.in[0], gi, error)) return false;
            std::vector<const Column*> groups;
            const std::string w = words(a.in[1]);
            for (const ColumnPtr& c : gi.a->columns)
                if (c->isGroup() && (c->domain == Domain::Point || c->domain == Domain::Face)) {
                    bool want = w.empty();
                    for (const std::string& s : splitValues(w))
                        for (size_t p = 0, q; p <= s.size(); p = q + 1) {
                            q = s.find(',', p);
                            if (q == std::string::npos) q = s.size();
                            std::string nm = s.substr(p, q - p);
                            while (!nm.empty() && nm.front() == ' ') nm.erase(0, 1);
                            while (!nm.empty() && nm.back() == ' ') nm.pop_back();
                            if (nm == c->name) want = true;
                        }
                    if (want) groups.push_back(c.get());
                }
            if (groups.empty()) {
                error = tr("This geometry has no point or face groups to colour.");
                return false;
            }
            std::vector<int> faceOf, pointOf;
            auto m = meshForColour(*gi.g, faceOf, pointOf);
            if (!m) {
                error = tr("Only meshes, SubDs, surfaces and polysurfaces can be coloured.");
                return false;
            }
            static const ON_Color palette[] = {ON_Color(230, 80, 60), ON_Color(60, 150, 230), ON_Color(240, 190, 40), ON_Color(80, 180, 100),
                                               ON_Color(170, 90, 200), ON_Color(240, 130, 40), ON_Color(40, 190, 190), ON_Color(220, 90, 150)};
            std::unique_ptr<NearestPoints> near;
            for (int v = 0; v < m->m_V.Count(); ++v) {
                ON_Color col(200, 200, 200);
                for (size_t gi2 = 0; gi2 < groups.size(); ++gi2) {
                    const Column* c = groups[gi2];
                    int e = c->domain == Domain::Face ? faceOf[size_t(v)] : pointOf[size_t(v)];
                    if (e < 0 && c->domain == Domain::Point) {
                        if (!near) near = std::make_unique<NearestPoints>(elementPositions(*gi.g, Domain::Point));
                        e = near->nearest(ON_3dPoint(m->m_V[v]));
                    }
                    if (e >= 0 && size_t(e) < c->size() && c->flag[size_t(e)]) col = palette[gi2 % 8];
                }
                m->m_C.Append(col);
            }
            a.out[0].push_back(Value::geometry(GeomPtr(m)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A preview mesh with each group's points or faces in a colour of its own and the rest light grey (Groups: which, split by commas; empty: all)"));
        ks.push_back(std::move(k));
    }
    (void)kExprVarsHelp;
    return ks;
}

[[maybe_unused]] const bool attributeKindsAdded = addKindSource([] { return attributeKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib

// Card 43C: For Each's connected and group pieces (LoopBlocks.cpp).
dn::nodes::attr::GeomPtr dn::nodes::attr::keepOnly(const GeomPtr& g, Domain d, const std::vector<unsigned char>& keep, std::string& error)
{
    if (!g) return nullptr;
    kindlib::GIn gi;
    gi.g = g;
    gi.a = attributesOf(g);
    if (!gi.a) gi.a = std::make_shared<Attributes>();
    return kindlib::keepElements(gi, d, keep, error);
}

// Card 43B: the element code's remove() on geometry other than meshes and point clouds (AttrOps.h).
dn::nodes::attr::GeomPtr dn::nodes::attr::keepElementsCarrying(const GeomPtr& g, Domain d, const std::vector<unsigned char>& keep, std::string& error)
{
    return keepOnly(g, d, keep, error);
}
