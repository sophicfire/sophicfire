// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51C (docs/commands/batch51_light_bim.md, "51C 设计选项"): design options on the command line (core/DesignOptions.h).
//   select objects, AddToOption Group=Tower Option=B    the objects go into option B of the group Tower (made when
//                                                        missing); B becomes the primary option (Primary=No keeps it)
//   SwitchOption Group=Tower B                          B becomes the primary option: shown and counted
//   select objects, TakeOutOfOption                     the objects leave their options (shared by every scheme again)
//   AcceptOption Group=Tower B, then Yes                B's objects become ordinary objects; the other options' are deleted
// The DesignOptions panel (window side) does the same with buttons; MCP's design_options tool too. Options are not kept
// between runs: Group= starts as the document's only group (or the one worked on last), Option= as the next free letter.
#include <algorithm>
#include <cctype>
#include <optional>

#include "core/Command.h"
#include "core/DesignOptions.h"
#include "core/Tr.h"

namespace dn {

namespace {

namespace op = dn::options;

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }

// The group a run starts on: the one whose option holds the current layer, else the document's only group.
std::string defaultGroup(const Document& doc)
{
    const op::Set s = op::read(doc);
    if (s.groups.empty()) return {};
    if (s.groups.size() == 1) return s.groups.front().name;
    for (const op::Group& g : s.groups)
        for (const op::Option& o : g.options)
            if (op::optionLayers(doc, g.name, o.name).count(doc.currentLayer())) return g.name;
    return {};
}

std::string optionList(const Document& doc, const std::string& group)
{
    const op::Set s = op::read(doc);
    const int g = s.find(group);
    if (g < 0) return {};
    std::string out;
    for (const op::Option& o : s.groups[size_t(g)].options) out += (out.empty() ? "" : ", ") + o.name;
    return out;
}

// Text options typed as Name=Value or picked (then the value typed), each run starting afresh.
class OptionCommand : public Command {
protected:
    struct Opt {
        std::string name, value;
        bool yesNo = false;
    };
    std::vector<Opt> m_opts;
    std::optional<std::string> m_waiting;

    Opt* opt(const std::string& n)
    {
        for (auto& o : m_opts)
            if (lower(o.name) == lower(n)) return &o;
        return nullptr;
    }
    std::string val(const std::string& n) { return opt(n) ? opt(n)->value : std::string(); }
    std::vector<OptionState> states() const
    {
        std::vector<OptionState> s;
        for (const auto& o : m_opts) s.push_back({o.name, o.value.empty() ? "-" : o.value});
        return s;
    }
    // A typed option: nothing when the text is not one; else the line to say (empty: set).
    std::optional<std::string> typedOption(const std::string& text)
    {
        if (m_waiting) {
            Opt* o = opt(*m_waiting);
            m_waiting.reset();
            if (o) o->value = text == "-" ? std::string() : op::cleanName(text);
            return std::string();
        }
        const size_t eq = text.find('=');
        const std::string n = eq == std::string::npos ? text : text.substr(0, eq);
        Opt* o = opt(n);
        if (!o) return std::nullopt;
        if (eq != std::string::npos) {
            const std::string v = text.substr(eq + 1);
            if (o->yesNo) o->value = lower(v) == "no" || lower(v) == "false" ? "No" : "Yes";
            else o->value = v == "-" ? std::string() : op::cleanName(v);
            return std::string();
        }
        if (o->yesNo) {
            o->value = o->value == "Yes" ? "No" : "Yes";
            return std::string();
        }
        m_waiting = o->name;
        return tr("%1 <%2>:", o->name, o->value.empty() ? "-" : o->value);
    }
};

// ---- AddToOption
class AddToOptionCommand : public OptionCommand {
public:
    const char* name() const override { return "AddToOption"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_opts = {{"Group", defaultGroup(ctx.doc)}, {"Option", ""}, {"Primary", "Yes", true}};
        if (!val("Group").empty()) {
            // The next free letter of the group.
            const op::Set s = op::read(ctx.doc);
            const op::Group& g = s.groups[size_t(s.find(val("Group")))];
            for (char c = 'A'; c <= 'Z'; ++c)
                if (g.find(std::string(1, c)) < 0) {
                    opt("Option")->value = std::string(1, c);
                    break;
                }
        } else {
            opt("Group")->value = op::read(ctx.doc).groups.empty() ? std::string("Scheme") : std::string();
            opt("Option")->value = "A";
        }
        if (!ctx.doc.selected().empty() && !ctx.optionsWaiting && !val("Group").empty()) return run(ctx);
        Prompt p = prompt();
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return cont(prompt(), tr("AddToOption: select the objects to put in the option, then press Enter."));
            if (val("Group").empty()) return cont(prompt(), tr("AddToOption: name the option group first (Group=Tower)."));
            return run(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
            return cont(prompt(), tr("AddToOption: unknown input \"%1\" (options are Name=Value).", in.text));
        }
        return cont(prompt());
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Select objects to put in the design option, then press Enter");
        p.selectObjects = true;
        p.options = states();
        return p;
    }
    Step run(CommandContext& ctx)
    {
        std::string why;
        const std::string g = val("Group"), o = val("Option");
        const int n = op::put(ctx.doc, g, o, ctx.doc.selected(), &why);
        if (!n && !why.empty()) return done(tr("AddToOption: %1", why));
        if (val("Primary") == "Yes") op::setPrimary(ctx.doc, g, o);
        ctx.doc.clearSelection();
        const op::Set s = op::read(ctx.doc);
        const int gi = s.find(g);
        const std::string primary = gi >= 0 ? s.groups[size_t(gi)].primary : std::string();
        return done(tr("AddToOption: %1 objects into %2 %3; options %4, primary %5.", std::to_string(n), g, o, optionList(ctx.doc, g), primary));
    }
};

// ---- SwitchOption
class SwitchOptionCommand : public OptionCommand {
public:
    const char* name() const override { return "SwitchOption"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_opts = {{"Group", defaultGroup(ctx.doc)}};
        if (op::read(ctx.doc).groups.empty()) return done(tr("SwitchOption: the model has no design options (AddToOption makes some)."));
        Prompt p = prompt(ctx);
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return cont(prompt(ctx), tr("SwitchOption: type the option to make primary (%1).", optionList(ctx.doc, val("Group"))));
        if (in.kind == Input::Kind::Text) {
            if (auto m = typedOption(in.text)) return cont(prompt(ctx), *m);
            std::string why;
            if (!op::setPrimary(ctx.doc, val("Group"), in.text, &why)) return cont(prompt(ctx), tr("SwitchOption: %1", why));
            return done(tr("SwitchOption: %1 is primary in %2 (the others hidden, kept).", in.text, val("Group")));
        }
        return cont(prompt(ctx));
    }

private:
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        const std::string g = m_opts.empty() ? std::string() : m_opts.front().value;
        p.text = tr("Option to make primary (%1)", optionList(ctx.doc, g));
        p.options = states();
        return p;
    }
};

