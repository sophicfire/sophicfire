// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ConvertCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/PointInput.h"

namespace dn {

namespace {

// As last time curves were converted (kept only then).
ConvertOptions s_options;
bool s_delete = true;

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::vector<ObjectId> selectedCurves(const CommandContext& ctx)
{
    std::vector<ObjectId> out;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) out.push_back(id);
    return out;
}

std::string counts(int lines, int arcs)
{
    std::string s = std::to_string(lines) + (lines == 1 ? " line" : " lines");
    if (arcs) s += ", " + std::to_string(arcs) + (arcs == 1 ? " arc" : " arcs");
    return s;
}

}  // namespace

ConvertCommand::ConvertCommand(bool arcs) : m_toArcs(arcs), m_o(s_options), m_delete(s_delete)
{
    if (arcs) m_o.arcs = true, m_outputForRun = true;
}

Prompt ConvertCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Number) {
        const char* what[] = {"", "Tolerance", "Angle tolerance in degrees (0: no limit)", "Shortest segment (0: no limit)",
                              "Longest segment (0: no limit)"};
        const double now[] = {0, m_o.tolerance, m_o.angle * 180 / ON_PI, m_o.minLength, m_o.maxLength};
        p.text = std::string(what[m_asking]) + " <" + number(now[m_asking]) + ">";
        return p;
    }
    if (m_stage == Stage::Select) {
        p.text = "Select curves to convert. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = "Press Enter to convert";
    p.options = {{"Output", m_o.arcs ? "Arcs" : "Lines"}, {"Tolerance", number(m_o.tolerance)}};
    if (!m_o.arcs) p.options.push_back({"AngleTolerance", number(m_o.angle * 180 / ON_PI)});
    p.options.push_back({"MinLength", number(m_o.minLength)});
    p.options.push_back({"MaxLength", number(m_o.maxLength)});
    p.options.push_back({"SimplifyInput", m_o.simplifyInput ? "Yes" : "No"});
    p.options.push_back({"DeleteInput", m_delete ? "Yes" : "No"});
    return p;
}

std::string ConvertCommand::refresh(const CommandContext& ctx)
{
    m_results.clear();
    int lines = 0, arcs = 0;
    double dev = 0;
    for (ObjectId id : m_curves) {
        const Object* o = ctx.doc.find(id);
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) continue;
        ConvertResult r = convertCurve(*c, m_o, ctx.doc.absoluteTolerance());
        if (!r.curve) return r.why;
        lines += r.lines, arcs += r.arcs, dev = std::max(dev, r.deviation);
        m_results.push_back(std::move(r.curve));
    }
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.2g", dev);
    return counts(lines, arcs) + " (largest deviation " + buf + ").";
}

Step ConvertCommand::start(CommandContext& ctx, const std::string& args)
{
    // The menu items and the Curve Tools button: "Curve to polyline", "Curve to arcs" set the output for this run.
    std::string a = args;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (a.find("arcs") != std::string::npos) m_o.arcs = true, m_outputForRun = true;
    else if (a.find("polyline") != std::string::npos || a.find("lines") != std::string::npos) m_o.arcs = false, m_outputForRun = true;
    m_curves = selectedCurves(ctx);
    if (m_curves.empty()) return cont(prompt());
    m_stage = Stage::Confirm;
    return cont(prompt(), refresh(ctx));
}

