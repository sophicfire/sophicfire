// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch edit tools (docs/commands/sketch_edit_tools.md): SketchEraser (click or drag across edges; Shift hides them,
// Ctrl softens them), SketchOffset, SketchFollowMe, SketchMove (point to point; moving an edge or a point bends the faces
// on it, folding those left out of plane), SketchRotate (a protractor on the face under the cursor), SketchCut (the cut's
// direction follows the cursor, the section shows as it moves) and SketchHole (a rectangle cut in to a depth, held at
// "through" near the far side). Each is one undo step. The model's side is in src/core/SketchEdit.cpp.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "core/Command.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SketchModel.h"
#include "core/SketchPicking.h"

namespace dn {

namespace {

std::string lowerText(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool optionIs(const std::string& typed, const char* name)
{
    const std::string t = lowerText(typed);
    return !t.empty() && lowerText(name).rfind(t, 0) == 0;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::optional<ON_3dPoint> pointFrom(const CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face || in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve)
        if (in.point.IsValid()) return in.point;
    if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    return std::nullopt;
}

// The model edge a pick names: a brep edge by its ends, else the edge at the point (a polyline object, a loose edge).
int edgeOf(const Document& doc, const SketchModel& m, ObjectId id, int brepEdge, const ON_3dPoint& at)
{
    const Object* o = doc.find(id);
    if (const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr; b && brepEdge >= 0 && brepEdge < b->m_E.Count()) {
        const int e = m.findEdge(m.findVertex(b->m_E[brepEdge].PointAtStart()), m.findVertex(b->m_E[brepEdge].PointAtEnd()));
        if (e >= 0) return e;
    }
    if (!at.IsValid()) return -1;
    const ON_BoundingBox box = m.boundingBox();
    return m.edgeNear(at, std::max(10 * m.tolerance(), 1e-4 * box.Diagonal().Length()));
}

// A model's shown edges, for previews.
void addWires(Preview& pv, const SketchModel& m)
{
    for (const auto& e : m.edges())
        if (e.alive && !e.soft && !e.hidden) pv.shapes.push_back({m.point(e.v[0]), m.point(e.v[1])});
}

// The plane of a picked brep face, facing as the face does.
bool pickedFacePlane(const Document& doc, ObjectId id, int face, ON_Plane& out)
{
    const Object* o = doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count()) return false;
    const ON_Surface* s = b->m_F[face].SurfaceOf();
    if (!s || !s->IsPlanar(&out, doc.absoluteTolerance())) return false;
    if (b->m_F[face].m_bRev) out.Flip();
    return true;
}

// Directions on a face: flat faces the world X and Y, standing ones "up x normal" and "normal x that".
ON_Plane faceFrame(const ON_3dPoint& at, const ON_3dVector& normal)
{
    ON_3dVector n = normal;
    n.Unitize();
    ON_3dVector x = std::abs(n.z) > 0.999 ? ON_3dVector::XAxis : ON_CrossProduct(ON_3dVector::ZAxis, n);
    x = x - (x * n) * n;
    x.Unitize();
    ON_3dVector y = ON_CrossProduct(n, x);
    y.Unitize();
    ON_Plane pl(at, x, y);
    pl.zaxis = n;
    pl.UpdateEquation();
    return pl;
}

// ---------------------------------------------------------------- what Move and Rotate act on

struct Target {
    std::map<ObjectId, std::pair<std::vector<int>, std::vector<int>>> parts;  // Sketch faces and edges
    std::map<ObjectId, std::vector<int>> points;                             // single Sketch points
    std::vector<ObjectId> whole;
    bool empty() const { return parts.empty() && points.empty() && whole.empty(); }
    std::vector<ObjectId> ids() const
    {
        std::vector<ObjectId> out = whole;
        for (const auto& [id, p] : parts) out.push_back(id);
        for (const auto& [id, p] : points) out.push_back(id);
        return out;
    }
};

Target fromSelection(const Document& doc)
{
    const SketchSelection s = sketchSelection(doc);
    Target t;
    t.parts = s.parts;
    t.whole = s.whole;
    return t;
}

// Card 58E: a typed point (or a click off any face) on a face of a Sketch object: the object and the model face whose
// area holds it (the selected Sketch objects first, then every shown one); nothing when no face holds it.
std::optional<std::pair<ObjectId, int>> sketchFaceAtPoint(const Document& doc, const ON_3dPoint& p)
{
    if (!p.IsValid()) return std::nullopt;
    std::vector<ObjectId> order = doc.selected();
    for (const auto& o : doc.objects())
        if (!o.hidden) order.push_back(o.id);
    for (ObjectId id : order) {
        const Object* o = doc.find(id);
        if (!o || o->hidden || !isSketchObject(*o) || isSketchGroup(*o)) continue;
        auto m = sketchModelOf(doc, id);
        if (!m) continue;
        if (const int f = m->faceAt(p); f >= 0) return std::make_pair(id, f);
    }
    return std::nullopt;
}

// What a click on the model names when nothing is selected: the point, edge or face of a Sketch object it is on, or
// the whole object (a group, a block instance, anything else).
Target fromPick(const Document& doc, const Input& in)
{
    Target t;
    const Object* o = doc.find(in.object);
    if (!o) return t;
    if (!isSketchObject(*o) || isSketchGroup(*o)) {
        t.whole.push_back(o->id);
        return t;
    }
    auto m = sketchModelOf(doc, o->id);
    if (!m) return t;
    if (const int v = m->findVertex(in.point); v >= 0) {
        t.points[o->id] = {v};
    } else if (in.kind == Input::Kind::Face) {
        if (const int f = m->faceForBrepFace(in.part); f >= 0) t.parts[o->id].first = {f};
    } else {
        if (const int e = edgeOf(doc, *m, o->id, in.kind == Input::Kind::Edge ? in.part : -1, in.point); e >= 0) t.parts[o->id].second = {e};
    }
    if (t.empty()) t.whole.push_back(o->id);
    return t;
}

// The models after the transform (parts) and the whole objects' new geometry.
struct Moved {
    std::map<ObjectId, SketchModel> models;
    std::map<ObjectId, std::unique_ptr<ON_Geometry>> geometry;
};
Moved moved(const Document& doc, const Target& t, const ON_Xform& xf, bool copy)
{
    Moved out;
    for (ObjectId id : t.whole)
        if (const Object* o = doc.find(id)) {
            std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
            if (g && g->Transform(xf)) out.geometry[id] = std::move(g);
        }
    std::set<ObjectId> ids;
    for (const auto& [id, p] : t.parts) ids.insert(id);
    for (const auto& [id, p] : t.points) ids.insert(id);
    for (ObjectId id : ids) {
        auto m = sketchModelOf(doc, id);
        if (!m) continue;
        std::vector<int> faces, edges, pts;
        if (auto it = t.parts.find(id); it != t.parts.end()) faces = it->second.first, edges = it->second.second;
        if (auto it = t.points.find(id); it != t.points.end()) pts = it->second;
        if (copy) {
            SketchModel sub = m->extract(faces, edges, false);
            sub.transform(xf);
            m->merge(sub);
        } else {
            std::vector<int> vs = partVertices(*m, faces, edges);
            vs.insert(vs.end(), pts.begin(), pts.end());
            m->transformVertices(vs, xf);
        }
        out.models.emplace(id, std::move(*m));
    }
    return out;
}

void previewMoved(Preview& pv, const Document& doc, const Target& t, const ON_Xform& xf, bool copy)
{
    const Moved mv = moved(doc, t, xf, copy);
    for (const auto& [id, g] : mv.geometry)
        for (auto& pl : wireframe(*g)) pv.shapes.push_back(std::move(pl));
    for (const auto& [id, m] : mv.models) addWires(pv, m);
    pv.highlight = true;
    if (!copy) pv.quiet = t.ids();
}

int applyMoved(Document& doc, const Target& t, const ON_Xform& xf, bool copy)
{
    Moved mv = moved(doc, t, xf, copy);
    int n = 0;
    for (auto& [id, g] : mv.geometry) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (copy) {
            const ON_Plane frame = transformedFrame(o->frame, xf);
            if (doc.add(*g, o->layer, &frame)) ++n;
        } else if (doc.replace(id, *g, &xf)) {
            ++n;
        }
    }
    for (auto& [id, m] : mv.models)
        if (!storeSketch(doc, id, m).empty()) ++n;
    return n;
}

bool copyHeld(const CommandContext& ctx)
{
    return (ctx.held() & (CommandContext::HeldControl | CommandContext::HeldOption)) || (ctx.keepHeld && ctx.keepHeld());
}

// ---------------------------------------------------------------- SketchEraser

class SketchEraserCommand : public Command {
public:
    const char* name() const override { return "SketchEraser"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return m_count ? done() : cancelled();
        if (in.kind == Input::Kind::Text) {
            for (auto [word, mode] : {std::pair{"Erase", Mode::Erase}, {"Hide", Mode::Hide}, {"Soften", Mode::Soften}, {"Show", Mode::Show}})
                if (optionIs(in.text, word)) {
                    m_mode = mode;
                    return cont(prompt());
                }
            if (optionIs(in.text, "Mode")) {
                m_mode = Mode((int(m_mode) + 1) % 4);
                return cont(prompt());
            }
            return cont(prompt(), "Click an edge, or drag across edges.");
        }
        // What was picked: each object's edges, by their ends or a point on them.
        std::map<ObjectId, std::vector<std::pair<int, ON_3dPoint>>> picks;  // (brep edge or -1, point)
        if (in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve) picks[in.object].push_back({in.kind == Input::Kind::Edge ? in.part : -1, in.point});
        else if (in.kind == Input::Kind::Edges)
            for (auto [id, e] : in.parts) picks[id].push_back({e, ON_3dPoint::UnsetPoint});
        else if (in.kind == Input::Kind::Stroke || in.kind == Input::Kind::Box)
            for (const BoxSample& s : in.samples) picks[s.object].push_back({-1, s.point});
        else return cont(prompt(), "Click an edge of a Sketch object, or drag across edges.");
        // Shift hides, Ctrl (Control or Option) softens, both show again; otherwise the Mode option.
        const unsigned held = ctx.held();
        const bool shift = held & CommandContext::HeldShift, ctrl = held & (CommandContext::HeldControl | CommandContext::HeldOption);
        const Mode mode = shift && ctrl ? Mode::Show : shift ? Mode::Hide : ctrl ? Mode::Soften : m_mode;
        int n = 0;
        for (auto& [id, list] : picks) {
            const Object* o = ctx.doc.find(id);
            if (!o || !isSketchObject(*o)) continue;
            auto m = sketchModelOf(ctx.doc, id);
            if (!m) continue;
            // Every edge first (indices change as edges go), by its ends.
            std::vector<std::pair<ON_3dPoint, ON_3dPoint>> ends;
            for (auto [be, at] : list) {
                const int e = edgeOf(ctx.doc, *m, id, be, at);
                if (e < 0) continue;
                const auto& E = m->edges()[size_t(e)];
                if (mode != Mode::Show && (E.hidden || E.soft) && in.kind != Input::Kind::Edge) continue;  // unseen: not swept
                ends.emplace_back(m->point(E.v[0]), m->point(E.v[1]));
            }
            std::sort(ends.begin(), ends.end(), [](const auto& a, const auto& b) {
                return std::tie(a.first.x, a.first.y, a.first.z, a.second.x, a.second.y, a.second.z) <
                       std::tie(b.first.x, b.first.y, b.first.z, b.second.x, b.second.y, b.second.z);
            });
            int here = 0;
            for (auto [a, b] : ends) {
                const int e = m->findEdge(m->findVertex(a), m->findVertex(b));
                if (e < 0) continue;
                switch (mode) {
                case Mode::Erase: here += m->deleteEdge(e) ? 1 : 0; break;
                case Mode::Hide: m->setEdgeHidden(e, true), ++here; break;
                case Mode::Soften: m->setEdgeSoft(e, true), ++here; break;
                case Mode::Show: m->setEdgeHidden(e, false), m->setEdgeSoft(e, false), ++here; break;
                }
            }
            if (here) storeSketch(ctx.doc, id, *m);
            n += here;
        }
        if (n == 0) return cont(prompt(), "Click an edge of a Sketch object, or drag across edges.");
        m_count += n;
        static const char* verbs[] = {"erased", "hidden", "softened", "shown"};
        return cont(prompt(), std::to_string(n) + (n == 1 ? " edge " : " edges ") + verbs[int(mode)] + ".");
    }

private:
    enum class Mode { Erase, Hide, Soften, Show };
    Mode m_mode = Mode::Erase;
    int m_count = 0;
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Edge to erase: click, or drag across edges (Shift hides, Ctrl softens; Enter when done)";
        p.pickEdges = true;
        p.pickCurve = true;  // a Sketch object of lines only is a curve
        p.stroke = 2;        // a drag sweeps (docs/commands/sketch_edit_tools.md)
        p.brushSize = 5;
        static const char* names[] = {"Erase", "Hide", "Soften", "Show"};
        p.options = {{"Mode", names[int(m_mode)]}};
        return p;
    }
};

