// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// NamedView (docs/commands/named_views.md): Save the active viewport's view by name, Restore one (over 0.3 s unless
// Animate=No), Delete or Rename one. The list is kept in the document (and its 3dm file); saving, deleting and renaming
// are undo steps, restoring is a step on the viewport's view history instead.

#include <algorithm>
#include <cctype>

#include "core/Command.h"
#include "core/NamedViews.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step finished(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A saved name as an option (no spaces).
std::string asOption(std::string n)
{
    std::replace(n.begin(), n.end(), ' ', '_');
    return n;
}

class NamedViewCommand : public Command {
public:
    const char* name() const override { return "NamedView"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) {
            // "Restore A" or just "Save": the option, then perhaps a name.
            const auto space = args.find(' ');
            Step s = choose(ctx, args.substr(0, space));
            if (space == std::string::npos || s.state != Step::State::Continue) return s;
            Input in;
            in.kind = Input::Kind::Text;
            in.text = args.substr(space + 1);
            return input(ctx, in);
        }
        return cont(prompt(ctx));
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        const std::string text = in.kind == Input::Kind::Text ? in.text : std::string();
        switch (m_mode) {
        case Mode::Choose:
            if (in.kind != Input::Kind::Text) return {Step::State::Cancelled, {}, {}};
            return choose(ctx, text);
        case Mode::Save: {
            const std::string name = text.empty() ? nextNamedViewName(ctx.doc.namedViews()) : text;
            if (namedViewIndex(ctx.doc.namedViews(), name) >= 0) {
                m_name = name;
                m_mode = Mode::Replace;
                return cont(prompt(ctx));
            }
            return save(ctx, name);
        }
        case Mode::Replace: {
            const std::string k = lower(text);
            if (in.kind == Input::Kind::Enter || k == "yes" || k == "y") return save(ctx, m_name);
            m_mode = Mode::Save;
            return cont(prompt(ctx), "Not replaced: another name?");
        }
        case Mode::Restore:
        case Mode::Delete:
        case Mode::RenameWhich: {
            if (in.kind != Input::Kind::Text) return {Step::State::Cancelled, {}, {}};
            const std::string k = lower(text);
            if (m_mode == Mode::Restore && (k == "animate" || k.rfind("animate=", 0) == 0)) {
                m_animate = k == "animate" ? !m_animate : k.substr(8) != "no";
                return cont(prompt(ctx));
            }
            const int i = namedViewIndex(ctx.doc.namedViews(), text);
            if (i < 0) return cont(prompt(ctx), "No view saved by that name.");
            const NamedView& v = ctx.doc.namedViews()[size_t(i)];
            if (m_mode == Mode::Restore) {
                if (!ctx.restoreView || !ctx.restoreView(v.view, m_animate)) return finished("No viewport to restore the view in.");
                return finished("View \"" + v.name + "\" restored.");
            }
            if (m_mode == Mode::Delete) {
                auto list = ctx.doc.namedViews();
                const std::string gone = list[size_t(i)].name;
                list.erase(list.begin() + i);
                ctx.doc.setNamedViews(std::move(list));
                return finished("View \"" + gone + "\" deleted.");
            }
            m_name = v.name;
            m_mode = Mode::RenameTo;
            return cont(prompt(ctx));
        }
        case Mode::RenameTo: {
            if (text.empty()) return {Step::State::Cancelled, {}, {}};
            auto list = ctx.doc.namedViews();
            const int i = namedViewIndex(list, m_name), other = namedViewIndex(list, text);
            if (i < 0) return {Step::State::Cancelled, {}, {}};
            if (other >= 0 && other != i) return cont(prompt(ctx), "A view is already named \"" + list[size_t(other)].name + "\".");
            list[size_t(i)].name = text;
            list[size_t(i)].view.m_name = ON_wString(text.c_str());
            ctx.doc.setNamedViews(std::move(list));
            return finished("View \"" + m_name + "\" renamed \"" + text + "\".");
        }
        }
        return {Step::State::Cancelled, {}, {}};
    }

private:
    enum class Mode { Choose, Save, Replace, Restore, Delete, RenameWhich, RenameTo };

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        auto names = [&] {
            for (const NamedView& v : ctx.doc.namedViews()) p.options.push_back({asOption(v.name), {}});
        };
        switch (m_mode) {
        case Mode::Choose:
            p.text = "Named view";
            p.options = {{"Save", {}}, {"Restore", {}}, {"Delete", {}}, {"Rename", {}}};
            break;
        case Mode::Save: p.text = "Name for this view <" + nextNamedViewName(ctx.doc.namedViews()) + ">"; break;
        case Mode::Replace:
            p.text = "A view is already named \"" + m_name + "\". Replace it? <Yes>";
            p.options = {{"Yes", {}}, {"No", {}}};
            break;
        case Mode::Restore:
            p.text = "View to restore";
            p.options.push_back({"Animate", m_animate ? "Yes" : "No"});
            names();
            break;
        case Mode::Delete:
            p.text = "View to delete";
            names();
            break;
        case Mode::RenameWhich:
            p.text = "View to rename";
            names();
            break;
        case Mode::RenameTo: p.text = "New name for \"" + m_name + "\""; break;
        }
        return p;
    }

    Step choose(CommandContext& ctx, const std::string& option)
    {
        const std::string k = lower(option);
        if (k == "save") m_mode = Mode::Save;
        else if (k == "restore") m_mode = Mode::Restore;
        else if (k == "delete") m_mode = Mode::Delete;
        else if (k == "rename") m_mode = Mode::RenameWhich;
        else return cont(prompt(ctx), "Save, Restore, Delete or Rename.");
        if (m_mode != Mode::Save && ctx.doc.namedViews().empty()) return finished("No views saved yet (NamedView Save keeps one).");
        return cont(prompt(ctx));
    }

    Step save(CommandContext& ctx, const std::string& name)
    {
        NamedView v;
        v.name = name;
        if (!ctx.currentView || !ctx.currentView(name, v.view, v.thumbnail)) return finished("No viewport to save the view of.");
        v.view.m_name = ON_wString(name.c_str());
        // Replacing keeps the old one's id (the file's table and its picture go by it).
        const int i = namedViewIndex(ctx.doc.namedViews(), name);
        if (i >= 0) v.view.m_vp.ChangeViewportId(ctx.doc.namedViews()[size_t(i)].view.m_vp.ViewportId());
        else v.view.m_vp.ChangeViewportId(ON_CreateId());
        ctx.doc.setNamedViews(withNamedView(ctx.doc.namedViews(), std::move(v)));
        return finished("View saved as \"" + name + "\".");
    }

    Mode m_mode = Mode::Choose;
    std::string m_name;
    bool m_animate = true;
};

const bool registered = registerCommand("NamedView", [] { return std::make_unique<NamedViewCommand>(); });

}  // namespace

}  // namespace dn