Step ConvertCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Number) {
            m_stage = Stage::Confirm;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Select) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select curves, then press Enter.");
        m_curves = selectedCurves(ctx);
        if (m_curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
        m_stage = Stage::Confirm;
        return cont(prompt(), refresh(ctx));
    }
    if (m_stage == Stage::Number) {
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Confirm;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || *v < 0 || (m_asking == 1 && !(*v > 0)))
            return cont(prompt(), m_asking == 1 ? "The tolerance is a number greater than 0." : "Give a number from 0.");
        if (m_asking == 1) m_o.tolerance = *v;
        else if (m_asking == 2) m_o.angle = *v * ON_PI / 180;
        else if (m_asking == 3) m_o.minLength = *v;
        else m_o.maxLength = *v;
        m_stage = Stage::Confirm;
        return cont(prompt(), refresh(ctx));
    }
    if (in.kind == Input::Kind::Text) {
        const struct {
            const char* name;
            int ask;
        } numbers[] = {{"tolerance", 1}, {"angletolerance", 2}, {"minlength", 3}, {"maxlength", 4}};
        for (const auto& n : numbers)
            if (isOption(in.text, n.name) && !(n.ask == 1 && isOption(in.text, "angletolerance"))) {
                m_asking = n.ask;
                m_stage = Stage::Number;
                return cont(prompt());
            }
        if (isOption(in.text, "output")) m_o.arcs = !m_o.arcs;
        else if (isOption(in.text, "simplifyinput")) m_o.simplifyInput = !m_o.simplifyInput;
        else if (isOption(in.text, "deleteinput")) m_delete = !m_delete;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(), refresh(ctx));
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Press Enter to convert, or change the options.");
    const std::string said = refresh(ctx);
    if (m_results.size() != m_curves.size()) return cont(prompt(), said);
    const bool before = s_options.arcs;
    s_options = m_o;
    if (m_outputForRun) s_options.arcs = before;  // a button's or menu item's output is for that run; Convert keeps its own
    s_delete = m_delete;
    std::vector<ObjectId> made;
    for (size_t i = 0; i < m_curves.size(); ++i) {
        if (m_delete) {
            ctx.doc.replace(m_curves[i], *m_results[i]);
            made.push_back(m_curves[i]);
        } else {
            const Object* o = ctx.doc.find(m_curves[i]);
            const ON_Plane frame = o->frame;
            made.push_back(ctx.doc.add(*m_results[i], o->layer, &frame));
        }
    }
    ctx.doc.setSelection(made);
    const size_t n = m_curves.size();
    return {Step::State::Done, {}, std::to_string(n) + (n == 1 ? " curve converted: " : " curves converted: ") + said};
}

Preview ConvertCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage == Stage::Select) return pv;
    pv.highlight = true;
    for (const auto& c : m_results) {
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
        // The joints between segments.
        if (const auto* pc = ON_PolyCurve::Cast(c.get()))
            for (int i = 0; i < pc->Count(); ++i) pv.dots.push_back(pc->SegmentCurve(i)->PointAtStart());
        else if (const auto* pl = ON_PolylineCurve::Cast(c.get()))
            for (int i = 0; i < pl->PointCount(); ++i) pv.dots.push_back(pl->m_pline[i]);
    }
    pv.quiet = m_curves;
    return pv;
}

Step SimplifyCrvCommand::start(CommandContext& ctx, const std::string&)
{
    if (!selectedCurves(ctx).empty()) return run(ctx);
    Prompt p;
    p.text = "Select curves to simplify. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step SimplifyCrvCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) {
        Prompt p;
        p.text = "Select curves to simplify. Press Enter when done";
        p.selectObjects = true;
        return cont(p, "Select curves, then press Enter.");
    }
    return run(ctx);
}

Step SimplifyCrvCommand::run(CommandContext& ctx)
{
    const auto ids = selectedCurves(ctx);
    if (ids.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
    int changed = 0, lines = 0, arcs = 0;
    for (ObjectId id : ids) {
        const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
        SimplifyResult r = simplifyCurve(*c, ctx.doc.absoluteTolerance());
        if (!r.curve) continue;
        ctx.doc.replace(id, *r.curve);
        ++changed, lines += r.lines, arcs += r.arcs;
    }
    if (!changed) return {Step::State::Cancelled, {}, "Nothing to simplify."};
    return {Step::State::Done, {},
            std::to_string(changed) + (changed == 1 ? " curve simplified: " : " curves simplified: ") + counts(lines, arcs) + "."};
}

}  // namespace dn
