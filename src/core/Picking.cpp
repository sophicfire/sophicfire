// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Picking.h"

#include <optional>
#include "core/GenRecord.h"
#include "core/CacheRegistry.h"  // card MEM1
#include "core/UndoEditMore.h"
#include "core/Cage.h"
#include "core/ClippingPlane.h"
#include "core/ClippingSection.h"
#include "core/Blocks.h"

#include "core/Annotation.h"
#include "core/Dimension.h"
#include "core/Hatch.h"

#include "core/Meshing.h"

#include "core/ControlPoints.h"
#include "core/SubD.h"
#include "core/SketchModel.h"
#include "core/SubDView.h"
#include "core/SurfaceTools.h"  // card 58A
#include "core/Terrain.h"  // batch 15, terrain card

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <array>
#include <mutex>

namespace dn {

namespace {

double distanceToSegment(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector ab = b - a, ap = p - a;
    const double len2 = ab * ab;
    const double t = len2 > 0 ? std::clamp((ap * ab) / len2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * ab);
}

struct Rect {
    double x0, y0, x1, y1;
    bool contains(const ON_2dPoint& p) const { return p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1; }
};

// Liang-Barsky: does the segment a-b touch the rectangle?
bool segmentTouches(const ON_2dPoint& a, const ON_2dPoint& b, const Rect& r)
{
    double t0 = 0, t1 = 1;
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {a.x - r.x0, r.x1 - a.x, a.y - r.y0, r.y1 - a.y};
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0) {
            if (q[i] < 0) return false;
        } else {
            const double t = q[i] / p[i];
            if (p[i] < 0) t0 = std::max(t0, t);
            else t1 = std::min(t1, t);
            if (t0 > t1) return false;
        }
    }
    return true;
}

// The object's wireframe on screen, piece by piece.
bool onScreen(const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); }

// An object's wireframe on screen. Points the projection cannot place (behind a perspective camera) are
// left out; a segment running from in front of the camera to behind it is cut up so its visible part stays.
std::vector<std::vector<ON_2dPoint>> screenPieces(const Document& doc, const Object& o, const Projector& project, bool textBox = true)
{
    std::vector<std::vector<ON_2dPoint>> out;
    std::vector<std::vector<ON_3dPoint>> pieces;
    if (ON_InstanceRef::Cast(o.geometry.get())) {
        // A block instance (docs/commands/blocks.md): what it draws, each piece moved where the instance puts it.
        for (const BlockPiece& bp : blockPieces(doc, o)) {
            if (const auto wire = cachedWire(bp.geometry))
                for (const auto& w : *wire) {
                    std::vector<ON_3dPoint> pts = w.pts;
                    for (ON_3dPoint& p : pts) p.Transform(bp.xf);
                    pieces.push_back(std::move(pts));
                }
            if (const auto* pt = ON_Point::Cast(bp.geometry.get())) {
                ON_3dPoint p = pt->point;
                p.Transform(bp.xf);
                pieces.push_back({p});
            }
        }
    } else if (ON_Mesh::Cast(o.geometry.get()) || ON_SubD::Cast(o.geometry.get()))
        for (const auto& w : *cachedWire(o.geometry)) pieces.push_back(w.pts);  // made once per mesh or SubD
    else
        pieces = wireframe(*o.geometry);
    // A text's or leader's words: the box round them, at the size they are drawn (their own style).
    if (textBox && (ON_Text::Cast(o.geometry.get()) || ON_Leader::Cast(o.geometry.get())))
        if (auto box = textBoxOf(doc, *o.geometry); !box.empty()) pieces.push_back(std::move(box));
    for (const auto& piece : pieces) {
        std::vector<ON_2dPoint> run;
        auto flush = [&] {
            if (!run.empty()) out.push_back(std::move(run));
            run.clear();
        };
        for (size_t i = 0; i < piece.size(); ++i) {
            const ON_2dPoint s = project(piece[i]);
            if (i > 0) {
                const ON_2dPoint prev = project(piece[i - 1]);
                if (onScreen(prev) != onScreen(s)) {
                    // Crossing out of view: walk the segment in small steps, keeping the visible ones.
                    for (int k = 1; k < 64; ++k) {
                        const ON_2dPoint m = project(piece[i - 1] + (k / 64.0) * (piece[i] - piece[i - 1]));
                        if (onScreen(m)) run.push_back(m);
                        else flush();
                    }
                }
            }
            if (onScreen(s)) run.push_back(s);
            else flush();
        }
        flush();
    }
    return out;
}

}  // namespace

std::vector<ON_3dPoint> displayPoints(const ON_Geometry& g)
{
    if (const auto* line = ON_LineCurve::Cast(&g)) return {line->m_line.from, line->m_line.to};
    if (const auto* pl = ON_PolylineCurve::Cast(&g)) {
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i < pl->m_pline.Count(); ++i) pts.push_back(pl->m_pline[i]);
        return pts;
    }
    std::vector<ON_3dPoint> pts;
    if (const auto* pc = ON_PolyCurve::Cast(&g)) {
        // Joined lines and arcs: each segment as it is drawn on its own.
        for (int i = 0; i < pc->Count(); ++i) {
            const ON_Curve* s = pc->SegmentCurve(i);
            if (!s) continue;
            auto sp = displayPoints(*s);
            if (sp.empty()) continue;
            pts.insert(pts.end(), sp.begin() + (pts.empty() ? 0 : 1), sp.end());
        }
        return pts;
    }
    if (const auto* arc = ON_ArcCurve::Cast(&g)) {
        // Circles and arcs: at most 3 degrees per segment, so they look round when zoomed in.
        const int n = std::max(8, int(std::ceil(arc->m_arc.AngleRadians() / (ON_PI / 60))));
        const ON_Interval d = arc->Domain();
        for (int i = 0; i <= n; ++i) pts.push_back(arc->PointAt(d.ParameterAt(double(i) / n)));
        return pts;
    }
    if (const auto* curve = ON_Curve::Cast(&g)) {
        // Free-form curves: 16 pieces per span (between knots), so every span looks smooth.
        const int spans = curve->SpanCount();
        std::vector<double> knots(size_t(std::max(spans, 0) + 1));
        if (spans > 0 && curve->GetSpanVector(knots.data())) {
            pts.push_back(curve->PointAt(knots[0]));
            for (int s = 0; s < spans; ++s)
                for (int i = 1; i <= 16; ++i) pts.push_back(curve->PointAt(knots[s] + (knots[s + 1] - knots[s]) * i / 16.0));
        } else {
            const ON_Interval d = curve->Domain();
            for (int i = 0; i <= 64; ++i) pts.push_back(curve->PointAt(d.ParameterAt(i / 64.0)));
        }
    }
    return pts;
}

ON_3dPoint nearestDisplayPoint(const ON_Geometry& g, const Projector& project, const ON_2dPoint& cursor)
{
    // Curves: their display polyline; surfaces: their wireframe (edges and structure lines).
    std::vector<std::vector<ON_3dPoint>> pieces;
    if (const auto* pt = ON_Point::Cast(&g)) return pt->point;
    if (const auto* dot = ON_TextDot::Cast(&g)) return dot->CenterPoint();
    if (const auto* cloud = ON_PointCloud::Cast(&g)) {  // its point nearest the cursor on screen
        ON_3dPoint best = ON_3dPoint::UnsetPoint;
        double bestDist = ON_DBL_MAX;
        for (int i = 0; i < cloud->m_P.Count(); ++i)
            if (const double d = cursor.DistanceTo(project(cloud->m_P[i])); d < bestDist) bestDist = d, best = cloud->m_P[i];
        return best;
    }
    if (ON_Curve::Cast(&g)) pieces.push_back(displayPoints(g));
    else pieces = wireframe(g);
    ON_3dPoint best = ON_3dPoint::UnsetPoint;
    double bestDist = ON_DBL_MAX;
    for (const auto& pts : pieces)
        for (size_t i = 0; i < pts.size(); ++i) {
            if (i == 0) {
                const double d = cursor.DistanceTo(project(pts[0]));
                if (d < bestDist) bestDist = d, best = pts[0];
                continue;
            }
            const ON_2dPoint a = project(pts[i - 1]), b = project(pts[i]);
            const ON_2dVector ab = b - a;
            const double len2 = ab * ab;
            const double t = len2 > 0 ? std::clamp(((cursor - a) * ab) / len2, 0.0, 1.0) : 0.0;
            const double d = cursor.DistanceTo(a + t * ab);
            if (d < bestDist) {
                bestDist = d;
                best = pts[i - 1] + t * (pts[i] - pts[i - 1]);
            }
        }
    return best;
}

namespace {

// One wire curve's starting samples. Lines and polylines are exact as they are; other curves start from
// the parameters of their model-space polyline (per span, or per 3 degrees of an arc), with the points
// there and halfway between, so a view only evaluates the curve where it must refine further.
// `scale`: the size of the object the curve belongs to (0: the curve's own). Its samples need be no finer than a part of
// that: a tiny ring round a long thin pipe was sampled as finely, for its own size, as the whole object.
void addSamples(std::vector<WireSamples>& out, std::shared_ptr<const ON_Curve> c, double scale = 0)
{
    if (const auto* pc = ON_PolyCurve::Cast(c.get())) {
        // Segment by segment, so straight segments stay two points.
        for (int i = 0; i < pc->Count(); ++i)
            if (const ON_Curve* seg = pc->SegmentCurve(i)) addSamples(out, std::shared_ptr<const ON_Curve>(seg->DuplicateCurve()), scale);
        return;
    }
    WireSamples w;
    w.curve = c;
    if (ON_LineCurve::Cast(c.get()) || ON_PolylineCurve::Cast(c.get())) {
        w.pts = displayPoints(*c);
        w.exact = true;
        w.curve.reset();  // card 56E: exact, its points are the curve (nothing reads it; a dense mesh's lines held it twice)
        out.push_back(std::move(w));
        return;
    }
    if (const auto* arc = ON_ArcCurve::Cast(c.get())) {
        const int n = std::max(8, int(std::ceil(arc->m_arc.AngleRadians() / (ON_PI / 60))));
        for (int i = 0; i <= n; ++i) w.ts.push_back(arc->Domain().ParameterAt(double(i) / n));
    } else {
        // Free-form: a couple of samples per span, then halved in model space wherever the middle sits
        // off the chord by more than a ten-thousandth of the curve's size (a straight-ish span of a dense
        // fitted surface stays a few points; views refine further on screen when zoomed in).
        const int spans = c->SpanCount();
        std::vector<double> knots(size_t(std::max(spans, 0) + 1));
        std::vector<double> start;
        if (spans > 0 && c->GetSpanVector(knots.data())) {
            const int per = spans >= 16 ? 2 : spans >= 4 ? 4 : 8;
            start.push_back(knots[0]);
            for (int s = 0; s < spans; ++s)
                for (int i = 1; i <= per; ++i) start.push_back(knots[s] + (knots[s + 1] - knots[s]) * i / per);
        } else {
            for (int i = 0; i <= 16; ++i) start.push_back(c->Domain().ParameterAt(i / 16.0));
        }
        // Model space, a ten-thousandth of the curve's size, but not finer than a fifty-thousandth of its object's (修正
        // 2026-11-24, the user: a model of 163 thin pipes, 3.2 million wire points, turning slowly).
        const double dev = std::max({1e-4 * c->BoundingBox().Diagonal().Length(), 2e-5 * scale, 1e-9});
        std::function<void(double, double, int)> add = [&](double t0, double t1, int depth) {
            const double tm = 0.5 * (t0 + t1);
            const ON_3dPoint p0 = c->PointAt(t0), p1 = c->PointAt(t1), pm = c->PointAt(tm);
            // The middle and the quarter points against the chord (a quarter catches an S-bend).
            const ON_Line chord(p0, p1);
            double off = pm.DistanceTo(chord.ClosestPointTo(pm));
            for (double f : {0.25, 0.75}) {
                const ON_3dPoint q = c->PointAt(t0 + f * (t1 - t0));
                off = std::max(off, q.DistanceTo(chord.ClosestPointTo(q)));
            }
            if (depth < 8 && off > dev) {
                add(t0, tm, depth + 1);
                add(tm, t1, depth + 1);
            } else {
                w.ts.push_back(t1);
            }
        };
        w.ts.push_back(start[0]);
        for (size_t i = 1; i < start.size(); ++i) add(start[i - 1], start[i], 0);
    }
    for (double t : w.ts) w.pts.push_back(c->PointAt(t));
    for (size_t i = 1; i < w.ts.size(); ++i) w.mids.push_back(c->PointAt(0.5 * (w.ts[i - 1] + w.ts[i])));
    out.push_back(std::move(w));
}

}  // namespace

