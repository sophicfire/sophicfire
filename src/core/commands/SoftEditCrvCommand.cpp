// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SoftEditCrvCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/PointInput.h"
#include "core/SoftEdit.h"

namespace dn {

namespace {

double s_length = 0;  // 0: a quarter of the curve; else as typed last time an edit was made
bool s_fixEnds = false, s_copy = false;
double s_srfLength = 0;  // SoftEditSrf's, the same way
bool s_fixEdges = false, s_srfCopy = false;

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

double SoftEditCrvCommand::length(const CommandContext& ctx) const
{
    if (m_length) return *m_length;
    if (s_length > 0) return s_length;
    const ON_Curve* c = curveOf(ctx, m_curve);
    return c ? 0.25 * curveLength(*c) : 1.0;
}

Prompt SoftEditCrvCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Length) {
        p.text = "Length along the curve either way <" + number(m_shownLength) + ">";
        return p;
    }
    if (m_stage == Stage::Curve) {
        p.text = "Select the point on a curve to pull";
        p.pickCurve = true;
    } else {
        p.text = "Point to pull it to";
        p.orthoFrom = m_from;
    }
    p.options = {{"Length", m_shownLength > 0 ? number(m_shownLength) : std::string("Auto")},
                 {"FixEnds", m_fixEnds ? "Yes" : "No"},
                 {"Copy", m_copy ? "Yes" : "No"}};
    return p;
}

Step SoftEditCrvCommand::start(CommandContext&, const std::string&)
{
    m_fixEnds = s_fixEnds, m_copy = s_copy;
    m_shownLength = s_length;
    return cont(prompt());
}

Step SoftEditCrvCommand::input(CommandContext& ctx, const Input& typed)
{
    // Typed coordinates for the target are a point.
    Input in = typed;
    if (m_stage == Stage::Target && in.kind == Input::Kind::Text)
        if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) in = Input::picked(*p);
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Length) {
            m_stage = m_curve ? Stage::Target : Stage::Curve;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Length) {
        m_stage = m_curve ? Stage::Target : Stage::Curve;
        if (in.kind == Input::Kind::Enter) return cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > 0)) {
            m_stage = Stage::Length;
            return cont(prompt(), "The length is a number greater than 0.");
        }
        m_length = *v;
        m_shownLength = *v;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "length")) {
            m_shownLength = m_curve ? length(ctx) : (s_length > 0 ? s_length : 0);
            m_stage = Stage::Length;
            return cont(prompt());
        }
        if (isOption(in.text, "fixends")) m_fixEnds = !m_fixEnds;
        else if (isOption(in.text, "copy")) m_copy = !m_copy;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    if (m_stage == Stage::Curve) {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Curve || !curveOf(ctx, in.object)) return cont(prompt(), "Click a point on a curve.");
        m_curve = in.object;
        m_from = in.point;
        m_shownLength = length(ctx);
        ctx.lastPoint = m_from;
        m_stage = Stage::Target;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Point) return cont(prompt(), "Click where the point goes.");
    const ON_Curve* c = curveOf(ctx, m_curve);
    if (!c) return {Step::State::Cancelled, {}, "The curve is gone."};
    SoftEditResult r = softEditCurve(*c, m_from, in.point - m_from, length(ctx), m_fixEnds);
    if (!r.curve) return cont(prompt(), r.why);
    if (m_length) s_length = *m_length;
    s_fixEnds = m_fixEnds, s_copy = m_copy;
    if (m_copy) {
        const Object* o = ctx.doc.find(m_curve);
        const ON_Plane frame = o->frame;
        ctx.doc.setSelection({ctx.doc.add(*r.curve, o->layer, &frame)});
    } else {
        ctx.doc.replace(m_curve, *r.curve);
    }
    std::string said = "Curve edited.";
    if (r.knotsAdded) said += " " + std::to_string(r.knotsAdded) + (r.knotsAdded == 1 ? " knot added." : " knots added.");
    return {Step::State::Done, {}, said};
}

Preview SoftEditCrvCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::Target || !cursor.IsValid()) return pv;
    const ON_Curve* c = curveOf(ctx, m_curve);
    if (!c) return pv;
    pv.markers = {m_from};
    pv.guides.push_back({m_from, cursor});
    SoftEditResult r = softEditCurve(*c, m_from, cursor - m_from, length(ctx), m_fixEnds);
    if (r.curve) {
        pv.highlight = true;
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.curve.release()));
        if (!m_copy) pv.quiet = {m_curve};
    }
    return pv;
}

// ---- SoftEditSrf

