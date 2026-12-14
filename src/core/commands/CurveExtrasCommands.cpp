// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Crv2View, ArcBlend, ContinueCurve and OffsetNormal (docs/commands/curve_extras.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>

#include "core/Command.h"
#include "core/CurveExtras.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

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

std::optional<double> numberOf(const std::string& t)
{
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str()) return std::nullopt;
    while (*end == ' ') ++end;
    if (*end) return std::nullopt;
    return v;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

const ON_Curve* pickedCurve(CommandContext& ctx, const Input& in)
{
    if (in.kind != Input::Kind::Curve) return nullptr;
    const Object* o = ctx.doc.find(ObjectId(in.object));
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// The curves already picked, shown as picked (the selection's yellow, thick) while the command goes on (the user,
// 2026-11-14: ArcBlend showed nothing after the first pick); `ends` dotted.
PreviewMarks pickedMarks(const CommandContext& ctx, std::initializer_list<ObjectId> ids, std::vector<ON_3dPoint> ends = {})
{
    PreviewMarks m;
    m.color = ON_Color(255, 204, 0);
    m.width = 2.6f;
    for (ObjectId id : ids)
        if (const Object* o = id ? ctx.doc.find(id) : nullptr)
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) m.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
    m.dots = std::move(ends);
    return m;
}

Prompt pickPrompt(std::string text)
{
    Prompt p;
    p.text = std::move(text);
    p.pickCurve = true;
    return p;
}

// ---------------------------------------------------------------- Crv2View

class Crv2ViewCommand : public Command {
public:
    const char* name() const override { return "Crv2View"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        std::vector<ObjectId> curves;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) curves.push_back(id);
        if (curves.size() == 2) {
            m_first = curves[0];
            return run(ctx, curves[1]);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!pickedCurve(ctx, in)) return cont(prompt(), "Pick a curve.");
        if (!m_first) {
            m_first = ObjectId(in.object);
            return cont(prompt());
        }
        if (ObjectId(in.object) == m_first) return cont(prompt(), "Pick the other curve.");
        return run(ctx, ObjectId(in.object));
    }

private:
    Prompt prompt() const { return pickPrompt(m_first ? "Select the curve drawn in the other view" : "Select the first curve"); }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_first) pv.marks.push_back(pickedMarks(ctx, {m_first}));
        return pv;
    }
    Step run(CommandContext& ctx, ObjectId second)
    {
        const Object* a = ctx.doc.find(m_first);
        const Object* b = ctx.doc.find(second);
        const auto* c1 = a ? ON_Curve::Cast(a->geometry.get()) : nullptr;
        const auto* c2 = b ? ON_Curve::Cast(b->geometry.get()) : nullptr;
        if (!c1 || !c2) return cancelled("The curves are gone.");
        const double tol = ctx.doc.absoluteTolerance();
        // A curve with a plane of its own first: a straight line then takes the world axis least like it.
        const bool firstLinear = c1->IsLinear(tol);
        std::optional<ON_3dVector> d1, d2;
        if (firstLinear) {
            d2 = viewDirection(*c2, ON_3dVector::UnsetVector, ctx.cplane, tol);
            d1 = viewDirection(*c1, d2 ? *d2 : ON_3dVector::UnsetVector, ctx.cplane, tol);
        } else {
            d1 = viewDirection(*c1, ON_3dVector::UnsetVector, ctx.cplane, tol);
            d2 = viewDirection(*c2, d1 ? *d1 : ON_3dVector::UnsetVector, ctx.cplane, tol);
        }
        if (!d1 || !d2) return cancelled("Each curve must be flat (drawn in one view).");
        std::string why;
        auto curves = curveFrom2Views(*c1, *d1, *c2, *d2, tol, why);
        if (curves.empty()) return cancelled(why);
        std::vector<ObjectId> made;
        for (const auto& c : curves)
            if (ObjectId id = ctx.doc.add(*c)) made.push_back(id);
        ctx.doc.clearSelection();
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, made.size() == 1 ? "1 curve made." : std::to_string(made.size()) + " curves made."};
    }
    ObjectId m_first = 0;
};

// ---------------------------------------------------------------- ArcBlend

