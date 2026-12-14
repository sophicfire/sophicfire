// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch objects' first commands (docs/commands/sketch_face_model.md, sketch_push_pull.md): SketchLine, SketchRectangle
// (draw, then pull it up in the same gesture), SketchPushPull, SketchToPolysurface and
// SketchFromPolysurface. The full drawing tools with inference (sketch_draw_infer.md) and the edit tools
// (sketch_edit_tools.md, SketchEditCommands.cpp: the full SketchEraser) build on these.

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <sstream>

#include "core/Command.h"
#include "core/Meshing.h"
#include "core/Panelize.h"
#include "core/PointInput.h"
#include "core/SketchInfer.h"
#include "core/SketchModel.h"
#include "core/SketchNurbsEdit.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

// The plane of a face of any brep, and the drawing directions on it (now shared in core/SketchInfer.h).
bool facePlaneOf(const Document& doc, ObjectId id, int face, ON_Plane& out) { return sketchFacePlane(doc, id, face, out); }
ON_Plane drawingPlane(const ON_3dPoint& at, const ON_3dVector& normal) { return sketchDrawingPlane(at, normal); }

// Where a pushed face may stop (sketch_push_pull.md): the heights of other objects' points along the normal, the far
// side of the solid; the nearest one within reach of `d` is taken.
struct PullSnap {
    double d = 0;
    std::optional<ON_3dPoint> from;  // the point lined up with (drawn as a dashed guide)
};
PullSnap snapPull(const Document& doc, ObjectId self, const SketchModel& m, int face, const ON_3dPoint& base,
                  const ON_3dVector& n, double d)
{
    PullSnap out{d, {}};
    if (face < 0) return out;
    const double tol = doc.absoluteTolerance();
    ON_BoundingBox fb;
    for (const auto& loop : m.faceLoops(face))
        for (int v : loop) fb.Set(m.point(v), fb.IsValid());
    const double reach = std::max(0.03 * fb.Diagonal().Length(), 10 * tol);
    double best = reach;
    auto offer = [&](const ON_3dPoint& q, bool guide) {
        const double h = (q - base) * n;
        if (std::abs(h - d) < best) {
            best = std::abs(h - d);
            out.d = h;
            out.from = guide ? std::optional<ON_3dPoint>(q) : std::nullopt;
        }
    };
    if (const double t = m.throughDistance(face); t > 0) offer(base - t * n, false);
    std::set<int> mine;
    for (const auto& loop : m.faceLoops(face)) mine.insert(loop.begin(), loop.end());
    for (int v = 0; v < int(m.vertices().size()); ++v)
        if (m.vertices()[size_t(v)].alive && !mine.count(v)) offer(m.point(v), true);
    for (const Object& o : doc.objects()) {
        if (o.id == self || o.hidden || !o.geometry || !doc.layerShown(o.layer)) continue;
        const ON_Geometry* g = o.geometry.get();
        if (const auto* b = ON_Brep::Cast(g)) {
            for (int i = 0; i < b->m_V.Count(); ++i) offer(b->m_V[i].point, true);
            for (int i = 0; i < b->m_E.Count(); ++i) offer(b->m_E[i].PointAt(b->m_E[i].Domain().Mid()), true);
            for (int i = 0; i < b->m_F.Count(); ++i) offer(b->m_F[i].BoundingBox().Center(), true);
        } else if (const auto* c = ON_Curve::Cast(g)) {
            offer(c->PointAtStart(), true);
            offer(c->PointAtEnd(), true);
            offer(c->PointAt(c->Domain().Mid()), true);
        } else if (const auto* p = ON_Point::Cast(g)) {
            offer(p->point, true);
        } else if (const auto* me = ON_Mesh::Cast(g); me && me->VertexCount() <= 5000) {
            for (int i = 0; i < me->VertexCount(); ++i) offer(ON_3dPoint(me->Vertex(i)), true);
        }
    }
    return out;
}

// The outline of a face pushed by d: its loops there and the lines up to them.
void pullOutline(Preview& pv, const SketchModel& m, int face, const ON_3dVector& n, double d)
{
    if (face < 0) return;
    for (const auto& loop : m.faceLoops(face)) {
        PreviewPolyline top, bottom;
        for (int v : loop) {
            top.push_back(m.point(v) + d * n);
            bottom.push_back(m.point(v));
            pv.shapes.push_back({m.point(v), m.point(v) + d * n});
        }
        if (!top.empty()) top.push_back(top.front()), bottom.push_back(bottom.front());
        pv.shapes.push_back(std::move(top));
        pv.shapes.push_back(std::move(bottom));
    }
    pv.highlight = true;
}

// A typed point or a clicked one (on a face or not).
std::optional<ON_3dPoint> pointOf(const CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) return in.point;
    if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    return std::nullopt;
}

// ---------------------------------------------------------------- SketchLine

class SketchLineCommand : public Command {
public:
    const char* name() const override { return "SketchLine"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter)
            return m_lines > 0 ? done(std::to_string(m_lines) + (m_lines == 1 ? " line drawn." : " lines drawn.") + noted()) : cancelled();
        if (in.kind == Input::Kind::Text && m_infer.typed(in.text)) return cont(prompt(), lockText());
        if (in.kind == Input::Kind::Text && m_pts.size() >= 3 && isOption(in.text, "Close")) {
            addLine(ctx, m_pts.back(), m_pts.front());
            return done("Closed." + noted());
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Text && !m_pts.empty() && in.text.find(',') == std::string::npos && in.text[0] != '@') {
            // A length along the way the line points now (sketch_draw_infer.md: typed while drawing).
            if (auto len = parseNumber(in.text)) {
                if (*len <= 0) return cont(prompt(), "Type a length above zero.");
                p = m_pts.back() + *len * direction();
            }
        }
        if (!p && (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face)) {
            const auto face = in.kind == Input::Kind::Face ? std::optional(std::make_pair(in.object, in.part)) : std::nullopt;
            p = m_infer.infer(ctx.doc, ctx, in.point, from(), m_pts, std::nullopt, face).point;
        }
        if (!p) p = pointOf(ctx, in);
        if (!p || !p->IsValid()) return cont(prompt(), "Pick a point, or type one (or a length).");
        if (m_pts.empty()) {
            m_pts.push_back(*p);
            m_infer.reset();
            return cont(prompt());
        }
        if (p->DistanceTo(m_pts.back()) <= ctx.doc.absoluteTolerance()) return cont(prompt());
        m_dir = *p - m_pts.back();
        addLine(ctx, m_pts.back(), *p);
        m_infer.reset();
        // Back at the start: the loop is closed (a face if it is flat).
        if (m_pts.size() >= 3 && p->DistanceTo(m_pts.front()) <= ctx.doc.absoluteTolerance()) return done("Closed." + noted());
        m_pts.push_back(*p);
        return cont(prompt());
    }
    std::vector<PreviewPolyline> snapTargets() const override { return {m_pts}; }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        pv.markers = m_pts;
        if (!cursor.IsValid()) return pv;
        const InferResult r = m_infer.infer(ctx.doc, ctx, cursor, from(), m_pts);
        std::string dim;
        if (!m_pts.empty()) {
            pv.shapes.push_back({m_pts.back(), r.point});
            dim = lengthText(ctx.doc, m_pts.back().DistanceTo(r.point));
            pv.readout = dim;
        }
        addSketchCue(pv, ctx.doc, ctx, r, from(), dim);
        return pv;
    }

