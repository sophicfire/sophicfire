// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SetObjectDisplayMode (docs/commands/display_modes_more.md): the selected objects drawn in one display mode in every
// viewport (Mode=Wireframe, Shaded, Rendered, ...), or back to the viewport's own (Mode=UseViewport). One undo step.
#include <cctype>
#include <string>

#include "core/Command.h"
#include "core/ObjectDisplayMode.h"

namespace dn {

namespace {

class SetObjectDisplayModeCommand : public Command {
public:
    const char* name() const override { return "SetObjectDisplayMode"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        // Options typed with the command: "Mode=Wireframe" or just "Wireframe".
        if (!args.empty() && takeMode(args) && !ctx.doc.selected().empty()) return apply(ctx);
        if (!ctx.doc.selected().empty()) return {Step::State::Continue, modePrompt(), {}};
        return {Step::State::Continue, selectPrompt(), {}};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (!m_choosing) {
            if (in.kind == Input::Kind::Text && takeMode(in.text)) return {Step::State::Continue, selectPrompt(), {}};
            if (in.kind == Input::Kind::Enter) {
                if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
                if (m_chosen) return apply(ctx);
                m_choosing = true;
                return {Step::State::Continue, modePrompt(), {}};
            }
            return {Step::State::Continue, selectPrompt(), "Select objects in a viewport, then press Enter."};
        }
        if (in.kind == Input::Kind::Enter) return apply(ctx);  // the mode shown as the option's value
        if (in.kind == Input::Kind::Text) {
            if (!takeMode(in.text)) return {Step::State::Continue, modePrompt(), "Unknown display mode: " + in.text + "."};
            return apply(ctx);
        }
        return {Step::State::Continue, modePrompt(), {}};
    }

private:
    // A mode typed (with or without "Mode="): true when understood. UseViewport takes the objects back to the view's mode.
    bool takeMode(std::string text)
    {
        if (const auto eq = text.find('='); eq != std::string::npos) text = text.substr(eq + 1);
        while (!text.empty() && text.back() == ' ') text.pop_back();
        while (!text.empty() && text.front() == ' ') text.erase(text.begin());
        std::string lower;
        for (char c : text) lower.push_back(char(std::tolower(static_cast<unsigned char>(c))));
        if (lower == "useviewport" || lower == "viewport" || lower == "use_viewport") {
            m_mode.clear();
            m_chosen = true;
            return true;
        }
        const std::string m = objectDisplayModeNamed(text);
        if (m.empty()) return false;
        m_mode = m;
        m_chosen = true;
        return true;
    }

    Prompt selectPrompt() const
    {
        Prompt p;
        p.text = "Select objects to set their display mode. Press Enter when done";
        p.selectObjects = true;
        p.options.push_back({"Mode", m_mode.empty() ? std::string("UseViewport") : m_mode});
        return p;
    }

    Prompt modePrompt()
    {
        m_choosing = true;
        Prompt p;
        p.text = "Display mode for the selected objects";
        p.options.push_back({"UseViewport", {}});
        for (const std::string& n : objectDisplayModeNames()) p.options.push_back({n, {}});
        return p;
    }

    Step apply(CommandContext& ctx)
    {
        int changed = 0;
        for (const ObjectId id : ctx.doc.selected()) changed += ctx.doc.setObjectDisplayMode(id, m_mode) ? 1 : 0;
        const int n = int(ctx.doc.selected().size());
        const std::string what = std::to_string(n) + (n == 1 ? " object" : " objects");
        if (m_mode.empty()) return {Step::State::Done, {}, what + " drawn in the viewport's display mode."};
        return {Step::State::Done, {}, what + " drawn in " + m_mode + " in every viewport." + (changed < n ? " (some already were)" : "")};
    }

    std::string m_mode;
    bool m_chosen = false;
    bool m_choosing = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("SetObjectDisplayMode", dn::SetObjectDisplayModeCommand())
