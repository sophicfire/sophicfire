// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "LinetypeCommands.h"

#include <algorithm>
#include <cctype>

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string nameOf(const ON_Linetype& lt)
{
    const ON_String s(lt.Name());
    return s.Array() ? std::string(s.Array()) : std::string();
}

}  // namespace

Prompt SetLinetypeCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    if (m_selecting) {
        p.text = "Select objects to give a linetype. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = "Linetype";
    p.options.push_back({"ByLayer", {}});
    for (const ON_Linetype& lt : ctx.doc.linetypes()) {
        const std::string n = nameOf(lt);
        // Names with spaces cannot be typed as one option: shown with underscores.
        std::string shown = n;
        std::replace(shown.begin(), shown.end(), ' ', '_');
        if (!shown.empty()) p.options.push_back({shown, {}});
    }
    return p;
}

Step SetLinetypeCommand::start(CommandContext& ctx, const std::string& args)
{
    if (!ctx.doc.selected().empty()) m_selecting = false;
    if (!m_selecting && !args.empty()) return apply(ctx, args);
    return {Step::State::Continue, prompt(ctx), {}};
}

Step SetLinetypeCommand::apply(CommandContext& ctx, const std::string& choice)
{
    int index = -2;
    if (lower(choice) == "bylayer") {
        index = -1;
    } else {
        for (size_t i = 0; i < ctx.doc.linetypes().size(); ++i) {
            std::string n = nameOf(ctx.doc.linetypes()[i]);
            std::replace(n.begin(), n.end(), ' ', '_');
            if (lower(n) == lower(choice)) index = int(i);
        }
        if (index == -2) {
            // A standard one the file's table lacks: added.
            const std::string want = choice;
            index = ctx.doc.linetypeIndex(std::wstring(want.begin(), want.end()));
            if (index < 0) return {Step::State::Continue, prompt(ctx), "No linetype by that name."};
        }
    }
    int changed = 0;
    for (ObjectId id : ctx.doc.selected()) changed += ctx.doc.setObjectLinetype(id, index) ? 1 : 0;
    return {Step::State::Done, {}, std::to_string(changed) + (changed == 1 ? " object" : " objects") + " changed."};
}

Step SetLinetypeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_selecting) {
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
            m_selecting = false;
            return {Step::State::Continue, prompt(ctx), {}};
        }
        return {Step::State::Continue, prompt(ctx), "Select objects in a viewport, then press Enter."};
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(ctx), "Choose a linetype."};
    return apply(ctx, in.text);
}

Step ToggleLinetypeDisplayCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.setLinetypeDisplay(!ctx.doc.linetypeDisplay());
    return {Step::State::Done, {}, ctx.doc.linetypeDisplay() ? "Linetypes shown." : "Linetypes off: every line drawn solid."};
}

}  // namespace dn
