// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DimRotated, DimOrdinate, DimCurveLength, DimArea, Centermark and DimRecenterText (docs/commands/more_dims.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <optional>

#include "core/Command.h"
#include "core/CurveMath.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/MoreDims.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool isOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

std::optional<ON_3dPoint> pointOf(CommandContext& ctx, const Input& in)
{
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (p && p->IsValid()) ctx.lastPoint = p;
    else p.reset();
    return p;
}

std::optional<double> numberOf(const std::string& t)
{
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str()) return std::nullopt;
    while (*end == ' ') ++end;
    if (*end) return std::nullopt;
    return v;
}

void addDrawing(Preview& pv, const ON_Geometry& g)
{
    const DimDrawing dr = anyDimensionDrawing(g, defaultDimStyle());
    for (const auto& l : dr.lines) pv.shapes.push_back(l);
    for (const auto& a : dr.arrows) pv.shapes.push_back({a[0], a[1], a[2], a[0]});
    pv.readout = dr.text;
}

Step finish(CommandContext& ctx, const ON_Geometry& g, std::string msg = {})
{
    if (ObjectId id = ctx.doc.add(g)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, std::move(msg)};
    }
    return {Step::State::Cancelled, {}, "The dimension came out invalid; nothing was made."};
}

const ON_Curve* curveOf(CommandContext& ctx, const Input& in)
{
    if (in.kind != Input::Kind::Curve) return nullptr;
    const Object* o = ctx.doc.find(ObjectId(in.object));
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// ---------------------------------------------------------------- DimRotated

class DimRotatedCommand : public Command {
public:
    const char* name() const override { return "DimRotated"; }
    Step start(CommandContext&, const std::string& args) override
    {
        // "Continue" (the Drafting toolbar's right click): after the first, each next point dimensions on from the last
        // one, along the same dimension line, until Enter.
        m_continue = lower(args).find("continue") != std::string::npos;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_stage == Stage::Next) {
            if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter)
                return {Step::State::Done, {}, std::to_string(m_made) + (m_made == 1 ? " dimension made." : " dimensions made.")};
            const auto p = pointOf(ctx, in);
            if (!p) return cont(prompt(), "Pick the next point, or press Enter when done.");
            if (p->DistanceTo(m_p2) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The point must differ from the last one.");
            auto d = makeRotatedDimension(ctx.cplane, m_angle, m_p2, *p, m_line);
            if (!d) return cont(prompt(), "The points are square to that angle: no length to dimension.");
            if (const ObjectId id = ctx.doc.add(*d)) {
                ++m_made;
                ctx.doc.clearSelection();
                ctx.doc.setSelection({id});
            }
            m_p2 = *p;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_stage == Stage::Angle && in.kind == Input::Kind::Enter) {  // the angle as it stands (0, or the last)
            m_stage = Stage::First;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        if (m_stage == Stage::Angle && in.kind == Input::Kind::Text) {
            if (auto a = numberOf(in.text)) {
                m_angle = *a * ON_PI / 180;
                m_stage = Stage::First;
                return cont(prompt());
            }
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Pick a point, or type the angle in degrees.");
        switch (m_stage) {
        case Stage::Angle: m_a0 = *p; m_stage = Stage::Angle2; return cont(prompt());
        case Stage::Angle2: {
            double x = 0, y = 0;
            const ON_3dVector v = *p - m_a0;
            x = v * ctx.cplane.xaxis, y = v * ctx.cplane.yaxis;
            if (std::hypot(x, y) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The two points must differ.");
            m_angle = std::atan2(y, x);
            m_stage = Stage::First;
            return cont(prompt());
        }
        case Stage::First: m_p1 = *p; m_stage = Stage::Second; return cont(prompt());
        case Stage::Second:
            if (p->DistanceTo(m_p1) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The second point must differ from the first.");
            m_p2 = *p;
            m_stage = Stage::Line;
            return cont(prompt());
        case Stage::Line: {
            auto d = makeRotatedDimension(ctx.cplane, m_angle, m_p1, m_p2, *p);
            if (!d) return cont(prompt(), "The points are square to that angle: no length to dimension.");
            if (!m_continue) return finish(ctx, *d);
            const Step s = finish(ctx, *d);
            if (s.state != Step::State::Done) return s;
            m_made = 1;
            m_line = *p;
            m_stage = Stage::Next;
            return cont(prompt());
        }
        case Stage::Next: break;
        }
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!cursor.IsValid()) return pv;
        switch (m_stage) {
        case Stage::Angle2: pv.markers.push_back(m_a0); pv.guides.push_back({m_a0, cursor}); break;
        case Stage::Second: pv.markers.push_back(m_p1); pv.guides.push_back({m_p1, cursor}); break;
        case Stage::Line:
            if (auto d = makeRotatedDimension(ctx.cplane, m_angle, m_p1, m_p2, cursor)) addDrawing(pv, *d);
            break;
        case Stage::Next:
            pv.markers.push_back(m_p2);
            if (cursor.DistanceTo(m_p2) > ctx.doc.absoluteTolerance())
                if (auto d = makeRotatedDimension(ctx.cplane, m_angle, m_p2, cursor, m_line)) addDrawing(pv, *d);
            break;
        default: break;
        }
        return pv;
    }

private:
    enum class Stage { Angle, Angle2, First, Second, Line, Next };
    Prompt prompt() const
    {
        Prompt p;
        char buf[96];
        switch (m_stage) {
        case Stage::Angle:
            std::snprintf(buf, sizeof buf, "Angle of the dimension line <%.2f>, or its first point", m_angle * 180 / ON_PI);
            p.text = buf;
            break;
        case Stage::Angle2: p.text = "Second point of the dimension line's direction"; p.orthoFrom = m_a0; break;
        case Stage::First: p.text = "First dimension point"; break;
        case Stage::Second: p.text = "Second dimension point"; break;
        case Stage::Line: p.text = "Dimension line location"; break;
        case Stage::Next: p.text = "Next dimension point. Press Enter when done"; break;
        }
        return p;
    }
    Stage m_stage = Stage::Angle;
    double m_angle = 0;
    ON_3dPoint m_a0 = ON_3dPoint::UnsetPoint, m_p1 = ON_3dPoint::UnsetPoint, m_p2 = ON_3dPoint::UnsetPoint;
    bool m_continue = false;
    ON_3dPoint m_line = ON_3dPoint::UnsetPoint;  // Continue: where the dimension line lies
    int m_made = 0;
};

// ---------------------------------------------------------------- DimOrdinate

class DimOrdinateCommand : public Command {
public:
    const char* name() const override { return "DimOrdinate"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_base = ctx.cplane.origin;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text && m_stage != Stage::Base) {
            if (isOption(in.text, "XDatum")) return m_axis = m_axis == OrdinateAxis::X ? OrdinateAxis::Auto : OrdinateAxis::X, cont(prompt());
            if (isOption(in.text, "YDatum")) return m_axis = m_axis == OrdinateAxis::Y ? OrdinateAxis::Auto : OrdinateAxis::Y, cont(prompt());
            if (isOption(in.text, "Base")) return m_stage = Stage::Base, cont(prompt());
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Pick a point.");
        switch (m_stage) {
        case Stage::Base: m_base = *p; m_stage = Stage::Point; return cont(prompt());
        case Stage::Point: m_point = *p; m_stage = Stage::Leader; return cont(prompt());
        case Stage::Leader: {
            auto d = makeOrdinateDimension(ctx.cplane, m_base, m_point, *p, m_axis);
            if (!d) return cont(prompt(), "Pull the leader away from the point.");
            return finish(ctx, *d);
        }
        }
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::Base) pv.markers.push_back(m_base);
        if (m_stage != Stage::Leader || !cursor.IsValid()) return pv;
        if (auto d = makeOrdinateDimension(ctx.cplane, m_base, m_point, cursor, m_axis)) addDrawing(pv, *d);
        return pv;
    }

private:
    enum class Stage { Base, Point, Leader };
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Base: p.text = "Base point (the coordinates are measured from it)"; return p;
        case Stage::Point: p.text = "Point to dimension"; break;
        case Stage::Leader: p.text = "Leader end (pull across for X, up or down for Y)"; p.orthoFrom = m_point; break;
        }
        p.options = {{"XDatum", m_axis == OrdinateAxis::X ? "Yes" : "No"},
                     {"YDatum", m_axis == OrdinateAxis::Y ? "Yes" : "No"},
                     {"Base", {}}};
        return p;
    }
    Stage m_stage = Stage::Point;
    OrdinateAxis m_axis = OrdinateAxis::Auto;
    ON_3dPoint m_base = ON_3dPoint::Origin, m_point = ON_3dPoint::UnsetPoint;
};

