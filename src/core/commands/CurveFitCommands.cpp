// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveFitCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/CurvatureGraph.h"
#include "core/CurveFit.h"
#include "core/PointInput.h"

namespace dn {

namespace {

// As last time (kept when curves were changed). Tolerance 0: the document's (FitCrv).
struct Remembered {
    double tol;
    int degree = 3, keep = 1;
    bool del = true;
};
Remembered s_fit{0}, s_fair{0.01};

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

const char* keepName(int k) { return k == 0 ? "Position" : k == 1 ? "Tangency" : "Curvature"; }

}  // namespace

CurveFitCommand::CurveFitCommand(bool fair) : m_fair(fair)
{
    const Remembered& r = fair ? s_fair : s_fit;
    m_tol = r.tol, m_degree = r.degree, m_keep = r.keep, m_delete = r.del;
}

Prompt CurveFitCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Number) {
        p.text = m_asking == 1 ? std::string(m_fair ? "Move at most" : "Tolerance") + " <" + number(m_tol) + ">"
                               : "Degree <" + std::to_string(m_degree) + ">";
        return p;
    }
    if (m_stage == Stage::Select) {
        p.text = m_fair ? "Select curves to fair. Press Enter when done" : "Select curves to refit. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = m_fair ? "Press Enter to fair" : "Press Enter to refit";
    p.options = {{"Tolerance", number(m_tol)}};
    if (m_fair) p.options.push_back({"KeepEnds", keepName(m_keep)});
    else p.options.push_back({"Degree", std::to_string(m_degree)});
    p.options.push_back({"DeleteInput", m_delete ? "Yes" : "No"});
    return p;
}

std::string CurveFitCommand::refresh(const CommandContext& ctx)
{
    m_results.clear();
    m_done.clear();
    const double docTol = ctx.doc.absoluteTolerance();
    int before = 0, after = 0, flips0 = 0, flips1 = 0, skipped = 0;
    double dev = 0;
    std::string why;
    for (ObjectId id : m_curves) {
        const Object* o = ctx.doc.find(id);
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) continue;
        if (m_fair) {
            FairResult r = fairCurve(*c, m_tol, m_keep, docTol);
            if (!r.curve) {
                ++skipped, why = r.why;
                continue;
            }
            flips0 += r.flipsBefore, flips1 += r.flipsAfter, dev = std::max(dev, r.moved);
            m_results.push_back(std::move(r.curve));
        } else {
            FitResult r = refitToTolerance(*c, m_tol, m_degree, docTol);
            if (!r.curve) {
                ++skipped, why = r.why;
                continue;
            }
            before += r.before, after += r.after, dev = std::max(dev, r.deviation);
            m_results.push_back(std::move(r.curve));
        }
        m_done.push_back(id);
    }
    char d[32];
    std::snprintf(d, sizeof d, "%.2g", dev);
    const size_t n = m_done.size();
    std::string msg;
    if (n) {
        msg = std::to_string(n) + (n == 1 ? " curve: " : " curves: ");
        if (m_fair)
            msg += "curvature now changes direction " + std::to_string(flips1) + (flips1 == 1 ? " time" : " times") + " (was " +
                   std::to_string(flips0) + "); moved at most " + d + ".";
        else msg += std::to_string(before) + " control points -> " + std::to_string(after) + " (largest deviation " + d + ").";
    }
    if (skipped) msg += (msg.empty() ? "" : " ") + std::to_string(skipped) + (skipped == 1 ? " curve left: " : " curves left: ") + why + ".";
    return msg;
}

Step CurveFitCommand::start(CommandContext& ctx, const std::string&)
{
    if (m_tol <= 0) m_tol = ctx.doc.absoluteTolerance();
    m_curves = selectedCurves(ctx);
    if (m_curves.empty()) return cont(prompt());
    m_stage = Stage::Confirm;
    return cont(prompt(), refresh(ctx));
}