private:
    std::vector<ON_3dPoint> m_pts;
    int m_lines = 0;
    SketchInferState m_infer;
    ON_3dVector m_dir = ON_3dVector::XAxis;  // the last segment's way, for a length typed before the cursor moves

    std::optional<ON_3dPoint> from() const { return m_pts.empty() ? std::nullopt : std::optional(m_pts.back()); }
    // The way a typed length goes: an axis locked by an arrow key, else towards the inferred point, else the last way.
    ON_3dVector direction() const
    {
        ON_3dVector d = ON_3dVector::ZeroVector;
        if (m_infer.axis() >= 0) d = m_infer.axis() == 0 ? ON_3dVector::XAxis : m_infer.axis() == 1 ? ON_3dVector::YAxis : ON_3dVector::ZAxis;
        if (m_infer.last() && !m_pts.empty()) {
            const ON_3dVector toward = m_infer.last().point - m_pts.back();
            if (d.IsZero()) d = toward;
            else if (toward * d < 0) d = -d;
        }
        if (d.IsZero() || !d.Unitize()) d = m_dir;
        if (!d.Unitize()) d = ON_3dVector::XAxis;
        return d;
    }
    std::string lockText() const
    {
        const int a = m_infer.axis();
        return a < 0 ? "Unlocked." : std::string("Locked to the ") + (a == 0 ? "red (X)" : a == 1 ? "green (Y)" : "blue (Z)") + " axis.";
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_pts.empty() ? "Start of line" : "Next point, or type a length (Enter to finish)";
        p.faceUnderCursor = p.pointOffFace = true;
        p.sketchInfer = p.noSnap = true;
        if (m_pts.size() >= 3) p.options = {{"Close", {}}};
        return p;
    }
    void addLine(CommandContext& ctx, const ON_3dPoint& a, const ON_3dPoint& b)
    {
        // Into the Sketch object it starts on (or ends on, or crosses); on empty ground a new one.
        const ObjectId target = sketchTargetFor(ctx.doc, {a, b}, false);
        SketchModel m(ctx.doc.absoluteTolerance());
        if (target)
            if (auto have = sketchModelOf(ctx.doc, target)) m = std::move(*have);
        m.addEdge(a, b);
        storeSketch(ctx.doc, target, m);
        if (m_note.empty()) m_note = sketchOnPolysurfaceNote(ctx.doc, {a, b}, target);  // card SK-ROUND
        ++m_lines;
    }
    std::string noted() const { return m_note.empty() ? std::string() : " " + m_note; }
    std::string m_note;
};

// ---------------------------------------------------------------- SketchRectangle

bool s_rectanglePull = true;  // pulled up in the same gesture (sketch_push_pull.md, decision 1)
double s_lastPull = 0;        // the last push or pull, for a double click (or Enter) on the next face

