// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch architectural tools that go point by point (docs/commands/sketch_1001_setout.md, sketch_1001_draw_edit.md,
// sketch_1001_arrays.md): SketchPointOnFace, SketchAlign, SketchPerpLine, SketchFaceOnPlane, SketchBestFitFace,
// SketchExtrudeAlong, SketchMoveVertex, SketchOffsetEdge, SketchRevolve, SketchLinearArray, SketchRectArray and
// SketchPolarArray. Each is one undo step. The geometry is in src/core/Sketch1001.cpp.

#include "core/commands/Sketch1001Common.h"

namespace dn {
namespace {

using namespace s1001cmd;
using namespace s1001;

// The plane of a picked face (a Sketch face, or any planar brep face), facing as the face does.
bool pickedPlane(const Document& doc, const Input& in, ON_Plane& out)
{
    const Object* o = doc.find(in.object);
    if (!o || in.kind != Input::Kind::Face) return false;
    if (isSketchObject(*o)) {
        auto m = sketchModelOf(doc, o->id);
        const int f = m ? m->faceForBrepFace(in.part) : -1;
        if (f < 0) return false;
        out = levelFrame(m->facePlane(f).ClosestPointTo(in.point), m->faces()[size_t(f)].normal);
        return true;
    }
    const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
    if (!b || in.part < 0 || in.part >= b->m_F.Count()) return false;
    ON_Plane pl;
    const ON_Surface* s = b->m_F[in.part].SurfaceOf();
    if (!s || !s->IsPlanar(&pl, doc.absoluteTolerance())) return false;
    if (b->m_F[in.part].m_bRev) pl.Flip();
    out = levelFrame(pl.ClosestPointTo(in.point), pl.zaxis);
    return true;
}

// Adds a closed loop of points to the Sketch object the first point touches (not a group), or to a new one.
void storeLoop(Document& doc, const std::vector<ON_3dPoint>& pts)
{
    const ObjectId id = sketchObjectAt(doc, pts.front());
    SketchModel m(doc.absoluteTolerance());
    if (id)
        if (auto have = sketchModelOf(doc, id)) m = *have;
    m.addPolyline(pts, true);
    storeSketch(doc, id, m);
}

// Two numbers "x,y" (offsets on a face), or nothing.
std::optional<std::pair<double, double>> twoNumbers(const std::string& text)
{
    const auto c = text.find(',');
    if (c == std::string::npos || text.find(',', c + 1) != std::string::npos) return std::nullopt;
    const auto a = parseNumber(text.substr(0, c)), b = parseNumber(text.substr(c + 1));
    if (!a || !b) return std::nullopt;
    return std::make_pair(*a, *b);
}

// ---------------------------------------------------------------- SketchPointOnFace

class SketchPointOnFaceCommand : public Command {
public:
    const char* name() const override { return "SketchPointOnFace"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return m_count ? done(std::to_string(m_count) + " points.") : cancelled();
        if (in.kind == Input::Kind::Enter) return m_count ? done(std::to_string(m_count) + " points.") : cancelled();
        if (m_stage == 0) {
            if (!pickedPlane(ctx.doc, in, m_plane)) return cont(prompt(), "Pick a flat face.");
            m_stage = 1;
            return cont(prompt());
        }
        if (m_stage == 1) {
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt(), "Pick the point to measure from.");
            m_ref = m_plane.ClosestPointTo(*p);
            m_stage = 2;
            return cont(prompt());
        }
        ON_3dPoint q;
        if (in.kind == Input::Kind::Text) {
            if (const auto xy = twoNumbers(in.text)) {
                q = m_ref + xy->first * m_plane.xaxis + xy->second * m_plane.yaxis;
            } else {
                const auto p = pointFrom(ctx, in);
                if (!p) return cont(prompt(), "Type across,up from the reference point (e.g. 3,2).");
                q = m_plane.ClosestPointTo(*p);
            }
        } else {
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt());
            q = m_plane.ClosestPointTo(*p);
        }
        ctx.doc.add(ON_Point(q));
        ++m_count;
        const ON_3dVector d = q - m_ref;
        return cont(prompt(), "Point at " + lengthText(ctx.doc, d * m_plane.xaxis) + " across, " + lengthText(ctx.doc, d * m_plane.yaxis) + " up.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage < 2 || !cursor.IsValid()) return pv;
        const ON_3dPoint q = m_plane.ClosestPointTo(cursor);
        const ON_3dVector d = q - m_ref;
        const ON_3dPoint corner = m_ref + (d * m_plane.xaxis) * m_plane.xaxis;
        pv.guides = {{m_ref, corner}, {corner, q}};
        pv.markers = {m_ref, q};
        pv.readout = lengthText(ctx.doc, d * m_plane.xaxis) + ", " + lengthText(ctx.doc, d * m_plane.yaxis);
        return pv;
    }

private:
    int m_stage = 0, m_count = 0;
    ON_Plane m_plane;
    ON_3dPoint m_ref;
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case 0:
            p.text = "Face to set out on";
            p.faceUnderCursor = true;
            break;
        case 1: p.text = "Point to measure from"; break;
        default: p.text = "Point on the face: type across,up (e.g. 3,2) or pick (Enter ends)"; break;
        }
        return p;
    }
};

