// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TweenCurvesCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/PointInput.h"

namespace dn {

namespace {

int s_count = 1, s_samples = 10;
TweenMatch s_match = TweenMatch::Auto;

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const char* matchName(TweenMatch m)
{
    return m == TweenMatch::Auto ? "Auto" : m == TweenMatch::None ? "None" : m == TweenMatch::Refit ? "Refit" : "SamplePoints";
}
TweenMatch next(TweenMatch m)
{
    return m == TweenMatch::Auto ? TweenMatch::None : m == TweenMatch::None ? TweenMatch::Refit
                                                    : m == TweenMatch::Refit ? TweenMatch::SamplePoints : TweenMatch::Auto;
}

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

TweenCurvesCommand::TweenCurvesCommand() : m_count(s_count), m_samples(s_samples), m_match(s_match) {}

Prompt TweenCurvesCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Number) {
        p.text = m_asking == 1 ? "Number of curves between <" + std::to_string(m_count) + ">"
                               : "Number of sample points <" + std::to_string(m_samples) + ">";
        return p;
    }
    if (m_stage == Stage::Confirm) p.text = "Press Enter to make the curves";
    else {
        p.text = m_stage == Stage::First ? "Select the start curve" : "Select the end curve";
        p.pickCurve = true;
    }
    p.options = {{"Number", std::to_string(m_count)}, {"MatchMethod", matchName(m_match)}};
    if (m_match == TweenMatch::SamplePoints || m_match == TweenMatch::Auto) p.options.push_back({"SampleNumber", std::to_string(m_samples)});
    return p;
}

Step TweenCurvesCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

std::string TweenCurvesCommand::refresh(const CommandContext& ctx)
{
    m_result = {};
    const ON_Curve *a = curveOf(ctx, m_a), *b = curveOf(ctx, m_b);
    if (!a || !b) return "The curves are gone.";
    m_result = tweenCurves(*a, *b, m_count, m_match, m_samples, ctx.doc.absoluteTolerance());
    return m_result.why;
}

Step TweenCurvesCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Number) {
            m_stage = m_back;
            return cont(prompt());
        }
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Number) {
        if (in.kind == Input::Kind::Enter) {
            m_stage = m_back;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        const int lo = m_asking == 1 ? 1 : 2;
        if (!v || std::floor(*v) != *v || *v < lo || *v > 1000)
            return cont(prompt(), m_asking == 1 ? "The number of curves is a whole number from 1." : "The number of sample points is a whole number from 2.");
        (m_asking == 1 ? m_count : m_samples) = int(*v);
        m_stage = m_back;
        return cont(prompt(), m_stage == Stage::Confirm ? refresh(ctx) : std::string());
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "number")) {
            m_back = m_stage, m_stage = Stage::Number, m_asking = 1;
            return cont(prompt());
        }
        if (isOption(in.text, "samplenumber")) {
            m_back = m_stage, m_stage = Stage::Number, m_asking = 2;
            return cont(prompt());
        }
        if (isOption(in.text, "matchmethod")) {
            m_match = next(m_match);
            return cont(prompt(), m_stage == Stage::Confirm ? refresh(ctx) : std::string());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (m_stage == Stage::Confirm) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Press Enter to make the curves, or change the options.");
        const std::string why = refresh(ctx);
        if (m_result.curves.empty()) return cont(prompt(), why.empty() ? "The curves could not be made." : why);
        s_count = m_count, s_samples = m_samples, s_match = m_match;
        const Object* first = ctx.doc.find(m_a);
        const int layer = first->layer;
        const ON_Plane frame = first->frame;
        std::vector<ObjectId> made;
        for (const auto& c : m_result.curves) made.push_back(ctx.doc.add(*c, layer, &frame));
        ctx.doc.setSelection(made);
        std::string said = std::to_string(made.size()) + (made.size() == 1 ? " curve made." : " curves made.");
        if (m_result.sampled) said += " The two curves are built differently: matched by length, cut at their corners.";
        return {Step::State::Done, {}, said};
    }
    if (in.kind == Input::Kind::Enter) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, {}};
    }
    if (in.kind != Input::Kind::Curve || !curveOf(ctx, in.object)) return cont(prompt(), "Click a curve.");
    if (m_stage == Stage::First) {
        m_a = in.object;
        m_stage = Stage::Second;
        ctx.doc.setSelection({m_a});
        return cont(prompt());
    }
    if (in.object == m_a) return cont(prompt(), "Pick another curve.");
    m_b = in.object;
    const std::string why = refresh(ctx);
    if (m_result.curves.empty()) {
        m_b = 0;
        return cont(prompt(), why.empty() ? "The curves could not be made." : why);
    }
    ctx.doc.setSelection({m_a, m_b});
    m_stage = Stage::Confirm;
    return cont(prompt());
}

Preview TweenCurvesCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage != Stage::Confirm && !(m_stage == Stage::Number && m_back == Stage::Confirm)) return pv;
    pv.highlight = true;
    for (const auto& c : m_result.curves) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
    return pv;
}

}  // namespace dn
