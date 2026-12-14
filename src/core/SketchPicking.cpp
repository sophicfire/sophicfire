// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Picking parts of Sketch objects (docs/commands/sketch_groups_paint.md, sketch_edit_tools.md).
#include "core/SketchPicking.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace dn {

namespace {

double segDist2d(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b, double* tOut = nullptr)
{
    const ON_2dVector ab = b - a;
    const double l2 = ab * ab;
    const double t = l2 > 0 ? std::clamp(((p - a) * ab) / l2, 0.0, 1.0) : 0.0;
    if (tOut) *tOut = t;
    return p.DistanceTo(a + t * ab);
}

bool finite(const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); }

// Distance between two 2d segments (0 when they cross).
double segSegDist(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    auto cr = [](const ON_2dPoint& o, const ON_2dPoint& p, const ON_2dPoint& q) { return (p.x - o.x) * (q.y - o.y) - (p.y - o.y) * (q.x - o.x); };
    const double d1 = cr(c, d, a), d2 = cr(c, d, b), d3 = cr(a, b, c), d4 = cr(a, b, d);
    if (((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0))) return 0;
    return std::min({segDist2d(a, c, d), segDist2d(b, c, d), segDist2d(c, a, b), segDist2d(d, a, b)});
}

// The Sketch objects a part can be picked on: shown, pickable, not groups.
bool partPickable(const Document& doc, const Object& o)
{
    return isSketchObject(o) && (!isSketchGroup(o) || doc.sketchGroupEdit() == o.id) && doc.isSelectable(o) && doc.isVisible(o);
}

}  // namespace

SketchPartPick sketchPartAt(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                            const ON_2dPoint& cursor, double tolerance)
{
    SketchPartPick best;
    const SubRef face = pickBrepFace(doc, project, distance, cursor, 0.0);
    const double faceDepth = face && distance ? distance(face.at) : 1e300;
    double bestD = tolerance;
    for (const Object& o : doc.objects()) {
        if (!partPickable(doc, o)) continue;
        SketchModel m(doc.absoluteTolerance());
        if (!m.fromGeometry(*o.geometry)) continue;
        for (int e = 0; e < int(m.edges().size()); ++e) {
            const auto& E = m.edges()[size_t(e)];
            if (!E.alive || E.soft || E.hidden) continue;
            const ON_3dPoint a3 = m.point(E.v[0]), b3 = m.point(E.v[1]);
            const ON_2dPoint a = project(a3), b = project(b3);
            if (!finite(a) || !finite(b)) continue;
            double t = 0;
            const double d = segDist2d(cursor, a, b, &t);
            if (d > bestD) continue;
            const ON_3dPoint at = a3 + t * (b3 - a3);
            // Behind the face hit (Shaded): hidden there.
            if (distance && face && distance(at) > faceDepth + 1e-3 * (1 + std::abs(faceDepth))) continue;
            bestD = d;
            best = {o.id, 0, e, at};
        }
    }
    if (best) return best;
    if (face) {
        const Object* o = doc.find(face.id);
        if (o && partPickable(doc, *o)) {
            SketchModel m(doc.absoluteTolerance());
            if (m.fromGeometry(*o->geometry)) {
                const int f = m.faceForBrepFace(face.index);
                if (f >= 0) return {o->id, 1, f, face.at};
            }
        }
    }
    return {};
}

std::vector<Document::SketchPart> sketchClickParts(const SketchModel& m, const SketchPartPick& p, int clicks)
{
    std::vector<Document::SketchPart> out;
    if (!p) return out;
    std::set<int> faces, edges;
    if (clicks >= 3) {
        const auto [fs, es] = m.connected(p.kind == 1 ? p.index : -1, p.kind == 0 ? p.index : -1);
        faces.insert(fs.begin(), fs.end());
        edges.insert(es.begin(), es.end());
    } else if (p.kind == 1) {
        faces.insert(p.index);
        if (clicks == 2)
            for (const auto& loop : m.faceLoops(p.index))
                for (size_t i = 0; i < loop.size(); ++i)
                    if (const int e = m.findEdge(loop[i], loop[(i + 1) % loop.size()]); e >= 0) edges.insert(e);
    } else {
        edges.insert(p.index);
        if (clicks == 2)
            for (int f : m.facesOfEdge(p.index)) faces.insert(f);
    }
    for (int f : faces) out.push_back({p.id, 1, f});
    for (int e : edges)
        if (!m.edges()[size_t(e)].hidden) out.push_back({p.id, 0, e});
    return out;
}

