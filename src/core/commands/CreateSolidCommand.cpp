// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CreateSolidCommand.h"

#include <algorithm>
#include <cctype>

#include "core/CreateSolid.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool& lastDeleteInput()
{
    static bool d = true;
    return d;
}

}  // namespace

Prompt CreateSolidCommand::prompt() const
{
    Prompt p;
    p.text = "Surfaces and polysurfaces closing off a space. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"DeleteInput", m_deleteInput ? "Yes" : "No"}};
    return p;
}

Step CreateSolidCommand::start(CommandContext&, const std::string&)
{
    m_deleteInput = lastDeleteInput();
    return {Step::State::Continue, prompt(), {}};
}

Step CreateSolidCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text && lower(in.text) == "deleteinput") {
        m_deleteInput = !m_deleteInput;
        return {Step::State::Continue, prompt(), {}};
    }
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select surfaces in a viewport, then press Enter."};
    return run(ctx);
}

Step CreateSolidCommand::run(CommandContext& ctx)
{
    std::vector<ObjectId> ids;
    std::vector<const ON_Brep*> breps;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr) {
            ids.push_back(id);
            breps.push_back(b);
        }
    }
    if (breps.empty()) return {Step::State::Cancelled, {}, {}};
    lastDeleteInput() = m_deleteInput;
    CreateSolidResult r = createSolids(breps, ctx.doc.absoluteTolerance());
    if (r.solids.empty()) return {Step::State::Done, {}, r.why + " Nothing was changed."};
    const Object* first = ctx.doc.find(ids[0]);
    const int layer = first ? first->layer : ctx.doc.currentLayer();
    std::vector<ObjectId> made;
    for (auto& s : r.solids)
        if (ObjectId id = ctx.doc.add(*s, layer)) made.push_back(id);
    if (m_deleteInput)
        for (ObjectId id : ids) ctx.doc.remove(id);
    ctx.doc.setSelection(made);
    const size_t n = made.size();
    return {Step::State::Done, {}, std::to_string(n) + (n == 1 ? " solid" : " solids") + " made."};
}

}  // namespace dn