std::vector<ON_3dPoint> screenPoints(const WireSamples& w, const Projector& project, double tolerance)
{
    if (w.exact || w.ts.size() < 2) return w.pts;
    const ON_Curve* c = w.curve.get();
    auto finite = [](const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    std::vector<ON_3dPoint> out = {w.pts[0]};
    // Halve an interval while its middle sits more than `tolerance` pixels off the straight chord.
    std::function<void(double, double, const ON_3dPoint&, const ON_3dPoint&, const ON_3dPoint&, int)> add =
        [&](double t0, double t1, const ON_3dPoint& p0, const ON_3dPoint& p1, const ON_3dPoint& pm, int depth) {
            const double tm = 0.5 * (t0 + t1);
            const ON_2dPoint a = project(p0), b = project(p1), m = project(pm);
            bool split = false;
            if (depth < 12 && finite(a) && finite(b) && finite(m) && a.DistanceTo(b) > 0.5) {
                const ON_2dVector ab = b - a;
                const double len = ab.Length();
                const double off = std::abs(ab.x * (m.y - a.y) - ab.y * (m.x - a.x)) / len;
                split = off > tolerance;
            }
            if (split) {
                add(t0, tm, p0, pm, c->PointAt(0.5 * (t0 + tm)), depth + 1);
                add(tm, t1, pm, p1, c->PointAt(0.5 * (tm + t1)), depth + 1);
            } else {
                out.push_back(p1);
            }
        };
    for (size_t i = 1; i < w.ts.size(); ++i) add(w.ts[i - 1], w.ts[i], w.pts[i - 1], w.pts[i], w.mids[i - 1], 0);
    return out;
}

std::vector<ON_3dPoint> screenPoints(const ON_Geometry& g, const Projector& project, double tolerance)
{
    const auto* c = ON_Curve::Cast(&g);
    if (!c) return displayPoints(g);
    std::vector<WireSamples> ws;
    addSamples(ws, std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
    std::vector<ON_3dPoint> pts;
    for (const auto& w : ws) {
        auto sp = screenPoints(w, project, tolerance);
        if (!sp.empty()) pts.insert(pts.end(), sp.begin() + (pts.empty() ? 0 : 1), sp.end());
    }
    return pts;
}

// ---- batch 18, sculpt card (docs/commands/sculpt.md): lines seeded by a brush, looked up before the caches below.
namespace {
using SeededWires = std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<WireSamples>>>>;
std::mutex& seededLock()
{
    static std::mutex m;
    return m;
}
SeededWires& seededWires(int kind)
{
    static SeededWires maps[3];
    return maps[std::clamp(kind, 0, 2)];
}
std::shared_ptr<const std::vector<WireSamples>> seeded(const std::shared_ptr<const ON_Geometry>& g, int kind)
{
    if (!g) return nullptr;
    std::lock_guard<std::mutex> l(seededLock());
    auto& map = seededWires(kind);
    if (map.empty()) return nullptr;
    auto it = map.find(g.get());
    if (it == map.end()) return nullptr;
    if (it->second.first.lock() == g) return it->second.second;
    return nullptr;
}
const bool kSeededRegistered = [] {  // card MEM1
    for (int kind = 0; kind < 3; ++kind)
        registerCache([kind](bool s) {
            return sweepWeakMap(kind == 0 ? "seeded outlines" : kind == 1 ? "seeded edges" : "seeded wires", seededLock(), seededWires(kind), s, wireBytes);
        });
    return true;
}();
}  // namespace

size_t wireBytes(const std::shared_ptr<const std::vector<WireSamples>>& ws)
{
    if (!ws) return 0;
    size_t b = ws->capacity() * sizeof(WireSamples);
    for (const WireSamples& w : *ws)
        b += w.ts.capacity() * sizeof(double) + (w.pts.capacity() + w.mids.capacity()) * sizeof(ON_3dPoint) +
             (w.curve && w.curve.use_count() == 1 ? size_t(w.curve->SizeOf()) : 0);
    return b;
}

std::shared_ptr<const std::vector<WireSamples>> seededMeshWires(const std::shared_ptr<const ON_Geometry>& g, int kind)
{
    return seeded(g, kind);
}

void seedMeshWires(const std::shared_ptr<const ON_Geometry>& g, int kind, std::shared_ptr<const std::vector<WireSamples>> ws)
{
    if (!g || !ws) return;
    std::lock_guard<std::mutex> l(seededLock());
    auto& map = seededWires(kind);
    for (auto e = map.begin(); e != map.end();) e = e->second.first.expired() ? map.erase(e) : std::next(e);
    map[g.get()] = {g, std::move(ws)};
}

namespace {
using WirePieces = std::vector<std::shared_ptr<const std::vector<WireSamples>>>;
std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, WirePieces>>& seededPieces()  // under seededLock
{
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, WirePieces>> map;
    return map;
}
}  // namespace

void seedMeshWirePieces(const std::shared_ptr<const ON_Geometry>& g, WirePieces pieces)
{
    if (!g) return;
    std::lock_guard<std::mutex> l(seededLock());
    auto& map = seededPieces();
    for (auto e = map.begin(); e != map.end();) e = e->second.first.expired() ? map.erase(e) : std::next(e);
    if (pieces.empty()) map.erase(g.get());
    else map[g.get()] = {g, std::move(pieces)};
}

WirePieces seededMeshWirePieces(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return {};
    std::lock_guard<std::mutex> l(seededLock());
    const auto it = seededPieces().find(g.get());
    return it != seededPieces().end() && it->second.first.lock() == g ? it->second.second : WirePieces{};
}

std::shared_ptr<const std::vector<WireSamples>> cachedWire(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return std::make_shared<const std::vector<WireSamples>>();
    if (auto s = seeded(g, 2)) return s;  // batch 18, sculpt card
    // Keyed by the geometry (immutable once in a document); an entry dies with it (weak pointer).
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<WireSamples>>>> cache;
    static const bool registered = registerCache([](bool s) { return sweepWeakMap("cachedWire", m, cache, s, wireBytes); });  // card MEM1
    (void)registered;
    std::lock_guard<std::mutex> lock(m);
    // A SubD's lines are made again when the SubD panel's level changes (docs/commands/subd_panel_display.md).
    static unsigned subdMadeAt = 0;
    if (subdMadeAt != subdViewGeneration()) {
        subdMadeAt = subdViewGeneration();
        for (auto e = cache.begin(); e != cache.end();) {
            const auto held = e->second.first.lock();
            e = !held || ON_SubD::Cast(held.get()) ? cache.erase(e) : std::next(e);
        }
    }
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    auto ws = std::make_shared<std::vector<WireSamples>>();
    ON_BoundingBox gb;
    const double scale = g->GetBoundingBox(gb) && gb.IsValid() ? gb.Diagonal().Length() : 0;
    if (const auto shown = cachedSubDShown(g)) {  // made once for its mesh and its lines
        for (const auto& run : shown->wire) {
            ON_Polyline pl;
            for (const auto& p : run) pl.Append(p);
            addSamples(*ws, std::make_shared<const ON_PolylineCurve>(pl), scale);
        }
    } else
        for (auto& c : wireCurves(*g)) addSamples(*ws, std::shared_ptr<const ON_Curve>(c.release()), scale);
    cache[g.get()] = {g, ws};
    return ws;
}

std::vector<char> meshNgonInnerEdges(const ON_Mesh& m)
{
    const ON_MeshTopology& top = m.Topology();
    const int ne = top.m_tope.Count();
    std::vector<char> inner(size_t(ne), 0);
    const int ngons = m.NgonCount();
    if (ngons <= 0) return inner;
    const int nf = m.m_F.Count();
    std::vector<int> ngonOf(size_t(nf), -1);
    for (int k = 0; k < ngons; ++k)
        if (const ON_MeshNgon* g = m.Ngon(unsigned(k)))
            for (unsigned i = 0; i < g->m_Fcount; ++i)
                if (int(g->m_fi[i]) < nf) ngonOf[size_t(g->m_fi[i])] = k;
    for (int e = 0; e < ne; ++e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        if (te.m_topf_count < 2) continue;
        const int k = ngonOf[size_t(te.m_topfi[0])];
        bool same = k >= 0;
        for (int i = 1; i < te.m_topf_count && same; ++i) same = ngonOf[size_t(te.m_topfi[i])] == k;
        inner[size_t(e)] = same ? 1 : 0;
    }
    return inner;
}

std::vector<std::vector<ON_3dPoint>> meshEdgeRuns(const ON_Mesh& m, bool openOnly, double creaseCos, std::vector<double>* runCos)
{
    std::vector<std::vector<ON_3dPoint>> out;
    if (runCos) runCos->clear();
    // Roadmap 15, item 4: a large mesh's topology (168 bytes a face) was built here for the lines and then stayed with
    // the mesh for good, with every version of it the undo list holds. A mesh that has none yet is not given one: the
    // runs are made from a copy of its vertices and faces alone (the topology comes from those only), which goes with
    // its topology when the runs are made. The mesh itself is not touched (it may be read on another thread).
    if (!m.HasMeshTopology() && m.FaceCount() > 200000 && m.NgonCount() == 0) {
        ON_Mesh light;
        light.m_V = m.m_V;
        light.m_F = m.m_F;
        if (m.HasDoublePrecisionVertices()) light.m_dV = m.m_dV;
        if (light.Topology().m_tope.Count() > 0 && light.HasMeshTopology()) return meshEdgeRuns(light, openOnly, creaseCos, runCos);
    }
    const ON_MeshTopology& top = m.Topology();
    const int ne = top.m_tope.Count();
    std::vector<char> used = meshNgonInnerEdges(m);  // card 39S: an n-gon's inner edges count as used
    std::vector<char> sharp;
    std::vector<double> edgeCos;  // card 77I: each edge's turn, for runCos
    if (creaseCos > -1) {
        // Each face's normal (a quad's from its diagonals), then the edges where two faces turn too far, or more meet.
        std::vector<ON_3dVector> fn(size_t(m.FaceCount()));
        for (int fi = 0; fi < m.FaceCount(); ++fi) {
            const ON_MeshFace& f = m.m_F[fi];
            ON_3dVector n = ON_CrossProduct(ON_3dPoint(m.Vertex(f.vi[2])) - ON_3dPoint(m.Vertex(f.vi[0])),
                                            ON_3dPoint(m.Vertex(f.vi[3])) - ON_3dPoint(m.Vertex(f.vi[1])));
            if (f.IsTriangle())
                n = ON_CrossProduct(ON_3dPoint(m.Vertex(f.vi[1])) - ON_3dPoint(m.Vertex(f.vi[0])),
                                    ON_3dPoint(m.Vertex(f.vi[2])) - ON_3dPoint(m.Vertex(f.vi[0])));
            n.Unitize();
            fn[size_t(fi)] = n;
        }
        sharp.assign(size_t(ne), 0);
        if (runCos) edgeCos.assign(size_t(ne), -1.0);
        for (int e = 0; e < ne; ++e) {
            const ON_MeshTopologyEdge& te = top.m_tope[e];
            const double c = te.m_topf_count == 2 ? fn[size_t(te.m_topfi[0])] * fn[size_t(te.m_topfi[1])] : -1.0;
            sharp[size_t(e)] = te.m_topf_count != 2 || c < creaseCos;
            if (runCos) edgeCos[size_t(e)] = c;
        }
    }
    auto wanted = [&](int e) {
        if (used[size_t(e)]) return false;
        if (!sharp.empty()) return sharp[size_t(e)] != 0;
        return !openOnly || top.m_tope[e].m_topf_count == 1;
    };
    auto point = [&](int tv) { return ON_3dPoint(m.Vertex(top.m_topv[tv].m_vi[0])); };
    // From top vertex v, an edge not yet used (and wanted), or -1.
    auto nextEdge = [&](int v) {
        const ON_MeshTopologyVertex& tv = top.m_topv[v];
        for (int k = 0; k < tv.m_tope_count; ++k)
            if (wanted(tv.m_topei[k])) return tv.m_topei[k];
        return -1;
    };
    for (int e0 = 0; e0 < ne; ++e0) {
        if (!wanted(e0)) continue;
        used[size_t(e0)] = 1;
        double cosSum = edgeCos.empty() ? -1.0 : edgeCos[size_t(e0)];
        int edgesIn = 1;
        // Grown from both ends of the first edge into one run.
        std::vector<int> fwd{top.m_tope[e0].m_topvi[0], top.m_tope[e0].m_topvi[1]}, back;
        for (int dir = 0; dir < 2; ++dir) {
            std::vector<int>& run = dir == 0 ? fwd : back;
            int v = dir == 0 ? fwd.back() : fwd.front();
            for (int e; (e = nextEdge(v)) >= 0;) {
                used[size_t(e)] = 1;
                cosSum += edgeCos.empty() ? -1.0 : edgeCos[size_t(e)];
                ++edgesIn;
                v = top.m_tope[e].m_topvi[0] == v ? top.m_tope[e].m_topvi[1] : top.m_tope[e].m_topvi[0];
                run.push_back(v);
            }
        }
        std::vector<ON_3dPoint> pts;
        for (auto it = back.rbegin(); it != back.rend(); ++it) pts.push_back(point(*it));
        for (int v : fwd) pts.push_back(point(v));
        out.push_back(std::move(pts));
        if (runCos) runCos->push_back(cosSum / edgesIn);
    }
    return out;
}

// Card 49B: a brep marked as many planar facets (a style component; card 77I: a mass floor's slab, its sides a facet a
// step of its cut outline) shows only the edges where the facets fold by more than 25 degrees.
static bool isFaceted(const ON_Brep& b)
{
    ON_wString facets;
    return b.GetUserString(L"DNURBS.Facets", facets);
}
static bool facetSeam(const ON_Brep& b, const ON_BrepEdge& e)
{
    if (e.m_ti.Count() != 2) return false;
    ON_3dVector n[2];
    for (int k = 0; k < 2; ++k) {
        const ON_BrepFace* f = b.m_T[e.m_ti[k]].Face();
        ON_Plane pl;
        if (!f || !f->SurfaceOf() || !f->SurfaceOf()->IsPlanar(&pl)) return false;
        n[k] = f->m_bRev ? -pl.zaxis : pl.zaxis;
    }
    return n[0] * n[1] > 0.906;
}

bool smoothSeam(const ON_BrepEdge& e)
{
    if (e.m_edge_index < 0 || e.TrimCount() != 2) return false;
    const ON_BrepTrim* t[2] = {e.Trim(0), e.Trim(1)};
    if (!t[0] || !t[1] || !t[0]->Face() || t[0]->Face() != t[1]->Face()) return false;
    const ON_BrepFace& f = *t[0]->Face();
    const double smooth = std::cos(10.0 * ON_PI / 180.0);  // as surfaceFolds
    for (double k : {0.2, 0.5, 0.8}) {
        ON_3dVector n[2];
        for (int i = 0; i < 2; ++i) {
            const ON_2dPoint uv(t[i]->PointAt(t[i]->Domain().ParameterAt(t[i]->m_bRev3d ? 1 - k : k)));
            n[i] = f.NormalAt(uv.x, uv.y);
        }
        if (n[0].Length() > 0.5 && n[1].Length() > 0.5 && n[0] * n[1] < smooth) return false;
    }
    return true;
}

std::shared_ptr<const std::vector<WireSamples>> cachedOutline(const std::shared_ptr<const ON_Geometry>& g)
{
    if (auto s = seeded(g, 0)) return s;  // batch 18, sculpt card
    const auto* me = g ? ON_Mesh::Cast(g.get()) : nullptr;
    if (!me) return cachedWire(g);
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<WireSamples>>>> cache;
    static const bool registered = registerCache([](bool s) { return sweepWeakMap("cachedOutline", m, cache, s, wireBytes); });  // card MEM1
    (void)registered;
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    auto ws = std::make_shared<std::vector<WireSamples>>();
    // ---- batch 15, terrain card: a terrain's outline is its grid's border (no edges worked out; it changes at every
    // move while sculpting).
    if (isTerrain(*me)) {
        ON_Polyline pl;
        for (const ON_3dPoint& p : terrainBorder(*me)) pl.Append(p);
        if (pl.Count() > 1) pl.Append(pl[0]);
        if (pl.Count() > 1) addSamples(*ws, std::make_shared<const ON_PolylineCurve>(pl));
        cache[g.get()] = {g, ws};
        return ws;
    }
    for (auto& run : meshEdgeRuns(*me, true)) {
        ON_Polyline pl;
        for (const auto& p : run) pl.Append(p);
        addSamples(*ws, std::make_shared<const ON_PolylineCurve>(pl));
    }
    cache[g.get()] = {g, ws};
    return ws;
}

std::shared_ptr<const std::vector<WireSamples>> cachedSubDRim(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* s = g ? ON_SubD::Cast(g.get()) : nullptr;
    const auto* me = g ? ON_Mesh::Cast(g.get()) : nullptr;
    const auto shown = s ? cachedSubDShown(g) : nullptr;
    if (!shown && !me) return cachedWire(g);
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<WireSamples>>>> cache;
    static unsigned madeAt = 0;  // the SubD panel's level
    static const bool registered = registerCache([](bool x) { return sweepWeakMap("cachedSubDRim", m, cache, x, wireBytes); });
    (void)registered;
    std::lock_guard<std::mutex> lock(m);
    if (madeAt != subdViewGeneration()) cache.clear(), madeAt = subdViewGeneration();
    auto it = cache.find(g.get());
    if (it != cache.end() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    // A membrane's coarse lines, as they were while it was shaped (keepMembraneLines).
    std::set<std::pair<unsigned, unsigned>> lines;
    if (const auto r = genRecordOf(*g); r && r->value("lines") > 0 && !r->numbers.empty())
        for (size_t i = 0; i + 1 < r->numbers.back().size(); i += 2) {
            const unsigned a = unsigned(r->numbers.back()[i]), b = unsigned(r->numbers.back()[i + 1]);
            lines.insert({std::min(a, b), std::max(a, b)});
        }
    if (me) {
        auto ws = std::make_shared<std::vector<WireSamples>>(*cachedOutline(g));
        for (const auto& [a, b] : lines)
            if (int(b) < me->VertexCount()) addSamples(*ws, std::make_shared<const ON_LineCurve>(me->Vertex(int(a)), me->Vertex(int(b))));
        cache[g.get()] = {g, ws};
        return ws;
    }
    std::set<unsigned> rim;
    ON_SubDEdgeIterator eit = s->EdgeIterator();
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
        const unsigned a = e->VertexId(0), b = e->VertexId(1);
        if (e->FaceCount() != 2 || e->IsCrease() || lines.count({std::min(a, b), std::max(a, b)})) rim.insert(e->m_id);
    }
    auto ws = std::make_shared<std::vector<WireSamples>>();
    for (size_t i = 0; i < shown->wire.size(); ++i) {
        if (!rim.count(shown->wireOwner[i]) || shown->wire[i].size() < 2) continue;
        ON_Polyline pl;
        for (const ON_3dPoint& p : shown->wire[i]) pl.Append(p);
        addSamples(*ws, std::make_shared<const ON_PolylineCurve>(pl));
    }
    cache[g.get()] = {g, ws};
    return ws;
}

// Card 58H: the lines where a face's own surface folds (defined after the trim helpers below).
static void surfaceFolds(const ON_Brep& b, std::vector<std::unique_ptr<ON_Curve>>& out);

std::shared_ptr<const std::vector<WireSamples>> cachedEdges(const std::shared_ptr<const ON_Geometry>& g)
{
    if (auto s = seeded(g, 1)) return s;  // batch 18, sculpt card
    const auto* me = g ? ON_Mesh::Cast(g.get()) : nullptr;
    const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    if (!me && !b) return cachedWire(g);
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<WireSamples>>>> cache;
    static const bool registered = registerCache([](bool s) { return sweepWeakMap("cachedEdges", m, cache, s, wireBytes); });  // card MEM1
    (void)registered;
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    auto ws = std::make_shared<std::vector<WireSamples>>();
    if (me && isTerrain(*me)) {  // ---- batch 15, terrain card: the grid's border, as for its outline
        ON_Polyline pl;
        for (const ON_3dPoint& p : terrainBorder(*me)) pl.Append(p);
        if (pl.Count() > 1) pl.Append(pl[0]);
        if (pl.Count() > 1) addSamples(*ws, std::make_shared<const ON_PolylineCurve>(pl));
        // Card 77I (the tutorial's terrain pictures): in Pen and the other ink modes a terrain is white faces on white
        // paper, its border alone: seen from above nothing showed the ground's shape. Contour lines at ten even heights
        // between its lowest and highest points (none on flat ground) draw it as a site plan does.
        const ON_BoundingBox box = me->BoundingBox();
        const double rise = box.m_max.z - box.m_min.z;
        if (rise > 1e-3 * box.Diagonal().Length()) {
            std::vector<ON_3dPoint> vs(size_t(me->VertexCount()));
            for (int i = 0; i < me->VertexCount(); ++i) vs[size_t(i)] = me->Vertex(i);
            std::vector<std::array<int, 4>> fs;
            fs.reserve(size_t(me->FaceCount()));
            for (int f = 0; f < me->FaceCount(); ++f) {
                const ON_MeshFace& F = me->m_F[f];
                fs.push_back({F.vi[0], F.vi[1], F.vi[2], F.vi[3]});
            }
            const double join = box.Diagonal().Length() * 1e-6;
            for (int k = 1; k < 10; ++k) {
                const ON_Plane at(ON_3dPoint(0, 0, box.m_min.z + rise * k / 10.0), ON_3dVector::ZAxis);
                for (const auto& loop : meshSectionLoops(vs, fs, at, join)) {
                    if (loop.size() < 2) continue;
                    ON_Polyline c;
                    for (const ON_3dPoint& q : loop) c.Append(q);
                    addSamples(*ws, std::make_shared<const ON_PolylineCurve>(c));
                }
            }
        }
    } else if (me) {
        // Card 58H (batch58_plan, Pen): a dense mesh (a sculpt, an SDF's blend) has short runs of "sharp" edges wherever
        // its triangles kink a little: drawn, the form reads as broken scraps. There only runs reaching across at least
        // 15 % of its size (true creases, open borders) are drawn; its outline comes from the faces as for any mesh.
        const bool dense = me->FaceCount() > 4000 && !std::getenv("DN_PEN_ALL_EDGES");  // (the variable: before pictures)
        const double least = dense ? 0.15 * me->BoundingBox().Diagonal().Length() : 0;
        // Card 77I (batch58_plan, Pen): the 15 % rule dropped a genuine short crease on a big dense mesh (a spike, a
        // facet's rim, a cut corner): a run whose faces turn by 60 degrees or more on average is a real edge down to a
        // third of that reach (5 % of the size). A sculpt's kinks can turn as much on tiny triangles, but each reaches
        // only about two triangles. Open borders always stay.
        const double genuine = std::cos(60.0 * ON_PI / 180.0);
        std::vector<double> runCos;
        const auto runs = meshEdgeRuns(*me, true, std::cos(30.0 * ON_PI / 180.0), &runCos);
        for (size_t r = 0; r < runs.size(); ++r) {
            ON_Polyline pl;
            for (const auto& p : runs[r]) pl.Append(p);
            // Its reach, not its length (a run round a bump is long).
            const double reach = pl.BoundingBox().Diagonal().Length();
            if (dense && reach < least && !(runCos[r] <= genuine && reach >= least / 3)) continue;
            addSamples(*ws, std::make_shared<const ON_PolylineCurve>(pl));
        }
    } else if (SketchModel::isSketch(*b)) {
        for (auto& c : sketchWireCurves(*b)) addSamples(*ws, std::shared_ptr<const ON_Curve>(c.release()));
    } else {
        const bool faceted = isFaceted(*b);  // card 77I: Pen as the wireframe (no ladder of facet seams)
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (b->m_E[i].m_edge_index >= 0 && !(faceted && facetSeam(*b, b->m_E[i])) && !smoothSeam(b->m_E[i]))
                if (ON_Curve* e = b->m_E[i].DuplicateCurve()) addSamples(*ws, std::shared_ptr<const ON_Curve>(e));
        // Card 58H (the tutorial's ring shanks): a face folded inside itself (a D section turned whole) has no edge at
        // the fold, so Pen drew nothing there and the band's rim went missing: the folds drawn as edges.
        std::vector<std::unique_ptr<ON_Curve>> folds;
        surfaceFolds(*b, folds);
        for (auto& c : folds) addSamples(*ws, std::shared_ptr<const ON_Curve>(c.release()));
    }
    cache[g.get()] = {g, ws};
    return ws;
}

std::vector<std::shared_ptr<const ON_Curve>> meshCreases(const std::shared_ptr<const ON_Geometry>& g)
{
    std::vector<std::shared_ptr<const ON_Curve>> out;
    const auto* me = ON_Mesh::Cast(g.get());
    if (!me) return out;
    if (me->FaceCount() <= 4000) {
        // A coarse mesh standing for a smooth form (a net, a pressed sheet) turns 30 degrees here and there, lines that
        // start and end nowhere: only its open border and folds of 45 degrees and more.
        for (const auto& run : meshEdgeRuns(*me, true, std::cos(45.0 * ON_PI / 180.0))) {
            ON_Polyline pl;
            for (const auto& q : run) pl.Append(q);
            if (pl.Count() > 1) out.push_back(std::make_shared<const ON_PolylineCurve>(pl));
        }
        return out;
    }
    if (const auto wires = cachedEdges(g))
        for (const WireSamples& w : *wires) {
            if (w.curve) {
                out.push_back(w.curve);
                continue;
            }
            // Straight runs keep their points alone (addSamples).
            ON_Polyline pl;
            for (const auto& q : w.pts) pl.Append(q);
            if (pl.Count() > 1) out.push_back(std::make_shared<const ON_PolylineCurve>(pl));
        }
    return out;
}

std::shared_ptr<const std::vector<WireSamples>> cachedSdfWire(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* me = g ? ON_Mesh::Cast(g.get()) : nullptr;
    if (!me) return cachedCreaseEdges(g);
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<WireSamples>>>> cache;
    static const bool registered = registerCache([](bool s) { return sweepWeakMap("cachedSdfWire", m, cache, s, wireBytes); });  // card MEM1
    (void)registered;
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    auto ws = std::make_shared<std::vector<WireSamples>>();
    std::vector<ON_3dPoint> vs(size_t(me->VertexCount()));
    for (int i = 0; i < me->VertexCount(); ++i) vs[size_t(i)] = me->Vertex(i);
    std::vector<std::array<int, 4>> fs;
    fs.reserve(size_t(me->FaceCount()));
    for (int f = 0; f < me->FaceCount(); ++f) {
        const ON_MeshFace& F = me->m_F[f];
        fs.push_back({F.vi[0], F.vi[1], F.vi[2], F.vi[3]});
    }
    const ON_BoundingBox box = me->BoundingBox();
    const double join = box.Diagonal().Length() * 1e-6;
    for (int axis = 0; axis < 3; ++axis)
        for (double k : {0.25, 0.5, 0.75}) {
            ON_3dPoint o = box.m_min;
            o[axis] = box.m_min[axis] + k * (box.m_max[axis] - box.m_min[axis]);
            ON_3dVector n(0, 0, 0);
            n[axis] = 1;
            for (const auto& loop : meshSectionLoops(vs, fs, ON_Plane(o, n), join)) {
                if (loop.size() < 2) continue;
                ON_Polyline pl;
                for (const ON_3dPoint& p : loop) pl.Append(p);
                addSamples(*ws, std::make_shared<const ON_PolylineCurve>(pl));
            }
        }
    // The grid's small triangles turn now and then by themselves: only runs of some length are a real edge.
    const double shortest = 0.15 * box.Diagonal().Length();
    for (auto& run : meshEdgeRuns(*me, false, std::cos(40.0 * ON_PI / 180.0))) {
        ON_Polyline pl;
        for (const auto& p : run) pl.Append(p);
        if (pl.Count() > 1 && pl.Length() >= shortest) addSamples(*ws, std::make_shared<const ON_PolylineCurve>(pl));
    }
    cache[g.get()] = {g, ws};
    return ws;
}

namespace {
// A brep edge's kind for Technical's lines: a boundary or a crease (drawn), a smooth join of two faces (a fillet's or
// a blend's seam with its neighbour: card 39G2's overlay draws these on request), or a face's own seam (never).
enum class EdgeKind { Crease, SmoothJoin, FaceSeam };

// Whether two faces are pieces of one surface: the same surface, two planes in one plane, or two copies of one NURBS
// surface (a split keeps the whole surface under each piece, or shrinks it to a part: then their points at the
// second's corners lie on the first's surface).
bool onSameSurface(const ON_BrepFace& a, const ON_BrepFace& b)
{
    if (a.m_si >= 0 && a.m_si == b.m_si) return true;
    const ON_Surface* sa = a.SurfaceOf();
    const ON_Surface* sb = b.SurfaceOf();
    if (!sa || !sb) return false;
    ON_BoundingBox box = a.BoundingBox();
    box.Union(b.BoundingBox());
    const double tol = std::max(1e-6, 1e-6 * box.Diagonal().Length());
    ON_Plane pa, pb;
    if (sa->IsPlanar(&pa, tol) || sb->IsPlanar(&pb, tol)) {
        if (!sa->IsPlanar(&pa, tol) || !sb->IsPlanar(&pb, tol)) return false;
        return std::abs(pa.zaxis * pb.zaxis) > 1 - 1e-9 && std::abs(pa.DistanceTo(pb.origin)) <= tol;
    }
    // Curved: b's surface at nine places of its domain on a's surface (a's closest point within the tolerance).
    const ON_Interval u = sb->Domain(0), v = sb->Domain(1);
    const ON_Interval ua = sa->Domain(0), va = sa->Domain(1);
    for (double i : {0.1, 0.5, 0.9})
        for (double j : {0.1, 0.5, 0.9}) {
            const ON_3dPoint q = sb->PointAt(u.ParameterAt(i), v.ParameterAt(j));
            double s = u.ParameterAt(i), t = v.ParameterAt(j);
            // Seeded from b's own parameters when a's domain holds them (a split surface keeps them), else searched.
            const double d = ua.Includes(s) && va.Includes(t) && sa->PointAt(s, t).DistanceTo(q) <= 10 * tol ? 0.0
                                                                                                             : nearestOnSurface(*sa, q, s, t);
            if (!(d <= 10 * tol)) return false;
        }
    return true;
}
EdgeKind edgeKind(const ON_BrepEdge& e)
{
    if (e.TrimCount() != 2) return EdgeKind::Crease;
    const ON_BrepTrim* t0 = e.Trim(0);
    const ON_BrepTrim* t1 = e.Trim(1);
    const ON_BrepFace* f0 = t0 ? t0->Face() : nullptr;
    const ON_BrepFace* f1 = t1 ? t1->Face() : nullptr;
    if (!f0 || !f1) return EdgeKind::FaceSeam;
    // A seam: the face goes on across it, unless it folds there (card 77M: a closed section starting at a corner).
    if (f0 == f1) return smoothSeam(e) ? EdgeKind::FaceSeam : EdgeKind::Crease;
    // The faces' normals at three places along it (each face's point from its trim, which runs the edge's way or
    // against it): turning by less than 3 degrees at all three, a smooth join.
    const double smooth = std::cos(3.0 * ON_PI / 180.0);
    for (double k : {0.2, 0.5, 0.8}) {
        auto normalOn = [k](const ON_BrepTrim& t, const ON_BrepFace& f) {
            const ON_Interval d = t.Domain();
            const ON_2dPoint uv(t.PointAt(d.ParameterAt(t.m_bRev3d ? 1 - k : k)));
            return f.NormalAt(uv.x, uv.y);
        };
        const ON_3dVector n0 = normalOn(*t0, *f0), n1 = normalOn(*t1, *f1);
        if (std::abs(n0 * n1) < smooth) return EdgeKind::Crease;
    }
    // Card 58A: a line scored into one face (Knife, Split, DrawCut's Knife mode) joins two pieces of the same surface;
    // it is drawn, as in Pen (Technical showed nothing of it). A smooth join of two different surfaces (a fillet with
    // its neighbour) stays left out.
    if (onSameSurface(*f0, *f1)) return EdgeKind::Crease;
    return EdgeKind::SmoothJoin;
}

std::shared_ptr<const std::vector<WireSamples>> cachedEdgesOfKind(const std::shared_ptr<const ON_Geometry>& g, const ON_Brep& b, EdgeKind kind)
{
    static std::mutex m;
    static std::map<std::pair<const ON_Geometry*, int>, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<WireSamples>>>> cache;
    static const bool registered = registerCache([](bool s) { return sweepWeakMap("cachedEdgesOfKind", m, cache, s, wireBytes); });  // card MEM1
    (void)registered;
    std::lock_guard<std::mutex> lock(m);
    const auto key = std::make_pair(g.get(), int(kind));
    auto it = cache.find(key);
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    auto ws = std::make_shared<std::vector<WireSamples>>();
    const bool faceted = isFaceted(b);
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        if (e.m_edge_index < 0) continue;
        // Card 77I: a faceted brep's seams (folding under 25 degrees) are smooth joins, not creases.
        const EdgeKind k = faceted && facetSeam(b, e) ? EdgeKind::SmoothJoin : edgeKind(e);
        if (k != kind) continue;
        if (ON_Curve* c = e.DuplicateCurve()) addSamples(*ws, std::shared_ptr<const ON_Curve>(c));
    }
    if (kind == EdgeKind::Crease) {  // card 58H: a face's own folds are creases too (Technical, Artistic)
        std::vector<std::unique_ptr<ON_Curve>> folds;
        surfaceFolds(b, folds);
        for (auto& c : folds) addSamples(*ws, std::shared_ptr<const ON_Curve>(c.release()));
    }
    cache[key] = {g, ws};
    return ws;
}
}  // namespace

namespace {
// Card CUTWIRE: a trimmed face's loops in its (u, v), each trim sampled densely (its points with their parameters), so
// a structure line can be cut where it crosses them.
struct TrimRun {
    const ON_Curve* curve = nullptr;
    std::vector<double> ts;
    std::vector<ON_2dPoint> pts;
};

std::vector<TrimRun> trimRuns(const ON_BrepFace& f)
{
    std::vector<TrimRun> runs;
    const ON_Brep* b = f.Brep();
    if (!b) return runs;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l) continue;
        for (int k = 0; k < l->TrimCount(); ++k) {
            const ON_BrepTrim* t = l->Trim(k);
            const ON_Curve* c = t ? t->TrimCurveOf() : nullptr;
            if (!c) continue;
            TrimRun r;
            r.curve = c;
            const ON_Interval d = t->Domain();
            // Per span of a NURBS trim (its form when it has one), enough points to follow a circle's quarter closely.
            int spans = 1;
            if (const auto* nc = ON_NurbsCurve::Cast(c)) spans = std::max(1, nc->SpanCount());
            else if (const auto* pc = ON_PolyCurve::Cast(c)) spans = std::max(1, pc->Count() * 2);
            const bool straight = c->IsLinear(1e-9);
            const int n = straight ? 1 : std::min(4096, 24 * spans);
            for (int i = 0; i <= n; ++i) {
                const double tt = d.ParameterAt(double(i) / n);
                r.ts.push_back(tt);
                r.pts.push_back(ON_2dPoint(t->PointAt(tt)));
            }
            runs.push_back(std::move(r));
        }
    }
    return runs;
}

