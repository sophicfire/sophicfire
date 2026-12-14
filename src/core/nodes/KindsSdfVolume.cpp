// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54D (docs/commands/batch54_plan.md, "54D 成套的体积节点"): volume nodes for SDFs. SDF Offset grows or shrinks
// (exactly, with Exact=Yes: the distance worked out again on a grid first, so blended fields offset true); SDF Open
// Close fills gaps or takes off thin bits; SDF Smooth averages the distance on a grid; SDF Blend goes from one SDF to
// another; SDF Smooth Union All melts a list together; SDF Sample reads the distance, normal and nearest surface point
// at points; SDF Info gives volume, area, box and part counts. The grid ones give a sampled part (an SDF Field leaf).
// Our own code.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>

#include "core/Interrupt.h"
#include "core/Measure.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/Tr.h"
#include "core/VoxelField.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

bool stopped(const RunArgs& a) { return (a.ctx.cancel && a.ctx.cancel->load()) || dn::interrupted(); }

// The SDF a value carries, in the model's space, with the resolution it asks for.
struct SdfIn {
    SdfNode root;
    int resolution = 128;
};

std::optional<SdfIn> sdfValueOf(const Data& d)
{
    const ON_Geometry* g = geometryOf(d);
    if (!g) return std::nullopt;
    auto o = sdfOf(*g);
    if (!o) return std::nullopt;
    SdfIn s;
    s.root = o->tree.root;
    s.root.xform = o->toWorld * s.root.xform;
    s.root.op = SdfOp::Union, s.root.blend = 0;
    s.resolution = o->tree.resolution;
    return s;
}

bool sdfArg(const RunArgs& a, size_t i, SdfIn& out, std::string& error)
{
    auto s = sdfValueOf(a.in[i]);
    if (!s) return error = tr("SDF takes an SDF (from an SDF node, or an SDF object from the model)."), false;
    out = std::move(*s);
    return true;
}

SdfTree treeOf(SdfNode root)
{
    SdfTree t;
    t.root.children.push_back(std::move(root));
    return t;
}

Value carryTree(SdfNode root)
{
    SdfTree t;
    if (root.isGroup() && root.xform.IsIdentity() && root.mods.empty()) t.root = std::move(root);
    else t.root.children.push_back(std::move(root));
    t.root.name = "SDF";
    return Value::geometry(std::make_shared<const ON_Mesh>(sdfCarrier(t)));
}

Value carryGrid(std::shared_ptr<const ScalarGrid> grid, const char* name)
{
    SdfNode part;
    part.shape = SdfShape::Field;
    part.name = name;
    part.field = std::move(grid);
    SdfTree t;
    t.root.children.push_back(std::move(part));
    t.root.name = "SDF";
    return Value::geometry(std::make_shared<const ON_Mesh>(sdfCarrier(t)));
}

// fn(k) for every slice k of nz, over the machine's threads; false when stopped.
template <class F>
bool eachSlice(const RunArgs& a, size_t nz, F fn)
{
    std::atomic<size_t> next{0};
    std::atomic<bool> stop{false};
    const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    auto work = [&] {
        for (size_t k; !stop.load() && (k = next.fetch_add(1)) < nz;) {
            if (stopped(a)) stop = true;
            else fn(k);
        }
    };
    std::vector<std::thread> pool;
    for (unsigned i = 1; i < nt; ++i) pool.emplace_back(work);
    work();
    for (auto& t : pool) t.join();
    return !stop.load();
}

int cellsFor(const Data& d, int own)
{
    const long long r = integerOf(d);
    return int(std::clamp<long long>(r > 0 ? r : std::min(own, 160), 16, 320));
}

