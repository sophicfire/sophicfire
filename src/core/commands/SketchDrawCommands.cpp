// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch drawing tools (docs/commands/sketch_draw_infer.md): SketchCircle, SketchPolygon and SketchArc, drawn into the
// Sketch object on the face under the first point (in that face's plane) or onto the ground, with the inference of
// core/SketchInfer.h. SketchLine and SketchRectangle are in SketchCommands.cpp.

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SketchInfer.h"
#include "core/SketchModel.h"
#include "core/SketchNurbsEdit.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

bool startsWithNoCase(const std::string& typed, const char* name)
{
    if (typed.empty()) return false;
    for (size_t i = 0; i < typed.size(); ++i)
        if (!name[i] || std::tolower((unsigned char)typed[i]) != std::tolower((unsigned char)name[i])) return false;
    return true;
}

// The plane drawn in from the first point: the clicked face's, else the construction plane through the point.
ON_Plane planeAt(const CommandContext& ctx, const Input& in, const ON_3dPoint& p)
{
    ON_Plane fp;
    if (in.kind == Input::Kind::Face && sketchFacePlane(ctx.doc, in.object, in.part, fp)) return sketchDrawingPlane(p, fp.zaxis);
    ON_Plane pl = ctx.cplane;
    pl.origin = p;
    pl.UpdateEquation();
    return pl;
}

std::optional<std::pair<std::uint64_t, int>> faceOf(const Input& in)
{
    if (in.kind == Input::Kind::Face) return std::make_pair(in.object, in.part);
    return std::nullopt;
}

// Adds a chain to the Sketch object it touches (or a new one); false when nothing could be stored.
// `note` (card SK-ROUND): a line when it went into a new object on a face of a polysurface.
bool store(CommandContext& ctx, const std::vector<ON_3dPoint>& pts, bool closed, bool curve, std::string* note = nullptr)
{
    const std::uint64_t target = sketchTargetFor(ctx.doc, pts, closed);
    SketchModel m(ctx.doc.absoluteTolerance());
    if (target)
        if (auto have = sketchModelOf(ctx.doc, target)) m = std::move(*have);
    m.addPolyline(pts, closed, curve ? m.newCurveId() : -1);
    const bool ok = !storeSketch(ctx.doc, target, m).empty();
    if (ok && note) {
        const std::string n = sketchOnPolysurfaceNote(ctx.doc, pts, target);
        *note = n.empty() ? std::string() : " " + n;
    }
    return ok;
}

// ---------------------------------------------------------------- SketchCircle, SketchPolygon

int s_circleSides = 24, s_polygonSides = 6;

class SketchRoundCommand : public Command {
public:
    explicit SketchRoundCommand(bool polygon) : m_polygon(polygon), m_sides(polygon ? s_polygonSides : s_circleSides) {}
    const char* name() const override { return m_polygon ? "SketchPolygon" : "SketchCircle"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (m_infer.typed(in.text)) return cont(prompt());
            // "8s", or Sides then the number.
            if (auto n = parseSides(in.text)) return setSides(*n);
            if (startsWithNoCase(in.text, "Sides")) {
                m_askSides = true;
                return cont(prompt());
            }
            if (m_askSides) {
                m_askSides = false;
                if (auto n = parseNumber(in.text); n && *n >= 3 && *n <= 1000) return setSides(int(std::lround(*n)));
                return cont(prompt(), "Sides: a whole number from 3.");
            }
        }
        if (!m_center) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face)
                p = m_infer.infer(ctx.doc, ctx, in.point, std::nullopt, {}, std::nullopt, faceOf(in)).point;
            else if (in.kind == Input::Kind::Text)
                p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p || !p->IsValid()) return cont(prompt(), "Pick the centre.");
            m_center = *p;
            m_plane = planeAt(ctx, in, *p);
            m_infer.reset();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        double r = 0;
        ON_3dVector dir = m_dir;
        if (in.kind == Input::Kind::Text) {
            if (auto n = parseNumber(in.text)) r = *n;
        } else if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) {
            const ON_3dPoint q = m_plane.ClosestPointTo(m_infer.infer(ctx.doc, ctx, in.point, *m_center, {*m_center}, m_plane).point);
            dir = q - *m_center;
            r = dir.Length();
        }
        if (r <= ctx.doc.absoluteTolerance()) return cont(prompt(), m_polygon ? "Pick a corner, or type the radius." : "Pick the radius, or type it.");
        std::string note;
        if (!store(ctx, points(r, dir), true, !m_polygon, &note)) return cont(prompt(), "Could not draw it.");
        return done((m_polygon ? "Polygon drawn." : "Circle drawn.") + note);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!cursor.IsValid()) return pv;
        if (!m_center) {
            addSketchCue(pv, ctx.doc, ctx, m_infer.infer(ctx.doc, ctx, cursor, std::nullopt, {}), std::nullopt, {});
            return pv;
        }
        const InferResult res = m_infer.infer(ctx.doc, ctx, cursor, *m_center, {*m_center}, m_plane);
        const ON_3dPoint q = m_plane.ClosestPointTo(res.point);
        const ON_3dVector d = q - *m_center;
        const double r = d.Length();
        pv.markers = {*m_center};
        if (r > 0) {
            m_dir = d;
            auto pts = points(r, d);
            pts.push_back(pts.front());
            pv.shapes.push_back(std::move(pts));
            pv.guides.push_back({*m_center, q});
        }
        pv.readout = "radius " + lengthText(ctx.doc, r);
        addSketchCue(pv, ctx.doc, ctx, res, *m_center, pv.readout);
        pv.sketch->axisPlane = sketchAxisPlane(m_plane.zaxis);
        return pv;
    }