// ---------------------------------------------------------------- SketchAlign

class SketchAlignCommand : public Command {
public:
    const char* name() const override { return "SketchAlign"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_ids = ctx.doc.selected();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_ids = ctx.doc.selected();
            if (m_ids.empty()) return cancelled("Nothing selected.");
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_targets.empty() && !m_src.empty()) {
                m_srcDone = true;
                return cont(prompt());
            }
            return cancelled();
        }
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt());
        if (!m_srcDone) {
            m_src.push_back(*p);
            if (m_src.size() == 3) m_srcDone = true;
            return cont(prompt());
        }
        m_targets.push_back(*p);
        if (m_targets.size() < m_src.size()) return cont(prompt());
        const auto xf = transform();
        if (!xf) return cancelled("Those points do not give a direction (two of them meet).");
        int n = 0;
        for (ObjectId id : m_ids)
            if (const Object* o = ctx.doc.find(id)) {
                std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
                if (g && g->Transform(*xf) && ctx.doc.replace(id, *g, &*xf)) ++n;
            }
        return done("Aligned " + std::to_string(n) + (n == 1 ? " object." : " objects."));
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        pv.markers = m_src;
        pv.markers.insert(pv.markers.end(), m_targets.begin(), m_targets.end());
        for (size_t i = 0; i < m_targets.size(); ++i) pv.guides.push_back({m_src[i], m_targets[i]});
        if (m_srcDone && cursor.IsValid() && m_targets.size() < m_src.size()) pv.guides.push_back({m_src[m_targets.size()], cursor});
        return pv;
    }

private:
    std::vector<ObjectId> m_ids;
    std::vector<ON_3dPoint> m_src, m_targets;
    bool m_srcDone = false;
    Prompt prompt() const
    {
        Prompt p;
        static const char* nth[] = {"first", "second", "third"};
        if (m_ids.empty()) {
            p.text = "Objects to align (Enter when done)";
            p.selectObjects = true;
        } else if (!m_srcDone) {
            p.text = std::string("Source ") + nth[m_src.size()] + " point" + (m_src.empty() ? "" : " (Enter: no more)");
        } else {
            p.text = std::string("Target ") + nth[m_targets.size()] + " point";
        }
        return p;
    }
    std::optional<ON_Xform> transform() const
    {
        const double eps = 1e-9;
        if (m_src.size() == 1) return ON_Xform::TranslationTransformation(m_targets[0] - m_src[0]);
        ON_3dVector a = m_src[1] - m_src[0], b = m_targets[1] - m_targets[0];
        if (a.Length() < eps || b.Length() < eps) return std::nullopt;
        if (m_src.size() == 2) {
            ON_Xform r;
            r.Rotation(a, b, m_src[0]);
            return ON_Xform::TranslationTransformation(m_targets[0] - m_src[0]) * r;
        }
        ON_Plane p0, p1;
        if (!p0.CreateFromPoints(m_src[0], m_src[1], m_src[2]) || !p1.CreateFromPoints(m_targets[0], m_targets[1], m_targets[2]))
            return std::nullopt;
        ON_Xform r;
        r.Rotation(p0, p1);
        return r;
    }
};

// ---------------------------------------------------------------- SketchPerpLine

class SketchPerpLineCommand : public Command {
public:
    const char* name() const override { return "SketchPerpLine"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_obj) {
            const Object* o = ctx.doc.find(in.object);
            auto m = o && isSketchObject(*o) && in.kind == Input::Kind::Face ? sketchModelOf(ctx.doc, o->id) : std::nullopt;
            const int f = m ? m->faceForBrepFace(in.part) : -1;
            if (f < 0) return cont(prompt(), "Pick a point on a face of a Sketch object.");
            m_obj = o->id;
            m_base = m->facePlane(f).ClosestPointTo(in.point);
            m_n = m->faces()[size_t(f)].normal;
            return cont(prompt());
        }
        double L = 0;
        if (in.kind == Input::Kind::Text && in.text.find(',') == std::string::npos) {
            const auto v = parseNumber(in.text);
            if (!v) return cont(prompt(), "Type a length (negative goes in).");
            L = *v;
        } else {
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt());
            L = (*p - m_base) * m_n;
        }
        if (std::abs(L) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The line needs a length.");
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return cancelled();
        m->addEdge(m_base, m_base + L * m_n);
        storeSketch(ctx.doc, m_obj, *m);
        return done("A line " + lengthText(ctx.doc, std::abs(L)) + " square to the face.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_obj || !cursor.IsValid()) return pv;
        const double L = (cursor - m_base) * m_n;
        pv.shapes.push_back({m_base, m_base + L * m_n});
        pv.markers = {m_base};
        pv.readout = lengthText(ctx.doc, L);
        return pv;
    }

private:
    ObjectId m_obj = 0;
    ON_3dPoint m_base;
    ON_3dVector m_n;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_obj) {
            p.text = "Point on a face to stand the line on";
            p.faceUnderCursor = true;
        } else {
            p.text = "Length (or pick its end)";
            p.constrainTo = ON_Line(m_base, m_base + m_n);
        }
        return p;
    }
};