Step CurveFitCommand::input(CommandContext& ctx, const Input& in)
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
        if (m_asking == 1) {
            if (!v || !(*v > 0)) return cont(prompt(), "The tolerance is a number greater than 0.");
            m_tol = *v;
        } else {
            if (!v || *v != std::floor(*v) || *v < 1 || *v > 11) return cont(prompt(), "The degree is a whole number from 1 to 11.");
            m_degree = int(*v);
        }
        m_stage = Stage::Confirm;
        return cont(prompt(), refresh(ctx));
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "tolerance")) {
            m_asking = 1, m_stage = Stage::Number;
            return cont(prompt());
        }
        if (!m_fair && isOption(in.text, "degree")) {
            m_asking = 2, m_stage = Stage::Number;
            return cont(prompt());
        }
        if (m_fair && isOption(in.text, "keepends")) m_keep = (m_keep + 1) % 3;
        else if (isOption(in.text, "deleteinput")) m_delete = !m_delete;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(), refresh(ctx));
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), m_fair ? "Press Enter to fair, or change the options." : "Press Enter to refit, or change the options.");
    const std::string said = refresh(ctx);
    if (m_done.empty()) return {Step::State::Cancelled, {}, said};
    (m_fair ? s_fair : s_fit) = Remembered{m_fair || m_tol != ctx.doc.absoluteTolerance() ? m_tol : 0, m_degree, m_keep, m_delete};
    std::vector<ObjectId> made;
    for (size_t i = 0; i < m_done.size(); ++i) {
        if (m_delete) {
            ctx.doc.replace(m_done[i], *m_results[i]);
            made.push_back(m_done[i]);
        } else {
            const Object* o = ctx.doc.find(m_done[i]);
            const ON_Plane frame = o->frame;
            made.push_back(ctx.doc.add(*m_results[i], o->layer, &frame));
        }
    }
    ctx.doc.setSelection(made);
    return {Step::State::Done, {}, said};
}

Preview CurveFitCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage == Stage::Select) return pv;
    pv.highlight = true;
    pv.quiet = m_done;
    for (const auto& c : m_results) pv.curves.push_back(c);
    if (!m_fair) {
        for (const auto& c : m_results) {
            ON_NurbsCurve n;
            if (!c->GetNurbForm(n)) continue;
            PreviewPolyline hull;
            for (int i = 0; i < n.CVCount(); ++i) {
                ON_3dPoint p;
                n.GetCV(i, p);
                pv.dots.push_back(p);
                hull.push_back(p);
            }
            pv.guides.push_back(hull);
        }
        return pv;
    }
    // Fair: the curvature combs, as it was (thin grey) and as it would be (thin blue), at one scale.
    std::vector<std::shared_ptr<const ON_Geometry>> both;
    for (size_t i = 0; i < m_done.size(); ++i) {
        if (const Object* o = ctx.doc.find(m_done[i])) both.push_back(o->geometry);
        else both.push_back(m_results[i]);
        both.push_back(m_results[i]);
    }
    const CombOptions opt;
    const double scale = autoCombFactor(both, opt);
    if (scale <= 0) return pv;
    PreviewMarks before, after;
    before.color = ON_Color(120, 124, 132);
    after.color = ON_Color(31, 111, 235);
    before.width = after.width = 1.0f;
    for (size_t i = 0; i < both.size(); ++i) {
        PreviewMarks& m = i % 2 ? after : before;
        for (const CombRun& run : curvatureCombs(*both[i], opt).runs) {
            ON_3dPointArray tips;
            for (size_t k = 0; k < run.lineAt.size(); ++k) tips.Append(run.lineAt[k] + scale * run.lineTooth[k]);
            if (tips.Count() > 1) m.curves.push_back(std::make_shared<ON_PolylineCurve>(tips));
            for (size_t k = 0; k < run.at.size(); k += 2)
                m.curves.push_back(std::make_shared<ON_LineCurve>(run.at[k], run.at[k] + scale * run.tooth[k]));
        }
    }
    pv.marks.push_back(std::move(before));
    pv.marks.push_back(std::move(after));
    return pv;
}

}  // namespace dn