class SketchRectangleCommand : public Command {
public:
    const char* name() const override { return "SketchRectangle"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st = step(ctx, in);
        if (st.state == Step::State::Done) s_rectanglePull = m_pull;  // the option as it was, for the next rectangle
        return st;
    }
    Step step(CommandContext& ctx, const Input& in)
    {
        const double tol = ctx.doc.absoluteTolerance();
        if (in.kind == Input::Kind::Text && isOption(in.text, "Pull")) {
            m_pull = !m_pull;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && m_stage != Stage::Height && m_infer.typed(in.text)) return cont(prompt());
        switch (m_stage) {
        case Stage::First: {
            if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
            auto p = pointOf(ctx, in);
            if (!p) return cont(prompt(), "Pick the first corner.");
            if (in.kind != Input::Kind::Text) {
                const auto face = in.kind == Input::Kind::Face ? std::optional(std::make_pair(in.object, in.part)) : std::nullopt;
                p = m_infer.infer(ctx.doc, ctx, *p, std::nullopt, {}, std::nullopt, face).point;
            }
            ON_Plane fp;
            if (in.kind == Input::Kind::Face && facePlaneOf(ctx.doc, in.object, in.part, fp)) {
                m_plane = drawingPlane(*p, fp.zaxis);
            } else {
                m_plane = ctx.cplane;
                m_plane.origin = *p;
                m_plane.UpdateEquation();
            }
            m_stage = Stage::Second;
            m_infer.reset();
            return cont(prompt());
        }
        case Stage::Second: {
            if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
            double u = 0, v = 0;
            if (in.kind == Input::Kind::Text && in.text.find(',') != std::string::npos) {
                // "length,width"
                const auto c = in.text.find(',');
                auto a = parseNumber(in.text.substr(0, c)), b = parseNumber(in.text.substr(c + 1));
                // Typed sizes go the way the cursor shows (sketch_draw_infer.md).
                if (a && b && in.text.find(',', c + 1) == std::string::npos) u = m_signU * *a, v = m_signV * *b;
            }
            if (u == 0 && v == 0) {
                auto p = pointOf(ctx, in);
                if (!p) return cont(prompt(), "Pick the other corner, or type length,width.");
                if (in.kind != Input::Kind::Text) p = m_infer.infer(ctx.doc, ctx, *p, m_plane.origin, {m_plane.origin}, m_plane).point;
                const ON_3dPoint q = m_plane.ClosestPointTo(*p);
                u = (q - m_plane.origin) * m_plane.xaxis;
                v = (q - m_plane.origin) * m_plane.yaxis;
            }
            if (std::abs(u) <= tol || std::abs(v) <= tol) return cont(prompt(), "The rectangle has no area.");
            const auto corners = cornersFor(u, v);
            const ObjectId target = sketchTargetFor(ctx.doc, corners, true);
            SketchModel m(tol);
            if (target)
                if (auto have = sketchModelOf(ctx.doc, target)) m = std::move(*have);
            m.addPolyline(corners, true);
            const auto ids = storeSketch(ctx.doc, target, m);
            if (ids.empty()) return cont(prompt(), "Could not make the rectangle.");
            m_note = sketchOnPolysurfaceNote(ctx.doc, corners, target);  // card SK-ROUND
            m_obj = ids[0];
            m_center = 0.25 * (corners[0] + corners[1] + corners[2] + corners[3]);
            m_corners = corners;
            if (auto fresh = sketchModelOf(ctx.doc, m_obj)) {
                const int f = fresh->faceAt(m_center);
                if (f >= 0) m_normal = fresh->faces()[size_t(f)].normal;
            }
            if (!m_pull || !m_normal.IsValid() || m_normal.IsZero()) return done("Rectangle drawn." + noted());
            m_stage = Stage::Height;
            return cont(prompt());
        }
        case Stage::Height: {
            // Esc or Enter: the rectangle stays as it is (decision 1).
            if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return done("Rectangle drawn." + noted());
            double h = 0;
            if (in.kind == Input::Kind::Text) {
                if (auto n = parseNumber(in.text)) h = *n;
            }
            if (h == 0) {
                const auto p = pointOf(ctx, in);
                if (!p) return cont(prompt(), "Pick a height, or type one.");
                h = (*p - m_center) * m_normal;
                if (auto m = sketchModelOf(ctx.doc, m_obj)) h = snapPull(ctx.doc, m_obj, *m, faceOf(*m), m_center, m_normal, h).d;
            }
            if (std::abs(h) <= tol) return done("Rectangle drawn." + noted());
            auto m = sketchModelOf(ctx.doc, m_obj);
            if (!m) return done("Rectangle drawn." + noted());
            const auto r = m->pushPull(faceOf(*m), h);
            if (!r.ok) return cont(prompt(), r.why);
            storeSketch(ctx.doc, m_obj, *m);
            s_lastPull = r.distance;
            return done("Box made." + noted());
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!cursor.IsValid()) return pv;
        if (m_stage == Stage::First) {
            addSketchCue(pv, ctx.doc, ctx, m_infer.infer(ctx.doc, ctx, cursor, std::nullopt, {}), std::nullopt, {});
        } else if (m_stage == Stage::Second) {
            const InferResult r = m_infer.infer(ctx.doc, ctx, cursor, m_plane.origin, {m_plane.origin}, m_plane);
            const ON_3dPoint q = m_plane.ClosestPointTo(r.point);
            const double u = (q - m_plane.origin) * m_plane.xaxis, v = (q - m_plane.origin) * m_plane.yaxis;
            if (std::abs(u) > ctx.doc.absoluteTolerance()) m_signU = u < 0 ? -1 : 1;
            if (std::abs(v) > ctx.doc.absoluteTolerance()) m_signV = v < 0 ? -1 : 1;
            auto c = cornersFor(u, v);
            c.push_back(c.front());
            pv.shapes.push_back(c);
            // Width x depth beside the cursor (sketch_menu_mode.md, 6).
            pv.readout = lengthText(ctx.doc, std::abs(u)) + " \u00d7 " + lengthText(ctx.doc, std::abs(v));
            addSketchCue(pv, ctx.doc, ctx, r, m_plane.origin, pv.readout);
            // The cue's axis plane is the rectangle's own.
            pv.sketch->axisPlane = sketchAxisPlane(m_plane.zaxis);
        } else if (m_stage == Stage::Height) {
            double h = (cursor - m_center) * m_normal;
            std::optional<ON_3dPoint> from;
            if (auto m = sketchModelOf(ctx.doc, m_obj)) {
                const int f = faceOf(*m);
                const auto s = snapPull(ctx.doc, m_obj, *m, f, m_center, m_normal, h);
                h = s.d;
                from = s.from;
                pullOutline(pv, *m, f, m_normal, h);
            }
            if (from) pv.guides.push_back({*from, m_center + h * m_normal});
            pv.readout = "height " + lengthText(ctx.doc, h);
            Preview::SketchCue cue;
            cue.cursor = m_center + h * m_normal;
            cue.dimension = pv.readout;
            pv.sketch = cue;
        }
        return pv;
    }

private:
    enum class Stage { First, Second, Height };
    Stage m_stage = Stage::First;
    ON_Plane m_plane = ON_xy_plane;
    ObjectId m_obj = 0;
    ON_3dPoint m_center = ON_3dPoint::Origin;
    ON_3dVector m_normal = ON_3dVector::ZeroVector;
    std::vector<ON_3dPoint> m_corners;
    bool m_pull = s_rectanglePull;
    std::string m_note;  // card SK-ROUND: drawn as a new object on a polysurface
    std::string noted() const { return m_note.empty() ? std::string() : " " + m_note; }
    SketchInferState m_infer;
    mutable double m_signU = 1, m_signV = 1;  // the way the cursor last showed the rectangle going

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::First:
            p.text = "First corner of rectangle";
            p.faceUnderCursor = p.pointOffFace = true;
            p.sketchInfer = p.noSnap = true;
            break;
        case Stage::Second:
            p.text = "Other corner (or length,width)";
            p.faceUnderCursor = p.pointOffFace = true;
            p.sketchInfer = p.noSnap = true;
            break;
        case Stage::Height:
            p.text = "Height (Enter or Esc keeps the rectangle)";
            p.constrainTo = ON_Line(m_center, m_center + m_normal);
            break;
        }
        p.options = {{"Pull", m_pull ? "Yes" : "No"}};
        return p;
    }
    std::vector<ON_3dPoint> cornersFor(double u, double v) const
    {
        const ON_3dPoint o = m_plane.origin;
        return {o, o + u * m_plane.xaxis, o + u * m_plane.xaxis + v * m_plane.yaxis, o + v * m_plane.yaxis};
    }
    // The rectangle's face in the model (facing the way it was made).
    int faceOf(const SketchModel& m) const
    {
        for (int f = 0; f < int(m.faces().size()); ++f)
            if (m.faces()[size_t(f)].alive && std::abs(m.faces()[size_t(f)].normal * m_normal) > 0.999 && m.pointInFace(f, m_center) &&
                std::abs(m.facePlane(f).DistanceTo(m_center)) <= m.tolerance())
                return f;
        return -1;
    }
};

// ---------------------------------------------------------------- SketchPushPull

bool s_keepFace = false;