private:
    bool m_polygon;
    int m_sides;
    bool m_askSides = false;
    std::optional<ON_3dPoint> m_center;
    ON_Plane m_plane = ON_xy_plane;
    SketchInferState m_infer;
    mutable ON_3dVector m_dir = ON_3dVector::ZeroVector;  // the way the cursor last pointed from the centre

    Step setSides(int n)
    {
        m_sides = std::clamp(n, 3, 1000);
        (m_polygon ? s_polygonSides : s_circleSides) = m_sides;
        return cont(prompt());
    }
    // The corners: the first one the way `dir` points (or the plane's x).
    std::vector<ON_3dPoint> points(double r, ON_3dVector dir) const
    {
        dir = dir - (dir * m_plane.zaxis) * m_plane.zaxis;
        if (!dir.Unitize()) dir = m_plane.xaxis;
        const ON_3dVector y = ON_CrossProduct(m_plane.zaxis, dir);
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i < m_sides; ++i) {
            const double a = 2 * ON_PI * i / m_sides;
            pts.push_back(*m_center + r * std::cos(a) * dir + r * std::sin(a) * y);
        }
        return pts;
    }
    Prompt prompt() const
    {
        Prompt p;
        if (m_askSides) p.text = "Number of sides";
        else if (!m_center) p.text = m_polygon ? "Centre of polygon" : "Centre of circle";
        else p.text = m_polygon ? "Corner (or type the radius; 8s: eight sides)" : "Radius (or type it; 48s: 48 sides)";
        p.faceUnderCursor = p.pointOffFace = true;
        p.sketchInfer = p.noSnap = true;
        p.options = {{"Sides", std::to_string(m_sides)}};
        return p;
    }
};

// ---------------------------------------------------------------- SketchArc

int s_arcSides = 12;

