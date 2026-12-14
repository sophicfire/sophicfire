// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71D (docs/commands/batch71_blender_unreal.md, "71D 操作即命令"): the Properties panel's name and colour as
// commands, so an edit there is recorded as a line that runs again.
//   SetObjectName "Wall A"      the selected objects' name (select them first, or select and Enter); Enter alone at the
//                               name prompt clears it
//   SetObjectColor #ff0000      their display colour (#rrggbb, r,g,b or a name such as red); ByLayer: their layer's
// Each run is one undo step.
#include <algorithm>
#include <cctype>

#include "core/Command.h"
#include "core/nodes/NodeValue.h"

namespace dn {

namespace {

std::string trimmedText(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    std::string t = s.substr(a, s.find_last_not_of(" \t") - a + 1);
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    return t;
}

class SetObjectAttrCommand : public Command {
public:
    enum class Kind { Name, Color };
    explicit SetObjectAttrCommand(Kind k) : m_kind(k) {}
    const char* name() const override { return m_kind == Kind::Name ? "SetObjectName" : "SetObjectColor"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string given = trimmedText(args);
        if (ctx.doc.selected().empty()) {
            m_value = given;
            m_valueGiven = !given.empty();
            return cont(ctx);
        }
        m_stage = Stage::Value;
        if (!given.empty()) return apply(ctx, given);
        return cont(ctx);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_stage == Stage::Select) {
            if (in.kind != Input::Kind::Enter) return cont(ctx, "Select objects, then press Enter.");
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
            m_stage = Stage::Value;
            if (m_valueGiven) return apply(ctx, m_value);
            return cont(ctx);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_kind == Kind::Name) return apply(ctx, {});  // no name
            return {Step::State::Cancelled, {}, {}};
        }
        if (in.kind != Input::Kind::Text) return cont(ctx);
        return apply(ctx, trimmedText(in.text));
    }

private:
    enum class Stage { Select, Value };
    Kind m_kind;
    Stage m_stage = Stage::Select;
    std::string m_value;
    bool m_valueGiven = false;

    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.selectObjects = true;
            p.text = "Select objects. Press Enter when done";
        } else {
            p.text = m_kind == Kind::Name ? "Name (Enter: no name)" : "Colour (#rrggbb, r,g,b, a name, or ByLayer)";
        }
        return p;
    }
    Step cont(const CommandContext&, std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    Step apply(CommandContext& ctx, const std::string& value)
    {
        const std::vector<ObjectId> sel = ctx.doc.selected();
        const std::string n = std::to_string(sel.size()) + (sel.size() == 1 ? " object" : " objects");
        if (m_kind == Kind::Name) {
            for (ObjectId id : sel) ctx.doc.setObjectName(id, value);
            return {Step::State::Done, {}, value.empty() ? n + ": no name." : n + " named \"" + value + "\"."};
        }
        std::string l = value;
        std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        ON_Color c = ON_Color::UnsetColor;
        if (l != "bylayer" && l != "layer") {
            const auto read = nodes::readColour(value);
            if (!read) return cont(ctx, "Not a colour: " + value + " (#rrggbb, r,g,b, a name, or ByLayer).");
            c = *read;
            c.SetAlpha(0);
        }
        for (ObjectId id : sel) ctx.doc.setObjectColor(id, c);
        return {Step::State::Done, {}, n + (c == ON_Color::UnsetColor ? ": their layer's colour." : ": colour set.")};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SetObjectName", dn::SetObjectAttrCommand(dn::SetObjectAttrCommand::Kind::Name))
DN_COMMAND("SetObjectColor", dn::SetObjectAttrCommand(dn::SetObjectAttrCommand::Kind::Color))