class SketchPushPullCommand : public Command {
public:
    const char* name() const override { return "SketchPushPull"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && isOption(in.text, "KeepFace")) {
            m_keep = !m_keep;
            return cont(prompt());
        }
        if (m_stage == Stage::Face) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Face) return cont(prompt(), "Click a face of a Sketch object.");
            if (in.object == 0) return cont(prompt(), "Click a face of a Sketch object.");
            auto m = sketchModelOf(ctx.doc, in.object);
            if (!m) return cont(prompt(), "That is not a Sketch object (SketchFromPolysurface makes one).");
            const int f = m->faceForBrepFace(in.part);
            if (f < 0) return cont(prompt(), "Click a face of a Sketch object.");
            m_obj = in.object;
            m_face = f;
            m_normal = m->faces()[size_t(f)].normal;
            m_base = m->facePlane(f).ClosestPointTo(in.point);
            m_stage = Stage::Distance;
            return cont(prompt());
        }
        // Enter: the last distance again.
        if (in.kind == Input::Kind::Enter) return s_lastPull != 0 ? finish(ctx, s_lastPull) : cancelled();
        if (in.kind == Input::Kind::Text)
            if (auto n = parseNumber(in.text)) return finish(ctx, *n);
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Type a distance, or pick a point.");
        double d = (*p - m_base) * m_normal;
        // A second click where the face was picked (a double click): the last distance again.
        if (std::abs(d) <= ctx.doc.absoluteTolerance() && s_lastPull != 0) return finish(ctx, s_lastPull);
        if (auto m = sketchModelOf(ctx.doc, m_obj)) d = snapPull(ctx.doc, m_obj, *m, m_face, m_base, m_normal, d).d;
        return finish(ctx, d);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::Distance || !cursor.IsValid()) return pv;
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return pv;
        const auto s = snapPull(ctx.doc, m_obj, *m, m_face, m_base, m_normal, (cursor - m_base) * m_normal);
        pullOutline(pv, *m, m_face, m_normal, s.d);
        pv.guides.push_back({m_base, m_base + s.d * m_normal});
        if (s.from) pv.guides.push_back({*s.from, m_base + s.d * m_normal});
        pv.readout = (s.d >= 0 ? "out " : "in ") + lengthText(ctx.doc, std::abs(s.d));
        return pv;
    }

private:
    enum class Stage { Face, Distance };
    Stage m_stage = Stage::Face;
    ObjectId m_obj = 0;
    int m_face = -1;
    ON_3dPoint m_base = ON_3dPoint::Origin;
    ON_3dVector m_normal = ON_3dVector::ZAxis;
    bool m_keep = s_keepFace;

    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Face) {
            p.text = "Face of a Sketch object to push or pull";
            p.pickFaces = true;
        } else {
            p.text = s_lastPull != 0 ? "Distance (out positive, in negative; Enter or double-click: the last one)"
                                     : "Distance (out positive, in negative)";
            p.constrainTo = ON_Line(m_base, m_base + m_normal);
            p.doubleClickEnter = true;
        }
        p.options = {{"KeepFace", m_keep ? "Yes" : "No"}};
        return p;
    }
    Step finish(CommandContext& ctx, double d)
    {
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return cancelled();
        const bool keep = m_keep || (ctx.keepHeld && ctx.keepHeld());
        const auto r = m->pushPull(m_face, d, keep);
        if (!r.ok) return cont(prompt(), r.why);
        storeSketch(ctx.doc, m_obj, *m);
        s_lastPull = r.distance;
        s_keepFace = m_keep;  // the option as it was, for the next push
        if (r.through) return done("Pushed through.");
        return done(std::string(r.distance > 0 ? "Pulled out " : "Pushed in ") + lengthText(ctx.doc, std::abs(r.distance)) + ".");
    }
};

// SketchEraser (click, drag, Shift, Ctrl) is in SketchEditCommands.cpp (docs/commands/sketch_edit_tools.md).

// ---------------------------------------------------------------- conversions

// Runs on the selected objects (or asks for them).
std::string lowerCase(std::string t)
{
    for (char& c : t) c = char(std::tolower(static_cast<unsigned char>(c)));
    return t;
}