// Whether a point in (u, v) is inside the face's loops (an odd number of crossings of a ray along +u).
bool insideRuns(const std::vector<TrimRun>& runs, const ON_2dPoint& p)
{
    bool in = false;
    for (const TrimRun& r : runs)
        for (size_t i = 0; i + 1 < r.pts.size(); ++i) {
            const ON_2dPoint &a = r.pts[i], &b = r.pts[i + 1];
            if ((a.y > p.y) == (b.y > p.y)) continue;
            const double x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
            if (x > p.x) in = !in;
        }
    return in;
}

// The parts of the structure line at parameter `at` of direction `dir` (dir 0: u = at, the line runs along v) inside the
// face: the values of the other parameter where it crosses the trims, worked out on each trim curve itself (bisection
// from the samples), sorted, and each piece between two kept when its middle is inside.
std::vector<ON_Interval> insidePieces(const std::vector<TrimRun>& runs, int dir, double at, const ON_Interval& along)
{
    std::vector<double> cross;
    const int o = 1 - dir;
    for (const TrimRun& r : runs)
        for (size_t i = 0; i + 1 < r.pts.size(); ++i) {
            const double a = r.pts[i][dir] - at, b = r.pts[i + 1][dir] - at;
            // Half open, so a line through a sample point counts it once.
            if (!((a < 0 && b >= 0) || (a >= 0 && b < 0))) continue;
            double t0 = r.ts[i], t1 = r.ts[i + 1], f0 = a;
            ON_3dPoint q = r.pts[i + 1];
            for (int it = 0; it < 60 && t1 - t0 > 1e-14 * std::max(1.0, std::abs(t1)); ++it) {
                const double tm = 0.5 * (t0 + t1);
                q = r.curve->PointAt(tm);
                const double fm = q[dir] - at;
                if ((fm < 0) == (f0 < 0)) t0 = tm, f0 = fm;
                else t1 = tm;
            }
            q = r.curve->PointAt(0.5 * (t0 + t1));
            cross.push_back(q[o]);
        }
    std::sort(cross.begin(), cross.end());
    std::vector<ON_Interval> out;
    const double tiny = 1e-9 * std::max(1.0, along.Length());
    for (size_t i = 0; i + 1 < cross.size(); ++i) {
        const double lo = std::max(cross[i], along.Min()), hi = std::min(cross[i + 1], along.Max());
        if (hi - lo <= tiny) continue;
        ON_2dPoint mid;
        mid[dir] = at;
        mid[o] = 0.5 * (lo + hi);
        if (insideRuns(runs, mid)) {
            if (!out.empty() && std::abs(out.back().Max() - lo) <= tiny) out.back().m_t[1] = hi;  // a trim along it ends here
            else out.push_back(ON_Interval(lo, hi));
        }
    }
    return out;
}
}  // namespace