std::vector<BoxSample> sketchEdgesAlong(const Document& doc, const Projector& project, const std::vector<ON_2dPoint>& path,
                                        double radius)
{
    std::vector<BoxSample> out;
    if (path.empty()) return out;
    for (const Object& o : doc.objects()) {
        if (!isSketchObject(o) || !doc.isSelectable(o) || !doc.isVisible(o)) continue;
        SketchModel m(doc.absoluteTolerance());
        if (!m.fromGeometry(*o.geometry)) continue;
        for (const auto& E : m.edges()) {
            if (!E.alive) continue;
            const ON_3dPoint a3 = m.point(E.v[0]), b3 = m.point(E.v[1]);
            const ON_2dPoint a = project(a3), b = project(b3);
            if (!finite(a) || !finite(b)) continue;
            double d = path.size() == 1 ? segDist2d(path[0], a, b) : 1e300;
            for (size_t i = 0; i + 1 < path.size() && d > radius; ++i) d = std::min(d, segSegDist(path[i], path[i + 1], a, b));
            if (d <= radius) out.push_back({o.id, 0.5 * (a3 + b3), true});
        }
    }
    return out;
}

std::vector<PreviewMarks> sketchPartMarks(const Document& doc)
{
    std::vector<PreviewMarks> out;
    const auto parts = doc.sketchParts();
    if (parts.empty()) return out;
    PreviewMarks marks;
    marks.color = ON_Color(31, 111, 235);  // picked parts in blue, as Sketch tools commonly show them
    marks.width = 2.6f;
    std::map<ObjectId, std::vector<Document::SketchPart>> byObject;
    for (const auto& p : parts) byObject[p.id].push_back(p);
    for (const auto& [id, ps] : byObject) {
        auto m = sketchModelOf(doc, id);
        if (!m) continue;
        for (const auto& p : ps) {
            if (p.kind == 0 && p.index < int(m->edges().size())) {
                const auto& E = m->edges()[size_t(p.index)];
                marks.curves.push_back(std::make_shared<ON_LineCurve>(m->point(E.v[0]), m->point(E.v[1])));
            }
        }
    }
    if (!marks.curves.empty()) out.push_back(std::move(marks));
    return out;
}

std::vector<std::vector<PreviewPolyline>> sketchPartFills(const Document& doc)
{
    std::vector<std::vector<PreviewPolyline>> out;
    std::map<ObjectId, std::vector<int>> faces;
    for (const auto& p : doc.sketchParts())
        if (p.kind == 1) faces[p.id].push_back(p.index);
    for (const auto& [id, fs] : faces) {
        auto m = sketchModelOf(doc, id);
        if (!m) continue;
        for (int f : fs) {
            if (f >= int(m->faces().size()) || !m->faces()[size_t(f)].alive) continue;
            std::vector<PreviewPolyline> region;
            for (const auto& loop : m->faceLoops(f)) {
                PreviewPolyline pl;
                for (int v : loop) pl.push_back(m->point(v));
                region.push_back(std::move(pl));
            }
            out.push_back(std::move(region));
        }
    }
    return out;
}

std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> sketchColourPieces(const std::shared_ptr<const ON_Geometry>& g)
{
    using Pieces = std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>>;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, Pieces>> cache;
    const ON_Brep* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    if (!b || !SketchModel::isSketch(*b)) return {};
    if (auto it = cache.find(g.get()); it != cache.end() && it->second.first.lock() == g) return it->second.second;
    if (cache.size() > 512)  // forget the pieces of geometry that is gone
        for (auto it = cache.begin(); it != cache.end();) it = it->second.first.expired() ? cache.erase(it) : std::next(it);
    std::map<unsigned, std::vector<int>> byColour;  // ON_Color as a number; unset faces under its own key
    bool any = false;
    for (int i = 0; i < b->m_F.Count(); ++i) {
        const ON_Color c = b->m_F[i].PerFaceColor();
        any = any || c != ON_Color::UnsetColor;
        byColour[unsigned(c)].push_back(i);
    }
    Pieces pieces;
    if (any)
        for (const auto& [c, faces] : byColour) {
            ON_Brep* sub = b->SubBrep(int(faces.size()), faces.data());
            if (sub) pieces.emplace_back(ON_Color(c), std::shared_ptr<const ON_Geometry>(sub));
        }
    cache[g.get()] = {g, pieces};
    return pieces;
}

SketchSelection sketchSelection(const Document& doc)
{
    SketchSelection s;
    for (const auto& p : doc.sketchParts()) (p.kind == 1 ? s.parts[p.id].first : s.parts[p.id].second).push_back(p.index);
    for (ObjectId id : doc.selected())
        if (!s.parts.count(id)) s.whole.push_back(id);
    return s;
}

std::vector<int> partVertices(const SketchModel& m, const std::vector<int>& faces, const std::vector<int>& edges)
{
    std::set<int> vs;
    for (int f : faces)
        if (f >= 0 && f < int(m.faces().size()) && m.faces()[size_t(f)].alive)
            for (const auto& loop : m.faceLoops(f)) vs.insert(loop.begin(), loop.end());
    for (int e : edges)
        if (e >= 0 && e < int(m.edges().size()) && m.edges()[size_t(e)].alive) vs.insert(m.edges()[size_t(e)].v[0]), vs.insert(m.edges()[size_t(e)].v[1]);
    return std::vector<int>(vs.begin(), vs.end());
}

}  // namespace dn
