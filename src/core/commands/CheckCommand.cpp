// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CheckCommand.h"

#include "core/Check.h"
#include "core/Document.h"
#include "core/Picking.h"

namespace dn {

Step CheckCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return report(ctx);
    Prompt p;
    p.text = "Select objects to check. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, {}};
}

Step CheckCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? Step{Step::State::Cancelled, {}, {}} : report(ctx);
    Prompt p;
    p.text = "Select objects to check. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, {}};
}

Step CheckCommand::report(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<std::string> good, bad;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const CheckResult r = checkGeometry(*o->geometry, tol);
        std::string line = objectLabel(ctx.doc, id) + ": " + r.summary;
        for (const std::string& d : r.details) line += "\n   " + d;
        (r.valid ? good : bad).push_back(line);
    }
    const size_t n = good.size() + bad.size();
    std::string msg;
    // Many objects: a line saying how many, then the bad ones; the good ones one by one only when there are few.
    if (n > 1)
        msg = std::to_string(n) + " objects checked: " + std::to_string(good.size()) + " valid, " + std::to_string(bad.size()) +
              (bad.size() == 1 ? " not valid." : " not valid.");
    for (const auto& l : bad) msg += (msg.empty() ? "" : "\n") + l;
    if (n < 10)
        for (const auto& l : good) msg += (msg.empty() ? "" : "\n") + l;
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