// ---------------------------------------------------------------- SketchOffset

double s_lastOffset = 0;

class SketchOffsetCommand : public Command {
public:
    const char* name() const override { return "SketchOffset"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_obj) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Face) return cont(prompt(), "Click a face of a Sketch object.");
            auto m = sketchModelOf(ctx.doc, in.object);
            const int f = m ? m->faceForBrepFace(in.part) : -1;
            if (f < 0) return cont(prompt(), "Click a face of a Sketch object.");
            m_obj = in.object;
            m_face = f;
            m_plane = m->facePlane(f);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return s_lastOffset != 0 ? finish(ctx, s_lastOffset) : cancelled();
        if (in.kind == Input::Kind::Text)
            if (auto n = parseNumber(in.text)) return finish(ctx, *n);
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), "Pick a point, or type a distance (inwards positive).");
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return cancelled();
        return finish(ctx, distanceAt(*m, *p));
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_obj || !cursor.IsValid()) return pv;
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return pv;
        const double d = distanceAt(*m, cursor);
        auto pts = m->offsetLoop(m_face, d);
        if (!pts.empty()) {
            pts.push_back(pts.front());
            pv.shapes.push_back(pts);
            pv.highlight = true;
        }
        pv.readout = (d >= 0 ? "in " : "out ") + lengthText(ctx.doc, std::abs(d));
        return pv;
    }