// ---------------------------------------------------------------- DimCurveLength

class DimCurveLengthCommand : public Command {
public:
    const char* name() const override { return "DimCurveLength"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_curve) {
            const ON_Curve* c = curveOf(ctx, in);
            if (!c) return cont(prompt(), "Pick a curve.");
            m_curve.reset(c->DuplicateCurve());
            return cont(prompt());
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Pick where the dimension goes.");
        auto d = makeCurveLengthDimension(*m_curve, ctx.cplane, *p, curveLengthText(*m_curve));
        if (!d) return cont(prompt(), "The curve has no length.");
        return finish(ctx, *d, "Curve length " + lengthText(ctx.doc, arcLength(*m_curve, m_curve->Domain().Min(), m_curve->Domain().Max())) + ".");
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_curve || !cursor.IsValid()) return pv;
        if (auto d = makeCurveLengthDimension(*m_curve, ctx.cplane, cursor, curveLengthText(*m_curve))) addDrawing(pv, *d);
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_curve) {
            p.text = "Select a curve to dimension its length";
            p.pickCurve = true;
        } else {
            p.text = "Dimension location (beside the curve)";
        }
        return p;
    }
    std::unique_ptr<ON_Curve> m_curve;
};

// ---------------------------------------------------------------- DimArea

class DimAreaCommand : public Command {
public:
    const char* name() const override { return "DimArea"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        // One object picked beforehand with an area: that one. Anything else (the dimension the last command made, say)
        // is let go and the command asks.
        const auto sel = ctx.doc.selected();
        if (sel.size() == 1)
            if (const Object* o = ctx.doc.find(sel.front()); o && areaOf(*o->geometry, ctx.doc.absoluteTolerance())) return take(ctx);
        ctx.doc.clearSelection();
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_text.empty()) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select a closed curve, surface or mesh, then press Enter.");
            if (ctx.doc.selected().empty()) return cancelled();
            return take(ctx);
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Pick a point.");
        if (!m_target.IsValid()) {
            m_target = *p;
            return cont(prompt());
        }
        auto d = makeAreaDimension(m_target, *p, ctx.cplane, m_text);
        if (!d) return cont(prompt(), "Put the words away from the leader's point.");
        return finish(ctx, *d, "Area " + m_text + ".");
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_text.empty() || !cursor.IsValid()) return pv;
        if (!m_target.IsValid()) {
            pv.readout = m_text;
            return pv;
        }
        if (auto d = makeAreaDimension(m_target, cursor, ctx.cplane, m_text)) addDrawing(pv, *d);
        return pv;
    }

