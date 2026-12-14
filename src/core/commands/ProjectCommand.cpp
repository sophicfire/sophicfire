// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ProjectCommand.h"

#include <algorithm>
#include <cctype>

#include "core/Project.h"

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
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

Step ProjectCommand::cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

Prompt ProjectCommand::prompt() const
{
    Prompt p;
    p.text = m_stage == Stage::Curves ? "Select curves to project. Press Enter when done"
                                      : "Select surfaces and polysurfaces to project onto. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"DeleteInput", m_deleteInput ? "Yes" : "No"}, {"Loose", m_loose ? "Yes" : "No"}};
    return p;
}

bool ProjectCommand::option(const std::string& typed)
{
    if (isOption(typed, "deleteinput")) m_deleteInput = !m_deleteInput;
    else if (isOption(typed, "loose")) m_loose = !m_loose;
    else return false;
    return true;
}

Step ProjectCommand::start(CommandContext& ctx, const std::string& args)
{
    if (lower(args).find("loose") != std::string::npos) m_loose = true;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
    if (!m_curves.empty()) {
        m_stage = Stage::Targets;
        ctx.doc.clearSelection();
    }
    return cont();
}

Step ProjectCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (option(in.text)) return cont();
        return cont("Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont("Select objects in a viewport, then press Enter.");
    if (m_stage == Stage::Curves) {
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
        if (m_curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
        m_stage = Stage::Targets;
        ctx.doc.clearSelection();
        return cont();
    }
    return make(ctx);
}

Step ProjectCommand::make(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<const ON_Brep*> targets;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id))
            if (const auto* b = ON_Brep::Cast(o->geometry.get())) targets.push_back(b);
    if (targets.empty()) return cont("Select at least one surface or polysurface.");
    const ON_3dVector dir = ctx.cplane.zaxis;  // along the view's construction-plane normal, both ways
    std::vector<std::unique_ptr<ON_Curve>> made;
    std::string why;
    for (ObjectId id : m_curves) {
        const Object* o = ctx.doc.find(id);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) continue;
        for (const ON_Brep* b : targets) {
            if (m_loose) {
                if (auto r = projectControlPoints(*c, *b, dir, tol, why)) made.push_back(std::move(r));
            } else {
                for (auto& r : projectCurve(*c, *b, dir, tol)) made.push_back(std::move(r));
            }
        }
    }
    if (made.empty()) return {Step::State::Cancelled, {}, why.empty() ? "Nothing to project: the curves miss the surfaces." : why};
    std::vector<ObjectId> ids;
    size_t bad = 0;
    for (const auto& c : made) {
        if (ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer())) ids.push_back(id);
        else ++bad;  // an invalid curve: say so rather than leave it out silently
    }
    if (ids.empty()) return {Step::State::Cancelled, {}, "The projected curves came out invalid; nothing was made."};
    if (m_deleteInput)
        for (ObjectId id : m_curves) ctx.doc.remove(id);
    ctx.doc.setSelection(ids);
    std::string msg = count(ids.size(), "curve", "curves") + " projected.";
    if (bad) msg += " " + count(bad, "piece came", "pieces came") + " out invalid and " + (bad == 1 ? "was" : "were") + " left out.";
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