private:
    ObjectId m_obj = 0;
    int m_face = -1;
    ON_Plane m_plane;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_obj) {
            p.text = "Face of a Sketch object to offset";
            p.pickFaces = true;
        } else {
            p.text = "Offset distance (inwards positive; Enter: the last one)";
            p.dragThrough = m_plane.origin;
        }
        return p;
    }
    // Signed distance from the face's outline to the cursor (on the face's plane): inside positive.
    double distanceAt(const SketchModel& m, const ON_3dPoint& p) const
    {
        const ON_3dPoint q = m_plane.ClosestPointTo(p);
        double best = 1e300;
        const auto& outer = m.faces()[size_t(m_face)].outer;
        for (size_t i = 0; i < outer.size(); ++i) {
            const ON_Line l(m.point(outer[i]), m.point(outer[(i + 1) % outer.size()]));
            double t = 0;
            l.ClosestPointTo(q, &t);
            best = std::min(best, q.DistanceTo(l.PointAt(std::clamp(t, 0.0, 1.0))));
        }
        return m.pointInFace(m_face, q) ? best : -best;
    }
    Step finish(CommandContext& ctx, double d)
    {
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return cancelled();
        if (!m->offsetFace(m_face, d)) return cont(prompt(), "That offset folds over itself or leaves the face; try a smaller one.");
        storeSketch(ctx.doc, m_obj, *m);
        s_lastOffset = d;
        return done("Offset " + lengthText(ctx.doc, std::abs(d)) + (d >= 0 ? " in." : " out."));
    }
};

// ---------------------------------------------------------------- SketchFollowMe

// Edges in order along a run (no branches): its points and whether it closes.
bool orderChain(const SketchModel& m, const std::set<int>& edges, std::vector<ON_3dPoint>& pts, bool& closed)
{
    std::map<int, std::vector<int>> at;
    for (int e : edges) {
        at[m.edges()[size_t(e)].v[0]].push_back(e);
        at[m.edges()[size_t(e)].v[1]].push_back(e);
    }
    int start = -1;
    for (const auto& [v, es] : at) {
        if (es.size() > 2) return false;
        if (es.size() == 1 && start < 0) start = v;
    }
    closed = start < 0;
    if (closed) start = at.begin()->first;
    std::set<int> used;
    int v = start;
    pts = {m.point(v)};
    for (;;) {
        int next = -1;
        for (int e : at[v])
            if (!used.count(e)) {
                next = e;
                break;
            }
        if (next < 0) break;
        used.insert(next);
        v = m.edges()[size_t(next)].v[0] == v ? m.edges()[size_t(next)].v[1] : m.edges()[size_t(next)].v[0];
        if (closed && v == start) break;
        pts.push_back(m.point(v));
    }
    return used.size() == edges.size();
}