// Panelization (the user, 2026-11-15: a curved surface as flat quad panels, its shape allowed to change a little): the
// mesh's points moved, a few hundred rounds, towards the plane of every quad they belong to (the plane through the quad's
// middle across its two diagonals), each round averaged over its quads and kept within `allowed` of where it started.
// Returns how far a point moved at most.
// An untrimmed surface as a grid of quads along its u and v (the panels to make flat): grid lines at every span boundary,
// each span divided so the turn across a panel is about 15° (measured along a few isocurves).
// `us`/`vs`: given (not empty), the grid's parameters as they are (shared with a neighbouring face); empty, filled with the
// ones worked out here.
ON_Mesh quadGrid(const ON_Surface& srf, bool reversed, double maxGap, int countU, int countV, std::vector<double>* usIo = nullptr,
                 std::vector<double>* vsIo = nullptr)
{
    ON_Mesh out;
    const ON_Interval du = srf.Domain(0), dv = srf.Domain(1);
    // The grid's parameters in one direction: every span boundary (so a polyline's corners stay corners: the user,
    // 2026-11-15, they were cut off), each span divided so a panel turns about 15° (one division where it is straight).
    auto params = [&](int dir) {
        const int spans = std::max(1, srf.SpanCount(dir));
        std::vector<double> sv(size_t(spans) + 1);
        if (!srf.GetSpanVector(dir, sv.data())) {
            const ON_Interval& d = dir == 0 ? du : dv;
            sv = {d.Min(), d.Max()};
        }
        const ON_Interval& o = dir == 0 ? dv : du;
        std::vector<double> out;
        for (size_t k = 0; k + 1 < sv.size(); ++k) {
            const double a = sv[k], b = sv[k + 1];
            if (!(b > a)) continue;
            double turn = 0;
            for (double f : {0.2, 0.5, 0.8}) {
                double t = 0;
                ON_3dVector last = ON_3dVector::UnsetVector;
                for (int i = 0; i <= 16; ++i) {
                    const double x = a + (b - a) * (0.001 + 0.998 * i / 16.0), y = o.ParameterAt(f);
                    ON_3dPoint p;
                    ON_3dVector su, svv;
                    if (!srf.Ev1Der(dir == 0 ? x : y, dir == 0 ? y : x, p, su, svv)) continue;
                    ON_3dVector tg = dir == 0 ? su : svv;
                    if (!tg.Unitize()) continue;
                    if (last.IsValid()) t += std::acos(std::clamp(tg * last, -1.0, 1.0));
                    last = tg;
                }
                turn = std::max(turn, t);
            }
            const int n = std::clamp(int(std::ceil(turn / (15.0 * ON_PI / 180.0) - 1e-9)), 1, 48);
            for (int i = 0; i < n; ++i) out.push_back(a + (b - a) * i / n);
        }
        out.push_back(sv.back());
        return out;
    };
    // Or as many panels as the user asked for in a direction (the user, 2026-11-15: U and V), shared out over the spans by
    // their length (at least one a span, so the corners stay).
    auto counted = [&](int dir, int count) {
        const int spans = std::max(1, srf.SpanCount(dir));
        std::vector<double> sv(size_t(spans) + 1);
        if (!srf.GetSpanVector(dir, sv.data())) {
            const ON_Interval& d = dir == 0 ? du : dv;
            sv = {d.Min(), d.Max()};
        }
        const ON_Interval& o = dir == 0 ? dv : du;
        std::vector<double> len;
        double total = 0;
        for (size_t k = 0; k + 1 < sv.size(); ++k) {
            double l = 0;
            for (double f : {0.25, 0.5, 0.75})
                for (int i = 0; i < 8; ++i) {
                    const double a = sv[k] + (sv[k + 1] - sv[k]) * i / 8.0, b = sv[k] + (sv[k + 1] - sv[k]) * (i + 1) / 8.0, y = o.ParameterAt(f);
                    l += (dir == 0 ? srf.PointAt(a, y) : srf.PointAt(y, a)).DistanceTo(dir == 0 ? srf.PointAt(b, y) : srf.PointAt(y, b)) / 3;
                }
            len.push_back(l);
            total += l;
        }
        std::vector<double> out;
        int left = std::max(count, int(len.size()));
        double rest = total;
        for (size_t k = 0; k < len.size(); ++k) {
            const int spansLeft = int(len.size() - k);
            int n = rest > 0 ? int(std::lround(left * len[k] / rest)) : 1;
            n = std::clamp(n, 1, left - (spansLeft - 1));
            for (int i = 0; i < n; ++i) out.push_back(sv[k] + (sv[k + 1] - sv[k]) * i / n);
            left -= n;
            rest -= len[k];
        }
        out.push_back(sv.back());
        return out;
    };
    const bool given = usIo && vsIo && !usIo->empty() && !vsIo->empty();
    std::vector<double> us = given ? *usIo : countU > 0 ? counted(0, countU) : params(0);
    std::vector<double> vs = given ? *vsIo : countV > 0 ? counted(1, countV) : params(1);
    // Fine enough for the shape too (the user, 2026-11-15: a twisted loft came out in a few big panels): a cell whose middle
    // or edge middles are further from the surface than `maxGap` from its corners' bilinear patch is halved, in u or v,
    // over its whole row of cells, a few rounds.
    for (int round = 0; round < (given || (countU > 0 && countV > 0) ? 0 : 8); ++round) {
        std::vector<char> splitU(us.size(), 0), splitV(vs.size(), 0);
        bool any = false;
        for (size_t j = 0; j + 1 < vs.size(); ++j)
            for (size_t i = 0; i + 1 < us.size(); ++i) {
                const ON_3dPoint p00 = srf.PointAt(us[i], vs[j]), p10 = srf.PointAt(us[i + 1], vs[j]);
                const ON_3dPoint p01 = srf.PointAt(us[i], vs[j + 1]), p11 = srf.PointAt(us[i + 1], vs[j + 1]);
                auto gap = [&](double a, double b) {
                    const ON_3dPoint flat = (1 - a) * (1 - b) * p00 + a * (1 - b) * p10 + (1 - a) * b * p01 + a * b * p11;
                    return flat.DistanceTo(srf.PointAt(us[i] + a * (us[i + 1] - us[i]), vs[j] + b * (vs[j + 1] - vs[j])));
                };
                const double gu = std::max(gap(0.5, 0), gap(0.5, 1)), gv = std::max(gap(0, 0.5), gap(1, 0.5)), gc = gap(0.5, 0.5);
                // How far the cell is from flat (the gap between its diagonals): a twisted cell fits its bilinear patch
                // exactly but is far from its two flat triangles (the user, 2026-11-16: Auto came out in a few big cells).
                ON_3dVector dn = ON_CrossProduct(p11 - p00, p01 - p10);
                const double twist = dn.Unitize() ? std::abs(dn * (p10 - p00)) : 0.0;
                if (twist > maxGap) {
                    any = true;
                    splitU[i] = splitV[j] = 1;
                    continue;
                }
                if (std::max({gu, gv, gc}) <= maxGap) continue;
                any = true;
                if (gu >= gv) splitU[i] = 1;
                else splitV[j] = 1;
                if (gc > maxGap && std::abs(gu - gv) <= 0.25 * std::max(gu, gv)) splitU[i] = splitV[j] = 1;  // twisted: both
            }
        if (countU > 0) std::fill(splitU.begin(), splitU.end(), 0);  // a count the user set stays as set
        if (countV > 0) std::fill(splitV.begin(), splitV.end(), 0);
        any = std::count(splitU.begin(), splitU.end(), 1) + std::count(splitV.begin(), splitV.end(), 1) > 0;
        if (!any || us.size() * vs.size() > 4000) break;
        auto refine = [](const std::vector<double>& t, const std::vector<char>& split) {
            std::vector<double> out;
            for (size_t k = 0; k + 1 < t.size(); ++k) {
                out.push_back(t[k]);
                if (split[k]) out.push_back(0.5 * (t[k] + t[k + 1]));
            }
            out.push_back(t.back());
            return out;
        };
        us = refine(us, splitU);
        vs = refine(vs, splitV);
    }
    if (usIo && usIo->empty()) *usIo = us;
    if (vsIo && vsIo->empty()) *vsIo = vs;
    const int nu = int(us.size()) - 1, nv = int(vs.size()) - 1;
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i <= nu; ++i) out.SetVertex(j * (nu + 1) + i, srf.PointAt(us[size_t(i)], vs[size_t(j)]));
    int f = 0;
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const int a = j * (nu + 1) + i, b = a + 1, c = a + nu + 2, d = a + nu + 1;
            if (reversed) out.SetQuad(f++, a, d, c, b);
            else out.SetQuad(f++, a, b, c, d);
        }
    out.CombineIdenticalVertices(true, true);
    out.CullDegenerateFaces();
    return out;
}

// How SketchFromPolysurface panels a curved thing: all quads along its u and v, made flat (the shape moved), or all
// triangles (the shape kept exactly); never the two mixed (the user, 2026-11-15: clean lines, all quads or all triangles).
enum class Panels { Quads, Triangles };