// The tree's distance on a grid over `box` grown by `pad`, about `cells` along its longest side.
std::shared_ptr<ScalarGrid> sampled(const RunArgs& a, const SdfTree& t, const ON_BoundingBox& box, int cells, double pad,
                                    std::string& error)
{
    if (!box.IsValid()) return error = tr("The SDF has no size (an endless shape alone cannot be sampled)."), nullptr;
    const double h = gridStepFor(box, cells);
    auto g = std::make_shared<ScalarGrid>(ScalarGrid::over(box, h, pad + 3 * h));
    if (g->count() > 30000000) return error = tr("The grid would be too large: a lower Resolution."), nullptr;
    g->v.assign(g->count(), 0.f);
    SdfField f(t);
    if (!eachSlice(a, g->nz, [&](size_t k) {
            for (size_t j = 0; j < g->ny; ++j)
                for (size_t i = 0; i < g->nx; ++i) g->v[g->at(i, j, k)] = float(f.distance(g->node(i, j, k)));
        }))
        return error = tr("Stopped."), nullptr;
    return g;
}

// The grid's values made true distances again (to the surface where they cross 0, sign kept), within `band`; further
// out they are +-band (less than the truth, which is safe for an SDF).
bool redistance(const RunArgs& a, ScalarGrid& g, double band, std::string& error)
{
    ON_Mesh m = isoSurface(g, 0);
    if (m.m_F.Count() == 0) return error = tr("The SDF has no surface in its box."), false;
    // Slivers (a corner of the surface on a grid node gives triangles of no area) stay in: closestOnTriangle gives
    // their nearest point on their sides (card 54-FIX), so they never make a node look nearer than it is.
    TriangleTree tree(trianglesOfMeshes({&m}));
    if (!eachSlice(a, g.nz, [&](size_t k) {
            for (size_t j = 0; j < g.ny; ++j)
                for (size_t i = 0; i < g.nx; ++i) {
                    float& v = g.v[g.at(i, j, k)];
                    const auto n = tree.nearest(g.node(i, j, k), band);
                    const double d = n.triangle >= 0 ? std::min(n.distance, band) : band;
                    v = float(v < 0 ? -d : d);
                }
        }))
        return error = tr("Stopped."), false;
    return true;
}

// Separable box average, `width` nodes each side, `passes` times (the grid's edges clamped).
void boxBlur(ScalarGrid& g, int width, int passes)
{
    std::vector<float> line;
    const size_t n[3] = {g.nx, g.ny, g.nz};
    for (int p = 0; p < passes; ++p)
        for (int axis = 0; axis < 3; ++axis) {
            const size_t len = n[axis];
            line.resize(len);
            const size_t stride = axis == 0 ? 1 : axis == 1 ? g.nx : g.nx * g.ny;
            const size_t o1 = axis == 0 ? g.ny : g.nx, o2 = axis == 2 ? g.ny : g.nz;
            for (size_t b = 0; b < o2; ++b)
                for (size_t c = 0; c < o1; ++c) {
                    size_t base = 0;
                    if (axis == 0) base = g.at(0, c, b);
                    else if (axis == 1) base = g.at(c, 0, b);
                    else base = g.at(c, b, 0);
                    for (size_t s = 0; s < len; ++s) line[s] = g.v[base + s * stride];
                    for (size_t s = 0; s < len; ++s) {
                        double sum = 0;
                        for (int w = -width; w <= width; ++w)
                            sum += line[size_t(std::clamp<long long>((long long)s + w, 0, (long long)len - 1))];
                        g.v[base + s * stride] = float(sum / (2 * width + 1));
                    }
                }
        }
}

ON_BoundingBox boundsOf(const SdfTree& t) { return sdfBounds(t); }