class SketchFollowMeCommand : public Command {
public:
    const char* name() const override { return "SketchFollowMe"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_obj) {
            if (in.kind != Input::Kind::Face) return cont(prompt(), "Click the profile: a face of a Sketch object.");
            auto m = sketchModelOf(ctx.doc, in.object);
            const int f = m ? m->faceForBrepFace(in.part) : -1;
            if (f < 0) return cont(prompt(), "Click the profile: a face of a Sketch object.");
            m_obj = in.object;
            m_face = f;
            m_profileCenter = m->faceCenter(f);
            // Edges picked beforehand (one click each, or a double click) are the path.
            const SketchSelection sel = sketchSelection(ctx.doc);
            for (const auto& [id, p] : sel.parts)
                if (!p.second.empty()) {
                    auto pm = sketchModelOf(ctx.doc, id);
                    std::vector<ON_3dPoint> pts;
                    bool closed = false;
                    if (pm && orderChain(*pm, std::set<int>(p.second.begin(), p.second.end()), pts, closed)) return sweep(ctx, pts, closed);
                }
            return cont(prompt());
        }
        std::vector<ON_3dPoint> pts;
        bool closed = false;
        if (!pathFrom(ctx, in, pts, closed)) return cont(prompt(), "Click the path: an edge (or a run of lines), or a face whose outline it is.");
        return sweep(ctx, pts, closed);
    }

private:
    ObjectId m_obj = 0;
    int m_face = -1;
    ON_3dPoint m_profileCenter;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_obj) {
            p.text = "Profile to sweep (a face of a Sketch object)";
            p.pickFaces = true;
        } else {
            p.text = "Path: an edge or a run of lines, or a face (its outline)";
            p.curveUnderCursor = p.faceUnderCursor = true;
        }
        return p;
    }
    bool pathFrom(const CommandContext& ctx, const Input& in, std::vector<ON_3dPoint>& pts, bool& closed) const
    {
        const Object* o = ctx.doc.find(in.object);
        if (!o) return false;
        if (!isSketchObject(*o)) {
            // A plain polyline curve.
            const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
            ON_SimpleArray<ON_3dPoint> a;
            if (!c || !c->IsPolyline(&a) || a.Count() < 2) return false;
            pts.assign(a.Array(), a.Array() + a.Count());
            closed = c->IsClosed();
            if (closed) pts.pop_back();
            return true;
        }
        auto m = sketchModelOf(ctx.doc, o->id);
        if (!m) return false;
        if (in.kind == Input::Kind::Face) {
            const int f = m->faceForBrepFace(in.part);
            if (f < 0) return false;
            for (int v : m->faces()[size_t(f)].outer) pts.push_back(m->point(v));
            closed = true;
            return true;
        }
        const int e = edgeOf(ctx.doc, *m, o->id, in.kind == Input::Kind::Edge ? in.part : -1, in.point);
        if (e < 0) return false;
        const auto fs = m->facesOfEdge(e);
        if (fs.empty()) {
            // The run of loose lines it is part of.
            std::set<int> run{e};
            std::vector<int> todo{e};
            while (!todo.empty()) {
                const int x = todo.back();
                todo.pop_back();
                for (int v : m->edges()[size_t(x)].v)
                    for (int y : m->edgesAt(v))
                        if (m->facesOfEdge(y).empty() && run.insert(y).second) todo.push_back(y);
            }
            return orderChain(*m, run, pts, closed);
        }
        // The outline of the face on it (not the profile).
        for (int f : fs) {
            if (o->id == m_obj && f == m_face) continue;
            for (int v : m->faces()[size_t(f)].outer) pts.push_back(m->point(v));
            closed = true;
            return true;
        }
        return false;
    }
    Step sweep(CommandContext& ctx, const std::vector<ON_3dPoint>& pts, bool closed)
    {
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return cancelled();
        std::string why;
        const int made = m->followMe(m_face, pts, closed, &why);
        if (!made) return cont(prompt(), why);
        storeSketch(ctx.doc, m_obj, *m);
        ctx.doc.setSketchParts({});
        return done("Swept along the path: " + std::to_string(made) + " faces.");
    }
};

// ---------------------------------------------------------------- SketchMove

