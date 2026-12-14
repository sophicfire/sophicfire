// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "HatchCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>

#include "core/Hatch.h"

namespace dn {

namespace {

// The last choices, kept while the program runs (docs/commands/hatch.md, item 6).
struct Choice {
    std::string pattern = "Hatch1";
    double scale = 0;     // 0: not chosen yet (see defaultScale)
    double rotation = 0;  // degrees
};
Choice& last()
{
    static Choice c;
    return c;
}

// The standard patterns are drawn to inches (Hatch1's lines 0.125 apart): until a scale is chosen, one inch in the
// model's units, so they come out the same size on paper in any unit (about 3 mm apart in a millimetre model).
double defaultScale(const Document& doc)
{
    const double perInch = ON::UnitScale(ON::LengthUnitSystem::Inches, doc.units());
    return perInch > 0 && std::isfinite(perInch) ? perInch : 1.0;
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::string patternName(const ON_HatchPattern& p)
{
    const ON_String s(p.Name());
    return s.Array() ? std::string(s.Array()) : std::string();
}

std::vector<std::string> patternNames()
{
    std::vector<std::string> out;
    for (const ON_HatchPattern& p : standardHatchPatterns()) out.push_back(patternName(p));
    return out;
}

std::optional<double> parseNumber(const std::string& t)
{
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::vector<const ON_Curve*> selectedCurves(const CommandContext& ctx)
{
    std::vector<const ON_Curve*> out;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) out.push_back(c);
    return out;
}

}  // namespace

Prompt HatchCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select closed planar curves to hatch. Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::Options:
        p.text = "Hatch (Enter to fill)";
        p.options = {{"Pattern", last().pattern}, {"Scale", number(last().scale)}, {"Rotation", number(last().rotation)}};
        break;
    case Stage::Pattern:
        p.text = "Pattern";
        for (const std::string& n : patternNames()) p.options.push_back({n, {}});
        break;
    case Stage::Scale: p.text = "Pattern scale <" + number(last().scale) + ">"; break;
    case Stage::Rotation: p.text = "Pattern rotation in degrees <" + number(last().rotation) + ">"; break;
    }
    return p;
}

Step HatchCommand::start(CommandContext& ctx, const std::string&)
{
    if (last().scale <= 0) last().scale = defaultScale(ctx.doc);
    if (!selectedCurves(ctx).empty()) m_stage = Stage::Options;
    return {Step::State::Continue, prompt(), {}};
}

Step HatchCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Select:
        if (in.kind == Input::Kind::Enter) {
            if (selectedCurves(ctx).empty()) return {Step::State::Cancelled, {}, "No curves selected."};
            m_stage = Stage::Options;
            return {Step::State::Continue, prompt(), {}};
        }
        return {Step::State::Continue, prompt(), "Select closed curves in a viewport, then press Enter."};
    case Stage::Options: {
        if (in.kind == Input::Kind::Enter) return make(ctx);
        const std::string t = lower(in.text);
        if (t == "pattern") m_stage = Stage::Pattern;
        else if (t == "scale") m_stage = Stage::Scale;
        else if (t == "rotation") m_stage = Stage::Rotation;
        else {
            // A pattern's name typed straight away chooses it.
            for (const std::string& n : patternNames())
                if (lower(n) == t) {
                    last().pattern = n;
                    return {Step::State::Continue, prompt(), {}};
                }
            return {Step::State::Continue, prompt(), "Choose an option, or press Enter to fill."};
        }
        return {Step::State::Continue, prompt(), {}};
    }
    case Stage::Pattern: {
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Options;
            return {Step::State::Continue, prompt(), {}};
        }
        for (const std::string& n : patternNames())
            if (lower(n) == lower(in.text)) {
                last().pattern = n;
                m_stage = Stage::Options;
                return {Step::State::Continue, prompt(), {}};
            }
        return {Step::State::Continue, prompt(), "No pattern by that name."};
    }
    case Stage::Scale:
    case Stage::Rotation: {
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Options;
            return {Step::State::Continue, prompt(), {}};
        }
        const auto v = parseNumber(in.text);
        if (!v) return {Step::State::Continue, prompt(), "Type a number."};
        if (m_stage == Stage::Scale) {
            if (*v <= 0) return {Step::State::Continue, prompt(), "The scale must be more than 0."};
            last().scale = *v;
        } else {
            last().rotation = *v;
        }
        m_stage = Stage::Options;
        return {Step::State::Continue, prompt(), {}};
    }
    }
    return {Step::State::Cancelled, {}, {}};
}

Step HatchCommand::make(CommandContext& ctx)
{
    const auto curves = selectedCurves(ctx);
    const int pattern = ctx.doc.hatchPatternIndex(std::wstring(last().pattern.begin(), last().pattern.end()));
    int skipped = 0;
    auto hatches = makeHatches(curves, ctx.cplane, std::max(0, pattern), last().rotation * ON_PI / 180, last().scale,
                               ctx.doc.absoluteTolerance(), &skipped);
    const int notCurves = int(ctx.doc.selected().size() - curves.size());
    std::vector<ObjectId> ids;
    for (const auto& h : hatches)
        if (ObjectId id = ctx.doc.add(*h)) ids.push_back(id);
    ctx.doc.clearSelection();
    if (!ids.empty()) ctx.doc.setSelection(ids);
    std::string msg = ids.empty() ? "No hatch made." : std::to_string(ids.size()) + (ids.size() == 1 ? " hatch made." : " hatches made.");
    if (skipped) msg += " " + std::to_string(skipped) + (skipped == 1 ? " curve is" : " curves are") + " not closed and planar.";
    if (notCurves > 0) msg += " Only curves can be hatched.";
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