// A curved surface, polysurface or mesh as flat panels in a Sketch model. Quads: an untrimmed surface as a grid along its u
// and v (`countU` by `countV` panels, 0: about 15° a panel and close to the shape; every span boundary a grid line), the
// points moved until every quad is flat (real flat quads, never two triangles posing as one: the user, 2026-11-15), however
// far the shape has to move (the report says how far). Triangles: meshed, the edges between nearly level triangles soft.
// `report`: the panels and the largest move. False, with `why`, when there is nothing to mesh, far too many panels, or the
// quads could not be made flat.
bool facetted(const Document& doc, const ON_Geometry& g, SketchModel& m, std::string& why, Panels kind, int countU, int countV,
              std::string* report = nullptr)
{
    ON_Mesh mesh;
    bool gridded = false;  // panels from the faces' u/v grids (their lines the structure lines: kept as they are)
    if (const auto* me = ON_Mesh::Cast(&g)) {
        mesh = *me;
    } else {
        std::unique_ptr<ON_Brep> owned;
        const ON_Brep* b = ON_Brep::Cast(&g);
        if (!b) {
            if (const auto* ex = ON_Extrusion::Cast(&g)) owned.reset(ex->BrepForm());
            else if (const auto* sf = ON_Surface::Cast(&g)) owned.reset(sf->BrepForm());
            b = owned.get();
        }
        if (!b || b->m_F.Count() == 0) {
            why = "Only surfaces, polysurfaces, meshes and polylines can become Sketch objects.";
            return false;
        }
        MeshSettings ms;
        const ON_BoundingBox box = b->BoundingBox();
        ms.maxDeviation = std::max(10 * doc.absoluteTolerance(), 0.004 * box.Diagonal().Length());
        ms.maxAngle = 15.0;
        // Every face untrimmed (a surface, or a polysurface of them, as a loft divided at its corners): each face its own u/v
        // grid, the grids meeting point to point along shared edges (the user, 2026-11-16: triangles with clean structure
        // lines, as a polysurface's faces too).
        gridded = true;
        for (int f = 0; f < b->m_F.Count() && gridded; ++f) gridded = b->FaceIsSurface(f) && b->m_F[f].SurfaceOf();
        if (gridded) {
            // U and V are for the biggest face; a smaller face of a polysurface gets fewer, by its size (a loft's narrow sides
            // fewer than its wide ones, the panels about the same size).
            auto across = [](const ON_Surface& srf, int dir) {
                double len = 0;
                for (double f : {0.25, 0.5, 0.75}) {
                    ON_3dPoint last = ON_3dPoint::UnsetPoint;
                    for (int i = 0; i <= 16; ++i) {
                        const double a = srf.Domain(dir).ParameterAt(i / 16.0), o = srf.Domain(1 - dir).ParameterAt(f);
                        const ON_3dPoint p = dir == 0 ? srf.PointAt(a, o) : srf.PointAt(o, a);
                        if (last.IsValid()) len += p.DistanceTo(last) / 3;
                        last = p;
                    }
                }
                return len;
            };
            std::vector<double> lu, lv;
            double mu = 0, mv = 0;
            for (int f = 0; f < b->m_F.Count(); ++f) {
                lu.push_back(across(*b->m_F[f].SurfaceOf(), 0));
                lv.push_back(across(*b->m_F[f].SurfaceOf(), 1));
                mu = std::max(mu, lu.back());
                mv = std::max(mv, lv.back());
            }
            auto scaled = [](int count, double len, double most) {
                return count > 0 && most > 0 ? std::max(1, int(std::lround(count * len / most))) : count;
            };
            // Each face's grid lines first; then faces over one parameter range in a direction (a divided loft's sides, all
            // the same v) take the same lines there, the most of them any of them has, so the rows meet across the corners
            // point to point (the user, 2026-11-16: the nodes must line up, not be offset).
            const int nF = b->m_F.Count();
            std::vector<std::vector<double>> ps[2];
            ps[0].resize(size_t(nF));
            ps[1].resize(size_t(nF));
            for (int f = 0; f < nF; ++f)
                quadGrid(*b->m_F[f].SurfaceOf(), b->m_F[f].m_bRev, ms.maxDeviation, scaled(countU, lu[size_t(f)], mu), scaled(countV, lv[size_t(f)], mv),
                         &ps[0][size_t(f)], &ps[1][size_t(f)]);
            for (int d = 0; d < 2; ++d) {
                std::vector<std::vector<double>> shared = ps[d];
                for (int f = 0; f < nF; ++f) {
                    const ON_Interval df = b->m_F[f].SurfaceOf()->Domain(d);
                    for (int g = 0; g < nF; ++g) {
                        const ON_Interval dg = b->m_F[g].SurfaceOf()->Domain(d);
                        const double eps = 1e-9 * std::max(1.0, df.Length());
                        if (std::abs(df.Min() - dg.Min()) <= eps && std::abs(df.Max() - dg.Max()) <= eps && ps[d][size_t(g)].size() > shared[size_t(f)].size())
                            shared[size_t(f)] = ps[d][size_t(g)];
                    }
                }
                ps[d] = shared;
            }
            for (int f = 0; f < nF; ++f)
                mesh.Append(quadGrid(*b->m_F[f].SurfaceOf(), b->m_F[f].m_bRev, ms.maxDeviation, 0, 0, &ps[0][size_t(f)], &ps[1][size_t(f)]));
        } else if (kind == Panels::Quads) {
            why = "Quad panels need untrimmed surfaces (Panels=Triangles for this one).";
            return false;
        } else {
            mesh = closedMesh(*b, ms);
        }
    }
    // Points at one place made one, so the panels share them.
    mesh.m_N.Destroy();
    mesh.m_T.Destroy();
    mesh.m_C.Destroy();
    mesh.CombineIdenticalVertices(true, true);
    // And points a hair apart (two faces' grids along their shared edge) made one too.
    PanelMesh pm;
    std::vector<int> to(size_t(mesh.VertexCount()));
    {
        const double weld = 10 * doc.absoluteTolerance();
        std::map<std::array<long long, 3>, std::vector<int>> cells;
        for (int i = 0; i < mesh.VertexCount(); ++i) {
            const ON_3dPoint p = mesh.Vertex(i);
            const std::array<long long, 3> c{(long long)std::floor(p.x / weld), (long long)std::floor(p.y / weld), (long long)std::floor(p.z / weld)};
            int found = -1;
            for (long long dx = -1; dx <= 1 && found < 0; ++dx)
                for (long long dy = -1; dy <= 1 && found < 0; ++dy)
                    for (long long dz = -1; dz <= 1 && found < 0; ++dz) {
                        auto it = cells.find({c[0] + dx, c[1] + dy, c[2] + dz});
                        if (it == cells.end()) continue;
                        for (int o : it->second)
                            if (pm.points[size_t(o)].DistanceTo(p) <= weld) {
                                found = o;
                                break;
                            }
                    }
            if (found < 0) {
                found = int(pm.points.size());
                pm.points.push_back(p);
                cells[c].push_back(found);
            }
            to[size_t(i)] = found;
        }
    }
    bool anyQuad = false;
    for (int f = 0; f < mesh.FaceCount(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        std::vector<int> face;
        for (int k = 0; k < (F.IsQuad() ? 4 : 3); ++k)
            if (face.empty() || face.back() != to[size_t(F.vi[k])]) face.push_back(to[size_t(F.vi[k])]);
        while (face.size() > 1 && face.front() == face.back()) face.pop_back();
        if (face.size() < 3) continue;
        anyQuad = anyQuad || face.size() == 4;
        pm.faces.push_back(face);
    }
    const int nf = int(pm.faces.size());
    if (nf == 0) {
        why = "It could not be divided into flat faces.";
        return false;
    }
    if (nf > 6000) {
        why = "It would make " + std::to_string(nf) + " flat faces: too many for a Sketch object (ReduceMesh first).";
        return false;
    }
    const double tol = doc.absoluteTolerance();
    auto flatFace = [&](const PanelMesh& p, const std::vector<int>& f) {
        // Every corner within the tolerance of the panel's plane (through its middle, across its Newell normal).
        if (f.size() == 3) return true;
        ON_3dVector nrm(0, 0, 0);
        ON_3dPoint mid(0, 0, 0);
        for (size_t k = 0; k < f.size(); ++k) {
            const ON_3dPoint &a = p.points[size_t(f[k])], &c = p.points[size_t(f[(k + 1) % f.size()])];
            nrm += ON_3dVector((a.y - c.y) * (a.z + c.z), (a.z - c.z) * (a.x + c.x), (a.x - c.x) * (a.y + c.y));
            mid += a;
        }
        mid /= double(f.size());
        if (!nrm.Unitize()) return false;
        for (int v : f)
            if (std::abs((p.points[size_t(v)] - mid) * nrm) > 0.5 * tol) return false;
        return true;
    };
    double moved = 0;
    if (kind == Panels::Quads && anyQuad) {
        moved = planarizePanels(pm, tol);
        int notFlat = 0;
        for (const auto& f : pm.faces) notFlat += flatFace(pm, f) ? 0 : 1;
        if (notFlat) {
            why = std::to_string(notFlat) + " of the quads could not be made flat (try more U and V, or Panels=Triangles).";
            return false;
        }
        // Flat only by changing the shape a lot (a twisted surface: flat quads along its u and v mean untwisting it; the
        // user, 2026-11-16, markup 20261116-004411: a tower moved 31 and came out wrecked): not converted.
        ON_BoundingBox box;
        for (const auto& p : pm.points) box.Set(p, box.IsValid());
        const double most = 0.02 * box.Diagonal().Length();
        if (moved > most) {
            char b[300];
            std::snprintf(b, sizeof b,
                          "Flat quads would move the shape %.4g, more than 2%% of its size: it twists, and flat quads along its u and "
                          "v would untwist it. Panels=Triangles keeps its shape.",
                          moved);
            why = b;
            return false;
        }
    } else if (kind == Panels::Triangles) {
        // Quads as two triangles each, every one cut the same way (from its first corner to its third: the diagonals all
        // run one way, a clean pattern): triangles are triangles, every edge drawn.
        std::vector<std::vector<int>> tri;
        for (const auto& f : pm.faces) {
            tri.push_back({f[0], f[1], f[2]});
            if (f.size() == 4) tri.push_back({f[0], f[2], f[3]});
        }
        pm.faces = tri;
    }
    // Panels as faces of a brep, read as a Sketch model: its faces taken as they are (the model's own face finding is for
    // drawing, not for thousands of facets at once).
    ON_Mesh tris;
    for (size_t i = 0; i < pm.points.size(); ++i) tris.SetVertex(int(i), pm.points[i]);
    int quads = 0, triangles = 0;
    for (const auto& f : pm.faces) {
        if (f.size() == 4) tris.SetQuad(tris.FaceCount(), f[0], f[1], f[2], f[3]), ++quads;
        else tris.SetTriangle(tris.FaceCount(), f[0], f[1], f[2]), ++triangles;
    }
    tris.CombineIdenticalVertices();
    tris.CullDegenerateFaces();
    ON_Brep facets;
    if (!ON_BrepFromMesh(tris.Topology(), true, &facets) || !m.fromGeometry(facets, false, &why)) {
        if (why.empty()) why = "It could not be divided into flat faces.";
        return false;
    }
    if (kind == Panels::Triangles && !gridded) {
        // Triangles of an irregular mesh (a trimmed surface): the edges between triangles turning a little soft (not drawn: the surface looks smooth).
        const double softCos = std::cos(30.0 * ON_PI / 180.0);
        for (int e = 0; e < int(m.edges().size()); ++e) {
            if (!m.edges()[size_t(e)].alive) continue;
            const auto fs = m.facesOfEdge(e);
            if (fs.size() != 2) continue;
            if (std::abs(m.faces()[size_t(fs[0])].normal * m.faces()[size_t(fs[1])].normal) >= softCos) m.setEdgeSoft(e, true);
        }
    }
    if (m.faceCount() == 0) {
        why = "It could not be divided into flat faces.";
        return false;
    }
    if (report) {
        char b[260];
        if (quads) std::snprintf(b, sizeof b, "%d flat quad panels; the shape moved %.4g at most.", quads, moved);
        else std::snprintf(b, sizeof b, "%d triangles.", triangles);
        *report = b;
    }
    return true;
}

// What a Sketch object was made from, kept with it (the user, 2026-11-16: a surface turned into a Sketch object and back
// should come back as it was): the original geometry, written as an openNURBS archive in hex, and a print of the Sketch
// object as made (its points), so an edited or moved one (a different print) is turned back from its faces instead.
const wchar_t* const kOriginKey = L"dnurbs.sketch.origin";
const wchar_t* const kOriginPrintKey = L"dnurbs.sketch.origin.print";

std::string sketchPrint(const ON_Geometry& g)
{
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b) return {};
    ON_3dVector sum(0, 0, 0);
    for (int i = 0; i < b->m_V.Count(); ++i) sum += ON_3dVector(b->m_V[i].point);
    char t[160];
    std::snprintf(t, sizeof t, "%d/%d/%.9g/%.9g/%.9g", b->m_V.Count(), b->m_F.Count(), sum.x, sum.y, sum.z);
    return t;
}