NodeKind offsetKind()
{
    NodeKind k = kind("sdf.offset", "SDF Offset", "SDF");
    k.inputs = {in("SDF", Type::Geometry), in("Distance", Type::Number, num(1)), in("Exact", Type::Boolean, boolean(false)),
                in("Resolution", Type::Integer, integer(0))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        SdfIn s;
        if (!sdfArg(a, 0, s, error)) return false;
        const double d = number(a.in[1]);
        if (!std::isfinite(d)) return error = tr("Distance must be a finite number."), false;
        if (!yes(a.in[2])) {
            SdfModifier m;
            m.kind = SdfModKind::Round;
            m.a = d;
            SdfNode g;
            g.shape = SdfShape::Group;
            g.name = "Offset";
            g.children.push_back(std::move(s.root));
            g.mods.push_back(m);
            SdfNode outer;
            outer.shape = SdfShape::Group;
            outer.children.push_back(std::move(g));
            a.out[0].push_back(carryTree(std::move(outer)));
            return true;
        }
        const SdfTree t = treeOf(std::move(s.root));
        const int cells = cellsFor(a.in[3], s.resolution);
        const ON_BoundingBox box = boundsOf(t);
        auto g = sampled(a, t, box, cells, std::max(0.0, d), error);
        if (!g) return false;
        if (!redistance(a, *g, std::abs(d) + 4 * g->h, error)) return false;
        for (float& v : g->v) v -= float(d);
        a.out[0].push_back(carryGrid(g, "Offset"));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "Grows an SDF by Distance (less than 0: shrinks it). Exact=Yes works the distance out again on a grid first (Resolution cells along the longest side, 0: the SDF's own), so blended and bent shapes offset by exactly Distance; else the distance is taken as it is"));
    return k;
}

NodeKind morphKind()
{
    NodeKind k = kind("sdf.morph", "SDF Open Close", "SDF");
    k.inputs = {in("SDF", Type::Geometry), in("Mode", Type::Text, text("Close")), in("Radius", Type::Number, num(1)),
                in("Resolution", Type::Integer, integer(0))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        SdfIn s;
        if (!sdfArg(a, 0, s, error)) return false;
        std::string mode = words(a.in[1]);
        std::transform(mode.begin(), mode.end(), mode.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (mode != "close" && mode != "open") return error = tr("Mode takes Close or Open."), false;
        const double r = number(a.in[2]);
        if (!(r > 0) || !std::isfinite(r)) return error = tr("Radius must be more than zero."), false;
        const SdfTree t = treeOf(std::move(s.root));
        const int cells = cellsFor(a.in[3], s.resolution);
        auto g = sampled(a, t, boundsOf(t), cells, r, error);
        if (!g) return false;
        const double band = r + 4 * g->h;
        // Close: grow then shrink (gaps and small holes filled); Open: shrink then grow (thin bits taken off).
        const float first = mode == "close" ? float(r) : float(-r);
        if (!redistance(a, *g, band, error)) return false;
        for (float& v : g->v) v -= first;
        if (!redistance(a, *g, band, error)) return false;
        for (float& v : g->v) v += first;
        a.out[0].push_back(carryGrid(g, mode == "close" ? "Close" : "Open"));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "Close (grows an SDF by Radius, then shrinks it back: gaps and holes narrower than twice Radius are filled) or Open (shrinks, then grows: bits thinner than twice Radius are taken off), on a grid of Resolution cells along the longest side (0: the SDF's own)"));
    return k;
}

NodeKind smoothKind()
{
    NodeKind k = kind("sdf.smooth", "SDF Smooth", "SDF");
    k.inputs = {in("SDF", Type::Geometry), in("Iterations", Type::Integer, integer(2)), in("Width", Type::Integer, integer(1)),
                in("Resolution", Type::Integer, integer(0))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        SdfIn s;
        if (!sdfArg(a, 0, s, error)) return false;
        const int passes = int(std::clamp<long long>(integerOf(a.in[1]), 0, 50));
        const int width = int(std::clamp<long long>(integerOf(a.in[2]), 1, 8));
        const SdfTree t = treeOf(std::move(s.root));
        const int cells = cellsFor(a.in[3], s.resolution);
        const ON_BoundingBox box = boundsOf(t);
        if (!box.IsValid()) return error = tr("The SDF has no size (an endless shape alone cannot be sampled)."), false;
        const double h = gridStepFor(box, cells);
        auto g = sampled(a, t, box, cells, h * width * passes, error);
        if (!g) return false;
        boxBlur(*g, width, passes);
        a.out[0].push_back(carryGrid(g, "Smooth"));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "Smooths an SDF: its distance averaged over Width grid steps each way, Iterations times, on a grid of Resolution cells along the longest side (0: the SDF's own); sharp edges round off and noise calms down"));
    return k;
}

