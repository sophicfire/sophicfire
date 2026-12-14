// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71F (docs/commands/batch71_blender_unreal.md, "71F 节点图变成一个工具"): the node tools kept in the settings
// folder (core/NodeTools.h), managed from the command line:
//   NodeTools                 lists them (command, names, inputs);
//   ExportNodeTool <name> <path>   writes one to a file to give someone (.sftool, the asset record);
//   ImportNodeTool <path>          reads one from such a file into the settings folder and makes it a command;
//   DeleteNodeTool <name>          removes one (its file and its command).
// None of them changes the model (no undo step). A tool is made in the node editor (Save as Tool..., MakeNodeTool) or
// through MCP (nodes op=save_tool).
#include <cctype>
#include <cstdlib>

#include "core/Command.h"
#include "core/FullPath.h"
#include "core/NodeTools.h"
#include "core/Tr.h"

namespace dn {

namespace {

namespace nt = dn::nodetools;

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string unquoted(std::string t)
{
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    size_t a = 0;
    while (a < t.size() && std::isspace(static_cast<unsigned char>(t[a]))) ++a;
    t = t.substr(a);
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    if (t.rfind("~/", 0) == 0)
        if (const char* home = std::getenv("HOME")) t = std::string(home) + t.substr(1);
    return t;
}

// The tools' names as a prompt's options.
Prompt toolPrompt(const std::string& text)
{
    Prompt p;
    p.text = text;
    for (const nt::NodeTool& t : nt::tools()) p.options.push_back({t.command, {}, {}});
    return p;
}

// The first word and the rest of an argument line ("StackedBox /path/a b.sftool").
std::pair<std::string, std::string> split(const std::string& args)
{
    const std::string a = unquoted(args);
    const size_t sp = a.find(' ');
    if (sp == std::string::npos) return {a, {}};
    return {a.substr(0, sp), unquoted(a.substr(sp + 1))};
}

class NodeToolsCommand : public Command {
public:
    const char* name() const override { return "NodeTools"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override
    {
        const auto list = nt::tools();
        if (list.empty())
            return done(tr("No node tools yet: in the node editor, Save as Tool... makes the graph a command (MCP: nodes op=save_tool)."));
        std::string s = tr("%1 node tools (kept in %2):", int(list.size()), nt::folder());
        for (const nt::NodeTool& t : list) s += "\n" + nt::describe(t);
        return done(s);
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

class ExportNodeToolCommand : public Command {
public:
    const char* name() const override { return "ExportNodeTool"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (nt::tools().empty()) return cancelled(tr("There are no node tools to export."));
        const auto [tool, path] = split(args);
        if (!tool.empty() && !take(tool)) return cont(toolPrompt(tr("Node tool to export")), tr("No node tool named %1.", tool));
        if (!m_tool.empty() && !path.empty()) return write(path);
        (void)ctx;
        return cont(m_tool.empty() ? toolPrompt(tr("Node tool to export")) : filePrompt());
    }
    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Text) return cont(m_tool.empty() ? toolPrompt(tr("Node tool to export")) : filePrompt());
        if (m_tool.empty()) {
            if (!take(unquoted(in.text))) return cont(toolPrompt(tr("Node tool to export")), tr("No node tool named %1.", unquoted(in.text)));
            return cont(filePrompt());
        }
        return write(unquoted(in.text));
    }

private:
    bool take(const std::string& n)
    {
        const nt::NodeTool* t = nt::findTool(n);
        if (t) m_tool = t->command;
        return t != nullptr;
    }
    Prompt filePrompt() const
    {
        Prompt p;
        p.text = tr("File to write %1 to (%2)", m_tool, std::string(nt::kFileExtension));
        return p;
    }
    Step write(std::string path)
    {
        if (path.empty()) return cont(filePrompt());
        if (path.find('.', fileNameStart(path)) == std::string::npos) path += nt::kFileExtension;
        std::string why;
        if (!nt::exportTool(m_tool, path, &why)) return cont(filePrompt(), why);
        return done(tr("Node tool %1 written to %2 (ImportNodeTool reads it).", m_tool, path));
    }
    std::string m_tool;
};

class ImportNodeToolCommand : public Command {
public:
    const char* name() const override { return "ImportNodeTool"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string path = unquoted(args);
        if (!path.empty()) return read(path);
        if (ctx.askFileToOpen && ctx.windows()) {
            const auto f = ctx.askFileToOpen(tr("Import a node tool"), nt::kFileExtension);
            if (!f) return cancelled();
            return read(*f);
        }
        return cont(prompt());
    }
    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Text) return cont(prompt());
        return read(unquoted(in.text));
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = tr("Node tool file to import (%1)", std::string(nt::kFileExtension));
        return p;
    }
    Step read(const std::string& path)
    {
        std::string why;
        const auto t = nt::importTool(path, &why);
        if (!t) return cont(prompt(), tr("Not imported: %1", why));
        std::string msg = tr("Node tool %1 imported: it is a command now (%2).", t->command, nt::exampleLine(*t));
        // Card 75B (L67): its Python is named, and whether it may run yet.
        if (const auto scripts = nt::pythonScripts(*t); !scripts.empty()) {
            msg += "\n" + (nt::scriptsAllowed(*t) ? tr("It has %1 Python script nodes (allowed): their code runs with your rights.", int(scripts.size()))
                                                   : tr("It has %1 Python script nodes: their code runs with your rights, so it asks before it runs.",
                                                        int(scripts.size())));
            for (const std::string& s : scripts) msg += "\n  " + s;
        }
        return done(msg);
    }
};

class DeleteNodeToolCommand : public Command {
public:
    const char* name() const override { return "DeleteNodeTool"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string& args) override
    {
        if (nt::tools().empty()) return cancelled(tr("There are no node tools to delete."));
        const std::string n = unquoted(args);
        if (!n.empty()) return remove(n);
        return cont(toolPrompt(tr("Node tool to delete")));
    }
    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Text) return cont(toolPrompt(tr("Node tool to delete")));
        return remove(unquoted(in.text));
    }

private:
    Step remove(const std::string& n)
    {
        std::string why;
        const nt::NodeTool* t = nt::findTool(n);
        const std::string name = t ? t->command : n;
        if (!nt::deleteTool(n, &why)) return cont(toolPrompt(tr("Node tool to delete")), why);
        return done(tr("Node tool %1 deleted (its file is gone from the settings folder).", name));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("NodeTools", dn::NodeToolsCommand())
DN_COMMAND("ExportNodeTool", dn::ExportNodeToolCommand())
DN_COMMAND("ImportNodeTool", dn::ImportNodeToolCommand())
DN_COMMAND("DeleteNodeTool", dn::DeleteNodeToolCommand())