class SketchMoveCommand : public Command {
public:
    const char* name() const override { return "SketchMove"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_target = fromSelection(ctx.doc);
        m_stage = m_target.empty() ? Stage::Pick : Stage::From;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        // Esc: nothing has changed yet, so everything stays where it was.
        if (in.kind == Input::Kind::Escape) return cancelled("Put back.");
        if (in.kind == Input::Kind::Text && optionIs(in.text, "Copy")) {
            m_copy = !m_copy;
            return cont(prompt());
        }
        switch (m_stage) {
        case Stage::Pick: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            // Card 58E: a typed point on a Sketch face picks that face, as a click on it does.
            if (!in.object) {
                const auto p = pointFrom(ctx, in);
                const auto hit = p ? sketchFaceAtPoint(ctx.doc, *p) : std::nullopt;
                if (!hit) return cont(prompt(), "Click or type a point on a point, edge or face of a Sketch object (or select first).");
                auto m = sketchModelOf(ctx.doc, hit->first);
                if (const int v = m ? m->findVertex(*p) : -1; v >= 0) m_target.points[hit->first] = {v};
                else m_target.parts[hit->first].first = {hit->second};
                m_from = *p;
                m_stage = Stage::To;
                return cont(prompt());
            }
            if (!in.point.IsValid()) return cont(prompt(), "Click a point, edge or face of a Sketch object (or select first).");
            m_target = fromPick(ctx.doc, in);
            if (m_target.empty()) return cont(prompt(), "Click a point, edge or face of a Sketch object.");
            m_from = in.point;
            m_stage = Stage::To;
            return cont(prompt());
        }
        case Stage::From: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt(), "Pick the point to move from.");
            m_from = *p;
            m_stage = Stage::To;
            return cont(prompt());
        }
        case Stage::To: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            ON_3dVector d = ON_3dVector::ZeroVector;
            if (in.kind == Input::Kind::Text && !in.text.empty() && in.text.find(',') == std::string::npos) {
                // A typed length goes the way the cursor last pointed.
                if (auto n = parseNumber(in.text); n && m_lastDir.IsValid() && !m_lastDir.IsZero()) d = *n * m_lastDir;
            }
            if (d.IsZero()) {
                ctx.lastPoint = m_from;
                const auto p = pointFrom(ctx, in);
                if (!p) return cont(prompt(), "Pick the point to move to (Esc puts it back).");
                d = *p - m_from;
            }
            if (d.Length() <= ctx.doc.absoluteTolerance()) return cancelled("Not moved.");
            const bool copy = m_copy || copyHeld(ctx);
            const ON_Xform xf = ON_Xform::TranslationTransformation(d);
            const int n = applyMoved(ctx.doc, m_target, xf, copy);
            ctx.doc.setSketchParts({});
            if (!n) return cancelled("Nothing could be moved.");
            return done(std::string(copy ? "Copied " : "Moved ") + lengthText(ctx.doc, d.Length()) + ".");
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::To || !cursor.IsValid()) return pv;
        const ON_3dVector d = cursor - m_from;
        if (d.Length() > ctx.doc.absoluteTolerance()) {
            m_lastDir = d;
            m_lastDir.Unitize();
        }
        previewMoved(pv, ctx.doc, m_target, ON_Xform::TranslationTransformation(d), m_copy || copyHeld(ctx));
        pv.markers = {m_from};
        pv.guides.push_back({m_from, cursor});
        pv.readout = lengthText(ctx.doc, d.Length());
        return pv;
    }

private:
    enum class Stage { Pick, From, To };
    Stage m_stage = Stage::Pick;
    Target m_target;
    ON_3dPoint m_from = ON_3dPoint::Origin;
    bool m_copy = false;
    mutable ON_3dVector m_lastDir = ON_3dVector::ZeroVector;
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Pick:
            p.text = "Point, edge or face of a Sketch object to move (it is the point moved from)";
            p.faceUnderCursor = p.curveUnderCursor = true;
            break;
        case Stage::From: p.text = "Point to move from"; break;
        case Stage::To: p.text = "Point to move to (Ctrl copies; Esc puts it back)"; break;
        }
        p.options = {{"Copy", m_copy ? "Yes" : "No"}};
        return p;
    }
};

// ---------------------------------------------------------------- SketchRotate

class SketchRotateCommand : public Command {
public:
    const char* name() const override { return "SketchRotate"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_target = fromSelection(ctx.doc);
        m_stage = m_target.empty() ? Stage::Select : Stage::Center;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && optionIs(in.text, "Copy")) {
            m_copy = !m_copy;
            return cont(prompt());
        }
        switch (m_stage) {
        case Stage::Select:
            m_target = fromSelection(ctx.doc);
            if (in.kind == Input::Kind::Enter) {
                if (m_target.empty()) return cancelled();
                m_stage = Stage::Center;
            }
            return cont(prompt());
        case Stage::Center: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt(), "Pick the centre of the rotation.");
            m_center = *p;
            m_axis = ctx.cplane.zaxis;
            // The protractor lies on the face clicked.
            ON_Plane fp;
            if (in.kind == Input::Kind::Face && pickedFacePlane(ctx.doc, in.object, in.part, fp)) m_axis = fp.zaxis;
            m_axis.Unitize();
            m_stage = Stage::Start;
            return cont(prompt());
        }
        case Stage::Start: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt(), "Pick where the angle starts.");
            ON_3dVector s = flat(*p - m_center);
            if (!s.Unitize()) return cont(prompt(), "Pick a point away from the centre.");
            m_start = s;
            m_stage = Stage::Angle;
            return cont(prompt());
        }
        case Stage::Angle: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            double a = 0;
            if (in.kind == Input::Kind::Text) {
                if (auto n = parseNumber(in.text)) a = *n * ON_PI / 180;
                else return cont(prompt(), "Type an angle in degrees.");
            } else {
                const auto p = pointFrom(ctx, in);
                if (!p) return cont(prompt(), "Pick the angle, or type it.");
                a = angleTo(*p);
            }
            if (std::abs(a) < 1e-9) return cancelled("Not rotated.");
            const bool copy = m_copy || copyHeld(ctx);
            ON_Xform xf;
            xf.Rotation(a, m_axis, m_center);
            const int n = applyMoved(ctx.doc, m_target, xf, copy);
            ctx.doc.setSketchParts({});
            if (!n) return cancelled("Nothing could be rotated.");
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.2f", a * 180 / ON_PI);
            return done(std::string(copy ? "Copied, turned " : "Rotated ") + buf + " degrees.");
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!cursor.IsValid()) return pv;
        const double size = protractorSize(ctx);
        if (m_stage == Stage::Center) {
            // The protractor on the face under the cursor (or the construction plane).
            ON_3dVector n = ctx.cplane.zaxis;
            ON_Plane fp;
            if (ctx.faceUnderCursor && pickedFacePlane(ctx.doc, ctx.faceUnderCursor->first, ctx.faceUnderCursor->second, fp)) n = fp.zaxis;
            const ON_Plane pl = faceFrame(cursor, n);
            pv.guides.push_back(circleGuide(cursor, pl.zaxis, pl.xaxis, size));
            for (int k = 0; k < 24; ++k) {  // a tick every 15 degrees
                const double t = k * ON_PI / 12;
                const ON_3dVector r = std::cos(t) * pl.xaxis + std::sin(t) * pl.yaxis;
                pv.guides.push_back({cursor + (k % 6 ? 0.88 : 0.75) * size * r, cursor + size * r});
            }
            return pv;
        }
        if (m_stage == Stage::Start || m_stage == Stage::Angle) {
            const ON_Plane pl = faceFrame(m_center, m_axis);
            pv.guides.push_back(circleGuide(m_center, m_axis, pl.xaxis, size));
            pv.markers = {m_center};
            if (m_stage == Stage::Start) {
                pv.guides.push_back({m_center, m_center + flat(cursor - m_center)});
                return pv;
            }
            const double a = angleTo(cursor);
            pv.guides.push_back({m_center, m_center + size * m_start});
            pv.guides.push_back(arcGuide(m_center, m_axis, m_start, 0.6 * size, a));
            ON_Xform xf;
            xf.Rotation(a, m_axis, m_center);
            previewMoved(pv, ctx.doc, m_target, xf, m_copy || copyHeld(ctx));
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.2f°", a * 180 / ON_PI);
            pv.readout = buf;
        }
        return pv;
    }

