// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveStructureCommands.h"

#include <algorithm>
#include <cctype>
#include <vector>

#include "core/CurveStructure.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const char* const kDirections[3] = {"U", "V", "Both"};

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool startsOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

bool isCurve(const Object& o) { return ON_Curve::Cast(o.geometry.get()) != nullptr; }
bool isSurface(const Object& o)
{
    const auto* b = ON_Brep::Cast(o.geometry.get());
    return b && b->m_F.Count() == 1;
}

std::vector<ObjectId> targets(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id))
            if (isCurve(*o) || isSurface(*o)) ids.push_back(id);
    return ids;
}

}  // namespace

int& CurveStructureCommand::rememberedDirection()
{
    static int dir = 0;
    return dir;
}

bool& CurveStructureCommand::rememberedSmooth()
{
    static bool smooth = true;
    return smooth;
}

CurveStructureCommand::CurveStructureCommand(Kind kind)
    : m_kind(kind), m_direction(rememberedDirection()), m_smooth(rememberedSmooth())
{
}

const char* CurveStructureCommand::name() const
{
    switch (m_kind) {
    case Kind::Uniform: return "MakeUniform";
    case Kind::Periodic: return "MakePeriodic";
    case Kind::NonPeriodic: return "MakeNonPeriodic";
    }
    return "";
}

Prompt CurveStructureCommand::selectPrompt() const
{
    Prompt p;
    switch (m_kind) {
    case Kind::Uniform: p.text = "Select curves or surfaces to make uniform. Press Enter when done"; break;
    case Kind::Periodic: p.text = "Select curves or surfaces to make periodic. Press Enter when done"; break;
    case Kind::NonPeriodic: p.text = "Select curves or surfaces to make non-periodic. Press Enter when done"; break;
    }
    p.selectObjects = true;
    return p;
}

Prompt CurveStructureCommand::optionsPrompt(const CommandContext& ctx) const
{
    Prompt p;
    p.text = "Press Enter to make periodic";
    bool surfaces = false;
    for (ObjectId id : targets(ctx.doc))
        if (isSurface(*ctx.doc.find(id))) surfaces = true;
    if (surfaces) p.options.push_back({"Direction", kDirections[m_direction]});
    p.options.push_back({"Smooth", m_smooth ? "Yes" : "No"});
    return p;
}

Step CurveStructureCommand::start(CommandContext& ctx, const std::string&)
{
    if (!targets(ctx.doc).empty()) return picked(ctx);
    return cont(selectPrompt());
}

Step CurveStructureCommand::picked(CommandContext& ctx)
{
    if (m_kind == Kind::Periodic) {
        m_asking = true;
        return cont(optionsPrompt(ctx));
    }
    return run(ctx);
}

Step CurveStructureCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_asking) {
        if (in.kind != Input::Kind::Enter)
            return cont(selectPrompt(), "Select curves or surfaces in a viewport, then press Enter.");
        if (targets(ctx.doc).empty()) return {Step::State::Cancelled, {}, "No curves or surfaces selected."};
        return picked(ctx);
    }
    if (in.kind == Input::Kind::Enter) return run(ctx);
    if (in.kind != Input::Kind::Text) return cont(optionsPrompt(ctx));
    if (startsOption(in.text, "Direction")) {
        m_direction = (m_direction + 1) % 3;
        return cont(optionsPrompt(ctx));
    }
    for (int d = 0; d < 3; ++d)
        if (lower(in.text) == lower(kDirections[d])) {
            m_direction = d;
            return cont(optionsPrompt(ctx));
        }
    if (startsOption(in.text, "Smooth")) {
        m_smooth = !m_smooth;
        return cont(optionsPrompt(ctx));
    }
    return cont(optionsPrompt(ctx), "Unknown input: \"" + in.text + "\"");
}

Step CurveStructureCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> ids = targets(ctx.doc);
    if (ids.empty()) return {Step::State::Cancelled, {}, "No curves or surfaces selected."};
    const double tol = ctx.doc.absoluteTolerance();
    int changed = 0;
    double deviation = 0;
    std::string why;
    for (ObjectId id : ids) {
        const Object* o = ctx.doc.find(id);
        StructureResult r;
        switch (m_kind) {
        case Kind::Uniform: r = makeUniform(*o->geometry, tol); break;
        case Kind::Periodic: r = makePeriodic(*o->geometry, isSurface(*o) ? m_direction : 0, m_smooth, tol); break;
        case Kind::NonPeriodic: r = makeNonPeriodic(*o->geometry, tol); break;
        }
        if (!r.geometry) {
            why = r.why;
            continue;
        }
        if (ctx.doc.replace(id, *r.geometry)) {
            ++changed;
            deviation = std::max(deviation, r.deviation);
        }
    }
    if (m_kind == Kind::Periodic) {
        rememberedDirection() = m_direction;
        rememberedSmooth() = m_smooth;
    }
    if (!changed) return {Step::State::Cancelled, {}, why.empty() ? "Nothing changed." : why};
    std::string msg = std::to_string(changed) + (changed == 1 ? " object changed." : " objects changed.");
    msg += " Maximum deviation " + lengthText(ctx.doc, deviation, 4) + ".";
    if (changed < int(ids.size())) msg += " " + std::to_string(int(ids.size()) - changed) + " not changed: " + why;
    return {Step::State::Done, {}, msg};
}

}  // namespace dn

DN_COMMAND("MakeUniform", dn::CurveStructureCommand(dn::CurveStructureCommand::Kind::Uniform))
DN_COMMAND("MakePeriodic", dn::CurveStructureCommand(dn::CurveStructureCommand::Kind::Periodic))
DN_COMMAND("MakeNonPeriodic", dn::CurveStructureCommand(dn::CurveStructureCommand::Kind::NonPeriodic))