// ---- TakeOutOfOption
class TakeOutOfOptionCommand : public Command {
public:
    const char* name() const override { return "TakeOutOfOption"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return cont(prompt(), tr("TakeOutOfOption: select objects in a design option, then press Enter."));
            return run(ctx);
        }
        return cont(prompt());
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = tr("Select objects to take out of their design options, then press Enter");
        p.selectObjects = true;
        return p;
    }
    static Step run(CommandContext& ctx)
    {
        const int n = op::takeOut(ctx.doc, ctx.doc.selected());
        if (!n) return done(tr("TakeOutOfOption: none of the selected objects is in a design option."));
        return done(tr("TakeOutOfOption: %1 objects are shared again (back on the layers they came from).", std::to_string(n)));
    }
};

// ---- AcceptOption
class AcceptOptionCommand : public OptionCommand {
public:
    const char* name() const override { return "AcceptOption"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_opts = {{"Group", defaultGroup(ctx.doc)}};
        m_plan.reset();
        if (op::read(ctx.doc).groups.empty()) return done(tr("AcceptOption: the model has no design options."));
        Prompt p = prompt(ctx);
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_plan) {
            // Asked: delete the other options?
            const std::string t = lower(in.text);
            if (in.kind == Input::Kind::Text && (t == "yes" || t == "y")) {
                const op::AcceptPlan p = op::accept(ctx.doc, m_plan->group, m_plan->option);
                if (!p.ok) return done(tr("AcceptOption: %1", p.why));
                return done(tr("AcceptOption: %1 of %2 kept (%3 objects, ordinary objects now); %4 objects of the other options deleted.",
                               p.option, p.group, std::to_string(p.keep), std::to_string(p.dropCount())));
            }
            if (in.kind == Input::Kind::Text && (t == "no" || t == "n")) return {Step::State::Cancelled, {}, tr("AcceptOption: nothing changed.")};
            return cont(confirm(), tr("AcceptOption: Yes deletes the other options, No keeps everything."));
        }
        if (in.kind == Input::Kind::Enter) return cont(prompt(ctx), tr("AcceptOption: type the option to keep (%1).", optionList(ctx.doc, val("Group"))));
        if (in.kind == Input::Kind::Text) {
            if (auto m = typedOption(in.text)) return cont(prompt(ctx), *m);
            op::AcceptPlan p = op::planAccept(ctx.doc, val("Group"), in.text);
            if (!p.ok) return cont(prompt(ctx), tr("AcceptOption: %1", p.why));
            if (p.dropCount() == 0) {
                p = op::accept(ctx.doc, p.group, p.option);
                return done(tr("AcceptOption: %1 of %2 kept (%3 objects, ordinary objects now); the other options were empty.", p.option, p.group, std::to_string(p.keep)));
            }
            m_plan = p;
            return cont(confirm());
        }
        return cont(prompt(ctx));
    }

private:
    std::optional<op::AcceptPlan> m_plan;
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        const std::string g = m_opts.empty() ? std::string() : m_opts.front().value;
        p.text = tr("Option to keep (%1)", optionList(ctx.doc, g));
        p.options = states();
        return p;
    }
    Prompt confirm() const
    {
        Prompt p;
        std::string what;
        for (const auto& [name, n] : m_plan->drop) what += (what.empty() ? "" : ", ") + name + " (" + std::to_string(n) + ")";
        p.text = tr("Keep %1 and delete options %2 with their objects?", m_plan->option, what);
        p.options = {{"Yes", ""}, {"No", ""}};
        return p;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("AddToOption", dn::AddToOptionCommand())
DN_COMMAND("SwitchOption", dn::SwitchOptionCommand())
DN_COMMAND("TakeOutOfOption", dn::TakeOutOfOptionCommand())
DN_COMMAND("AcceptOption", dn::AcceptOptionCommand())