private:
    enum class Stage { Select, Center, Start, Angle };
    Stage m_stage = Stage::Select;
    Target m_target;
    ON_3dPoint m_center = ON_3dPoint::Origin;
    ON_3dVector m_axis = ON_3dVector::ZAxis, m_start = ON_3dVector::XAxis;
    bool m_copy = false;
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select what to rotate (click Sketch faces or edges, triple-click a whole one). Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Center:
            p.text = "Centre of rotation (the protractor lies on the face under the cursor)";
            p.faceUnderCursor = p.pointOffFace = true;
            break;
        case Stage::Start: p.text = "Start of the angle"; p.orthoFrom = m_center; break;
        case Stage::Angle: p.text = "Angle (15 degree steps; type degrees; Ctrl copies)"; p.orthoFrom = m_center; break;
        }
        if (m_stage != Stage::Select) p.options = {{"Copy", m_copy ? "Yes" : "No"}};
        return p;
    }
    ON_3dVector flat(const ON_3dVector& v) const { return v - (v * m_axis) * m_axis; }
    // The angle from the start to the cursor about the axis, held at whole 15 degree steps within 3 degrees.
    double angleTo(const ON_3dPoint& p) const
    {
        ON_3dVector q = flat(p - m_center);
        if (!q.Unitize()) return 0;
        double a = std::atan2(ON_CrossProduct(m_start, q) * m_axis, m_start * q);
        const double step = ON_PI / 12;
        const double snapped = std::round(a / step) * step;
        if (std::abs(a - snapped) < 3 * ON_PI / 180) a = snapped;
        return a;
    }
    double protractorSize(const CommandContext& ctx) const
    {
        ON_BoundingBox box;
        for (ObjectId id : m_target.ids())
            if (const Object* o = ctx.doc.find(id)) box.Union(o->geometry->BoundingBox());
        return box.IsValid() ? std::max(0.25 * box.Diagonal().Length(), 1.0) : 10.0;
    }
};

// ---------------------------------------------------------------- SketchCut

