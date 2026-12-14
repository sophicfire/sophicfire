// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointCommand.h"

#include <algorithm>
#include <cctype>

#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// A picked point, or a typed one; nullopt (with `why`) for anything else.
std::optional<ON_3dPoint> location(CommandContext& ctx, const Input& in, std::string& why)
{
    if (in.kind == Input::Kind::Point) return in.point;
    if (in.kind != Input::Kind::Text) return std::nullopt;
    auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) why = tr("Unknown input: \"%1\"", in.text);
    else ctx.lastPoint = p;
    return p;
}

bool isUndo(const std::string& typed)
{
    std::string t = typed;
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !t.empty() && std::string("undo").rfind(t, 0) == 0;
}

}  // namespace

Step PointCommand::start(CommandContext&, const std::string&) { return cont({tr("Location of point object")}); }

Step PointCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    std::string why;
    const auto p = location(ctx, in, why);
    if (!p) return cont({tr("Location of point object")}, why);
    ctx.doc.add(ON_Point(*p));
    return {Step::State::Done, {}, {}};
}

Preview PointCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (cursor.IsValid()) pv.shapes = {{cursor}};  // a one-point shape is drawn as a point
    return pv;
}

Prompt MultiPointCommand::prompt() const
{
    Prompt p;
    p.text = m_added.empty() ? tr("Location of point object") : tr("Location of point object. Press Enter when done");
    if (!m_added.empty()) p.options = {{"Undo", ""}};
    return p;
}

Step MultiPointCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step MultiPointCommand::input(CommandContext& ctx, const Input& in)
{
    // Enter or Esc ends; the points already placed stay.
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter)
        return {m_added.empty() ? Step::State::Cancelled : Step::State::Done, {}, {}};
    if (in.kind == Input::Kind::Text && isUndo(in.text)) {
        if (m_added.empty()) return cont(prompt(), tr("Nothing to undo."));
        ctx.doc.remove(m_added.back());
        m_added.pop_back();
        return cont(prompt());
    }
    std::string why;
    const auto p = location(ctx, in, why);
    if (!p) return cont(prompt(), why);
    if (const ObjectId id = ctx.doc.add(ON_Point(*p))) m_added.push_back(id);
    return cont(prompt());
}

Preview MultiPointCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (cursor.IsValid()) pv.shapes = {{cursor}};
    return pv;
}

}  // namespace dn