// ---------------------------------------------------------------- SketchFaceOnPlane, SketchBestFitFace

class SketchFaceOnPlaneCommand : public Command {
public:
    explicit SketchFaceOnPlaneCommand(bool bestFit) : m_fit(bestFit) {}
    const char* name() const override { return m_fit ? "SketchBestFitFace" : "SketchFaceOnPlane"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter || (in.kind == Input::Kind::Text && prefixOf(in.text, "Close"))) return finish(ctx);
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt());
        if (!m_fit && m_plane.size() < 3) {
            m_plane.push_back(*p);
            if (m_plane.size() == 3 && !m_pl.CreateFromPoints(m_plane[0], m_plane[1], m_plane[2])) {
                m_plane.pop_back();
                return cont(prompt(), "The three points are in a line; pick another.");
            }
            return cont(prompt());
        }
        const ON_3dPoint q = m_fit ? *p : onPlane(*p, ctx.cplane.zaxis);
        if (m_pts.size() >= 3 && q.DistanceTo(m_pts.front()) <= ctx.doc.absoluteTolerance()) return finish(ctx);
        m_pts.push_back(q);
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        pv.markers = m_plane;
        if (m_pts.empty()) return pv;
        PreviewPolyline pl = m_pts;
        if (cursor.IsValid()) pl.push_back(m_fit || m_plane.size() < 3 ? cursor : onPlane(cursor, m_up));
        pl.push_back(m_pts.front());
        pv.shapes.push_back(pl);
        return pv;
    }

private:
    bool m_fit;
    std::vector<ON_3dPoint> m_plane, m_pts;
    ON_Plane m_pl;
    mutable ON_3dVector m_up = ON_3dVector::ZAxis;
    // A picked point taken onto the plane straight along the construction plane's normal (as seen from above it), or
    // square to the plane when the plane stands along that normal.
    ON_3dPoint onPlane(const ON_3dPoint& p, const ON_3dVector& up) const
    {
        m_up = up;
        const double den = up * m_pl.zaxis;
        if (std::abs(den) < 1e-3) return m_pl.ClosestPointTo(p);
        return p + (((m_pl.origin - p) * m_pl.zaxis) / den) * up;
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_fit && m_plane.size() < 3) {
            static const char* nth[] = {"First", "Second", "Third"};
            p.text = std::string(nth[m_plane.size()]) + " point of the plane";
        } else {
            p.text = m_pts.size() < 3 ? "Corner of the face" : "Next corner (Enter or the first one closes it)";
            p.options = {{"Close", ""}};
        }
        return p;
    }
    Step finish(CommandContext& ctx)
    {
        if (m_pts.size() < 3) return cancelled("A face needs three corners.");
        std::vector<ON_3dPoint> pts = m_pts;
        double dev = 0;
        if (m_fit) {
            ON_3dPoint c(0, 0, 0);
            for (const auto& q : pts) c = c + q;
            c = c / double(pts.size());
            ON_3dVector n = loopNormal(pts);
            if (!n.Unitize()) return cancelled("The points are in a line.");
            ON_Plane pl(c, n);
            for (auto& q : pts) {
                dev = std::max(dev, std::abs(pl.DistanceTo(q)));
                q = pl.ClosestPointTo(q);
            }
        }
        storeLoop(ctx.doc, pts);
        return done(m_fit ? "A face on the plane fitted to " + std::to_string(pts.size()) + " points; the farthest was " + lengthText(ctx.doc, dev) + " off it."
                          : "A face on the plane.");
    }
};

// ---------------------------------------------------------------- SketchExtrudeAlong