std::string packGeometry(const ON_Geometry& g)
{
    ON_Write3dmBufferArchive a(0, 16 << 20, 0, ON::Version());
    if (!a.WriteObject(g)) return {};
    const auto* bytes = static_cast<const unsigned char*>(a.Buffer());
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(a.SizeOfArchive() * 2);
    for (size_t i = 0; i < a.SizeOfArchive(); ++i) {
        out.push_back(hex[bytes[i] >> 4]);
        out.push_back(hex[bytes[i] & 15]);
    }
    return out;
}

std::unique_ptr<ON_Geometry> unpackGeometry(const std::string& text)
{
    if (text.size() % 2) return nullptr;
    std::vector<unsigned char> bytes(text.size() / 2);
    auto nib = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<unsigned char>(nib(text[2 * i]) * 16 + nib(text[2 * i + 1]));
    ON_Read3dmBufferArchive a(bytes.size(), bytes.data(), false, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    ON_Object* obj = nullptr;
    if (!a.ReadObject(&obj) || !obj) return nullptr;
    std::unique_ptr<ON_Object> owned(obj);
    if (!ON_Geometry::Cast(obj)) return nullptr;
    return std::unique_ptr<ON_Geometry>(static_cast<ON_Geometry*>(owned.release()));
}

class SketchConvertCommand : public Command {
public:
    explicit SketchConvertCommand(bool toPolysurface) : m_to(toPolysurface) {}
    const char* name() const override { return m_to ? "SketchToPolysurface" : "SketchFromPolysurface"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::tie(m_countU, m_countV) = rememberedCounts();
        m_panels = rememberedPanels();
        std::istringstream words(args);
        for (std::string w; words >> w;)
            if (!panelOption(w)) return {Step::State::Cancelled, {}, "Unknown option: \"" + w + "\""};
        // Chosen first: SketchToPolysurface (no options) runs; SketchFromPolysurface shows its options and runs on Enter (the
        // user, 2026-11-16: running at once with the last options looked like the command was broken), unless options were
        // typed with it.
        if (!ctx.doc.selected().empty() && (m_to || !args.empty())) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && !m_to) {
            if (!panelOption(in.text)) return {Step::State::Continue, prompt(), "Type Panels=Quads|Triangles, U=a count (or Auto) or V=a count (or Auto)."};
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : run(ctx);
        return cont(prompt());
    }

private:
    bool m_to;
    // Panelization (SketchFromPolysurface on curved things): how many quads along u and along v; 0 (Auto): about 15° a
    // panel and close to the shape (the user, 2026-11-15: let the user set the density).
    int m_countU = 0, m_countV = 0;
    static std::pair<int, int>& rememberedCounts()
    {
        static std::pair<int, int> c{0, 0};
        return c;
    }
    // Panels=Quads (panelized along u and v: all flat quads, the shape moved) or Triangles (the shape kept; the user,
    // 2026-11-15).
    Panels m_panels = Panels::Quads;
    static Panels& rememberedPanels()
    {
        static Panels q = Panels::Quads;
        return q;
    }
    bool panelOption(const std::string& text)
    {
        const auto eq = text.find('=');
        const std::string name = lowerCase(text.substr(0, eq)), value = eq == std::string::npos ? std::string() : lowerCase(text.substr(eq + 1));
        if (!name.empty() && std::string("panels").compare(0, name.size(), name) == 0) {
            if (value.empty()) m_panels = m_panels == Panels::Quads ? Panels::Triangles : Panels::Quads;
            else if (std::string("quads").compare(0, value.size(), value) == 0) m_panels = Panels::Quads;
            else if (std::string("triangles").compare(0, value.size(), value) == 0) m_panels = Panels::Triangles;
            else return false;
            rememberedPanels() = m_panels;
            return true;
        }
        if (name != "u" && name != "v") return false;
        int& count = name == "u" ? m_countU : m_countV;
        if (value.empty() || value == "auto") {
            count = 0;
        } else {
            const auto v = parseNumber(value);
            if (!v || *v < 1 || *v > 500) return false;
            count = int(std::lround(*v));
        }
        rememberedCounts() = {m_countU, m_countV};
        return true;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_to ? "Sketch objects to turn into polysurfaces"
                      : "Surfaces, polysurfaces, meshes or polylines to turn into Sketch objects (curved ones as flat faces; Enter when "
                        "chosen)";
        p.selectObjects = true;
        p.selectKinds = m_to ? SelectAnyKind : (SelectSurfaces | SelectPolysurfaces | SelectCurves | SelectMeshes);
        if (!m_to) {
            p.options.push_back({"Panels", m_panels == Panels::Quads ? "Quads" : "Triangles"});
            p.options.push_back({"U", m_countU > 0 ? std::to_string(m_countU) : std::string("Auto")});
            p.options.push_back({"V", m_countV > 0 ? std::to_string(m_countV) : std::string("Auto")});
        }
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const double tol = ctx.doc.absoluteTolerance();
        const auto sel = ctx.doc.selected();
        int made = 0, restored = 0;
        std::string why, panels;
        for (ObjectId id : std::vector<ObjectId>(sel.begin(), sel.end())) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (m_to) {
                if (!isSketchObject(*o)) continue;
                // Not changed since it was made from a surface, polysurface or mesh: that comes back as it was.
                ON_wString origin, print;
                if (o->geometry->GetUserString(kOriginKey, origin) && o->geometry->GetUserString(kOriginPrintKey, print) &&
                    std::string(ON_String(print).Array() ? ON_String(print).Array() : "") == sketchPrint(*o->geometry)) {
                    if (auto g = unpackGeometry(ON_String(origin).Array() ? std::string(ON_String(origin).Array()) : std::string())) {
                        if (ctx.doc.replace(id, *g)) {
                            ++made;
                            ++restored;
                            continue;
                        }
                    }
                }
                SketchModel m(tol);
                if (!m.fromGeometry(*o->geometry)) continue;
                const int layer = o->layer;
                // Loose edges as curves beside it.
                for (const auto& chain : m.looseChains()) {
                    ON_Polyline pl;
                    for (const auto& p : chain) pl.Append(p);
                    ctx.doc.add(ON_PolylineCurve(pl), layer);
                }
                if (auto b = m.toBrep(nullptr, true)) ctx.doc.replace(id, *b);  // tidy faces (the user, 2026-11-15)
                else ctx.doc.remove(id);
                ++made;
            } else {
                if (isSketchObject(*o)) continue;
                // Kept with the Sketch object, to come back as it was (not a curve: a polyline becomes a face).
                std::string packed;
                if (!ON_Curve::Cast(o->geometry.get())) packed = packGeometry(*o->geometry);
                SketchModel m(tol);
                std::string w;
                if (!m.fromGeometry(*o->geometry, false, &w)) {
                    // Curved: as flat facets (the user, 2026-11-15: curved things should become Sketch objects too).
                    m = SketchModel(tol);
                    std::string rep;
                    if (facetted(ctx.doc, *o->geometry, m, w, m_panels, m_countU, m_countV, &rep)) panels = rep;
                    else {
                        why = w;
                        continue;
                    }
                }
                const auto ids = storeSketch(ctx.doc, id, m);
                if (ids.empty()) continue;
                ++made;
                if (!packed.empty() && ids.size() == 1)
                    if (const Object* so = ctx.doc.find(ids[0])) {
                        std::unique_ptr<ON_Geometry> g(so->geometry->Duplicate());
                        g->SetUserString(kOriginKey, ON_wString(packed.c_str()));
                        g->SetUserString(kOriginPrintKey, ON_wString(sketchPrint(*g).c_str()));
                        ctx.doc.replace(ids[0], *g);
                    }
            }
        }
        if (made == 0)
            return done(m_to ? "No Sketch objects selected." : (why.empty() ? "Nothing could be turned into a Sketch object." : why));
        if (m_to && restored)
            return done(std::to_string(made) + " turned into polysurfaces (" + std::to_string(restored) +
                        (restored == 1 ? " as it was before it became a Sketch object)." : " as they were before they became Sketch objects)."));
        return done(std::to_string(made) + (m_to ? " turned into polysurfaces." : " turned into Sketch objects.") +
                    (panels.empty() ? std::string() : " " + panels));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SketchLine", dn::SketchLineCommand())
DN_COMMAND("SketchRectangle", dn::SketchRectangleCommand())
DN_COMMAND("SketchPushPull", dn::SketchPushPullCommand())
DN_COMMAND("SketchToPolysurface", dn::SketchConvertCommand(true))
DN_COMMAND("SketchFromPolysurface", dn::SketchConvertCommand(false))