NodeKind blendKind()
{
    NodeKind k = kind("sdf.blend", "SDF Blend", "SDF");
    k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry), in("T", Type::Number, num(0.5)), in("Resolution", Type::Integer, integer(0))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        SdfIn A, B;
        if (!sdfArg(a, 0, A, error) || !sdfArg(a, 1, B, error)) return false;
        const double tt = number(a.in[2]);
        if (!std::isfinite(tt)) return error = tr("T must be a finite number."), false;
        if (tt <= 0 || tt >= 1) {
            a.out[0].push_back(carryTree(std::move(tt <= 0 ? A.root : B.root)));
            return true;
        }
        const SdfTree ta = treeOf(std::move(A.root)), tb = treeOf(std::move(B.root));
        ON_BoundingBox box = boundsOf(ta);
        box.Union(boundsOf(tb));
        if (!box.IsValid()) return error = tr("The SDF has no size (an endless shape alone cannot be sampled)."), false;
        const int cells = cellsFor(a.in[3], std::max(A.resolution, B.resolution));
        const double h = gridStepFor(box, cells);
        auto g = std::make_shared<ScalarGrid>(ScalarGrid::over(box, h, 3 * h));
        if (g->count() > 30000000) return error = tr("The grid would be too large: a lower Resolution."), false;
        g->v.assign(g->count(), 0.f);
        SdfField fa(ta), fb(tb);
        if (!eachSlice(a, g->nz, [&](size_t kk) {
                for (size_t j = 0; j < g->ny; ++j)
                    for (size_t i = 0; i < g->nx; ++i) {
                        const ON_3dPoint p = g->node(i, j, kk);
                        g->v[g->at(i, j, kk)] = float((1 - tt) * fa.distance(p) + tt * fb.distance(p));
                    }
            }))
            return error = tr("Stopped."), false;
        a.out[0].push_back(carryGrid(g, "Blend"));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "The shape between two SDFs: T 0 is A, 1 is B, between the distances mixed (on a grid of Resolution cells along the longest side, 0: the SDFs' own); a row of T values gives the steps of A turning into B"));
    return k;
}

