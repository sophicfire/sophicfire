// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Sweep2Command.h"

#include <algorithm>
#include <cctype>

#include "core/History.h"
#include "core/Picking.h"
#include "core/Sweep.h"

namespace dn {

namespace {

bool s_maintainHeight = false;  // kept while the program runs (docs/commands/sweep2.md, item 2)

// History (docs/commands/history.md): the sweep again; the parents are the two rails, then the profiles.
std::vector<std::unique_ptr<ON_Geometry>> sweep2Again(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                      double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    std::vector<const ON_Curve*> cs;
    for (const ON_Geometry* g : parents)
        if (const auto* c = ON_Curve::Cast(g)) cs.push_back(c);
    if (cs.size() < 3 || cs.size() != parents.size()) {
        why = "the rails and profiles must be curves";
        return out;
    }
    const std::vector<const ON_Curve*> profiles(cs.begin() + 2, cs.end());
    Sweep2Result s = sweep2(*cs[0], *cs[1], profiles, r.value("maintainHeight") != 0, r.value("closed") != 0, tol, tol);
    if (!s.brep) {
        why = s.error;
        return out;
    }
    out.push_back(std::move(s.brep));
    return out;
}

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

bool Sweep2Command::railsClosed(const CommandContext& ctx) const
{
    const ON_Curve* a = curveOf(ctx, m_rails[0]);
    const ON_Curve* b = curveOf(ctx, m_rails[1]);
    return a && b && a->IsClosed() && b->IsClosed();
}

Prompt Sweep2Command::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Rail1:
        p.text = "Select the first rail";
        p.pickCurve = true;
        break;
    case Stage::Rail2:
        p.text = "Select the second rail";
        p.pickCurve = true;
        break;
    case Stage::Profiles:
        p.text = "Select cross-section curves (their ends on the rails). Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::Options:
        p.text = "Press Enter to make the surface";
        p.options = {{"MaintainHeight", s_maintainHeight ? "Yes" : "No"}};
        break;
    }
    return p;
}

Step Sweep2Command::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step Sweep2Command::options(CommandContext& ctx, std::string msg)
{
    std::vector<const ON_Curve*> profiles;
    for (ObjectId id : m_profiles) profiles.push_back(curveOf(ctx, id));
    const double tol = ctx.doc.absoluteTolerance();
    Sweep2Result r = sweep2(*curveOf(ctx, m_rails[0]), *curveOf(ctx, m_rails[1]), profiles, s_maintainHeight, m_closed, tol, tol);
    if (!r.badProfiles.empty()) {
        std::vector<ObjectId> bad;
        for (size_t k : r.badProfiles) bad.push_back(m_profiles[k]);
        ctx.doc.setSelection(bad);
        return {Step::State::Cancelled, {}, r.error + " The cross-sections in question are selected."};
    }
    m_result = std::shared_ptr<const ON_Brep>(r.brep.release());
    m_deviation = r.deviation;
    if (!m_result && msg.empty()) msg = r.error;
    if (m_result && msg.empty()) msg = "The rails and cross-sections lie within " + lengthText(ctx.doc, m_deviation, 4) + " of the surface.";
    Prompt p = prompt();
    if (railsClosed(ctx)) p.options.push_back({"Closed", m_closed ? "Yes" : "No"});
    return cont(p, msg);
}

Step Sweep2Command::make(CommandContext& ctx)
{
    if (!m_result) return options(ctx, "The sweep could not be made with these curves and options.");
    const ObjectId id = ctx.doc.add(*m_result);
    if (!id) return options(ctx, "The surface is not valid.");
    ctx.doc.setSelection({id});
    HistoryRecord h;  // docs/commands/history.md
    h.command = "Sweep2";
    h.values = {{"maintainHeight", s_maintainHeight ? 1 : 0}, {"closed", m_closed ? 1 : 0}};
    std::vector<ObjectId> parents = {m_rails[0], m_rails[1]};
    parents.insert(parents.end(), m_profiles.begin(), m_profiles.end());
    const std::string recorded = recordHistory(ctx.doc, {id}, parents, h) ? " History recorded." : "";
    return {Step::State::Done, {}, (m_result->m_F.Count() == 1 ? "1 surface made." : "1 polysurface made.") + recorded};
}

Step Sweep2Command::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Rail1:
    case Stage::Rail2: {
        if (in.kind != Input::Kind::Curve || !in.object || !curveOf(ctx, in.object)) return cont(prompt(), "Pick a curve for the rail.");
        if (m_stage == Stage::Rail2 && in.object == m_rails[0]) return cont(prompt(), "Pick a different curve for the second rail.");
        m_rails[m_stage == Stage::Rail1 ? 0 : 1] = in.object;
        m_stage = m_stage == Stage::Rail1 ? Stage::Rail2 : Stage::Profiles;
        return cont(prompt());
    }
    case Stage::Profiles: {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select cross-section curves, then press Enter.");
        m_profiles.clear();
        for (ObjectId id : ctx.doc.selected())
            if (id != m_rails[0] && id != m_rails[1] && curveOf(ctx, id)) m_profiles.push_back(id);
        if (m_profiles.empty()) return cont(prompt(), "Select at least one cross-section curve.");
        ctx.doc.clearSelection();
        m_stage = Stage::Options;
        return options(ctx);
    }
    case Stage::Options:
        if (in.kind == Input::Kind::Enter) return make(ctx);
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "maintainheight")) {
                s_maintainHeight = !s_maintainHeight;
                return options(ctx);
            }
            if (railsClosed(ctx) && isOption(in.text, "closed")) {
                m_closed = !m_closed;
                return options(ctx);
            }
        }
        return options(ctx, "Press Enter, or choose an option.");
    }
    return cont(prompt());
}

Preview Sweep2Command::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage == Stage::Rail2 || m_stage == Stage::Profiles) {
        // The rails picked so far stay highlighted.
        for (ObjectId id : m_rails)
            if (const ON_Curve* c = curveOf(ctx, id)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
        pv.highlight = true;
        return pv;
    }
    if (m_stage == Stage::Options && m_result) pv.shapes = wireframe(*m_result);
    return pv;
}

}  // namespace dn

DN_HISTORY("Sweep2", dn::sweep2Again)
