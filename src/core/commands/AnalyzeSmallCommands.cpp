// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "AnalyzeSmallCommands.h"

#include "core/DrawPartials.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/Check.h"
#include "core/CurvatureAnalysis.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/Thickness.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

const ON_Color kEnd(230, 0, 140), kGap(220, 30, 30);

}  // namespace

// ---------------------------------------------------------------- ShowEnds

Prompt ShowEndsCommand::prompt() const
{
    Prompt p;
    if (!m_report) {
        p.text = "Select curves. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = "Press Enter when done";
    p.options = {{"Zoom", ""}};
    return p;
}

Step ShowEndsCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return show(ctx);
    return cont(prompt());
}

Step ShowEndsCommand::show(CommandContext& ctx)
{
    std::vector<const ON_Curve*> curves;
    m_ids.clear();
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) curves.push_back(c), m_ids.push_back(id);
    if (curves.empty()) return cont(prompt(), "Select curves.");
    // "Nearly meet": farther apart than the tolerance, nearer than 10 of the document's units.
    m_report = findCurveEnds(curves, ctx.doc.absoluteTolerance(), 10.0);
    m_zoom = -1;
    const CurveEndReport& r = *m_report;
    std::string msg = std::to_string(r.ends.size()) + (r.ends.size() == 1 ? " curve end" : " curve ends");
    if (r.gaps.empty()) msg += "; no ends nearly meet without meeting.";
    else {
        msg += "; " + std::to_string(r.gaps.size()) + (r.gaps.size() == 1 ? " pair nearly meets but does not (" : " pairs nearly meet but do not (");
        for (size_t i = 0; i < r.gaps.size() && i < 5; ++i) {
            if (i) msg += i + 1 == r.gaps.size() ? " and " : ", ";
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.3g", r.gaps[i].distance);
            msg += buf;
        }
        msg += r.gaps.size() > 5 ? ", ...) apart." : " apart).";
    }
    return cont(prompt(), msg);
}

Step ShowEndsCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (!m_report) return ctx.doc.selected().empty() ? Step{Step::State::Cancelled, {}, {}} : show(ctx);
        // ---- card draw_partials_finish (docs/commands/draw_partials_finish.md): the ends stay shown until ShowEndsOff.
        auto& kept = keptShowEnds();
        for (ObjectId id : m_ids)
            if (std::find(kept.begin(), kept.end(), id) == kept.end()) kept.push_back(id);
        return {Step::State::Done, {}, "The ends stay shown (ShowEndsOff turns them off)."};
    }
    if (in.kind == Input::Kind::Text && m_report && lowered(in.text) == "zoom") {
        if (m_report->gaps.empty()) return cont(prompt(), "Nothing to zoom to.");
        m_zoom = (m_zoom + 1) % int(m_report->gaps.size());
        const auto& g = m_report->gaps[size_t(m_zoom)];
        ON_BoundingBox box(g.a, g.a);
        box.Set(g.b, true);
        const double pad = std::max(5 * g.distance, 1e-3);
        box.m_min -= ON_3dVector(pad, pad, pad);
        box.m_max += ON_3dVector(pad, pad, pad);
        if (ctx.zoomTo) ctx.zoomTo(box);
        char buf[96];
        std::snprintf(buf, sizeof buf, "Pair %d of %zu, %.3g apart.", m_zoom + 1, m_report->gaps.size(), g.distance);
        return cont(prompt(), buf);
    }
    return cont(prompt(), m_report ? "Press Enter when done." : "Select curves, then press Enter.");
}

Preview ShowEndsCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_report) return pv;
    pv.marks.push_back({{}, m_report->ends, kEnd, 3.2f});
    PreviewMarks gaps{{}, {}, kGap, 2.6f};
    for (const auto& g : m_report->gaps) {
        gaps.dots.push_back(g.a), gaps.dots.push_back(g.b);
        gaps.curves.push_back(std::make_shared<ON_LineCurve>(g.a, g.b));
    }
    if (!gaps.dots.empty()) pv.marks.push_back(gaps);
    return pv;
}

// ---------------------------------------------------------------- CheckNewObjects

Step CheckNewObjectsCommand::start(CommandContext&, const std::string&)
{
    checkNewObjects() = !checkNewObjects();
    return {Step::State::Done, {}, checkNewObjects() ? "New objects will be checked." : "New objects are no longer checked."};
}

// ---------------------------------------------------------------- ClearAnalysisMeshes

Step ClearAnalysisMeshesCommand::start(CommandContext&, const std::string&)
{
    const size_t bytes = clearCurvatureMeshes() + clearThicknessMeshes() + clearZebraMeshes();
    char buf[96];
    if (bytes >= 1024 * 1024) std::snprintf(buf, sizeof buf, "Analysis meshes cleared (about %.0f MB).", bytes / (1024.0 * 1024.0));
    else std::snprintf(buf, sizeof buf, "Analysis meshes cleared (about %.0f KB).", bytes / 1024.0);
    return {Step::State::Done, {}, buf};
}

}  // namespace dn