NodeKind unionAllKind()
{
    NodeKind k = kind("sdf.union_all", "SDF Smooth Union All", "SDF");
    k.inputs = {whole("SDFs", Type::Geometry), in("Blend", Type::Number, num(1))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const double blend = number(a.in[1]);
        if (!(blend >= 0) || !std::isfinite(blend)) return error = tr("Blend cannot be less than zero."), false;
        SdfNode g;
        g.shape = SdfShape::Group;
        g.name = "SDF";
        for (const Value& v : a.in[0]) {
            auto s = sdfValueOf(Data{v});
            if (!s) return error = tr("SDFs takes SDFs (from SDF nodes, or SDF objects from the model)."), false;
            s->root.blend = g.children.empty() ? 0 : blend;
            g.children.push_back(std::move(s->root));
        }
        if (g.children.empty()) return error = tr("SDFs takes SDFs (from SDF nodes, or SDF objects from the model)."), false;
        a.out[0].push_back(carryTree(std::move(g)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "A whole list of SDFs melted together with the same smooth Blend radius at every seam (as SDF Union between each in turn, without wiring them two by two)"));
    return k;
}

NodeKind sampleKind()
{
    NodeKind k = kind("sdf.sample", "SDF Sample", "SDF");
    k.inputs = {in("SDF", Type::Geometry), in("Point", Type::Point, point(0, 0, 0))};
    k.outputs = {out("Distance", Type::Number), out("Normal", Type::Vector), out("Closest", Type::Point), out("Inside", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        SdfIn s;
        if (!sdfArg(a, 0, s, error)) return false;
        const SdfTree t = treeOf(std::move(s.root));
        const ON_BoundingBox box = boundsOf(t);
        const double e = std::max(1e-6, (box.IsValid() ? box.Diagonal().Length() : 1.0) * 1e-5);
        auto grad = [&](const ON_3dPoint& p) {
            ON_3dVector n(sdfDistance(t, p + ON_3dVector(e, 0, 0)) - sdfDistance(t, p - ON_3dVector(e, 0, 0)),
                          sdfDistance(t, p + ON_3dVector(0, e, 0)) - sdfDistance(t, p - ON_3dVector(0, e, 0)),
                          sdfDistance(t, p + ON_3dVector(0, 0, e)) - sdfDistance(t, p - ON_3dVector(0, 0, e)));
            n.Unitize();
            return n;
        };
        const ON_3dPoint p = pointOf(a.in[1]);
        if (!p.IsValid()) return error = tr("Point takes a point."), false;
        const double d = sdfDistance(t, p);
        const ON_3dVector n = grad(p);
        ON_3dPoint q = p;
        for (int i = 0; i < 8; ++i) {
            const double dq = sdfDistance(t, q);
            if (std::abs(dq) < e * 0.1) break;
            q = q - dq * grad(q);
        }
        a.out[0].push_back(Value::number(d));
        a.out[1].push_back(Value::vector(n));
        a.out[2].push_back(Value::point(q));
        a.out[3].push_back(Value::boolean(d < 0));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "Reads an SDF at points: the signed distance (less than 0 inside), the normal (which way the distance grows), the nearest point on the surface and whether the point is inside"));
    return k;
}

NodeKind infoKind()
{
    NodeKind k = kind("sdf.info", "SDF Info", "SDF");
    k.inputs = {in("SDF", Type::Geometry), in("Resolution", Type::Integer, integer(0))};
    k.outputs = {out("Volume", Type::Number), out("Area", Type::Number), out("Box", Type::Geometry), out("Parts", Type::Integer),
                 out("Exact Parts", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        SdfIn s;
        if (!sdfArg(a, 0, s, error)) return false;
        const SdfTree t = treeOf(std::move(s.root));
        SdfMeshSettings ms;
        ms.resolution = cellsFor(a.in[1], s.resolution);
        auto cancel = a.ctx.cancel;
        const ON_Mesh m = sdfMesh(t, ms, [cancel](double) { return !(cancel && cancel->load()) && !dn::interrupted(); });
        if (m.m_F.Count() == 0) return error = stopped(a) ? tr("Stopped.") : tr("The SDF has no surface in its box."), false;
        double area = 0;
        for (int f = 0; f < m.m_F.Count(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            const ON_3dPoint p0 = m.Vertex(F.vi[0]), p1 = m.Vertex(F.vi[1]), p2 = m.Vertex(F.vi[2]), p3 = m.Vertex(F.vi[3]);
            area += 0.5 * ON_CrossProduct(p1 - p0, p2 - p0).Length();
            if (F.IsQuad()) area += 0.5 * ON_CrossProduct(p2 - p0, p3 - p0).Length();
        }
        const ON_BoundingBox b = m.BoundingBox();
        ON_3dPoint corners[8] = {b.Corner(0, 0, 0), b.Corner(1, 0, 0), b.Corner(1, 1, 0), b.Corner(0, 1, 0),
                                 b.Corner(0, 0, 1), b.Corner(1, 0, 1), b.Corner(1, 1, 1), b.Corner(0, 1, 1)};
        int exact = 0;
        for (const SdfExactPart& p : sdfExactParts(t)) exact += p.exact ? 1 : 0;
        a.out[0].push_back(Value::number(std::abs(meshVolume(m))));
        a.out[1].push_back(Value::number(area));
        a.out[2].push_back(geometry(ON_BrepBox(corners)));
        a.out[3].push_back(Value::integer(sdfPartCount(t)));
        a.out[4].push_back(Value::integer(exact));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "An SDF's volume and surface area (measured on its mesh at Resolution cells along the longest side, 0: the SDF's own), its bounding box, how many parts it has and how many of them Keep=Exact keeps as they are"));
    return k;
}

}  // namespace

[[maybe_unused]] const bool sdfVolumeKindsAdded = addKindSource([] {
    return std::vector<NodeKind>{offsetKind(), morphKind(), smoothKind(), blendKind(), unionAllKind(), sampleKind(), infoKind()};
});

}  // namespace dn::nodes::kindlib