private:
    static constexpr unsigned kKinds = SelectCurves | SelectSurfaces | SelectPolysurfaces | SelectMeshes;
    Step take(CommandContext& ctx)
    {
        const auto sel = ctx.doc.selected();
        if (sel.size() != 1) {
            ctx.doc.clearSelection();
            return cont(prompt(), "Select one object.");
        }
        const Object* o = ctx.doc.find(sel.front());
        const auto area = o ? areaOf(*o->geometry, ctx.doc.absoluteTolerance()) : std::nullopt;
        if (!area) {
            ctx.doc.clearSelection();
            return cont(prompt(), "That has no area: pick a closed planar curve, a surface or a mesh.");
        }
        m_text = lengthText(ctx.doc, *area, std::max(0, std::min(8, defaultDimStyle().LengthResolution()))) + "\xC2\xB2";
        return cont(prompt(), "Area " + m_text + ".");
    }
    Prompt prompt() const
    {
        Prompt p;
        if (m_text.empty()) {
            p.text = "Select a closed curve, surface or mesh for its area. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = kKinds;
        } else if (!m_target.IsValid()) {
            p.text = "Leader point (on the object)";
        } else {
            p.text = "Text location";
            p.orthoFrom = m_target;
        }
        return p;
    }
    std::string m_text;
    ON_3dPoint m_target = ON_3dPoint::UnsetPoint;
};