class SketchCutCommand : public Command {
public:
    const char* name() const override { return "SketchCut"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || (in.kind == Input::Kind::Enter && !m_obj)) return cancelled();
        if (!m_obj) {
            if (in.kind != Input::Kind::Face) return cont(prompt(), "Click a face of a Sketch object.");
            auto m = sketchModelOf(ctx.doc, in.object);
            const int f = m ? m->faceForBrepFace(in.part) : -1;
            if (f < 0) return cont(prompt(), "Click a face of a Sketch object.");
            m_obj = in.object;
            setFace(*m, f);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        ON_Plane cut;
        if (in.kind == Input::Kind::Text) {
            // A typed distance from the face's lower side along the direction last shown.
            auto n = parseNumber(in.text);
            if (!n) return cont(prompt(), "Pick where to cut, or type a distance.");
            const bool alongU = m_lastU;
            cut = ON_Plane(m_frame.origin + (alongU ? m_u.Min() + *n : 0) * m_frame.xaxis + (alongU ? 0 : m_v.Min() + *n) * m_frame.yaxis,
                           alongU ? m_frame.xaxis : m_frame.yaxis);
        } else {
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt(), "Pick where to cut.");
            cut = cutPlane(*p);
        }
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return cancelled();
        SketchModel front, back;
        if (!m->splitByPlane(cut, front, back)) return cont(prompt(), "The cut misses the object; pick inside the face.");
        const Object* o = ctx.doc.find(m_obj);
        const bool group = o && isSketchGroup(*o);
        const int layer = o ? o->layer : -1;
        storeSketch(ctx.doc, m_obj, front);
        // The other piece beside it, on its layer (a group's piece a group too).
        for (auto& g : back.toGeometry()) {
            if (group) g->SetUserString(kSketchGroupKey, L"1");
            ctx.doc.add(*g, layer);
        }
        return done("Cut in two.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_obj || !cursor.IsValid()) return pv;
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return pv;
        const ON_Plane cut = cutPlane(cursor);
        const auto loops = m->sectionLoops(cut);
        std::vector<PreviewPolyline> region;
        for (auto l : loops) {
            l.push_back(l.front());
            pv.shapes.push_back(l);
            region.push_back(l);
        }
        if (!region.empty()) pv.fills.push_back(std::move(region));
        pv.highlight = true;
        const double at = m_lastU ? (m_frame.ClosestPointTo(cursor) - m_frame.origin) * m_frame.xaxis - m_u.Min()
                                  : (m_frame.ClosestPointTo(cursor) - m_frame.origin) * m_frame.yaxis - m_v.Min();
        pv.readout = lengthText(ctx.doc, at);
        return pv;
    }

private:
    ObjectId m_obj = 0;
    ON_Plane m_frame;          // on the face: x along its longest side
    ON_Interval m_u, m_v;      // the face's extent along x and y
    mutable bool m_lastU = true;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_obj) {
            p.text = "Face of a Sketch object to cut across";
            p.pickFaces = true;
        } else {
            p.text = "Where to cut (the direction follows the cursor: across the way it is further from the sides)";
            p.dragThrough = m_frame.origin;
        }
        return p;
    }
    void setFace(const SketchModel& m, int f)
    {
        const auto& outer = m.faces()[size_t(f)].outer;
        size_t best = 0;
        double bl = -1;
        for (size_t i = 0; i < outer.size(); ++i) {
            const double l = m.point(outer[i]).DistanceTo(m.point(outer[(i + 1) % outer.size()]));
            if (l > bl) bl = l, best = i;
        }
        const ON_3dVector n = m.faces()[size_t(f)].normal;
        ON_3dVector x = m.point(outer[(best + 1) % outer.size()]) - m.point(outer[best]);
        x.Unitize();
        ON_3dVector y = ON_CrossProduct(n, x);
        y.Unitize();
        m_frame = ON_Plane(m.point(outer[0]), x, y);
        m_u = m_v = ON_Interval::EmptyInterval;
        for (int v : outer) {
            const ON_3dVector d = m.point(v) - m_frame.origin;
            const double u = d * x, w = d * y;
            m_u = m_u.IsValid() ? ON_Interval(std::min(m_u.Min(), u), std::max(m_u.Max(), u)) : ON_Interval(u, u);
            m_v = m_v.IsValid() ? ON_Interval(std::min(m_v.Min(), w), std::max(m_v.Max(), w)) : ON_Interval(w, w);
        }
    }
    // The cut at the cursor: across the face's x or y, whichever the cursor is further from the sides along.
    ON_Plane cutPlane(const ON_3dPoint& cursor) const
    {
        const ON_3dVector d = m_frame.ClosestPointTo(cursor) - m_frame.origin;
        const double u = d * m_frame.xaxis, v = d * m_frame.yaxis;
        const double du = std::min(u - m_u.Min(), m_u.Max() - u), dv = std::min(v - m_v.Min(), m_v.Max() - v);
        m_lastU = du >= dv;
        return m_lastU ? ON_Plane(m_frame.origin + u * m_frame.xaxis, m_frame.xaxis) : ON_Plane(m_frame.origin + v * m_frame.yaxis, m_frame.yaxis);
    }
};

// ---------------------------------------------------------------- SketchHole

class SketchHoleCommand : public Command {
public:
    const char* name() const override { return "SketchHole"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        const double tol = ctx.doc.absoluteTolerance();
        switch (m_stage) {
        case Stage::First: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            // Card 58E: a click on the face, or a point typed (or clicked) on it.
            ObjectId obj = 0;
            int f = -1, brepFace = -1;
            ON_3dPoint at = in.point;
            std::optional<SketchModel> m;
            if (in.kind == Input::Kind::Face && in.object) {
                m = sketchModelOf(ctx.doc, in.object);
                f = m ? m->faceForBrepFace(in.part) : -1;
                obj = in.object, brepFace = in.part;
            }
            if (f < 0) {
                const auto p = pointFrom(ctx, in);
                if (const auto hit = p ? sketchFaceAtPoint(ctx.doc, *p) : std::nullopt) {
                    obj = hit->first, f = hit->second, at = *p;
                    m = sketchModelOf(ctx.doc, obj);
                    brepFace = -1;
                    if (const Object* o = ctx.doc.find(obj); o && m)
                        if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get()))
                            for (int k = 0; k < b->m_F.Count() && brepFace < 0; ++k)
                                if (m->faceForBrepFace(k) == f) brepFace = k;
                }
            }
            if (f < 0 || !m) return cont(prompt(), "Click on a face of a Sketch object, or type a point on one.");
            m_obj = obj;
            m_brepFace = brepFace;
            m_normal = m->faces()[size_t(f)].normal;
            m_plane = faceFrame(m->facePlane(f).ClosestPointTo(at), m_normal);
            m_stage = Stage::Second;
            return cont(prompt());
        }
        case Stage::Second: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            double u = 0, v = 0;
            if (in.kind == Input::Kind::Text && in.text.find(',') != std::string::npos) {
                const auto c = in.text.find(',');
                auto a = parseNumber(in.text.substr(0, c)), b = parseNumber(in.text.substr(c + 1));
                if (a && b) u = *a, v = *b;
            }
            if (u == 0 && v == 0) {
                const auto p = pointFrom(ctx, in);
                if (!p) return cont(prompt(), "Pick the other corner, or type width,height.");
                const ON_3dVector d = m_plane.ClosestPointTo(*p) - m_plane.origin;
                u = d * m_plane.xaxis, v = d * m_plane.yaxis;
            }
            if (std::abs(u) <= tol || std::abs(v) <= tol) return cont(prompt(), "The rectangle has no area.");
            m_u = u, m_v = v;
            m_through = throughFor(ctx.doc);
            m_stage = Stage::Depth;
            return cont(prompt());
        }
        case Stage::Depth: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            double d = 0;
            if (in.kind == Input::Kind::Text) {
                if (auto n = parseNumber(in.text)) d = *n;
                else if (optionIs(in.text, "Through") && m_through > 0) d = m_through;
                else return cont(prompt(), "Type a depth.");
            } else {
                const auto p = pointFrom(ctx, in);
                if (!p) return cont(prompt(), "Pick the depth, or type it.");
                d = depthAt(*p);
            }
            if (std::abs(d) <= tol) return cancelled("No depth.");
            auto m = sketchModelOf(ctx.doc, m_obj);
            if (!m) return cancelled();
            const int f = rectFace(*m);
            if (f < 0) return cont(prompt(), "The rectangle must lie on the face.");
            const auto r = m->pushPull(f, -d);
            if (!r.ok) return cont(prompt(), r.why);
            storeSketch(ctx.doc, m_obj, *m);
            if (r.through) return done("Hole cut through.");
            return done(std::string(d > 0 ? "Hole cut " : "Raised ") + lengthText(ctx.doc, std::abs(r.distance)) + ".");
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!cursor.IsValid()) return pv;
        if (m_stage == Stage::Second) {
            const ON_3dVector d = m_plane.ClosestPointTo(cursor) - m_plane.origin;
            auto c = corners(d * m_plane.xaxis, d * m_plane.yaxis);
            c.push_back(c.front());
            pv.shapes.push_back(c);
            pv.readout = lengthText(ctx.doc, std::abs(d * m_plane.xaxis)) + " x " + lengthText(ctx.doc, std::abs(d * m_plane.yaxis));
        } else if (m_stage == Stage::Depth) {
            const double depth = depthAt(cursor);
            auto top = corners(m_u, m_v), bottom = top;
            for (auto& p : bottom) p = p - depth * m_normal;
            for (size_t i = 0; i < 4; ++i) pv.shapes.push_back({top[i], bottom[i]});
            top.push_back(top.front());
            bottom.push_back(bottom.front());
            pv.shapes.push_back(top);
            pv.shapes.push_back(bottom);
            pv.highlight = true;
            const bool through = m_through > 0 && std::abs(depth - m_through) < 1e-9;
            pv.readout = (depth >= 0 ? "depth " : "out ") + lengthText(ctx.doc, std::abs(depth)) + (through ? " (through)" : "");
        }
        return pv;
    }