class SketchExtrudeAlongCommand : public Command {
public:
    const char* name() const override { return "SketchExtrudeAlong"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_obj) {
            const Object* o = ctx.doc.find(in.object);
            auto m = o && isSketchObject(*o) && in.kind == Input::Kind::Face ? sketchModelOf(ctx.doc, o->id) : std::nullopt;
            const int f = m ? m->faceForBrepFace(in.part) : -1;
            if (f < 0) return cont(prompt(), "Pick the profile: a face of a Sketch object.");
            m_obj = o->id;
            m_face = f;
            m_center = m->faceCenter(f);
            return cont(prompt());
        }
        std::vector<ON_3dPoint> pts;
        bool closed = false;
        if (!pathFrom(ctx.doc, in, pts, closed)) return cont(prompt(), "Pick the path: an edge, a run of lines or a curve.");
        if (closed) pts.push_back(pts.front());
        if (pts.back().DistanceTo(m_center) < pts.front().DistanceTo(m_center)) std::reverse(pts.begin(), pts.end());
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return cancelled();
        std::string why;
        const int n = extrudeAlong(*m, m_face, pts, &why);
        if (!n) return cont(prompt(), why);
        storeSketch(ctx.doc, m_obj, *m);
        return done("Extruded along the path: " + std::to_string(n) + " faces.");
    }

private:
    ObjectId m_obj = 0;
    int m_face = -1;
    ON_3dPoint m_center;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_obj) {
            p.text = "Profile to extrude (a face of a Sketch object)";
            p.pickFaces = true;
        } else {
            p.text = "Path: an edge, a run of lines or a curve (the profile keeps its direction)";
            p.pickEdges = p.pickCurve = true;
        }
        return p;
    }
};

// ---------------------------------------------------------------- SketchMoveVertex

class SketchMoveVertexCommand : public Command {
public:
    const char* name() const override { return "SketchMoveVertex"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_obj) {
            const Object* o = ctx.doc.find(in.object);
            auto m = o && isSketchObject(*o) ? sketchModelOf(ctx.doc, o->id) : std::nullopt;
            if (!m || !in.point.IsValid()) return cont(prompt(), "Pick a point (corner) of a Sketch object.");
            int best = -1;
            double bd = 0.05 * m->boundingBox().Diagonal().Length();
            for (int v = 0; v < int(m->vertices().size()); ++v)
                if (m->vertices()[size_t(v)].alive && m->point(v).DistanceTo(in.point) <= bd) bd = m->point(v).DistanceTo(in.point), best = v;
            if (best < 0) return cont(prompt(), "Pick nearer a corner.");
            m_obj = o->id;
            m_v = best;
            m_from = m->point(best);
            return cont(prompt());
        }
        ON_3dVector d = ON_3dVector::ZeroVector;
        if (in.kind == Input::Kind::Text && in.text.find(',') == std::string::npos && !in.text.empty())
            if (auto n = parseNumber(in.text); n && !m_dir.IsZero()) d = *n * m_dir;
        if (d.IsZero()) {
            ctx.lastPoint = m_from;
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt());
            d = *p - m_from;
        }
        if (d.Length() <= ctx.doc.absoluteTolerance()) return cancelled("Not moved.");
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m || !m->transformVertices({m_v}, ON_Xform::TranslationTransformation(d))) return cancelled("That point could not be moved.");
        storeSketch(ctx.doc, m_obj, *m);
        return done("Moved the point " + lengthText(ctx.doc, d.Length()) + ".");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_obj || !cursor.IsValid()) return pv;
        const ON_3dVector d = cursor - m_from;
        if (d.Length() > ctx.doc.absoluteTolerance()) {
            m_dir = d;
            m_dir.Unitize();
        }
        if (auto m = sketchModelOf(ctx.doc, m_obj); m && m->transformVertices({m_v}, ON_Xform::TranslationTransformation(d))) addWires(pv, *m);
        pv.highlight = true;
        pv.quiet = {m_obj};
        pv.markers = {m_from};
        pv.readout = lengthText(ctx.doc, d.Length());
        return pv;
    }

private:
    ObjectId m_obj = 0;
    int m_v = -1;
    ON_3dPoint m_from;
    mutable ON_3dVector m_dir = ON_3dVector::ZeroVector;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_obj) {
            p.text = "Point (corner) of a Sketch object to move";
            p.faceUnderCursor = p.curveUnderCursor = true;
        } else {
            p.text = "Where to (or a distance along the cursor's direction)";
            p.dragThrough = m_from;
        }
        return p;
    }
};

// ---------------------------------------------------------------- SketchOffsetEdge

