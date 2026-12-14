// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DivideCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/PointInput.h"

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

// Kept while the program runs (docs/commands/divide.md, item 4). Length mode and MarkEnds start afresh
// each run, so clicking an option and typing its name give the same result.
int s_count = 4;
double s_length = 1;

}  // namespace

Step DivideCommand::cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

std::vector<const ON_Curve*> DivideCommand::curves(const CommandContext& ctx) const
{
    std::vector<const ON_Curve*> out;
    for (ObjectId id : m_curves)
        if (const Object* o = ctx.doc.find(id))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) out.push_back(c);
    return out;
}

Prompt DivideCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = m_segments ? "Select curves to cut into segments. Press Enter when done"
                            : "Select curves to divide. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    char buf[64];
    if (m_spec.byLength) {
        std::snprintf(buf, sizeof buf, "Segment length <%g>", m_spec.length);
        p.text = buf;
        p.options = {{"Number", ""}};
    } else {
        std::snprintf(buf, sizeof buf, "Number of segments <%d>", m_spec.count);
        p.text = buf;
        p.options = {{"Length", ""}};
    }
    if (!m_segments) p.options.push_back({"MarkEnds", m_spec.markEnds ? "Yes" : "No"});
    return p;
}

bool DivideCommand::option(const std::string& typed)
{
    if (m_spec.byLength && isOption(typed, "number")) m_spec.byLength = false;
    else if (!m_spec.byLength && isOption(typed, "length")) m_spec.byLength = true;
    else if (!m_segments && isOption(typed, "markends")) m_spec.markEnds = !m_spec.markEnds;
    else return false;
    return true;
}

Step DivideCommand::start(CommandContext& ctx, const std::string& args)
{
    m_segments = lower(args).find("segments") != std::string::npos;
    m_spec.count = s_count;
    m_spec.length = s_length;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
    if (!m_curves.empty()) m_stage = Stage::Value;
    return cont();
}

Step DivideCommand::make(CommandContext& ctx, const DivideSpec& spec)
{
    const double tol = ctx.doc.absoluteTolerance();
    std::string why;
    // Check every curve first, so nothing is made unless all of them can be divided.
    for (const ON_Curve* c : curves(ctx)) {
        if (m_segments ? divideIntoSegments(*c, spec, tol, why).empty() : divideCurve(*c, spec, tol, why).empty())
            return cont(why);
    }
    std::vector<ObjectId> made;
    for (ObjectId id : m_curves) {
        const Object* o = ctx.doc.find(id);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) continue;
        if (m_segments) {
            const int layer = o->layer;
            auto pieces = divideIntoSegments(*c, spec, tol, why);
            ctx.doc.remove(id);
            for (const auto& piece : pieces)
                if (ObjectId p = ctx.doc.add(*piece, layer)) made.push_back(p);
        } else {
            for (double t : divideCurve(*c, spec, tol, why))
                if (ObjectId p = ctx.doc.add(ON_Point(c->PointAt(t)))) made.push_back(p);
        }
    }
    if (spec.byLength) s_length = spec.length;
    else s_count = spec.count;
    ctx.doc.setSelection(made);  // the new points (or pieces), ready for the next command
    char buf[64];
    std::snprintf(buf, sizeof buf, m_segments ? "%zu curves made." : "%zu points added.", made.size());
    return {Step::State::Done, {}, buf};
}

Step DivideCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Text && option(in.text)) return cont();
        if (in.kind != Input::Kind::Enter) return cont("Select curves in a viewport, then press Enter.");
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
        if (m_curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
        m_stage = Stage::Value;
        return cont();
    }
    if (in.kind == Input::Kind::Enter) return make(ctx, m_spec);  // the value shown in <>
    if (in.kind == Input::Kind::Text) {
        if (option(in.text)) return cont();
        if (auto n = parseNumber(in.text)) {
            DivideSpec spec = m_spec;
            if (spec.byLength) {
                spec.length = *n;
            } else {
                if (std::abs(*n - std::round(*n)) > 1e-9) return cont("The number of segments must be a whole number.");
                spec.count = int(std::round(*n));
            }
            return make(ctx, spec);
        }
        return cont("Unknown input: \"" + in.text + "\"");
    }
    return cont("Type a number, or press Enter.");
}

Preview DivideCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage != Stage::Value) return pv;
    std::string why;
    for (const ON_Curve* c : curves(ctx))
        for (double t : divideCurve(*c, m_segments ? DivideSpec{m_spec.byLength, m_spec.count, m_spec.length, true} : m_spec,
                                    ctx.doc.absoluteTolerance(), why))
            pv.shapes.push_back({c->PointAt(t)});  // drawn as points
    return pv;
}

}  // namespace dn
