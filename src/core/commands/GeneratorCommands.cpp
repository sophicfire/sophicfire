// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CODEGEN (docs/commands/code_generators.md): RunGenerator, a code generator kept in the model run as a command.
//   RunGenerator Name=FastbackBase length=4500 width=2000     a new run (parameters not given keep their defaults)
//   RunGenerator Id=5 length=4200                             the run object 5 belongs to again, one value changed
//   RunGenerator List                                         the model's generators, their parameters and runs
// One undo step. Its words are its own (takesArguments): a parameter may have any name, and a text value may be quoted.
// The line written on the "All actions" page is always the whole one (every value), so it runs again as it is.
#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "core/ActionLog.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/Generators.h"
#include "core/ToolsFiles.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step refuse(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }

class RunGeneratorCommand : public Command {
public:
    const char* name() const override { return "RunGenerator"; }
    bool takesArguments() const override { return true; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        if (m_list || (m_name.empty() && m_id == 0)) {
            if (m_list) return done(gen::listText(ctx.doc));
            return cont(prompt(ctx), {});
        }
        return run(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (m_name.empty() && m_id == 0) return refuse("RunGenerator: give Name=NAME (a generator of this model) or Id=ID (an object a generator made).");
            return run(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            take(in.text);
            if (m_list) return done(gen::listText(ctx.doc));
        }
        return cont(prompt(ctx), {});
    }

private:
    std::string m_name;
    ObjectId m_id = 0;
    bool m_list = false;
    std::vector<std::pair<std::string, std::string>> m_values;

    void take(const std::string& text)
    {
        for (const std::string& w : macroWords(text)) {
            const size_t eq = w.find('=');
            if (eq == std::string::npos || eq == 0) {
                if (lower(w) == "list") m_list = true;
                else if (m_name.empty() && m_id == 0 && !w.empty()) m_name = w;  // RunGenerator FastbackBase
                continue;
            }
            const std::string k = w.substr(0, eq), v = w.substr(eq + 1);
            const std::string l = lower(k);
            if (l == "name") m_name = v;
            else if (l == "id") m_id = ObjectId(std::strtoull(v.c_str(), nullptr, 10));
            else if (l == "list") m_list = lower(v) == "yes" || lower(v) == "true";
            else {
                bool replaced = false;
                for (auto& [a, b] : m_values)
                    if (lower(a) == l) b = v, replaced = true;
                if (!replaced) m_values.emplace_back(k, v);
            }
        }
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        const gen::Store s = gen::readStore(ctx.doc);
        std::string names;
        for (const gen::Generator& g : s.generators) names += (names.empty() ? "" : ", ") + g.name;
        p.text = names.empty() ? "Run a generator: this model has none yet (run_code generator=NAME, or the Script Editor's Save as Generator). Press Esc"
                               : "Run a generator (" + names + "): Name=NAME and its values (length=4500 ...), or Id=ID to run an object's generator again, or List. Press Enter to run";
        p.enterAfterOptions = true;
        p.options.push_back({"Name", m_name});
        p.options.push_back({"Id", m_id ? std::to_string(m_id) : std::string()});
        return p;
    }

    Step run(CommandContext& ctx)
    {
        const gen::Outcome o = m_id ? gen::rerunGenerator(ctx.doc, m_id, m_values) : gen::runGenerator(ctx.doc, m_name, m_values);
        if (!o.ok) return refuse(o.why);
        setActionLine(o.line);
        return done(gen::outcomeText(o));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("RunGenerator", dn::RunGeneratorCommand())