class SketchOffsetEdgeCommand : public Command {
public:
    const char* name() const override { return "SketchOffsetEdge"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_obj) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const Object* o = ctx.doc.find(in.object);
            auto m = o && isSketchObject(*o) ? sketchModelOf(ctx.doc, o->id) : std::nullopt;
            const int e = m ? edgeOf(ctx.doc, *m, o->id, in.kind == Input::Kind::Edge ? in.part : -1, in.point) : -1;
            if (e < 0 || !chainOf(*m, e, false, m_pts, m_closed)) return cont(prompt(), "Pick an edge of a Sketch object.");
            m_obj = o->id;
            // The plane the lines lie in: the face on the edge, else the run's own, else the construction plane's.
            const auto fs = m->facesOfEdge(e);
            if (!fs.empty()) {
                m_n = m->faces()[size_t(fs[0])].normal;
            } else {
                m_n = ON_3dVector::ZeroVector;
                for (size_t i = 1; i + 1 < m_pts.size() && m_n.IsZero(); ++i) {
                    ON_3dVector c = ON_CrossProduct(m_pts[i] - m_pts[i - 1], m_pts[i + 1] - m_pts[i]);
                    if (c.Unitize()) m_n = c;
                }
                if (m_n.IsZero()) {
                    const ON_3dVector d = m_pts.back() - m_pts.front();
                    m_n = ctx.cplane.zaxis;
                    if (std::abs(ON_3dVector(d).UnitVector() * m_n) > 0.999) m_n = ctx.cplane.yaxis;
                    m_n = m_n - (m_n * d / (d * d)) * d;
                    m_n.Unitize();
                }
            }
            return cont(prompt());
        }
        double d = 0;
        if (in.kind == Input::Kind::Enter) {
            if (s_last == 0) return cancelled();
            d = s_last;
        } else if (in.kind == Input::Kind::Text) {
            const auto v = parseNumber(in.text);
            if (!v) return cont(prompt(), "Type a distance (the side the cursor is on).");
            d = *v * (m_side < 0 ? -1 : 1);
        } else {
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt());
            d = signedDistance(*p);
        }
        if (std::abs(d) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The offset needs a distance.");
        auto m = sketchModelOf(ctx.doc, m_obj);
        if (!m) return cancelled();
        m->addPolyline(offsetPolyline(m_pts, m_closed, m_n, d), m_closed);
        storeSketch(ctx.doc, m_obj, *m);
        s_last = d;
        return done("Offset " + lengthText(ctx.doc, std::abs(d)) + ".");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_obj || !cursor.IsValid()) return pv;
        const double d = signedDistance(cursor);
        m_side = d < 0 ? -1 : 1;
        auto pts = offsetPolyline(m_pts, m_closed, m_n, d);
        if (m_closed) pts.push_back(pts.front());
        pv.shapes.push_back(pts);
        pv.highlight = true;
        pv.readout = lengthText(ctx.doc, std::abs(d));
        return pv;
    }

private:
    ObjectId m_obj = 0;
    std::vector<ON_3dPoint> m_pts;
    bool m_closed = false;
    ON_3dVector m_n;
    mutable int m_side = 1;
    static inline double s_last = 0;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_obj) {
            p.text = "Edge to offset (a run of lines goes as a whole)";
            p.pickEdges = p.pickCurve = true;
        } else {
            p.text = "Side and distance (pick, or type a distance; Enter: the last one)";
            p.dragThrough = m_pts.front();
        }
        return p;
    }
    // Distance from the run to a point (on its plane), positive on the left (normal x direction).
    double signedDistance(const ON_3dPoint& at) const
    {
        const ON_Plane pl(m_pts.front(), m_n);
        const ON_3dPoint q = pl.ClosestPointTo(at);
        double best = 1e300, sgn = 1;
        const size_t n = m_pts.size(), segs = m_closed ? n : n - 1;
        for (size_t i = 0; i < segs; ++i) {
            const ON_Line l(m_pts[i], m_pts[(i + 1) % n]);
            double t = 0;
            l.ClosestPointTo(q, &t);
            const ON_3dPoint c = l.PointAt(std::clamp(t, 0.0, 1.0));
            const double d = q.DistanceTo(c);
            if (d < best) {
                best = d;
                sgn = (q - c) * ON_CrossProduct(m_n, l.Direction()) >= 0 ? 1 : -1;
            }
        }
        return sgn * best;
    }
};

// ---------------------------------------------------------------- SketchRevolve