namespace {

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

double SoftEditSrfCommand::length(const CommandContext& ctx) const
{
    if (m_length) return *m_length;
    if (s_srfLength > 0) return s_srfLength;
    const ON_Brep* b = brepOf(ctx, m_object);
    return b ? defaultSurfaceReach(*b) : 1.0;
}

Prompt SoftEditSrfCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Length) {
        p.text = "Length on the surface round the point <" + number(m_shownLength) + ">";
        return p;
    }
    if (m_stage == Stage::Surface) {
        p.text = "Select the point on a surface to pull";
        p.faceUnderCursor = true;
    } else {
        p.text = "Point to pull it to, or a distance along the normal";
        p.orthoFrom = m_from;
    }
    p.options = {{"Length", m_shownLength > 0 ? number(m_shownLength) : std::string("Auto")},
                 {"FixEdges", m_fixEdges ? "Yes" : "No"},
                 {"Copy", m_copy ? "Yes" : "No"}};
    return p;
}

Step SoftEditSrfCommand::start(CommandContext&, const std::string&)
{
    m_fixEdges = s_fixEdges, m_copy = s_srfCopy;
    m_shownLength = s_srfLength;
    return cont(prompt());
}

Step SoftEditSrfCommand::finish(CommandContext& ctx, const ON_3dVector& move)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, "The surface is gone."};
    SoftEditSrfResult r = softEditSurface(*b, m_from, move, length(ctx), m_fixEdges, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    if (m_length) s_srfLength = *m_length;
    s_fixEdges = m_fixEdges, s_srfCopy = m_copy;
    if (m_copy) {
        const Object* o = ctx.doc.find(m_object);
        const ON_Plane frame = o->frame;
        ctx.doc.setSelection({ctx.doc.add(*r.brep, o->layer, &frame)});
    } else {
        ctx.doc.replace(m_object, *r.brep);
    }
    std::string said = "Surface edited.";
    if (r.rowsAdded) said += " " + std::to_string(r.rowsAdded) + (r.rowsAdded == 1 ? " row of knots added." : " rows of knots added.");
    return {Step::State::Done, {}, said};
}

Step SoftEditSrfCommand::input(CommandContext& ctx, const Input& typed)
{
    // Typed coordinates for the target are a point (a plain number is a distance along the normal, below).
    Input in = typed;
    if (m_stage == Stage::Target && in.kind == Input::Kind::Text && !parseNumber(in.text))
        if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) in = Input::picked(*p);
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Length) {
            m_stage = m_object ? Stage::Target : Stage::Surface;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Length) {
        m_stage = m_object ? Stage::Target : Stage::Surface;
        if (in.kind == Input::Kind::Enter) return cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > 0)) {
            m_stage = Stage::Length;
            return cont(prompt(), "The length is a number greater than 0.");
        }
        m_length = *v;
        m_shownLength = *v;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "length")) {
            m_shownLength = m_object ? length(ctx) : (s_srfLength > 0 ? s_srfLength : 0);
            m_stage = Stage::Length;
            return cont(prompt());
        }
        if (isOption(in.text, "fixedges")) m_fixEdges = !m_fixEdges;
        else if (isOption(in.text, "copy")) m_copy = !m_copy;
        else if (m_stage == Stage::Target) {
            // A number: that far along the normal at the point.
            const auto d = parseNumber(in.text);
            if (!d) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            const ON_Brep* b = brepOf(ctx, m_object);
            if (!b) return {Step::State::Cancelled, {}, "The surface is gone."};
            return finish(ctx, *d * surfaceNormalNear(*b, m_from));
        } else {
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        return cont(prompt());
    }
    if (m_stage == Stage::Surface) {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
        if (!b) return cont(prompt(), "Click a point on a surface.");
        if (b->m_F.Count() != 1)
            return cont(prompt(), "Pick a single surface: a face of a polysurface would come apart from its neighbours (ExtractSrf it first).");
        m_object = in.object;
        m_from = in.point;
        m_shownLength = length(ctx);
        ctx.lastPoint = m_from;
        m_stage = Stage::Target;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Point) return cont(prompt(), "Click where the point goes, or type a distance.");
    return finish(ctx, in.point - m_from);
}

Preview SoftEditSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::Target || !cursor.IsValid()) return pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.markers = {m_from};
    pv.guides.push_back({m_from, cursor});
    SoftEditSrfResult r = softEditSurface(*b, m_from, cursor - m_from, length(ctx), m_fixEdges, ctx.doc.absoluteTolerance());
    if (r.brep) {
        // The edited surface as its edges and a few lines across it.
        const ON_Surface* s = r.brep->m_F[0].SurfaceOf();
        for (int e = 0; e < r.brep->m_E.Count(); ++e) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.brep->m_E[e].DuplicateCurve()));
        for (int k = 1; k < 10 && s; ++k)
            for (int dir = 0; dir < 2; ++dir) {
                const ON_Interval d = s->Domain(1 - dir);
                if (ON_Curve* iso = s->IsoCurve(dir, d.ParameterAt(k / 10.0))) pv.curves.push_back(std::shared_ptr<const ON_Curve>(iso));
            }
        pv.highlight = true;
    }
    return pv;
}

}  // namespace dn
