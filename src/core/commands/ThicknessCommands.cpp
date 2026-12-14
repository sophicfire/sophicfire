// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ThicknessCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>

#include "core/Document.h"
#include "core/PointInput.h"
#include "core/Thickness.h"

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

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

struct Kept {
    double lo = 1, hi = 5;
};
Kept& kept()
{
    static Kept k;
    return k;
}

bool closed(const ON_Geometry* g)
{
    if (const auto* b = ON_Brep::Cast(g)) return b->IsSolid();
    if (const auto* m = ON_Mesh::Cast(g)) return m->IsClosed();
    return false;
}

}  // namespace

Prompt ThicknessAnalysisCommand::prompt() const
{
    Prompt p;
    if (m_ask == Ask::Min) {
        p.text = "Thickness below which faces are red";
        return p;
    }
    if (m_ask == Ask::Max) {
        p.text = "Thickness above which faces are blue";
        return p;
    }
    p.text = "Select closed polysurfaces or meshes for thickness colours. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"Min", num(m_min)}, {"Max", num(m_max)}, {"AutoRange", m_auto ? "Yes" : "No"}};
    return p;
}

Step ThicknessAnalysisCommand::start(CommandContext& ctx, const std::string&)
{
    m_min = kept().lo;
    m_max = kept().hi;
    if (!ctx.doc.selected().empty()) return turnOn(ctx);
    return cont(prompt());
}

std::string ThicknessAnalysisCommand::summary(const CommandContext& ctx) const
{
    std::vector<std::shared_ptr<const ON_Geometry>> shown;
    for (ObjectId id : ctx.doc.objectsWithThicknessAnalysis()) shown.push_back(ctx.doc.find(id)->geometry);
    const ThicknessSummary s = summarizeThickness(shown, m_min);
    if (!s.any) return {};
    char share[32];
    std::snprintf(share, sizeof share, "%.0f", 100 * s.thinShare);
    return "Thickness from " + lengthText(ctx.doc, s.thinnest, 2) + " to " + lengthText(ctx.doc, s.thickest, 2) + "; " + share +
           " % of the surface thinner than " + num(m_min) + ". Red below " + num(m_min) + ", blue above " + num(m_max) +
           ". (Measured straight into the object from each point: less than the true wall in sharp inside corners.)";
}

Step ThicknessAnalysisCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_ask != Ask::Objects) {
        const Ask was = m_ask;
        m_ask = Ask::Objects;
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || *v < 0) return cont(prompt(), "Type a thickness, 0 or more.");
        (was == Ask::Min ? m_min : m_max) = *v;
        if (m_max < m_min) std::swap(m_min, m_max);
        m_auto = false;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "min")) m_ask = Ask::Min;
        else if (isOption(in.text, "max")) m_ask = Ask::Max;
        else if (isOption(in.text, "autorange")) m_auto = !m_auto;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
    if (ctx.doc.selected().empty()) {  // only the options changed: the colours shown follow them
        if (!ctx.doc.anyThicknessAnalysis()) return {Step::State::Cancelled, {}, {}};
        return turnOn(ctx);
    }
    return turnOn(ctx);
}

Step ThicknessAnalysisCommand::turnOn(CommandContext& ctx)
{
    size_t on = 0, open = 0, other = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        const ON_Geometry* g = o ? o->geometry.get() : nullptr;
        if (!g || !(ON_Brep::Cast(g) || ON_Mesh::Cast(g))) ++other;
        else if (!closed(g)) ++open;
        else {
            ctx.doc.setThicknessAnalysis(id, true);
            ++on;
        }
    }
    ctx.doc.clearSelection();
    if (m_auto) {
        std::vector<std::shared_ptr<const ON_Geometry>> shown;
        for (ObjectId id : ctx.doc.objectsWithThicknessAnalysis()) shown.push_back(ctx.doc.find(id)->geometry);
        const ThicknessSummary s = summarizeThickness(shown, 0);
        if (s.any) m_min = s.thinnest, m_max = std::max(s.thickest, s.thinnest * 1.001 + 1e-9);
    }
    ctx.doc.setThicknessRange(m_min, m_max);
    kept() = {m_min, m_max};
    std::string msg;
    if (on) msg = "Thickness colours on for " + std::to_string(on) + (on == 1 ? " object. " : " objects. ");
    if (open) msg += std::to_string(open) + (open == 1 ? " object" : " objects") + " skipped: not closed, no thickness. ";
    if (other) msg += std::to_string(other) + (other == 1 ? " object" : " objects") + " skipped: not a polysurface or mesh. ";
    msg += summary(ctx);
    const bool shown = ctx.doc.anyThicknessAnalysis();
    return {shown ? Step::State::Done : Step::State::Cancelled, {}, msg};
}

Step ThicknessAnalysisOffCommand::start(CommandContext& ctx, const std::string&)
{
    const size_t n = ctx.doc.objectsWithThicknessAnalysis().size();  // card 39M2a: said, so the answer is not empty
    ctx.doc.allThicknessAnalysisOff();
    return {Step::State::Done, {}, n ? "Thickness colours off on " + std::to_string(n) + (n == 1 ? " object." : " objects.")
                                     : std::string("No object had thickness colours on.")};
}

}  // namespace dn