// Card 58H: where a face's surface turns by more than about 10 degrees across a knot (a fold inside one face: a section
// with corners turned or swept whole), the line along that knot, cut to the face's trims. Only full-multiplicity knots
// are looked at, and each is checked across at five places.
static void surfaceFolds(const ON_Brep& b, std::vector<std::unique_ptr<ON_Curve>>& out)
{
    const double foldCos = std::cos(10.0 * ON_PI / 180.0);
    for (int fi = 0; fi < b.m_F.Count() && out.size() < 2000; ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* srf = f.SurfaceOf();
        if (!srf) continue;
        const auto* nurbsSelf = ON_NurbsSurface::Cast(srf);
        const bool whole = b.FaceIsSurface(fi);
        if (!nurbsSelf && !whole) continue;  // the trims are in the surface's own parameters: only cut a NURBS one's lines
        ON_NurbsSurface ns;
        if (!nurbsSelf && !srf->GetNurbForm(ns)) continue;
        const ON_NurbsSurface& n = nurbsSelf ? *nurbsSelf : ns;
        std::vector<TrimRun> runs;
        for (int dir = 0; dir < 2; ++dir) {
            const int deg = n.Degree(dir), cvs = n.CVCount(dir);
            if (deg < 1 || cvs <= deg + 1) continue;
            const ON_Interval along = n.Domain(1 - dir);
            for (int k = deg; k < cvs - 1; ++k) {
                const double t = n.Knot(dir, k);
                if (t <= n.Domain(dir).Min() || t >= n.Domain(dir).Max() || (k > deg && n.Knot(dir, k - 1) == t)) continue;
                if (n.KnotMultiplicity(dir, k) < deg) continue;
                bool fold = false;
                for (int j = 0; j < 5 && !fold; ++j) {
                    const double o = along.ParameterAt((j + 0.5) / 5);
                    const double u = dir == 0 ? t : o, v = dir == 0 ? o : t;
                    ON_3dPoint p;
                    ON_3dVector na, nb;
                    // Sides: 1 is (u+, v+); 2 (u-, v+) across a u knot; 4 (u+, v-) across a v knot.
                    if (!n.EvNormal(u, v, p, na, 1) || !n.EvNormal(u, v, p, nb, dir == 0 ? 2 : 4)) continue;
                    if (na.IsValid() && nb.IsValid() && na.Length() > 0.5 && nb.Length() > 0.5 && na * nb < foldCos) fold = true;
                }
                if (!fold) continue;
                std::unique_ptr<ON_Curve> iso(n.IsoCurve(1 - dir, t));
                if (!iso) continue;
                if (whole) {
                    out.push_back(std::move(iso));
                    continue;
                }
                if (runs.empty()) runs = trimRuns(f);
                // Card 77I (batch58_plan, Pen): where the fold line meets the trims at a slant or along a trim that
                // follows it, the cut left tiny pieces drawn as tick marks at the fold's ends: a piece is kept when it
                // reaches 2 % of the face's size and the surface really folds at its middle.
                const double shortest = 0.02 * f.BoundingBox().Diagonal().Length();
                for (const ON_Interval& piece : insidePieces(runs, dir, t, along)) {
                    std::unique_ptr<ON_Curve> part(iso->DuplicateCurve());
                    if (!part || !part->Trim(piece)) continue;
                    double len = 0;
                    const ON_Interval pd = part->Domain();
                    for (int q = 0; q < 16; ++q) len += part->PointAt(pd.ParameterAt(q / 16.0)).DistanceTo(part->PointAt(pd.ParameterAt((q + 1) / 16.0)));
                    if (len < shortest) continue;
                    const double o = piece.Mid();
                    const double u = dir == 0 ? t : o, v = dir == 0 ? o : t;
                    ON_3dPoint p;
                    ON_3dVector na, nb;
                    if (n.EvNormal(u, v, p, na, 1) && n.EvNormal(u, v, p, nb, dir == 0 ? 2 : 4) && na.Length() > 0.5 && nb.Length() > 0.5 &&
                        !(na * nb < foldCos))
                        continue;
                    out.push_back(std::move(part));
                }
            }
        }
    }
}

std::shared_ptr<const std::vector<WireSamples>> cachedCreaseEdges(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    if (!b || SketchModel::isSketch(*b)) return cachedEdges(g);
    return cachedEdgesOfKind(g, *b, EdgeKind::Crease);
}

std::shared_ptr<const std::vector<WireSamples>> cachedSmoothJoinEdges(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    if (!b || SketchModel::isSketch(*b)) return std::make_shared<const std::vector<WireSamples>>();
    return cachedEdgesOfKind(g, *b, EdgeKind::SmoothJoin);
}

