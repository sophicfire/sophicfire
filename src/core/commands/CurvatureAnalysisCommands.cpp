// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurvatureAnalysisCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <vector>

#include "core/CurvatureAnalysis.h"
#include "core/PointInput.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string rangeText(const Document& doc)
{
    char buf[160];
    std::snprintf(buf, sizeof buf, "%s from %.6g to %.6g%s.", curvatureStyleName(CurvatureStyle(doc.curvatureAnalysisStyle())), doc.curvatureRangeMin(),
                  doc.curvatureRangeMax(), doc.curvatureRangeTyped() ? "" : " (automatic)");
    return buf;
}

}  // namespace

std::string refreshCurvatureRange(Document& doc)
{
    if (!doc.curvatureRangeTyped()) {
        std::vector<std::shared_ptr<const ON_Geometry>> shown;
        for (ObjectId id : doc.objectsWithCurvatureAnalysis()) shown.push_back(doc.find(id)->geometry);
        double lo = 0, hi = 0;
        if (autoCurvatureRange(shown, CurvatureStyle(doc.curvatureAnalysisStyle()), lo, hi)) doc.setCurvatureRange(lo, hi, false);
    }
    return rangeText(doc);
}

Prompt CurvatureAnalysisCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    if (m_ask == Ask::Min) {
        p.text = "Smallest value of the range";
        return p;
    }
    if (m_ask == Ask::Max) {
        p.text = "Largest value of the range";
        return p;
    }
    p.text = "Select surfaces and polysurfaces for curvature colours. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"Style", curvatureStyleName(CurvatureStyle(ctx.doc.curvatureAnalysisStyle()))}, {"AutoRange", ""}, {"Range", ""}};
    return p;
}

Step CurvatureAnalysisCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return turnOn(ctx);
    return cont(prompt(ctx));
}

Step CurvatureAnalysisCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_ask != Ask::Objects) {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            m_ask = Ask::Objects;
            return cont(prompt(ctx));
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v) return cont(prompt(ctx), "Type a number.");
        if (m_ask == Ask::Min) {
            m_min = *v;
            m_ask = Ask::Max;
            return cont(prompt(ctx));
        }
        if (!(*v > m_min)) return cont(prompt(ctx), "The largest value must be above the smallest.");
        ctx.doc.setCurvatureRange(m_min, *v, true);
        m_ask = Ask::Objects;
        return cont(prompt(ctx), rangeText(ctx.doc));
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "style")) {
            ctx.doc.setCurvatureAnalysisStyle((ctx.doc.curvatureAnalysisStyle() + 1) % 4);
            return cont(prompt(ctx), refreshCurvatureRange(ctx.doc));
        }
        if (isOption(in.text, "autorange")) {
            ctx.doc.setCurvatureRange(ctx.doc.curvatureRangeMin(), ctx.doc.curvatureRangeMax(), false);
            return cont(prompt(ctx), refreshCurvatureRange(ctx.doc));
        }
        if (isOption(in.text, "range")) {
            m_ask = Ask::Min;
            return cont(prompt(ctx));
        }
        return cont(prompt(ctx), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Select objects in a viewport, then press Enter.");
    if (ctx.doc.selected().empty())  // only the options were changed
        return {ctx.doc.anyCurvatureAnalysis() ? Step::State::Done : Step::State::Cancelled, {}, {}};
    return turnOn(ctx);
}

Step CurvatureAnalysisCommand::turnOn(CommandContext& ctx)
{
    size_t on = 0, skipped = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (o && ON_Brep::Cast(o->geometry.get())) {
            ctx.doc.setCurvatureAnalysis(id, true);
            ++on;
        } else {
            ++skipped;
        }
    }
    ctx.doc.clearSelection();
    std::string msg = "Curvature colours on for " + std::to_string(on) + (on == 1 ? " object." : " objects.");
    if (skipped) msg += " " + std::to_string(skipped) + (skipped == 1 ? " object" : " objects") + " skipped: not a surface or polysurface.";
    if (on) msg += " " + refreshCurvatureRange(ctx.doc);
    return {on ? Step::State::Done : Step::State::Cancelled, {}, msg};
}

Step CurvatureAnalysisOffCommand::start(CommandContext& ctx, const std::string&)
{
    const size_t n = ctx.doc.objectsWithCurvatureAnalysis().size();  // card 39M2a: said, so the answer is not empty
    ctx.doc.allCurvatureAnalysisOff();
    return {Step::State::Done, {}, n ? "Curvature colours off on " + std::to_string(n) + (n == 1 ? " object." : " objects.")
                                     : std::string("No object had curvature colours on.")};
}

}  // namespace dn