// ---------------------------------------------------------------- Centermark

class CentermarkCommand : public Command {
public:
    const char* name() const override { return "Centermark"; }
    Step start(CommandContext&, const std::string& args)
    override
    {
        if (lower(args).find("extend") != std::string::npos) m_extend = true;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return m_made.empty() ? cancelled() : done(ctx);
        if (in.kind == Input::Kind::Enter) return m_made.empty() ? cancelled() : done(ctx);
        if (in.kind == Input::Kind::Text && isOption(in.text, "Extend")) {
            m_extend = !m_extend;
            return cont(prompt());
        }
        const ON_Curve* c = curveOf(ctx, in);
        ON_Arc arc;
        if (!c || !c->IsArc(nullptr, &arc, ctx.doc.absoluteTolerance())) return cont(prompt(), "Pick a circle or an arc.");
        auto d = makeCentermark(ON_Circle(arc.plane, arc.Radius()), m_extend);
        if (!d) return cont(prompt(), "No centre mark there.");
        if (ObjectId id = ctx.doc.add(*d)) m_made.push_back(id);
        return cont(prompt());
    }

private:
    Step done(CommandContext& ctx)
    {
        ctx.doc.clearSelection();
        ctx.doc.setSelection(m_made);
        return {Step::State::Done, {}, std::to_string(m_made.size()) + (m_made.size() == 1 ? " centre mark made." : " centre marks made.")};
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_made.empty() ? "Select a circle or arc" : "Select a circle or arc. Press Enter when done";
        p.pickCurve = true;
        p.options = {{"Extend", m_extend ? "Yes" : "No"}};
        return p;
    }
    bool m_extend = false;
    std::vector<ObjectId> m_made;
};

// ---------------------------------------------------------------- DimRecenterText

class DimRecenterTextCommand : public Command {
public:
    const char* name() const override { return "DimRecenterText"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!dims(ctx).empty()) return run(ctx);
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select dimensions in a viewport, then press Enter.");
        if (ctx.doc.selected().empty()) return cancelled();
        return run(ctx);
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select dimensions to put their text back in the middle. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectAnnotations;
        return p;
    }
    static std::vector<ObjectId> dims(CommandContext& ctx)
    {
        std::vector<ObjectId> v;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Dimension::Cast(o->geometry.get())) v.push_back(id);
        return v;
    }
    Step run(CommandContext& ctx)
    {
        int n = 0;
        for (ObjectId id : dims(ctx)) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (auto g = recenteredDimension(*o->geometry)) n += ctx.doc.replace(id, *g) ? 1 : 0;
        }
        if (n == 0) return {Step::State::Done, {}, "The text of those dimensions is already in its place."};
        return {Step::State::Done, {}, std::to_string(n) + (n == 1 ? " dimension's text recentred." : " dimensions' text recentred.")};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("DimRotated", dn::DimRotatedCommand())
DN_COMMAND("DimOrdinate", dn::DimOrdinateCommand())
DN_COMMAND("DimCurveLength", dn::DimCurveLengthCommand())
DN_COMMAND("DimArea", dn::DimAreaCommand())
DN_COMMAND("Centermark", dn::CentermarkCommand())
DN_COMMAND("DimRecenterText", dn::DimRecenterTextCommand())