static void structureLines(const ON_Brep& b, int fi, std::vector<std::unique_ptr<ON_Curve>>& out)
{
    // Isocurves at the interior knots of the face's NURBS form. Card CUTWIRE: a trimmed face's are cut to the parts
    // inside its trims (a sphere cut by DrawCut kept only its seam before: no lines on its one curved face); flat
    // trimmed faces (caps, a cut's floor and walls) have none.
    if (fi < 0 || fi >= b.m_F.Count()) return;
    const ON_BrepFace& face = b.m_F[fi];
    const ON_Surface* srf = face.SurfaceOf();
    ON_NurbsSurface ns;
    if (!srf || !srf->GetNurbForm(ns)) return;
    const bool trimmed = !b.FaceIsSurface(fi);
    if (trimmed && srf->IsPlanar(nullptr, 1e-9)) return;
    std::vector<TrimRun> runs;
    if (trimmed) {
        runs = trimRuns(face);
        if (runs.empty()) return;
    }
    // One structure line of direction `dir` at the NURBS form's parameter t: whole, or its pieces inside the trims.
    auto addIso = [&](int dir, double t) {
        const int o = 1 - dir;
        if (!trimmed) {
            if (ON_Curve* iso = ns.IsoCurve(o, t)) out.push_back(std::unique_ptr<ON_Curve>(iso));
            return;
        }
        // The trims are in the surface's own parameters, which may differ from its NURBS form's (a revolved surface's
        // angle): the line's place and its pieces' ends taken across.
        auto toSrf = [&](double a, double c) {  // the NURBS form's (a along dir, c along o) -> the surface's along dir
            double np[2], sp[2];
            np[dir] = a, np[o] = c;
            sp[0] = np[0], sp[1] = np[1];
            srf->GetSurfaceParameterFromNurbFormParameter(np[0], np[1], &sp[0], &sp[1]);
            return sp[dir];
        };
        auto toNs = [&](double a, double c) {  // the surface's (a along dir, c along o) -> the NURBS form's along o
            double sp[2], np[2];
            sp[dir] = a, sp[o] = c;
            np[0] = sp[0], np[1] = sp[1];
            srf->GetNurbFormParameterFromSurfaceParameter(sp[0], sp[1], &np[0], &np[1]);
            return np[o];
        };
        const ON_Interval nsAlong = ns.Domain(o);
        const double at = toSrf(t, nsAlong.Mid());
        for (const ON_Interval& piece : insidePieces(runs, dir, at, srf->Domain(o))) {
            ON_Interval keep(toNs(at, piece.Min()), toNs(at, piece.Max()));
            keep.MakeIncreasing();
            keep.Intersection(nsAlong);
            if (!keep.IsIncreasing() || keep.Length() <= 1e-9 * nsAlong.Length()) continue;
            std::unique_ptr<ON_Curve> iso(ns.IsoCurve(o, t));
            if (!iso) continue;
            if (keep.Length() < nsAlong.Length() * (1 - 1e-9) && !iso->Trim(keep)) continue;
            out.push_back(std::move(iso));
        }
    };
    for (int dir = 0; dir < 2; ++dir) {
        const int order = ns.Order(dir), cvs = ns.CVCount(dir);
        double last = ns.Knot(dir, order - 2);
        for (int k = order - 1; k < cvs - 1; ++k) {  // interior knots, each value once
            const double t = ns.Knot(dir, k);
            if (t <= last) continue;
            last = t;
            addIso(dir, t);
        }
        // A curved direction with no knots inside (a blend across its gap) still shows a line or two.
        if (cvs == order && order > 2) {
            const ON_Interval d = ns.Domain(dir);
            const int lines = std::max(1, (order - 1) / 2);
            for (int k = 1; k <= lines; ++k) addIso(dir, d.ParameterAt(double(k) / (lines + 1)));
        }
    }
}

std::vector<std::unique_ptr<ON_Curve>> wireCurves(const ON_Geometry& g)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    // A clipping plane: its rectangle and arrow (docs/commands/clipping_planes.md); a cage: its edges (cage_edit.md).
    if (const auto* cp = asClippingPlane(g); cp || isCage(g)) {
        for (const auto& l : cp ? clippingPlaneLines(*cp) : cageLines(*ON_MorphControl::Cast(&g))) {
            ON_Polyline pl;
            for (const auto& q : l) pl.Append(q);
            out.push_back(std::make_unique<ON_PolylineCurve>(pl));
        }
        return out;
    }
    if (const auto* d = ON_DetailView::Cast(&g)) {  // a page's detail: its rectangle (docs/commands/layouts_details.md)
        out.push_back(std::unique_ptr<ON_Curve>(d->m_boundary.DuplicateCurve()));
        return out;
    }
    if (const auto* s = ON_SubD::Cast(&g)) {
        // A SubD (docs/commands/subd_basics.md): the smooth surface's curves under its control net's edges.
        for (const auto& run : subdWire(*s)) {
            ON_Polyline pl;
            for (const auto& p : run) pl.Append(p);
            out.push_back(std::make_unique<ON_PolylineCurve>(pl));
        }
        return out;
    }
    if (const auto* me = ON_Mesh::Cast(&g)) {
        // Every mesh edge, joined into as few runs as can be.
        auto runs = meshEdgeRuns(*me, false);
        // Roadmap 15, item 4: a mesh of millions of faces. Its edges are closer together than a pixel, so all of them
        // drawn are one filled shape, and kept as lines they took more memory than the mesh itself (about 420 bytes a
        // face). Above a million faces the lines are kept to a budget of points: the open edges (the outline) all of
        // them, of the others one run in k, picked evenly over the mesh, so that the form still reads as a net of lines.
        if (me->FaceCount() > kDenseMeshFaces) {
            const size_t before = runs.size();
            thinDenseRuns(runs);
            if (runs.size() != before)
                for (auto& open : meshEdgeRuns(*me, true)) runs.push_back(std::move(open));
        }
        for (auto& run : runs) {
            ON_Polyline pl;
            for (const auto& p : run) pl.Append(p);
            out.push_back(std::make_unique<ON_PolylineCurve>(pl));
        }
        return out;
    }
    if (const auto* c = ON_Curve::Cast(&g)) {
        out.push_back(std::unique_ptr<ON_Curve>(c->DuplicateCurve()));
        return out;
    }
    if (isShownDimension(g)) {
        // A dimension's lines (its arrows and number are drawn over the picture: see ViewportWidget).
        for (const auto& l : anyDimensionDrawing(g, defaultDimStyle()).lines) {
            if (l.size() == 2) {
                out.push_back(std::make_unique<ON_LineCurve>(l.front(), l.back()));
            } else {
                ON_Polyline pl;
                for (const auto& q : l) pl.Append(q);
                out.push_back(std::make_unique<ON_PolylineCurve>(pl));
            }
        }
        return out;
    }
    const auto* b = ON_Brep::Cast(&g);
    if (!b) return out;
    // A Sketch object (docs/commands/sketch_face_model.md): its edges but the smooth and hidden ones, and its loose edges.
    if (SketchModel::isSketch(g)) return sketchWireCurves(g);
    // Card 49B: style components are many planar facets (a fluted shaft, a dome); their marked breps show only the edges
    // where the facets fold (more than 25 degrees), not the seams between the facets of one curved surface.
    const bool faceted = isFaceted(*b);
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (b->m_E[i].m_edge_index >= 0 && !(faceted && facetSeam(*b, b->m_E[i])))
            if (ON_Curve* e = b->m_E[i].DuplicateCurve()) out.push_back(std::unique_ptr<ON_Curve>(e));
    for (int fi = 0; fi < b->m_F.Count(); ++fi) structureLines(*b, fi, out);
    return out;
}

std::vector<ON_3dPoint> textBoxOf(const Document& doc, const ON_Geometry& g)
{
    const auto* a = ON_Annotation::Cast(&g);
    if (!a || !isShownDimension(g)) return {};
    const DimDrawing dr = anyDimensionDrawing(g, doc.effectiveDimStyle(*a), doc.modelSpaceAnnotationScaling());
    if (dr.text.empty()) return {};
    const double tall = dr.blockHeight > 0 ? dr.blockHeight : dr.textHeight;
    const double pad = 0.25 * dr.textHeight;  // a little round the letters: easier to hit
    const ON_3dVector x = dr.textX * (dr.textWidth / 2), y = dr.textY * (tall / 2);
    const ON_3dPoint c = dr.textCenter - double(dr.textAlign) * x;  // the block's middle
    const ON_3dVector px = x + dr.textX * pad, py = y + dr.textY * pad;
    return {c - px - py, c + px - py, c + px + py, c - px + py, c - px - py};
}

namespace {
thread_local std::map<const ON_Geometry*, std::vector<std::vector<ON_3dPoint>>>* wireMemo = nullptr;
thread_local int wireMemoHolds = 0;
std::vector<std::vector<ON_3dPoint>> wireframeWorkedOut(const ON_Geometry& g);
}  // namespace

WireframeMemo::WireframeMemo()
{
    if (wireMemoHolds++ == 0) wireMemo = new std::map<const ON_Geometry*, std::vector<std::vector<ON_3dPoint>>>();
}

WireframeMemo::~WireframeMemo()
{
    if (--wireMemoHolds == 0) delete wireMemo, wireMemo = nullptr;
}

std::vector<std::vector<ON_3dPoint>> wireframe(const ON_Geometry& g)
{
    if (!wireMemo) return wireframeWorkedOut(g);
    auto it = wireMemo->find(&g);
    if (it == wireMemo->end()) it = wireMemo->emplace(&g, wireframeWorkedOut(g)).first;
    return it->second;
}

namespace {
std::vector<std::vector<ON_3dPoint>> wireframeWorkedOut(const ON_Geometry& g)
{
    if (const auto* pt = ON_Point::Cast(&g)) return {{pt->point}};
    if (const auto* dot = ON_TextDot::Cast(&g)) return {{dot->CenterPoint()}};
    if (const auto* h = ON_Hatch::Cast(&g)) return hatchLoops(*h);  // its outline and holes
    if (ON_Curve::Cast(&g)) return {displayPoints(g)};
    std::vector<std::vector<ON_3dPoint>> out;
    for (const auto& c : wireCurves(g)) out.push_back(displayPoints(*c));
    if (isShownDimension(g) && !ON_Text::Cast(&g) && !ON_Leader::Cast(&g)) {
        // Its number can be clicked too: the box round it and a line through its middle. (A text's or leader's words:
        // see textBoxOf, sized by the document's styles.)
        const DimDrawing dr = anyDimensionDrawing(g, defaultDimStyle());
        for (const auto& a : dr.arrows) out.push_back({a[0], a[1], a[2], a[0]});
        if (dr.text.empty()) return out;  // a centre mark: lines only
        const double tall = dr.blockHeight > 0 ? dr.blockHeight : dr.textHeight;
        const ON_3dVector x = dr.textX * (dr.textWidth / 2), y = dr.textY * (tall / 2);
        // The block's middle (text and leaders give one edge of it, by their alignment).
        const ON_3dPoint c = dr.textCenter - double(dr.textAlign) * x;
        out.push_back({c - x - y, c + x - y, c + x + y, c - x + y, c - x - y});
        out.push_back({c - x, c + x});
    }
    return out;
}
}  // namespace

PointRef pickControlPoint(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance)
{
    PointRef best;
    double bestD = tolerance;
    for (ObjectId id : doc.objectsWithPointsOn()) {
        const auto pts = shownPoints(doc, id);  // edit points under EditPtOn (card undo_edit_more)
        for (size_t i = 0; i < pts.size(); ++i) {
            if (doc.isPointHidden(id, int(i))) continue;  // HidePt
            const ON_2dPoint s = project(pts[i]);
            if (!std::isfinite(s.x) || !std::isfinite(s.y)) continue;
            if (const double d = cursor.DistanceTo(s); d <= bestD) {
                bestD = d;
                best = {id, int(i)};
            }
        }
    }
    return best;
}

std::vector<PointRef> pickControlPointsInRect(const Document& doc, const Projector& project, const ON_2dPoint& a,
                                              const ON_2dPoint& b)
{
    const double x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    std::vector<PointRef> out;
    for (ObjectId id : doc.objectsWithPointsOn()) {
        const auto pts = shownPoints(doc, id);  // edit points under EditPtOn (card undo_edit_more)
        for (size_t i = 0; i < pts.size(); ++i) {
            if (doc.isPointHidden(id, int(i))) continue;  // HidePt
            const ON_2dPoint s = project(pts[i]);
            if (s.x >= x0 && s.x <= x1 && s.y >= y0 && s.y <= y1) out.push_back({id, int(i)});
        }
    }
    return out;
}