class ArcBlendCommand : public Command {
public:
    const char* name() const override { return "ArcBlend"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_second) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const ON_Curve* c = pickedCurve(ctx, in);
            if (!c) return cont(prompt(), "Pick a curve near the end to blend from.");
            const CurveEnd e = curveEndNear(*c, in.point);
            if (!m_first) {
                m_first = ObjectId(in.object), m_a = e;
                return cont(prompt());
            }
            if (ObjectId(in.object) == m_first && e.atEnd == m_a.atEnd) return cont(prompt(), "Pick the other end, or another curve.");
            m_second = ObjectId(in.object), m_b = e;
            if (!arcBlend(m_a, m_b, m_ratio).curve) {
                m_second = 0;
                return cont(prompt(), "No pair of arcs fits these ends (they point away from each other); pick other ends.");
            }
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return finish(ctx, m_ratio);
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "Join")) return m_join = !m_join, cont(prompt());
            if (isOption(in.text, "Ratio")) return cont(prompt(), "Type the ratio (the first arc's share over the second's).");
            if (auto r = numberOf(in.text)) {
                if (!(*r > 0)) return cont(prompt(), "The ratio must be more than 0.");
                if (!arcBlend(m_a, m_b, *r).curve) return cont(prompt(), "No pair of arcs with that ratio.");
                m_ratio = *r;
                return cont(prompt());
            }
            if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return finish(ctx, arcBlendRatioNear(m_a, m_b, *p));
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) return finish(ctx, arcBlendRatioNear(m_a, m_b, in.point));
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        std::vector<ON_3dPoint> ends;
        if (m_first) ends.push_back(m_a.point);
        if (m_second) ends.push_back(m_b.point);
        if (m_first) pv.marks.push_back(pickedMarks(ctx, {m_first, m_second}, ends));
        if (!m_second) return pv;
        const double r = cursor.IsValid() ? arcBlendRatioNear(m_a, m_b, cursor) : m_ratio;
        const auto b = arcBlend(m_a, m_b, r);
        if (!b.curve) return pv;
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(b.curve->DuplicateCurve()));
        pv.markers.push_back(b.join);
        pv.highlight = true;
        pv.readout = "Ratio " + number(std::round(r * 1000) / 1000);
        return pv;
    }

private:
    Prompt prompt() const
    {
        if (!m_first) return pickPrompt("Select the first curve near the end to blend");
        if (!m_second) return pickPrompt("Select the second curve near the end to blend");
        Prompt p;
        p.text = "Drag the point where the arcs meet, or type a ratio. Press Enter to keep Ratio=" + number(m_ratio);
        p.options = {{"Ratio", number(m_ratio)}, {"Join", m_join ? "Yes" : "No"}};
        p.noSnap = true;
        return p;
    }
    Step finish(CommandContext& ctx, double ratio)
    {
        auto b = arcBlend(m_a, m_b, ratio);
        if (!b.curve) return cont(prompt(), "No pair of arcs there.");
        const Object* oa = ctx.doc.find(m_first);
        const Object* ob = ctx.doc.find(m_second);
        const auto* ca = oa ? ON_Curve::Cast(oa->geometry.get()) : nullptr;
        const auto* cb = ob ? ON_Curve::Cast(ob->geometry.get()) : nullptr;
        if (m_join && ca && cb && m_first != m_second) {
            // The first curve running into the blend, the blend, the second curve running away from it: one curve.
            auto pc = std::make_unique<ON_PolyCurve>();
            ON_Curve* first = ca->DuplicateCurve();
            if (!m_a.atEnd) first->Reverse();
            ON_Curve* second = cb->DuplicateCurve();
            if (m_b.atEnd) second->Reverse();
            pc->Append(first);
            for (int i = 0; i < b.curve->Count(); ++i) pc->AppendAndMatch(b.curve->SegmentCurve(i)->DuplicateCurve());
            pc->AppendAndMatch(second);
            if (pc->IsValid() && ctx.doc.replace(m_first, *pc)) {
                ctx.doc.remove(m_second);
                ctx.doc.clearSelection();
                ctx.doc.setSelection({m_first});
                return {Step::State::Done, {}, "Arc blend made and joined, ratio " + number(ratio) + "."};
            }
        }
        const ObjectId id = ctx.doc.add(*b.curve);
        if (!id) return cancelled("The blend came out invalid; nothing was made.");
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, "Arc blend made, ratio " + number(ratio) + "."};
    }
    ObjectId m_first = 0, m_second = 0;
    CurveEnd m_a, m_b;
    double m_ratio = 1;
    bool m_join = false;
};

// ---------------------------------------------------------------- ContinueCurve

class ContinueCurveCommand : public Command {
public:
    const char* name() const override { return "ContinueCurve"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_curve) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const ON_Curve* c = pickedCurve(ctx, in);
            if (!c) return cont(prompt(), "Pick a curve near the end to continue.");
            m_atEnd = in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
            auto n = continueCurve(*c, m_atEnd, {});
            if (!n) return cont(prompt(), "Only an open curve can be continued.");
            m_id = ObjectId(in.object);
            m_curve = std::move(n);
            ON_3dPoint last;
            m_curve->GetCV(m_atEnd ? m_curve->CVCount() - 1 : 0, last);
            m_last = last;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_points.empty()) return cancelled();
            auto n = continueCurve(*m_curve, m_atEnd, m_points);
            if (!n || !ctx.doc.replace(m_id, *n)) return cancelled("The curve came out invalid; nothing was changed.");
            ctx.doc.clearSelection();
            ctx.doc.setSelection({m_id});
            return {Step::State::Done, {}, std::to_string(m_points.size()) + (m_points.size() == 1 ? " control point added." : " control points added.")};
        }
        if (in.kind == Input::Kind::Text && isOption(in.text, "Undo")) {
            if (!m_points.empty()) m_points.pop_back();
            return cont(prompt());
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Pick the next control point.");
        if (p->DistanceTo(lastPoint()) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "That is where the last control point is.");
        m_points.push_back(*p);
        ctx.lastPoint = p;
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_curve) return pv;
        std::vector<ON_3dPoint> pts = m_points;
        if (cursor.IsValid() && cursor.DistanceTo(lastPoint()) > ON_ZERO_TOLERANCE) pts.push_back(cursor);
        if (auto n = continueCurve(*m_curve, m_atEnd, pts)) {
            pv.curves.push_back(std::shared_ptr<const ON_Curve>(n.release()));
            pv.highlight = true;
        }
        PreviewPolyline polygon{m_last};
        polygon.insert(polygon.end(), pts.begin(), pts.end());
        if (polygon.size() > 1) pv.guides.push_back(polygon);
        for (const auto& q : m_points) pv.markers.push_back(q);
        return pv;
    }
    std::vector<PreviewPolyline> snapTargets() const override
    {
        if (!m_curve) return {};
        PreviewPolyline polygon{m_last};
        polygon.insert(polygon.end(), m_points.begin(), m_points.end());
        return {polygon};
    }

