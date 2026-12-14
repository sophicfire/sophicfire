// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurvatureGraphCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <sstream>
#include <vector>

#include "core/CurvatureGraph.h"
#include "core/PointInput.h"

namespace dn {

namespace {

const char* const kSurface[3] = {"Both", "U", "V"};

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    std::ostringstream s;
    s << v;
    return s.str();
}

CombOptions combOptions(const Document& doc)
{
    CombOptions o;
    o.density = doc.curvatureGraphStyle().density;
    o.surface = doc.curvatureGraphStyle().surface;
    return o;
}

}  // namespace

Prompt CurvatureGraphCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    if (m_ask == Ask::Scale) {
        p.text = "Scale, in percent";
        return p;
    }
    if (m_ask == Ask::Density) {
        p.text = "Density, 1 to 10";
        return p;
    }
    const auto& st = ctx.doc.curvatureGraphStyle();
    p.text = "Select curves, surfaces and polysurfaces for the curvature graph. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"Scale", number(st.scale)}, {"Density", std::to_string(st.density)}, {"Hair", st.hair ? "Yes" : "No"}, {"Surface", kSurface[st.surface]}};
    return p;
}

Step CurvatureGraphCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return turnOn(ctx);
    return cont(prompt(ctx));
}

Step CurvatureGraphCommand::input(CommandContext& ctx, const Input& in)
{
    Document::CurvatureGraphStyle st = ctx.doc.curvatureGraphStyle();
    if (m_ask != Ask::Objects) {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            m_ask = Ask::Objects;
            return cont(prompt(ctx));
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (m_ask == Ask::Scale) {
            if (!v || !(*v > 0) || !std::isfinite(*v)) return cont(prompt(ctx), "The scale must be a number above 0.");
            st.scale = *v;
        } else {
            if (!v || *v < 1 || *v > 10) return cont(prompt(ctx), "The density must be from 1 to 10.");
            st.density = int(std::lround(*v));
        }
        ctx.doc.setCurvatureGraphStyle(st);
        m_ask = Ask::Objects;
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "scale")) m_ask = Ask::Scale;
        else if (isOption(in.text, "density")) m_ask = Ask::Density;
        else if (isOption(in.text, "hair")) {
            st.hair = !st.hair;
            ctx.doc.setCurvatureGraphStyle(st);
        } else if (isOption(in.text, "surface")) {
            st.surface = (st.surface + 1) % 3;
            ctx.doc.setCurvatureGraphStyle(st);
        } else {
            return cont(prompt(ctx), "Unknown input: \"" + in.text + "\"");
        }
        return cont(prompt(ctx));
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Select objects in a viewport, then press Enter.");
    if (ctx.doc.selected().empty())  // only the options were changed
        return {ctx.doc.objectsWithCurvatureGraph().empty() ? Step::State::Cancelled : Step::State::Done, {}, {}};
    return turnOn(ctx);
}

Step CurvatureGraphCommand::turnOn(CommandContext& ctx)
{
    if (ctx.doc.objectsWithCurvatureGraph().empty()) ctx.doc.setCurvatureGraphFactor(0);
    size_t on = 0, skipped = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (o && (ON_Curve::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get()))) {
            ctx.doc.setCurvatureGraph(id, true);
            ++on;
        } else {
            ++skipped;
        }
    }
    ctx.doc.clearSelection();
    const CombOptions options = combOptions(ctx.doc);
    bool thinned = false;
    std::vector<std::shared_ptr<const ON_Geometry>> shown;
    for (ObjectId id : ctx.doc.objectsWithCurvatureGraph()) {
        const Object* o = ctx.doc.find(id);
        shown.push_back(o->geometry);
        if (const auto combs = cachedCombs(o->geometry, options)) thinned = thinned || combs->linesShown < combs->lines;
    }
    if (ctx.doc.curvatureGraphFactor() == 0) ctx.doc.setCurvatureGraphFactor(autoCombFactor(shown, options));
    std::string msg = "Curvature graph on for " + std::to_string(on) + (on == 1 ? " object." : " objects.");
    if (skipped) msg += " " + std::to_string(skipped) + (skipped == 1 ? " object" : " objects") + " skipped: not a curve or surface.";
    if (thinned) msg += " Dense surfaces show " + std::to_string(kMaxCombLinesPerObject) + " lines each.";
    return {on ? Step::State::Done : Step::State::Cancelled, {}, msg};
}

Step CurvatureGraphOffCommand::start(CommandContext& ctx, const std::string&)
{
    const size_t n = ctx.doc.objectsWithCurvatureGraph().size();  // card 39M2a: said, so the answer is not empty
    ctx.doc.allCurvatureGraphOff();
    return {Step::State::Done, {}, n ? "Curvature graph off on " + std::to_string(n) + (n == 1 ? " object." : " objects.")
                                     : std::string("No object had its curvature graph on.")};
}

}  // namespace dn