namespace {
// Card PERF-DWG: whether a box, seen from here, is farther than `margin` pixels from the cursor (false when a corner is
// behind the camera or off any screen: then it is not known).
bool boxMissesCursor(const Projector& project, const ON_BoundingBox& box, const ON_2dPoint& cursor, double margin)
{
    if (!box.IsValid()) return false;
    double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
    for (int i = 0; i < 8; ++i) {
        const ON_2dPoint q = project(box.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
        if (!std::isfinite(q.x) || !std::isfinite(q.y)) return false;
        x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
    }
    return cursor.x < x0 - margin || cursor.x > x1 + margin || cursor.y < y0 - margin || cursor.y > y1 + margin;
}
// Whether a box, seen from here, lies wholly outside a screen rectangle (false when not known).
bool boxOutsideRect(const Projector& project, const ON_BoundingBox& box, double rx0, double ry0, double rx1, double ry1)
{
    if (!box.IsValid()) return false;
    double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
    for (int i = 0; i < 8; ++i) {
        const ON_2dPoint q = project(box.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
        if (!std::isfinite(q.x) || !std::isfinite(q.y)) return false;
        x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
    }
    return x1 < rx0 - 1 || x0 > rx1 + 1 || y1 < ry0 - 1 || y0 > ry1 + 1;
}
}  // namespace

std::vector<ObjectId> pickAll(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance)
{
    struct Hit {
        double d;
        size_t order;  // place in the document
        ObjectId id;
    };
    std::vector<Hit> points, others;
    size_t order = 0;
    // Point objects first: they are small, so one within reach wins over a curve or edge nearer still. A dot (a label
    // round its point, a fixed size on the screen) is hit anywhere on its box.
    for (const Object& o : doc.objects()) {
        ++order;
        const auto* pt = ON_Point::Cast(o.geometry.get());
        const auto* dot = ON_TextDot::Cast(o.geometry.get());
        if (const auto* cloud = ON_PointCloud::Cast(o.geometry.get()); cloud && doc.isSelectable(o)) {
            // A point cloud: picked at any of its points (docs/commands/point_cloud.md).
            double d = ON_DBL_MAX;
            for (int i = 0; i < cloud->m_P.Count(); ++i)
                if (const ON_2dPoint s = project(cloud->m_P[i]); onScreen(s)) d = std::min(d, cursor.DistanceTo(s));
            if (d <= tolerance) points.push_back({d, order, o.id});
            continue;
        }
        if ((!pt && !dot) || !doc.isSelectable(o)) continue;
        const ON_2dPoint s = project(pt ? pt->point : dot->CenterPoint());
        if (!onScreen(s)) continue;
        double d = cursor.DistanceTo(s);
        if (dot) {
            const ON_2dVector half = dotHalfSize(*dot);
            const double dx = std::max(0.0, std::abs(cursor.x - s.x) - half.x), dy = std::max(0.0, std::abs(cursor.y - s.y) - half.y);
            d = std::hypot(dx, dy);
        }
        if (d <= tolerance) points.push_back({d, order, o.id});
    }
    order = 0;
    for (const Object& o : doc.objects()) {
        ++order;
        if (!doc.isSelectable(o) || ON_Point::Cast(o.geometry.get()) || ON_TextDot::Cast(o.geometry.get()) ||
            ON_PointCloud::Cast(o.geometry.get()))
            continue;
        // Card PERF-DWG: a block instance, curve or hatch whose box is not near the cursor is not looked at closer (a
        // drawing's thousands of instances were each taken apart and projected at every click and hover).
        if (const auto* ref = ON_InstanceRef::Cast(o.geometry.get())) {
            if (boxMissesCursor(project, ref->m_bbox, cursor, tolerance + 2)) continue;
        } else if (!ON_Text::Cast(o.geometry.get()) && !ON_Leader::Cast(o.geometry.get()) &&
                   !ON_Annotation::Cast(o.geometry.get())) {
            // 2026-12-15: every other kind too (solids, surfaces, meshes, SubDs): its wireframe lies in its box. A bridge
            // of 7770 solids had each one's edges evaluated and projected at every pick (Markup's save took 34 s). Words
            // are drawn beyond their geometry's box, so they are always looked at.
            if (boxMissesCursor(project, o.geometry->BoundingBox(), cursor, tolerance + 2)) continue;
        }
        double d = ON_DBL_MAX;
        // Anywhere in a hatch's region picks it (not in its holes).
        if (const auto* h = ON_Hatch::Cast(o.geometry.get())) {
            bool in = false, ok = true;
            for (const auto& loop : hatchLoops(*h)) {
                std::vector<ON_2dPoint> q;
                for (const ON_3dPoint& p : loop) ok = ok && onScreen(q.emplace_back(project(p)));
                for (size_t i = 0, j = q.size() - 1; ok && i < q.size(); j = i++)
                    if ((q[i].y > cursor.y) != (q[j].y > cursor.y) &&
                        cursor.x < (q[j].x - q[i].x) * (cursor.y - q[i].y) / (q[j].y - q[i].y) + q[i].x)
                        in = !in;
            }
            if (ok && in) d = 0;
        }
        // Anywhere on a text's, leader's or dimension's words picks it, not only near the box round them.
        if (const auto box = textBoxOf(doc, *o.geometry); box.size() == 5) {
            ON_2dPoint q[4];
            bool ok = true;
            for (int i = 0; i < 4; ++i) ok = ok && onScreen(q[i] = project(box[size_t(i)]));
            if (ok) {
                int sign = 0;
                bool inside = true;
                for (int i = 0; i < 4 && inside; ++i) {
                    const ON_2dPoint &p0 = q[i], &p1 = q[(i + 1) % 4];
                    const double cr = (p1.x - p0.x) * (cursor.y - p0.y) - (p1.y - p0.y) * (cursor.x - p0.x);
                    const int sg = cr > 0 ? 1 : cr < 0 ? -1 : 0;
                    if (sg != 0 && sign != 0 && sg != sign) inside = false;
                    if (sg != 0) sign = sg;
                }
                if (inside) d = 0;
            }
        }
        for (const auto& pts : screenPieces(doc, o, project)) {
            if (pts.size() == 1) d = std::min(d, cursor.DistanceTo(pts[0]));
            for (size_t i = 1; i < pts.size(); ++i) d = std::min(d, distanceToSegment(cursor, pts[i - 1], pts[i]));
        }
        if (d <= tolerance) others.push_back({d, order, o.id});
    }
    // Nearer first; equally near (within a hundredth of a pixel): the later added first.
    auto byNear = [](const Hit& a, const Hit& b) { return std::abs(a.d - b.d) > 0.01 ? a.d < b.d : a.order > b.order; };
    std::sort(points.begin(), points.end(), byNear);
    std::sort(others.begin(), others.end(), byNear);
    std::vector<ObjectId> out;
    for (const auto& h : points) out.push_back(h.id);
    for (const auto& h : others) out.push_back(h.id);
    return out;
}

ObjectId pickNearest(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance)
{
    const auto all = pickAll(doc, project, cursor, tolerance);
    return all.empty() ? 0 : all.front();
}

ObjectId PickCycle::next(const Document& doc, const std::vector<ObjectId>& under, const ON_2dPoint& at, Mode mode, size_t* index, double near)
{
    if (under.empty()) {
        reset();
        return 0;
    }
    const bool again = m_valid && m_under == under && at.DistanceTo(m_at) <= near;
    size_t k = 0;
    if (mode == Mode::Replace) {
        k = again ? (m_index + 1) % under.size() : 0;
    } else {
        // Adding: the first not yet selected (so each click adds the next); removing: the first selected.
        const bool wantSelected = mode == Mode::Remove;
        k = under.size();
        for (size_t i = 0; i < under.size() && k == under.size(); ++i)
            if (doc.isSelected(under[i]) == wantSelected) k = i;
        if (k == under.size()) k = 0;  // all already as wanted: the first (nothing changes)
    }
    m_valid = true;
    m_at = at;
    m_under = under;
    m_index = k;
    if (index) *index = k;
    return under[k];
}

std::string objectLabel(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return {};
    const ON_Geometry* g = o->geometry.get();
    std::string kind = "object";
    if (ON_Point::Cast(g)) kind = "point";
    else if (ON_PointCloud::Cast(g)) kind = "point cloud";
    else if (ON_TextDot::Cast(g)) kind = "dot";
    else if (ON_Curve::Cast(g)) kind = "curve";
    else if (const auto* b = ON_Brep::Cast(g)) kind = b->m_F.Count() == 1 ? "surface" : b->IsSolid() ? "solid" : "polysurface";
    else if (ON_Mesh::Cast(g)) kind = "mesh";
    else if (ON_SubD::Cast(g)) kind = "SubD";
    else if (isCage(*g)) kind = "cage";
    else if (isClippingPlane(*g)) kind = "clipping plane";
    else if (ON_Text::Cast(g)) kind = "text";
    else if (ON_Dimension::Cast(g)) kind = "dimension";
    else if (ON_Leader::Cast(g)) kind = "leader";
    else if (ON_Hatch::Cast(g)) kind = "hatch";
    else if (const auto* ref = ON_InstanceRef::Cast(g)) {
        const BlockDefinition* b = doc.block(ref->m_instance_definition_uuid);
        kind = "block instance \"" + (b ? b->name : std::string("?")) + "\"";
    }
    std::string out = kind;
    if (!o->name.empty()) out += " \"" + o->name + "\"";
    const auto& layers = doc.layers();
    if (o->layer >= 0 && o->layer < int(layers.size())) out += ", " + layers[size_t(o->layer)].name;
    return out;
}

namespace {
// True when every corner of the box projects to a finite point and the projected rectangle (grown by 2 px) misses the
// cursor; a box behind the eye or not set says nothing and is not skipped.
bool instanceMissesCursor(const Projector& project, const ON_BoundingBox& box, const ON_2dPoint& cursor)
{
    if (!box.IsValid()) return false;
    double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
    for (int i = 0; i < 8; ++i) {
        const ON_2dPoint q = project(box.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
        if (!std::isfinite(q.x) || !std::isfinite(q.y)) return false;
        x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
    }
    const double m = 2.0;
    return cursor.x < x0 - m || cursor.x > x1 + m || cursor.y < y0 - m || cursor.y > y1 + m;
}
// Whether a block (or a block nested in it) holds anything with faces (a surface, a polysurface, a mesh, a SubD).
// A 2D drawing's blocks hold only curves and text: their instances are never expanded for a face test. Kept per
// document and block-table version.
bool blockHasFacesIn(const Document& doc, const ON_UUID& block, std::map<ON_UUID, bool, bool (*)(const ON_UUID&, const ON_UUID&)>& memo, int depth)
{
    if (auto it = memo.find(block); it != memo.end()) return it->second;
    memo[block] = false;  // a block that uses itself is not followed
    const BlockDefinition* def = doc.block(block);
    bool faces = false;
    if (def && depth < 32)
        for (const BlockMember& m : def->members) {
            const ON_Geometry* g = m.object.geometry.get();
            if (ON_Brep::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g) || ON_Surface::Cast(g) || ON_Extrusion::Cast(g)) faces = true;
            else if (const auto* r = ON_InstanceRef::Cast(g)) faces = blockHasFacesIn(doc, r->m_instance_definition_uuid, memo, depth + 1);
            if (faces) break;
        }
    memo[block] = faces;
    return faces;
}

bool blockHasFaces(const Document& doc, const ON_UUID& block)
{
    static const Document* cachedDoc = nullptr;
    static unsigned cachedVersion = 0;
    static std::map<ON_UUID, bool, bool (*)(const ON_UUID&, const ON_UUID&)> memo(
        +[](const ON_UUID& a, const ON_UUID& b) { return ON_UuidCompare(a, b) < 0; });
    if (cachedDoc != &doc || cachedVersion != doc.blocksVersion()) {
        memo.clear();
        cachedDoc = &doc;
        cachedVersion = doc.blocksVersion();
    }
    return blockHasFacesIn(doc, block, memo, 0);
}
}  // namespace

bool blockHoldsFaces(const Document& doc, const ON_UUID& block) { return blockHasFaces(doc, block); }

bool anyPickableFaces(const Document& doc)
{
    for (const Object& o : doc.objects()) {
        const ON_Geometry* g = o.geometry.get();
        if (!g || !doc.isSelectable(o)) continue;
        if (ON_Brep::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g) || ON_Surface::Cast(g) || ON_Extrusion::Cast(g)) return true;
        if (const auto* r = ON_InstanceRef::Cast(g); r && blockHasFaces(doc, r->m_instance_definition_uuid)) return true;
    }
    return false;
}

ObjectId pickFace(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                  const ON_2dPoint& cursor, double* hitDistance)
{
    ObjectId best = 0;
    double bestDist = ON_DBL_MAX;
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o)) continue;
        // A block instance's faces are its pieces' (docs/commands/blocks.md), each moved where it goes.
        std::vector<std::pair<std::shared_ptr<const ON_Geometry>, const ON_Xform*>> parts;
        std::vector<BlockPiece> blockParts;
        if (const auto* ref = ON_InstanceRef::Cast(o.geometry.get())) {
            // A drawing with thousands of instances (an opened DWG) would expand every one for each face test: an
            // instance whose box, seen from here, misses the cursor has no face under it.
            if (!blockHasFaces(doc, ref->m_instance_definition_uuid) || instanceMissesCursor(project, ref->m_bbox, cursor)) continue;
            blockParts = blockPieces(doc, o);
            for (const BlockPiece& bp : blockParts) parts.emplace_back(bp.geometry, &bp.xf);
        } else {
            // 2026-12-15: an object whose box, seen from here, misses the cursor has no face under it (each one's display
            // mesh was projected whole at every pick: a million points for a 7770-solid bridge).
            if (!ON_Text::Cast(o.geometry.get()) && !ON_Annotation::Cast(o.geometry.get()) &&
                boxMissesCursor(project, o.geometry->BoundingBox(), cursor, 2))
                continue;
            parts.emplace_back(o.geometry, nullptr);
        }
        for (const auto& [geometry, xf] : parts) {
        // An object's own display mesh precision (docs/commands/render_leftovers.md): picked on what is drawn.
        const auto mesh = xf ? cachedMesh(geometry) : objectDisplayMesh(o);
        if (!mesh) continue;
        std::vector<ON_3dPoint> v(mesh->vertices.begin(), mesh->vertices.end());
        if (xf)
            for (ON_3dPoint& p : v) p.Transform(*xf);
        std::vector<ON_2dPoint> s(v.size());
        for (size_t i = 0; i < s.size(); ++i) s[i] = project(v[i]);
        auto tri = [&](int a, int b, int c) {
            const ON_2dPoint &A = s[size_t(a)], &B = s[size_t(b)], &C = s[size_t(c)];
            const double den = (B.y - C.y) * (A.x - C.x) + (C.x - B.x) * (A.y - C.y);
            if (!(std::abs(den) > 1e-12)) return;
            const double l0 = ((B.y - C.y) * (cursor.x - C.x) + (C.x - B.x) * (cursor.y - C.y)) / den;
            const double l1 = ((C.y - A.y) * (cursor.x - C.x) + (A.x - C.x) * (cursor.y - C.y)) / den;
            const double l2 = 1 - l0 - l1;
            if (l0 < 0 || l1 < 0 || l2 < 0) return;
            const ON_3dPoint p = l0 * v[size_t(a)] + l1 * v[size_t(b)] + l2 * v[size_t(c)];
            const double d = distance ? distance(p) : 0.0;  // no depth (a wireframe view): the first hit
            if (d < bestDist) {
                bestDist = d;
                best = o.id;
            }
        };
        for (const auto& f : mesh->faces) {
            tri(f[0], f[1], f[2]);
            if (f[2] != f[3]) tri(f[0], f[2], f[3]);
        }
        }
    }
    if (hitDistance) *hitDistance = bestDist;
    return best;
}

struct FaceHits::Part {
    ObjectId id = 0;
    std::shared_ptr<const DisplayMesh> mesh;
    std::vector<ON_3dPoint> v;
    std::vector<ON_2dPoint> s;
    double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
};

FaceHits::~FaceHits() = default;

FaceHits::FaceHits(const Document& doc, const Projector& project, std::function<double(const ON_3dPoint&)> distance)
    : m_distance(std::move(distance))
{
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o)) continue;
        std::vector<std::pair<std::shared_ptr<const ON_Geometry>, std::optional<ON_Xform>>> pieces;
        if (const auto* ref = ON_InstanceRef::Cast(o.geometry.get())) {
            if (!blockHasFaces(doc, ref->m_instance_definition_uuid)) continue;
            for (const BlockPiece& bp : blockPieces(doc, o)) pieces.emplace_back(bp.geometry, bp.xf);
        } else {
            const ON_Geometry* g = o.geometry.get();
            if (!(ON_Brep::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g) || ON_Surface::Cast(g) || ON_Extrusion::Cast(g))) continue;
            pieces.emplace_back(o.geometry, std::nullopt);
        }
        for (const auto& [geometry, xf] : pieces) {
            Part part;
            part.id = o.id;
            part.mesh = xf ? cachedMesh(geometry) : objectDisplayMesh(o);
            if (!part.mesh || part.mesh->faces.empty()) continue;
            part.v.assign(part.mesh->vertices.begin(), part.mesh->vertices.end());
            if (xf)
                for (ON_3dPoint& p : part.v) p.Transform(*xf);
            part.s.resize(part.v.size());
            for (size_t i = 0; i < part.v.size(); ++i) {
                const ON_2dPoint q = part.s[i] = project(part.v[i]);
                if (!std::isfinite(q.x) || !std::isfinite(q.y)) {
                    part.x0 = part.y0 = -ON_DBL_MAX, part.x1 = part.y1 = ON_DBL_MAX;  // not known: always tested
                    continue;
                }
                part.x0 = std::min(part.x0, q.x), part.y0 = std::min(part.y0, q.y);
                part.x1 = std::max(part.x1, q.x), part.y1 = std::max(part.y1, q.y);
            }
            m_parts.push_back(std::move(part));
        }
    }
}