private:
    ON_3dPoint lastPoint() const { return m_points.empty() ? m_last : m_points.back(); }
    Prompt prompt() const
    {
        if (!m_curve) return pickPrompt("Select a curve near the end to continue");
        Prompt p;
        p.text = m_points.empty() ? "Next control point" : "Next control point. Press Enter when done";
        if (!m_points.empty()) p.options = {{"Undo", {}}};
        p.orthoFrom = lastPoint();
        return p;
    }
    ObjectId m_id = 0;
    std::unique_ptr<ON_NurbsCurve> m_curve;
    bool m_atEnd = true;
    ON_3dPoint m_last = ON_3dPoint::UnsetPoint;
    std::vector<ON_3dPoint> m_points;
};

// ---------------------------------------------------------------- OffsetNormal

class OffsetNormalCommand : public Command {
public:
    const char* name() const override { return "OffsetNormal"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_curve) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const ON_Curve* c = pickedCurve(ctx, in);
            if (!c) return cont(prompt(), "Pick a curve on a surface.");
            m_curve = ObjectId(in.object);
            return cont(prompt());
        }
        if (!m_surface) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            const Object* o = in.kind == Input::Kind::Face ? ctx.doc.find(ObjectId(in.object)) : nullptr;
            const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), "Click the surface the curve lies on.");
            m_surface = ObjectId(in.object), m_face = in.part;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return run(ctx, m_distance);
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "Loft")) return m_loft = !m_loft, cont(prompt());
            if (auto d = numberOf(in.text)) {
                if (*d == 0) return cont(prompt(), "The distance must not be 0.");
                return run(ctx, *d);
            }
            return cont(prompt(), "Type the distance (negative goes the other way).");
        }
        return cont(prompt(), "Type the distance.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_curve) pv.marks.push_back(pickedMarks(ctx, {m_curve}));
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_curve) return pickPrompt("Select a curve on a surface");
        if (!m_surface) {
            p.text = "Select the surface the curve lies on";
            p.pickFaces = true;
            return p;
        }
        p.text = "Distance along the surface normal <" + number(m_distance) + ">";
        p.options = {{"Loft", m_loft ? "Yes" : "No"}};
        return p;
    }
    Step run(CommandContext& ctx, double distance)
    {
        m_distance = s_distance = distance;
        const Object* oc = ctx.doc.find(m_curve);
        const Object* os = ctx.doc.find(m_surface);
        const auto* c = oc ? ON_Curve::Cast(oc->geometry.get()) : nullptr;
        const auto* b = os ? ON_Brep::Cast(os->geometry.get()) : nullptr;
        if (!c || !b || m_face >= b->m_F.Count()) return cancelled("The curve or surface is gone.");
        auto off = offsetNormal(*c, b->m_F[m_face], distance, ctx.doc.absoluteTolerance());
        if (!off) return cancelled("The offset curve could not be made.");
        std::vector<ObjectId> made;
        if (ObjectId id = ctx.doc.add(*off)) made.push_back(id);
        std::string msg = "Curve offset " + number(distance) + " along the surface normals.";
        if (m_loft) {
            if (auto r = ruledBetween(*c, *off)) {
                if (ObjectId id = ctx.doc.add(*r)) made.push_back(id);
            } else {
                msg += " The surface between them could not be made.";
            }
        }
        ctx.doc.clearSelection();
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, msg};
    }
    ObjectId m_curve = 0, m_surface = 0;
    int m_face = -1;
    // The distance last used (in this session): the next OffsetNormal offers it.
    inline static double s_distance = 1;
    double m_distance = s_distance;
    bool m_loft = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Crv2View", dn::Crv2ViewCommand())
DN_COMMAND("ArcBlend", dn::ArcBlendCommand())
DN_COMMAND("ContinueCurve", dn::ContinueCurveCommand())
DN_COMMAND("OffsetNormal", dn::OffsetNormalCommand())