private:
    enum class Stage { First, Second, Depth };
    Stage m_stage = Stage::First;
    ObjectId m_obj = 0;
    int m_brepFace = -1;
    ON_Plane m_plane;
    ON_3dVector m_normal = ON_3dVector::ZAxis;
    double m_u = 0, m_v = 0;
    double m_through = 0;  // the solid's thickness under the rectangle (0: none)
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::First:
            p.text = "First corner of the hole (on a face of a Sketch object)";
            p.faceUnderCursor = true;
            break;
        case Stage::Second:
            p.text = "Other corner (or width,height)";
            p.hoverFace = std::make_pair(m_obj, m_brepFace);
            break;
        case Stage::Depth:
            p.text = m_through > 0 ? "Depth (into the face positive; held at Through near the far side)" : "Depth (into the face positive)";
            p.constrainTo = ON_Line(center(), center() + m_normal);
            if (m_through > 0) p.options = {{"Through", {}}};
            break;
        }
        return p;
    }
    std::vector<ON_3dPoint> corners(double u, double v) const
    {
        const ON_3dPoint o = m_plane.origin;
        return {o, o + u * m_plane.xaxis, o + u * m_plane.xaxis + v * m_plane.yaxis, o + v * m_plane.yaxis};
    }
    ON_3dPoint center() const { return m_plane.origin + 0.5 * m_u * m_plane.xaxis + 0.5 * m_v * m_plane.yaxis; }
    // The rectangle's face once drawn on the model.
    int rectFace(SketchModel& m) const
    {
        m.addPolyline(corners(m_u, m_v), true);
        const ON_3dPoint c = center();
        for (int f = 0; f < int(m.faces().size()); ++f)
            if (m.faces()[size_t(f)].alive && m.faces()[size_t(f)].normal * m_normal > 0.999 && m.pointInFace(f, c) &&
                std::abs(m.facePlane(f).DistanceTo(c)) <= m.tolerance()) {
                // the rectangle itself: all four corners on its outline
                int on = 0;
                for (const auto& p : corners(m_u, m_v))
                    for (int v : m.faces()[size_t(f)].outer)
                        if (m.point(v).DistanceTo(p) <= m.tolerance()) ++on;
                if (on == 4) return f;
            }
        return -1;
    }
    double throughFor(const Document& doc) const
    {
        auto m = sketchModelOf(doc, m_obj);
        if (!m) return 0;
        const int f = rectFace(*m);
        return f >= 0 ? m->throughDistance(f) : 0;
    }
    // Depth at the cursor: into the face positive; within 15% of the thickness of "through" it is held there.
    double depthAt(const ON_3dPoint& p) const
    {
        double d = (center() - p) * m_normal;
        if (m_through > 0 && std::abs(d - m_through) < 0.15 * m_through) d = m_through;
        return d;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SketchEraser", dn::SketchEraserCommand())
DN_COMMAND("SketchOffset", dn::SketchOffsetCommand())
DN_COMMAND("SketchFollowMe", dn::SketchFollowMeCommand())
DN_COMMAND("SketchMove", dn::SketchMoveCommand())
DN_COMMAND("SketchRotate", dn::SketchRotateCommand())
DN_COMMAND("SketchCut", dn::SketchCutCommand())
DN_COMMAND("SketchHole", dn::SketchHoleCommand())