ObjectId FaceHits::at(const ON_2dPoint& cursor, double* hitDistance) const
{
    ObjectId best = 0;
    double bestDist = ON_DBL_MAX;
    for (const Part& part : m_parts) {
        if (cursor.x < part.x0 || cursor.x > part.x1 || cursor.y < part.y0 || cursor.y > part.y1) continue;
        auto tri = [&](int a, int b, int c) {
            const ON_2dPoint &A = part.s[size_t(a)], &B = part.s[size_t(b)], &C = part.s[size_t(c)];
            const double den = (B.y - C.y) * (A.x - C.x) + (C.x - B.x) * (A.y - C.y);
            if (!(std::abs(den) > 1e-12)) return;
            const double l0 = ((B.y - C.y) * (cursor.x - C.x) + (C.x - B.x) * (cursor.y - C.y)) / den;
            const double l1 = ((C.y - A.y) * (cursor.x - C.x) + (A.x - C.x) * (cursor.y - C.y)) / den;
            const double l2 = 1 - l0 - l1;
            if (l0 < 0 || l1 < 0 || l2 < 0) return;
            const ON_3dPoint p = l0 * part.v[size_t(a)] + l1 * part.v[size_t(b)] + l2 * part.v[size_t(c)];
            const double d = m_distance ? m_distance(p) : 0.0;
            if (d < bestDist) {
                bestDist = d;
                best = part.id;
            }
        };
        for (const auto& f : part.mesh->faces) {
            tri(f[0], f[1], f[2]);
            if (f[2] != f[3]) tri(f[0], f[2], f[3]);
        }
    }
    if (hitDistance) *hitDistance = bestDist;
    return best;
}

SubRef pickEdge(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance,
                const std::function<double(const ON_3dPoint&)>& distance, const std::vector<std::uint64_t>& only)
{
    SubRef best;
    double bestD = tolerance, bestDepth = ON_DBL_MAX;
    for (const Object& o : doc.objects()) {
        const auto* b = ON_Brep::Cast(o.geometry.get());
        if (!b || !doc.isSelectable(o)) continue;
        if (!only.empty() && std::find(only.begin(), only.end(), o.id) == only.end()) continue;  // card 75F
        for (int ei = 0; ei < b->m_E.Count(); ++ei) {
            const auto pts = screenPoints(b->m_E[ei], project);
            for (size_t i = 1; i < pts.size(); ++i) {
                const ON_2dPoint a = project(pts[i - 1]), c = project(pts[i]);
                if (!onScreen(a) || !onScreen(c)) continue;
                const ON_2dVector ac = c - a;
                const double len2 = ac * ac;
                const double t = len2 > 0 ? std::clamp(((cursor - a) * ac) / len2, 0.0, 1.0) : 0.0;
                const double d = cursor.DistanceTo(a + t * ac);
                if (d > tolerance) continue;
                const ON_3dPoint at = pts[i - 1] + t * (pts[i] - pts[i - 1]);
                // Nearer on screen wins; edges lying over each other (within half a pixel): the one nearer
                // the viewer.
                const double depth = distance ? distance(at) : 0.0;
                if (!best || d < bestD - 0.5 || (std::abs(d - bestD) <= 0.5 && depth < bestDepth)) {
                    bestD = d;
                    bestDepth = depth;
                    best = {o.id, ei, at};
                }
            }
        }
    }
    if (best && distance) {
        // Hidden behind a face (of another object, or of this one) nearer the viewer: not pickable.
        double faceD = 0;
        if (pickFace(doc, project, distance, cursor, &faceD) &&
            faceD < distance(best.at) - std::max(doc.absoluteTolerance(), 1e-3 * std::abs(distance(best.at))))
            return {};
    }
    return best;
}

SubRef pickCurveOrEdge(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance,
                       const std::vector<std::uint64_t>& skip, const std::function<double(const ON_3dPoint&)>& distance)
{
    SubRef best;
    double bestD = tolerance, bestDepth = ON_DBL_MAX;
    auto consider = [&](const Object& o, int index, const std::vector<ON_3dPoint>& pts) {
        for (size_t i = 1; i < pts.size(); ++i) {
            const ON_2dPoint a = project(pts[i - 1]), c = project(pts[i]);
            if (!onScreen(a) || !onScreen(c)) continue;
            const ON_2dVector ac = c - a;
            const double len2 = ac * ac;
            const double t = len2 > 0 ? std::clamp(((cursor - a) * ac) / len2, 0.0, 1.0) : 0.0;
            const double d = cursor.DistanceTo(a + t * ac);
            if (d > tolerance) continue;
            const ON_3dPoint at = pts[i - 1] + t * (pts[i] - pts[i - 1]);
            const double depth = distance ? distance(at) : 0.0;
            if (!best || d < bestD - 0.5 || (std::abs(d - bestD) <= 0.5 && depth < bestDepth)) {
                bestD = d;
                bestDepth = depth;
                best = {o.id, index, at};
            }
        }
    };
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o) || std::find(skip.begin(), skip.end(), std::uint64_t(o.id)) != skip.end()) continue;
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) consider(o, -1, screenPoints(*c, project));
        else if (const auto* b = ON_Brep::Cast(o.geometry.get()))
            for (int ei = 0; ei < b->m_E.Count(); ++ei) consider(o, ei, screenPoints(b->m_E[ei], project));
    }
    if (best && distance) {
        double faceD = 0;
        if (pickFace(doc, project, distance, cursor, &faceD) &&
            faceD < distance(best.at) - std::max(doc.absoluteTolerance(), 1e-3 * std::abs(distance(best.at))))
            return {};
    }
    return best;
}

std::vector<int> groupsInRect(const std::vector<std::vector<ON_3dPoint>>& groups, const Projector& project, const ON_2dPoint& a,
                              const ON_2dPoint& b, bool crossing)
{
    const double x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    std::vector<int> out;
    for (int g = 0; g < int(groups.size()); ++g) {
        bool any = false, all = !groups[size_t(g)].empty();
        for (const ON_3dPoint& p : groups[size_t(g)]) {
            const ON_2dPoint q = project(p);
            const bool inside = q.x >= x0 && q.x <= x1 && q.y >= y0 && q.y <= y1;
            any = any || inside;
            all = all && inside;
        }
        if (crossing ? any : all) out.push_back(g);
    }
    return out;
}

std::vector<SubRef> edgesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                bool crossing)
{
    const Rect r{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
    std::vector<SubRef> out;
    for (const Object& o : doc.objects()) {
        const auto* br = ON_Brep::Cast(o.geometry.get());
        if (!br || !doc.isSelectable(o)) continue;
        for (int ei = 0; ei < br->m_E.Count(); ++ei) {
            std::vector<ON_2dPoint> pts;
            for (const ON_3dPoint& p : screenPoints(br->m_E[ei], project)) pts.push_back(project(p));
            if (pts.empty() || !std::all_of(pts.begin(), pts.end(), onScreen)) continue;
            bool hit;
            if (crossing) {
                hit = r.contains(pts[0]);
                for (size_t i = 1; i < pts.size() && !hit; ++i) hit = segmentTouches(pts[i - 1], pts[i], r);
            } else {
                hit = std::all_of(pts.begin(), pts.end(), [&](const ON_2dPoint& p) { return r.contains(p); });
            }
            if (hit) out.push_back({o.id, ei, br->m_E[ei].PointAt(br->m_E[ei].Domain().Mid())});
        }
    }
    return out;
}

std::vector<SubRef> facesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                bool crossing)
{
    const Rect r{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
    std::vector<SubRef> out;
    for (const Object& o : doc.objects()) {
        const auto* br = ON_Brep::Cast(o.geometry.get());
        if (!br || !doc.isSelectable(o)) continue;
        for (int fi = 0; fi < br->m_F.Count(); ++fi) {
            const ON_BrepFace& f = br->m_F[fi];
            // The face's outline on screen, edge by edge.
            std::vector<std::vector<ON_2dPoint>> runs;
            bool visible = true;
            for (int li = 0; li < f.LoopCount() && visible; ++li)
                for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
                    const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge();
                    if (!e) continue;
                    std::vector<ON_2dPoint> pts;
                    for (const ON_3dPoint& p : screenPoints(*e, project)) pts.push_back(project(p));
                    if (!std::all_of(pts.begin(), pts.end(), onScreen)) visible = false;
                    runs.push_back(std::move(pts));
                }
            if (!visible || runs.empty()) continue;
            bool hit;
            if (crossing) {
                hit = false;
                for (const auto& pts : runs) {
                    if (!pts.empty() && r.contains(pts[0])) hit = true;
                    for (size_t i = 1; i < pts.size() && !hit; ++i) hit = segmentTouches(pts[i - 1], pts[i], r);
                    if (hit) break;
                }
            } else {
                hit = true;
                for (const auto& pts : runs)
                    for (const auto& p : pts) hit = hit && r.contains(p);
            }
            if (hit) out.push_back({o.id, fi, f.BoundingBox().Center()});
        }
    }
    return out;
}