class SketchRevolveCommand : public Command {
public:
    const char* name() const override { return "SketchRevolve"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_opt.angle("Angle", 360).integer("Segments", 24).number("Scale", 1);
        m_opt.begin("SketchRevolve", ctx.doc);
        std::string err;
        if (!args.empty() && !m_opt.apply(args, err)) return cancelled(err);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (std::string askErr; m_opt.takeAsk(in, askErr)) return cont(prompt(), askErr);  // a clicked number option (the user, 2026-11-16)
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && m_opt.isOption(in.text)) {
            std::string err;
            if (!m_opt.apply(in.text, err)) return cont(prompt(), err);
            return cont(prompt());
        }
        if (m_stage == 0) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (!pathFrom(ctx.doc, in, m_prof, m_closed)) return cont(prompt(), "Pick the profile: a face, an edge or run of lines, or a curve.");
            m_stage = 1;
            return cont(prompt());
        }
        if (m_stage == 1) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const Object* o = ctx.doc.find(in.object);
            if (o && (in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve)) {
                std::vector<ON_3dPoint> pts;
                bool closed = false;
                Input one = in;
                if (isSketchObject(*o)) {
                    auto m = sketchModelOf(ctx.doc, o->id);
                    const int e = m ? edgeOf(ctx.doc, *m, o->id, in.kind == Input::Kind::Edge ? in.part : -1, in.point) : -1;
                    if (e >= 0) pts = {m->point(m->edges()[size_t(e)].v[0]), m->point(m->edges()[size_t(e)].v[1])};
                } else if (pathFrom(ctx.doc, one, pts, closed)) {
                    pts = {pts.front(), pts.back()};
                }
                if (pts.size() == 2 && pts[0].DistanceTo(pts[1]) > ctx.doc.absoluteTolerance()) {
                    m_axis = ON_Line(pts[0], pts[1]);
                    m_stage = 3;
                    return cont(prompt(), result(ctx).message);
                }
            }
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt(), "Pick the axis: an edge or line, or its first point.");
            m_axis.from = *p;
            m_stage = 2;
            return cont(prompt());
        }
        if (m_stage == 2) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const auto p = pointFrom(ctx, in);
            if (!p || p->DistanceTo(m_axis.from) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "Pick the axis's second point.");
            m_axis.to = *p;
            m_stage = 3;
            return cont(prompt(), result(ctx).message);
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        SketchModel out(ctx.doc.absoluteTolerance());
        const Built b = result(ctx, &out);
        if (!b.ok) return cont(prompt(), b.message);
        storeSketch(ctx.doc, 0, out);
        m_opt.remember(ctx.doc);
        return done(b.message);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage == 2 && cursor.IsValid()) pv.guides.push_back({m_axis.from, cursor});
        if (m_stage < 3) return pv;
        SketchModel out(ctx.doc.absoluteTolerance());
        if (result(ctx, &out).ok) addWires(pv, out);
        pv.guides.push_back({m_axis.from, m_axis.to});
        pv.highlight = true;
        return pv;
    }

private:
    Options m_opt;
    int m_stage = 0;
    std::vector<ON_3dPoint> m_prof;
    bool m_closed = false;
    ON_Line m_axis;
    Prompt prompt() const
    {
        Prompt p;
        if (m_opt.asking()) {
            p.text = m_opt.askText();
            return p;
        }
        switch (m_stage) {
        case 0:
            p.text = "Profile: a face, an edge (a run of lines) or a curve";
            p.faceUnderCursor = p.curveUnderCursor = true;
            break;
        case 1:
            p.text = "Axis: an edge or line, or its first point";
            p.curveUnderCursor = true;
            break;
        case 2: p.text = "Axis's second point"; break;
        default: p.text = "Enter to make it, or Name=Value to change it"; break;
        }
        p.options = m_opt.states();
        return p;
    }
    Built result(const CommandContext& ctx, SketchModel* out = nullptr) const
    {
        SketchModel tmp(ctx.doc.absoluteTolerance());
        std::string why;
        const int n = revolve(out ? *out : tmp, m_prof, m_closed, m_axis, m_opt.get("Angle"), m_opt.integer("Segments"), m_opt.get("Scale"), &why);
        return n ? Built{true, "Turned " + num(m_opt.get("Angle")) + "°: " + std::to_string(n) + " faces.", {}} : Built{false, why, {}};
    }
};

// ---------------------------------------------------------------- arrays

