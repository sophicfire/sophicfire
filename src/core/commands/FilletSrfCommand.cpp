// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FilletSrfCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/FilletEdge.h"
#include "core/PointInput.h"

namespace dn {

namespace {

double s_radius = 1;    // kept while the program runs (docs/commands/fillet_srf.md, item 2)
double s_distance = 1;  // ChamferSrf's, kept apart from the radius (docs/commands/chamfer.md, item 3)

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

std::string number(double r)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", r);
    return buf;
}

}  // namespace

double& FilletSrfCommand::size() const { return m_chamfer ? s_distance : s_radius; }

Prompt FilletSrfCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Radius) {
        p.text = std::string(m_chamfer ? "Chamfer distance <" : "Fillet radius <") + number(size()) + ">";
        return p;
    }
    const std::string v = m_chamfer ? "chamfer" : "fillet";
    p.text = m_stage == Stage::First ? "Select the first surface to " + v + " (on the part to keep)"
                                     : "Select the second surface to " + v + " (on the part to keep)";
    p.pickFaces = true;
    p.options = {{sizeName(), number(size())}, {"Extend", m_extend ? "Yes" : "No"}, {"Trim", m_trim ? "Yes" : "No"}};
    return p;
}

Step FilletSrfCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step FilletSrfCommand::make(CommandContext& ctx, ObjectId second, const ON_3dPoint& at)
{
    const ON_Brep* a = brepOf(ctx, m_first);
    const ON_Brep* b = brepOf(ctx, second);
    const double tol = ctx.doc.absoluteTolerance();
    FilletSrfResult r = m_chamfer ? chamferSurfaces(*a, m_firstAt, *b, at, size(), m_extend, m_trim, tol)
                                  : filletSurfaces(*a, m_firstAt, *b, at, size(), m_extend, m_trim, tol);
    if (!r.fillet) return {Step::State::Cancelled, {}, r.why};
    const Object* fo = ctx.doc.find(m_first);
    const int layer = fo->layer;
    std::vector<ObjectId> made;
    if (m_trim) {
        if (!r.first || !r.second) return {Step::State::Cancelled, {}, r.why.empty() ? "The surfaces could not be trimmed." : r.why};
        if (!ctx.doc.replace(m_first, *r.first) || !ctx.doc.replace(second, *r.second))
            return {Step::State::Cancelled, {}, "The trimmed surfaces are not valid."};
        made = {m_first, second};
    }
    if (ObjectId id = ctx.doc.add(*r.fillet, layer)) made.push_back(id);
    ctx.doc.setSelection(made);
    const std::string what = m_chamfer ? "Chamfer made" : "Fillet made";
    return {Step::State::Done, {}, m_trim ? what + "; both surfaces trimmed." : what + "."};
}

Step FilletSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Radius) {
            m_stage = m_back;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Radius) {
        if (in.kind == Input::Kind::Enter) {
            m_stage = m_back;
            return cont(prompt());
        }
        const auto r = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!r || !(*r > ctx.doc.absoluteTolerance()))
            return cont(prompt(), m_chamfer ? "The distance must be a positive number." : "The radius must be a positive number.");
        size() = *r;
        m_stage = m_back;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, sizeName())) {
            m_back = m_stage;
            m_stage = Stage::Radius;
            return cont(prompt());
        }
        if (isOption(in.text, "extend")) m_extend = !m_extend;
        else if (isOption(in.text, "trim")) m_trim = !m_trim;
        else if (auto r = parseNumber(in.text); r && *r > ctx.doc.absoluteTolerance()) size() = *r;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Face || !in.object) return cont(prompt(), "Click a surface.");
    const ON_Brep* b = brepOf(ctx, in.object);
    if (!b) return cont(prompt(), "Click a surface.");
    if (b->m_F.Count() != 1)
        return cont(prompt(), m_chamfer ? "That is a polysurface: for its edges use ChamferEdge, or take a face out with ExtractSrf."
                                        : "That is a polysurface: for its edges use FilletEdge, or take a face out with ExtractSrf.");
    if (m_stage == Stage::First) {
        m_first = in.object;
        m_firstAt = in.point;
        m_stage = Stage::Second;
        return cont(prompt());
    }
    if (ObjectId(in.object) == m_first) return cont(prompt(), "Pick a different surface.");
    return make(ctx, in.object, in.point);
}

Preview FilletSrfCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage == Stage::Second) pv.markers = {m_firstAt};
    return pv;
}

}  // namespace dn