std::optional<ON_3dPoint> hitOnFace(const std::shared_ptr<const ON_Geometry>& brep, int face, const Projector& project,
                                    const std::function<double(const ON_3dPoint&)>& distance, const ON_2dPoint& cursor)
{
    // The face's display mesh, made once per geometry (meshing a curved face again on every mouse move made the
    // cursor lag: markup 20261111-202701).
    const auto* b = ON_Brep::Cast(brep.get());
    if (!b || face < 0 || face >= b->m_F.Count()) return std::nullopt;
    const auto meshes = cachedFaceMeshes(brep);
    if (!meshes || size_t(face) >= meshes->size()) return std::nullopt;
    const DisplayMesh& mesh = (*meshes)[size_t(face)];
    std::optional<ON_3dPoint> best;
    double bestD = ON_DBL_MAX;
    std::vector<ON_2dPoint> s(mesh.vertices.size());
    for (size_t i = 0; i < s.size(); ++i) s[i] = project(mesh.vertices[i]);
    auto tri = [&](int a, int bb, int c) {
        const ON_2dPoint &A = s[size_t(a)], &B = s[size_t(bb)], &C = s[size_t(c)];
        const double den = (B.y - C.y) * (A.x - C.x) + (C.x - B.x) * (A.y - C.y);
        if (!(std::abs(den) > 1e-12)) return;
        const double l0 = ((B.y - C.y) * (cursor.x - C.x) + (C.x - B.x) * (cursor.y - C.y)) / den;
        const double l1 = ((C.y - A.y) * (cursor.x - C.x) + (A.x - C.x) * (cursor.y - C.y)) / den;
        const double l2 = 1 - l0 - l1;
        if (l0 < 0 || l1 < 0 || l2 < 0) return;
        const ON_3dPoint p = l0 * mesh.vertices[size_t(a)] + l1 * mesh.vertices[size_t(bb)] + l2 * mesh.vertices[size_t(c)];
        const double d = distance ? distance(p) : 0.0;  // no depth (a wireframe view): the first hit
        if (d < bestD) bestD = d, best = p;
    };
    for (const auto& f : mesh.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return best;
}

SubRef pickBrepFace(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                    const ON_2dPoint& cursor, double tolerance, const std::vector<std::uint64_t>& only)
{
    // The nearest face under the cursor, face by face (each meshed on its own, once per geometry). Faces whose box
    // on screen is nowhere near the cursor are passed over.
    SubRef best;
    double bestD = ON_DBL_MAX;
    auto aroundCursor = [&](const ON_BoundingBox& box) {
        ON_3dPoint corners[8];
        box.GetCorners(corners);
        double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
        for (const ON_3dPoint& c : corners) {
            const ON_2dPoint q = project(c);
            if (!q.IsValid()) return true;  // behind the viewer, say: look closer
            x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
        }
        return cursor.x >= x0 - 2 && cursor.x <= x1 + 2 && cursor.y >= y0 - 2 && cursor.y <= y1 + 2;
    };
    for (const Object& o : doc.objects()) {
        const auto* b = ON_Brep::Cast(o.geometry.get());
        if (!b || !doc.isSelectable(o)) continue;
        if (!only.empty() && std::find(only.begin(), only.end(), o.id) == only.end()) continue;  // card 75F
        if (!aroundCursor(b->BoundingBox())) continue;
        const auto meshes = cachedFaceMeshes(o.geometry);
        if (!meshes) continue;
        for (int fi = 0; fi < b->m_F.Count() && size_t(fi) < meshes->size(); ++fi) {
            if (!aroundCursor(b->m_F[fi].BoundingBox())) continue;
            const DisplayMesh& mesh = (*meshes)[size_t(fi)];
            std::vector<ON_2dPoint> s(mesh.vertices.size());
            for (size_t i = 0; i < s.size(); ++i) s[i] = project(mesh.vertices[i]);
            auto tri = [&](int a, int bb, int c) {
                const ON_2dPoint &A = s[size_t(a)], &B = s[size_t(bb)], &C = s[size_t(c)];
                const double den = (B.y - C.y) * (A.x - C.x) + (C.x - B.x) * (A.y - C.y);
                if (!(std::abs(den) > 1e-12)) return;
                const double l0 = ((B.y - C.y) * (cursor.x - C.x) + (C.x - B.x) * (cursor.y - C.y)) / den;
                const double l1 = ((C.y - A.y) * (cursor.x - C.x) + (A.x - C.x) * (cursor.y - C.y)) / den;
                const double l2 = 1 - l0 - l1;
                if (l0 < 0 || l1 < 0 || l2 < 0) return;
                const ON_3dPoint p = l0 * mesh.vertices[size_t(a)] + l1 * mesh.vertices[size_t(bb)] + l2 * mesh.vertices[size_t(c)];
                const double d = distance ? distance(p) : 0.0;  // no depth (a wireframe view): the first hit
                if (d < bestD) {
                    bestD = d;
                    best = {o.id, fi, p};
                }
            };
            for (const auto& f : mesh.faces) {
                tri(f[0], f[1], f[2]);
                if (f[2] != f[3]) tri(f[0], f[2], f[3]);
            }
        }
    }
    if (best) return best;
    // No face there: the face of the nearest edge.
    const SubRef e = pickEdge(doc, project, cursor, tolerance, {}, only);
    if (!e) return {};
    const auto* b = ON_Brep::Cast(doc.find(e.id)->geometry.get());
    const ON_BrepEdge& edge = b->m_E[e.index];
    if (edge.m_ti.Count() < 1) return {};
    return {e.id, b->m_T[edge.m_ti[0]].FaceIndexOf(), e.at};
}

namespace {

// Barycentric hit of `cursor` in the screen triangle a, b, c: the weights, or nothing when outside.
std::optional<std::array<double, 3>> screenHit(const ON_2dPoint& A, const ON_2dPoint& B, const ON_2dPoint& C, const ON_2dPoint& cursor)
{
    const double den = (B.y - C.y) * (A.x - C.x) + (C.x - B.x) * (A.y - C.y);
    if (!(std::abs(den) > 1e-12)) return std::nullopt;
    const double l0 = ((B.y - C.y) * (cursor.x - C.x) + (C.x - B.x) * (cursor.y - C.y)) / den;
    const double l1 = ((C.y - A.y) * (cursor.x - C.x) + (A.x - C.x) * (cursor.y - C.y)) / den;
    const double l2 = 1 - l0 - l1;
    if (l0 < 0 || l1 < 0 || l2 < 0) return std::nullopt;
    return std::array<double, 3>{l0, l1, l2};
}

}  // namespace

SubRef pickMeshFace(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                    const ON_2dPoint& cursor)
{
    SubRef best;
    double bestD = ON_DBL_MAX;
    for (const Object& o : doc.objects()) {
        const auto* m = ON_Mesh::Cast(o.geometry.get());
        if (!m || !doc.isSelectable(o)) continue;
        const int nv = m->m_V.Count();
        std::vector<ON_2dPoint> s(static_cast<size_t>(nv));
        std::vector<ON_3dPoint> w(static_cast<size_t>(nv));
        for (int i = 0; i < nv; ++i) w[size_t(i)] = m->Vertex(i), s[size_t(i)] = project(w[size_t(i)]);
        for (int fi = 0; fi < m->m_F.Count(); ++fi) {
            const ON_MeshFace& f = m->m_F[fi];
            auto tri = [&](int a, int b, int c) {
                const auto l = screenHit(s[size_t(a)], s[size_t(b)], s[size_t(c)], cursor);
                if (!l) return;
                const ON_3dPoint p = (*l)[0] * w[size_t(a)] + (*l)[1] * w[size_t(b)] + (*l)[2] * w[size_t(c)];
                const double d = distance ? distance(p) : 0.0;
                if (d < bestD) {
                    bestD = d;
                    best = {o.id, fi, p};
                }
            };
            tri(f.vi[0], f.vi[1], f.vi[2]);
            if (f.IsQuad()) tri(f.vi[0], f.vi[2], f.vi[3]);
        }
    }
    return best;
}

std::vector<SubRef> meshFacesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                    bool crossing)
{
    const Rect r{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
    std::vector<SubRef> out;
    for (const Object& o : doc.objects()) {
        const auto* m = ON_Mesh::Cast(o.geometry.get());
        if (!m || !doc.isSelectable(o)) continue;
        const int nv = m->m_V.Count();
        std::vector<ON_2dPoint> s(static_cast<size_t>(nv));
        for (int i = 0; i < nv; ++i) s[size_t(i)] = project(m->Vertex(i));
        for (int fi = 0; fi < m->m_F.Count(); ++fi) {
            const ON_MeshFace& f = m->m_F[fi];
            const int n = f.IsQuad() ? 4 : 3;
            bool visible = true, all = true, any = false;
            for (int k = 0; k < n; ++k) {
                const ON_2dPoint& p = s[size_t(f.vi[k])];
                if (!onScreen(p)) visible = false;
                all = all && r.contains(p);
            }
            if (!visible) continue;
            if (crossing) {
                for (int k = 0; k < n && !any; ++k) any = segmentTouches(s[size_t(f.vi[k])], s[size_t(f.vi[(k + 1) % n])], r);
                // The box lying inside the face.
                if (!any) any = screenHit(s[size_t(f.vi[0])], s[size_t(f.vi[1])], s[size_t(f.vi[2])], ON_2dPoint(r.x0, r.y0)) ||
                                (n == 4 && screenHit(s[size_t(f.vi[0])], s[size_t(f.vi[2])], s[size_t(f.vi[3])], ON_2dPoint(r.x0, r.y0)));
            }
            if (crossing ? any : all) {
                ON_3dPoint c = ON_3dPoint::Origin;
                for (int k = 0; k < n; ++k) c += m->Vertex(f.vi[k]);
                out.push_back({o.id, fi, c / n});
            }
        }
    }
    return out;
}

ObjectId pickShaded(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                    const ON_2dPoint& cursor, double tolerance)
{
    ObjectId id = pickNearest(doc, project, cursor, tolerance);
    if (id && (ON_Point::Cast(doc.find(id)->geometry.get()) || ON_TextDot::Cast(doc.find(id)->geometry.get()) ||
               ON_PointCloud::Cast(doc.find(id)->geometry.get())))
        return id;  // a point (a dot, a point cloud) under the cursor wins
    double faceDistance = 0;
    const ObjectId face = pickFace(doc, project, distance, cursor, &faceDistance);
    if (!id) return face;
    if (face && face != id) {
        const ON_3dPoint onEdge = nearestDisplayPoint(*doc.find(id)->geometry, project, cursor);
        const double edgeDistance = onEdge.IsValid() ? distance(onEdge) : faceDistance;
        if (faceDistance < edgeDistance - std::max(doc.absoluteTolerance(), 1e-3 * std::abs(edgeDistance))) return face;
    }
    return id;
}

std::vector<ObjectId> pickAllVisible(const Document& doc, const Projector& project,
                                     const std::function<double(const ON_3dPoint&)>& distance, const ON_2dPoint& cursor,
                                     double tolerance)
{
    std::vector<ObjectId> out;
    for (ObjectId id : pickAll(doc, project, cursor, tolerance)) {
        const ON_3dPoint at = nearestDisplayPoint(*doc.find(id)->geometry, project, cursor);
        if (at.IsValid() && distance) {
            // Hidden: a face nearer the viewer where that point is drawn (its own face there is as near, not nearer).
            double faceD = 0;
            const double d = distance(at);
            if (pickFace(doc, project, distance, project(at), &faceD) &&
                faceD < d - std::max(doc.absoluteTolerance(), 2e-3 * std::abs(d)))
                continue;
        }
        out.push_back(id);
    }
    return out;
}

std::vector<ObjectId> pickInRect(const Document& doc, const Projector& project, const ON_2dPoint& a,
                                 const ON_2dPoint& b, bool crossing)
{
    const Rect r{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o)) continue;
        if (const auto* cloud = ON_PointCloud::Cast(o.geometry.get())) {
            // A window takes a point cloud with all its points inside, a crossing box with any.
            bool any = false, all = cloud->m_P.Count() > 0;
            for (int i = 0; i < cloud->m_P.Count() && (crossing ? !any : all); ++i) {
                const ON_2dPoint s = project(cloud->m_P[i]);
                const bool in = onScreen(s) && r.contains(s);
                any = any || in;
                all = all && in;
            }
            if (crossing ? any : all) out.push_back(o.id);
            continue;
        }
        // Card PERF-DWG: a block instance, curve or hatch whose box lies wholly outside the rectangle is neither in it
        // nor crossing it.
        {
            const auto* ref = ON_InstanceRef::Cast(o.geometry.get());
            if (ref || ON_Curve::Cast(o.geometry.get()) || ON_Hatch::Cast(o.geometry.get())) {
                const ON_BoundingBox box = ref ? ref->m_bbox : o.geometry->BoundingBox();
                if (boxOutsideRect(project, box, r.x0, r.y0, r.x1, r.y1)) continue;
            }
        }
        const auto pieces = screenPieces(doc, o, project);
        if (pieces.empty()) continue;
        bool hit = !crossing;
        for (const auto& pts : pieces) {
            if (pts.empty()) continue;
            if (crossing) {
                hit = hit || r.contains(pts[0]);
                for (size_t i = 1; i < pts.size() && !hit; ++i) hit = segmentTouches(pts[i - 1], pts[i], r);
            } else {
                hit = hit && std::all_of(pts.begin(), pts.end(), [&](const ON_2dPoint& p) { return r.contains(p); });
            }
        }
        if (hit) out.push_back(o.id);
    }
    return out;
}

// ---- mesh edges and vertices (docs/commands/mesh_edge_edits.md)

namespace {

// Hidden behind a face nearer the viewer (Shaded views).
bool hiddenAt(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
              const ON_2dPoint& cursor, const ON_3dPoint& at)
{
    if (!distance) return false;
    double faceD = 0;
    const double d = distance(at);
    return pickFace(doc, project, distance, cursor, &faceD) && faceD < d - std::max(doc.absoluteTolerance(), 1e-3 * std::abs(d));
}

ON_3dPoint topVertexPoint(const ON_Mesh& m, const ON_MeshTopology& top, int tv) { return m.Vertex(top.m_topv[tv].m_vi[0]); }

}  // namespace

SubRef pickMeshEdge(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance,
                    const std::function<double(const ON_3dPoint&)>& distance)
{
    SubRef best;
    double bestD = tolerance, bestDepth = ON_DBL_MAX;
    for (const Object& o : doc.objects()) {
        const auto* m = ON_Mesh::Cast(o.geometry.get());
        if (!m || !doc.isSelectable(o)) continue;
        const ON_MeshTopology& top = m->Topology();
        std::vector<ON_2dPoint> s(size_t(top.m_topv.Count()));
        for (int tv = 0; tv < top.m_topv.Count(); ++tv) s[size_t(tv)] = project(topVertexPoint(*m, top, tv));
        const std::vector<char> inner = meshNgonInnerEdges(*m);  // card 39S: not drawn, not picked
        for (int ei = 0; ei < top.m_tope.Count(); ++ei) {
            if (inner[size_t(ei)]) continue;
            const ON_MeshTopologyEdge& e = top.m_tope[ei];
            const ON_2dPoint a = s[size_t(e.m_topvi[0])], c = s[size_t(e.m_topvi[1])];
            if (!onScreen(a) || !onScreen(c)) continue;
            const ON_2dVector ac = c - a;
            const double len2 = ac * ac;
            const double t = len2 > 0 ? std::clamp(((cursor - a) * ac) / len2, 0.0, 1.0) : 0.0;
            const double d = cursor.DistanceTo(a + t * ac);
            if (d > tolerance) continue;
            const ON_3dPoint p0 = topVertexPoint(*m, top, e.m_topvi[0]), p1 = topVertexPoint(*m, top, e.m_topvi[1]);
            const ON_3dPoint at = p0 + t * (p1 - p0);
            const double depth = distance ? distance(at) : 0.0;
            if (!best || d < bestD - 0.5 || (std::abs(d - bestD) <= 0.5 && depth < bestDepth)) {
                bestD = d;
                bestDepth = depth;
                best = {o.id, ei, at};
            }
        }
    }
    if (best && hiddenAt(doc, project, distance, cursor, best.at)) return {};
    return best;
}

SubRef pickMeshVertex(const Document& doc, const Projector& project, const ON_2dPoint& cursor, double tolerance,
                      const std::function<double(const ON_3dPoint&)>& distance)
{
    SubRef best;
    double bestD = tolerance, bestDepth = ON_DBL_MAX;
    for (const Object& o : doc.objects()) {
        const auto* m = ON_Mesh::Cast(o.geometry.get());
        if (!m || !doc.isSelectable(o)) continue;
        const ON_MeshTopology& top = m->Topology();
        for (int tv = 0; tv < top.m_topv.Count(); ++tv) {
            const ON_3dPoint p = topVertexPoint(*m, top, tv);
            const ON_2dPoint s = project(p);
            if (!onScreen(s)) continue;
            const double d = cursor.DistanceTo(s);
            if (d > tolerance) continue;
            const double depth = distance ? distance(p) : 0.0;
            if (!best || d < bestD - 0.5 || (std::abs(d - bestD) <= 0.5 && depth < bestDepth)) {
                bestD = d;
                bestDepth = depth;
                best = {o.id, tv, p};
            }
        }
    }
    if (best && hiddenAt(doc, project, distance, cursor, best.at)) return {};
    return best;
}

std::vector<SubRef> meshEdgesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                    bool crossing)
{
    const Rect r{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
    std::vector<SubRef> out;
    for (const Object& o : doc.objects()) {
        const auto* m = ON_Mesh::Cast(o.geometry.get());
        if (!m || !doc.isSelectable(o)) continue;
        const ON_MeshTopology& top = m->Topology();
        std::vector<ON_2dPoint> s(size_t(top.m_topv.Count()));
        for (int tv = 0; tv < top.m_topv.Count(); ++tv) s[size_t(tv)] = project(topVertexPoint(*m, top, tv));
        const std::vector<char> inner = meshNgonInnerEdges(*m);  // card 39S
        for (int ei = 0; ei < top.m_tope.Count(); ++ei) {
            if (inner[size_t(ei)]) continue;
            const ON_MeshTopologyEdge& e = top.m_tope[ei];
            const ON_2dPoint p = s[size_t(e.m_topvi[0])], q = s[size_t(e.m_topvi[1])];
            if (!onScreen(p) || !onScreen(q)) continue;
            const bool in = crossing ? segmentTouches(p, q, r) : (r.contains(p) && r.contains(q));
            if (in) out.push_back({o.id, ei, 0.5 * (topVertexPoint(*m, top, e.m_topvi[0]) + topVertexPoint(*m, top, e.m_topvi[1]))});
        }
    }
    return out;
}

std::vector<SubRef> meshVerticesInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const Rect r{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
    std::vector<SubRef> out;
    for (const Object& o : doc.objects()) {
        const auto* m = ON_Mesh::Cast(o.geometry.get());
        if (!m || !doc.isSelectable(o)) continue;
        const ON_MeshTopology& top = m->Topology();
        for (int tv = 0; tv < top.m_topv.Count(); ++tv) {
            const ON_3dPoint p = topVertexPoint(*m, top, tv);
            const ON_2dPoint s = project(p);
            if (onScreen(s) && r.contains(s)) out.push_back({o.id, tv, p});
        }
    }
    return out;
}

std::vector<std::vector<ON_2dPoint>> screenPiecesOf(const Document& doc, const Object& o, const Projector& project, bool textBox)
{
    return screenPieces(doc, o, project, textBox);
}

}  // namespace dn