class ArrayCommand : public Command {
public:
    enum class Kind { Linear, Rect, Polar };
    explicit ArrayCommand(Kind k) : m_kind(k) {}
    const char* name() const override
    {
        return m_kind == Kind::Linear ? "SketchLinearArray" : m_kind == Kind::Rect ? "SketchRectArray" : "SketchPolarArray";
    }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        switch (m_kind) {
        case Kind::Linear:
            m_opt.choice("Mode", {"Count", "Distance", "MaxLength"}).integer("Count", 5).choice("Arrange", {"Ends", "Middles"});
            m_opt.length("Distance", 1000).autoSized().choice("From", {"Start", "Middle", "MiddleSpaced"}).length("MaxLength", 1000).autoSized();
            m_opt.yesNo("Horizontal", false);
            break;
        case Kind::Rect:
            m_opt.integer("Columns", 3).length("ColumnDistance", 1000).autoSized().integer("Rows", 2).length("RowDistance", 1000).autoSized();
            break;
        case Kind::Polar: m_opt.angle("Angle", 360).integer("Count", 6).length("Rise", 0); break;
        }
        m_opt.begin(name(), ctx.doc);
        m_mm = mmUnit(ctx.doc);
        std::string err;
        if (!args.empty() && !m_opt.apply(args, err)) return cancelled(err);
        m_ids = ctx.doc.selected();
        measure(ctx);
        m_axisDir = ctx.cplane.zaxis;
        m_colDir = ctx.cplane.xaxis;
        m_cplaneZ = ctx.cplane.zaxis;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (std::string askErr; m_opt.takeAsk(in, askErr)) return cont(prompt(), askErr);  // a clicked number option (the user, 2026-11-16)
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_ids = ctx.doc.selected();
            measure(ctx);
            return m_ids.empty() ? cancelled("Nothing selected.") : cont(prompt());
        }
        if (in.kind == Input::Kind::Text && m_opt.isOption(in.text)) {
            std::string err;
            if (!m_opt.apply(in.text, err)) return cont(prompt(), err);
            return cont(prompt());
        }
        if (!m_ready) {
            if (in.kind == Input::Kind::Enter) {
                if (m_kind == Kind::Rect && m_base) {
                    m_ready = true;  // columns along the construction plane's X
                    return cont(prompt());
                }
                return cancelled();
            }
            if (m_kind == Kind::Linear) {
                bool closed = false;
                if (!pathFrom(ctx.doc, in, m_path, closed)) return cont(prompt(), "Pick the path: an edge, a run of lines or a curve.");
                if (closed) m_path.push_back(m_path.front());
                // The objects stand at its start: the end nearer them.
                ON_BoundingBox box;
                for (ObjectId id : m_ids)
                    if (const Object* o = ctx.doc.find(id)) o->geometry->GetBoundingBox(box, true);
                if (box.IsValid() && m_path.back().DistanceTo(box.Center()) < m_path.front().DistanceTo(box.Center()))
                    std::reverse(m_path.begin(), m_path.end());
                m_ready = true;
                const std::string msg = copiesText();  // before the prompt: it shows the sizes worked out
                return cont(prompt(), msg);
            }
            const auto p = pointFrom(ctx, in);
            if (!p) return cont(prompt());
            if (!m_base) {
                m_base = *p;
                if (m_kind == Kind::Polar) m_ready = true;
                return cont(prompt());
            }
            ON_3dVector d = *p - *m_base;
            d = d - (d * m_cplaneZ) * m_cplaneZ;
            if (!d.Unitize()) return cont(prompt(), "Pick a point off the base point.");
            m_colDir = d;
            m_ready = true;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return commit(ctx);
        if (m_kind == Kind::Polar) {
            const auto p = pointFrom(ctx, in);
            if (p && p->DistanceTo(*m_base) > ctx.doc.absoluteTolerance()) {
                m_axisDir = *p - *m_base;
                m_axisDir.Unitize();
                return cont(prompt(), "The axis goes through that point.");
            }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (!m_ready) return pv;
        const auto xfs = transforms();
        size_t budget = 4000;
        for (const auto& xf : xfs)
            for (ObjectId id : m_ids)
                if (const Object* o = ctx.doc.find(id)) {
                    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
                    if (!g || !g->Transform(xf)) continue;
                    for (auto& pl : wireframe(*g)) {
                        if (!budget--) return pv;
                        pv.shapes.push_back(std::move(pl));
                    }
                }
        pv.highlight = true;
        pv.readout = copiesText();
        return pv;
    }

private:
    Kind m_kind;
    Options m_opt;
    std::vector<ObjectId> m_ids;
    std::vector<ON_3dPoint> m_path;
    std::optional<ON_3dPoint> m_base;
    ON_3dVector m_colDir, m_axisDir, m_cplaneZ;
    bool m_ready = false;
    double m_mm = 1;    // model units per millimetre
    double m_span = 0;  // card SK-SIZE: the copied objects' size across (the box's longer side in plan)
    void measure(const CommandContext& ctx)
    {
        ON_BoundingBox box;
        for (ObjectId id : m_ids)
            if (const Object* o = ctx.doc.find(id); o && o->geometry) o->geometry->GetBoundingBox(box, true);
        m_span = box.IsValid() ? std::max(box.Diagonal().x, box.Diagonal().y) : 0;
    }
    // Card SK-SIZE: a quarter of the path (at most 1 m) apart along it; one and a half times the objects' size apart in rows
    // and columns.
    double pathStep(double L) const { return L > 1e-9 ? std::min(1000 * m_mm, niceSize(L / 4)) : 1000 * m_mm; }
    double gridStep() const { return m_span > 1e-9 ? niceSize(1.5 * m_span) : 1000 * m_mm; }
    Prompt prompt() const
    {
        Prompt p;
        if (m_opt.asking()) {
            p.text = m_opt.askText();
            return p;
        }
        if (m_ids.empty()) {
            p.text = "Objects to copy (Enter when done)";
            p.selectObjects = true;
            return p;
        }
        if (!m_ready) {
            if (m_kind == Kind::Linear) {
                p.text = "Path: an edge, a run of lines or a curve";
                p.pickEdges = p.pickCurve = true;
            } else if (m_kind == Kind::Rect) {
                p.text = m_base ? "Direction of the columns (Enter: the X axis)" : "Base point";
            } else {
                p.text = "Centre of the array";
            }
        } else {
            p.text = m_kind == Kind::Polar ? "Enter to make it (pick a point to tilt the axis through it; Name=Value changes)"
                                           : "Enter to make it, or Name=Value to change it";
        }
        p.options = m_opt.states();
        return p;
    }
    std::vector<ON_Xform> transforms() const
    {
        std::vector<ON_Xform> out;
        if (m_kind == Kind::Linear) {
            const bool hz = m_opt.yes("Horizontal");
            const double L = polylineLength(m_path, hz);
            const Spread sp = Spread(m_opt.index("Mode"));
            const Arrange ar = Arrange(m_opt.index("Arrange"));
            int count = m_opt.integer("Count");
            if (sp == Spread::Count) count = ar == Arrange::Ends ? std::max(1, count - 1) : std::max(1, count);
            const double step = pathStep(L);
            for (double s : spreadPositions(L, sp, count, ar, m_opt.sized("Distance", step), From(m_opt.index("From")), m_opt.sized("MaxLength", step))) {
                const ON_3dVector d = pointAlong(m_path, s, hz) - m_path.front();
                if (d.Length() > 1e-9) out.push_back(ON_Xform::TranslationTransformation(d));
                if (out.size() > 5000) break;
            }
        } else if (m_kind == Kind::Rect) {
            const ON_3dVector row = ON_CrossProduct(m_cplaneZ, m_colDir);
            for (int c = 0; c < std::max(1, m_opt.integer("Columns")); ++c)
                for (int r = 0; r < std::max(1, m_opt.integer("Rows")); ++r)
                    if (c || r)
                        out.push_back(ON_Xform::TranslationTransformation(c * m_opt.sized("ColumnDistance", gridStep()) * m_colDir +
                                                                          r * m_opt.sized("RowDistance", gridStep()) * row));
        } else if (m_base) {
            const int n = std::max(1, m_opt.integer("Count"));
            const double total = m_opt.get("Angle");
            const bool full = std::abs(total) >= 360 - 1e-6;
            const double step = n == 1 ? 0 : (full ? total / n : total / (n - 1)) * ON_PI / 180;
            const double rise = n == 1 ? 0 : m_opt.get("Rise") / (n - 1);
            for (int k = 1; k < n; ++k) {
                ON_Xform r;
                r.Rotation(k * step, m_axisDir, *m_base);
                out.push_back(ON_Xform::TranslationTransformation(k * rise * m_axisDir) * r);
            }
        }
        return out;
    }
    std::string copiesText() const { return std::to_string(transforms().size() + 1) + " in all."; }
    Step commit(CommandContext& ctx)
    {
        int n = 0;
        for (const auto& xf : transforms())
            for (ObjectId id : m_ids)
                if (const Object* o = ctx.doc.find(id)) {
                    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
                    if (!g || !g->Transform(xf)) continue;
                    const ON_Plane frame = transformedFrame(o->frame, xf);
                    if (ctx.doc.add(*g, o->layer, &frame)) ++n;
                }
        m_opt.remember(ctx.doc);
        return n ? done(std::to_string(n) + " copies made.") : cancelled("No copies to make with those options.");
    }
};

}  // namespace
}  // namespace dn

DN_COMMAND("SketchPointOnFace", dn::SketchPointOnFaceCommand())
DN_COMMAND("SketchAlign", dn::SketchAlignCommand())
DN_COMMAND("SketchPerpLine", dn::SketchPerpLineCommand())
DN_COMMAND("SketchFaceOnPlane", dn::SketchFaceOnPlaneCommand(false))
DN_COMMAND("SketchBestFitFace", dn::SketchFaceOnPlaneCommand(true))
DN_COMMAND("SketchExtrudeAlong", dn::SketchExtrudeAlongCommand())
DN_COMMAND("SketchMoveVertex", dn::SketchMoveVertexCommand())
DN_COMMAND("SketchOffsetEdge", dn::SketchOffsetEdgeCommand())
DN_COMMAND("SketchRevolve", dn::SketchRevolveCommand())
DN_COMMAND("SketchLinearArray", dn::ArrayCommand(dn::ArrayCommand::Kind::Linear))
DN_COMMAND("SketchRectArray", dn::ArrayCommand(dn::ArrayCommand::Kind::Rect))
DN_COMMAND("SketchPolarArray", dn::ArrayCommand(dn::ArrayCommand::Kind::Polar))