class SketchArcCommand : public Command {
public:
    const char* name() const override { return "SketchArc"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (m_infer.typed(in.text)) return cont(prompt());
            if (auto n = parseSides(in.text)) {
                m_sides = s_arcSides = std::clamp(*n, 2, 1000);
                return cont(prompt());
            }
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        const auto picked = [&](const std::optional<ON_3dPoint>& from, const std::optional<ON_Plane>& plane) -> std::optional<ON_3dPoint> {
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) {
                std::vector<ON_3dPoint> own;
                if (from) own.push_back(*from);
                return m_infer.infer(ctx.doc, ctx, in.point, from, own, plane, faceOf(in)).point;
            }
            if (in.kind == Input::Kind::Text && in.text.find(',') != std::string::npos) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            return std::nullopt;
        };
        switch (m_stage) {
        case 0: {
            const auto p = picked(std::nullopt, std::nullopt);
            if (!p || !p->IsValid()) return cont(prompt(), "Pick the start of the arc.");
            m_start = *p;
            m_plane = planeAt(ctx, in, *p);
            m_stage = 1;
            m_infer.reset();
            return cont(prompt());
        }
        case 1: {
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Text && in.text.find(',') == std::string::npos)
                if (auto len = parseNumber(in.text); len && *len > 0) {
                    ON_3dVector d = m_dir;
                    if (!d.Unitize()) d = m_plane.xaxis;
                    p = m_start + *len * d;
                }
            if (!p) p = picked(m_start, m_plane);
            if (!p || !p->IsValid()) return cont(prompt(), "Pick the end of the arc, or type the chord's length.");
            const ON_3dPoint q = m_plane.ClosestPointTo(*p);
            if (q.DistanceTo(m_start) <= ctx.doc.absoluteTolerance()) return cont(prompt());
            m_end = q;
            m_stage = 2;
            m_infer.reset();
            return cont(prompt());
        }
        default: {
            double h = 0;
            if (in.kind == Input::Kind::Text) {
                if (auto n = parseNumber(in.text)) h = *n * (m_bulgeSign < 0 ? -1 : 1);
            } else if (const auto p = picked(std::nullopt, m_plane)) {
                h = bulgeOf(*p);
            }
            const auto pts = arcPoints(h);
            if (pts.size() < 2) return cont(prompt(), "Pick how far the arc bulges, or type it.");
            std::string note;
            if (!store(ctx, pts, false, std::abs(h) > ctx.doc.absoluteTolerance(), &note)) return cont(prompt(), "Could not draw it.");
            return done("Arc drawn." + note);
        }
        }
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!cursor.IsValid()) return pv;
        if (m_stage == 0) {
            addSketchCue(pv, ctx.doc, ctx, m_infer.infer(ctx.doc, ctx, cursor, std::nullopt, {}), std::nullopt, {});
            return pv;
        }
        if (m_stage == 1) {
            const InferResult r = m_infer.infer(ctx.doc, ctx, cursor, m_start, {m_start}, m_plane);
            const ON_3dPoint q = m_plane.ClosestPointTo(r.point);
            m_dir = q - m_start;
            pv.markers = {m_start};
            pv.shapes.push_back({m_start, q});
            pv.readout = lengthText(ctx.doc, m_start.DistanceTo(q));
            addSketchCue(pv, ctx.doc, ctx, r, m_start, pv.readout);
            return pv;
        }
        const InferResult r = m_infer.infer(ctx.doc, ctx, cursor, std::nullopt, {}, m_plane);
        const double h = bulgeOf(r.point);
        if (std::abs(h) > 0) m_bulgeSign = h < 0 ? -1 : 1;
        pv.markers = {m_start, m_end};
        pv.shapes.push_back(arcPoints(h));
        pv.guides.push_back({m_start, m_end});
        pv.readout = "bulge " + lengthText(ctx.doc, std::abs(h));
        addSketchCue(pv, ctx.doc, ctx, r, std::nullopt, pv.readout);
        pv.sketch->axisPlane = sketchAxisPlane(m_plane.zaxis);
        return pv;
    }

private:
    int m_stage = 0;
    ON_3dPoint m_start = ON_3dPoint::Origin, m_end = ON_3dPoint::Origin;
    ON_Plane m_plane = ON_xy_plane;
    int m_sides = s_arcSides;
    SketchInferState m_infer;
    mutable ON_3dVector m_dir = ON_3dVector::ZeroVector;
    mutable int m_bulgeSign = 1;

    // Across the chord, in the plane: the way the bulge goes when positive.
    ON_3dVector across() const
    {
        ON_3dVector c = m_end - m_start;
        ON_3dVector w = ON_CrossProduct(m_plane.zaxis, c);
        w.Unitize();
        return w;
    }
    double bulgeOf(const ON_3dPoint& p) const
    {
        const ON_3dPoint mid = 0.5 * (m_start + m_end);
        return (m_plane.ClosestPointTo(p) - mid) * across();
    }
    std::vector<ON_3dPoint> arcPoints(double h) const
    {
        if (std::abs(h) <= 1e-12) return {m_start, m_end};
        const ON_3dPoint apex = 0.5 * (m_start + m_end) + h * across();
        ON_Arc arc;
        if (!arc.Create(m_start, apex, m_end)) return {m_start, m_end};
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i <= m_sides; ++i) pts.push_back(arc.PointAt(arc.Domain().ParameterAt(double(i) / m_sides)));
        pts.front() = m_start;
        pts.back() = m_end;
        return pts;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_stage == 0 ? "Start of arc" : m_stage == 1 ? "End of arc (or type the chord's length)" : "Bulge (or type it; 12s: twelve segments)";
        p.faceUnderCursor = p.pointOffFace = true;
        p.sketchInfer = p.noSnap = true;
        p.options = {{"Sides", std::to_string(m_sides)}};
        return p;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SketchCircle", dn::SketchRoundCommand(false))
DN_COMMAND("SketchPolygon", dn::SketchRoundCommand(true))
DN_COMMAND("SketchArc", dn::SketchArcCommand())
