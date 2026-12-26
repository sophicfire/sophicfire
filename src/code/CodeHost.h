// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37F (docs/commands/batch37_plan.md): run_code, JavaScript run in DNURBS against the current model. This is what a
// script reaches: the model (a Document), the command runner and its line player, and, in the window, DNURBS's own MCP
// tools (intent, nodes ...) and control requests (check ...). The script itself runs in CodeEngine; everything it does
// goes through a Host, so the same script runs in the window and in the tests (CoreHost: a document of its own).
// Qt Core only (QJsonObject for the window's answers); no widgets.

#include <QJsonObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace dn {
class Document;
class CommandRunner;
class CommandFilePlayer;
}  // namespace dn

namespace dn::code {

// How a command line or a step ended.
struct Outcome {
    bool ok = true;
    std::string error;  // why it failed (the command's own words where it said any)
    std::string note;   // said, not a failure (words left over after the command finished)
};

class Host {
public:
    virtual ~Host() = default;
    virtual Document& doc() = 0;
    virtual CommandRunner& runner() = 0;
    // One command line played as typed (options Name=Value, points x,y,z, "Enter"); returns when it ended, or when its
    // words ran out and it waits (the caller then gives it more, or cancels it).
    virtual Outcome playLine(const std::string& line) = 0;
    // After input reached a waiting command: lets the window catch up (its events); nothing in the tests.
    virtual void settle() {}
    // A DNURBS MCP tool by name (intent, nodes ...), answered as the tool answers ({"text", "isError"}); nothing when
    // this host has no tools (the tests).
    virtual std::optional<QJsonObject> tool(const QString& name, const QJsonObject& args)
    {
        (void)name, (void)args;
        return std::nullopt;
    }
    // A control request answered by the window (check ...); nothing when this host has none.
    virtual std::optional<QJsonObject> request(const QJsonObject& req)
    {
        (void)req;
        return std::nullopt;
    }
    // dn.render (docs/commands/three_js_scripts.md, "the render window from a script"): why this host has no render
    // window to ask; empty when it has one. A script's requests are kept in the run's result (RunResult::render) and
    // done by the window after the run has ended and been kept, never while the script runs.
    virtual std::string renderWhy() const { return "the render window is reached from Sophicfire's window only (not in a script node or a code generator)"; }
    // A line for the command history.
    virtual void say(const std::string& line) { (void)line; }
    // Whether a command works with files (refused in a script, whatever the permission).
    virtual bool fileCommand(const std::string& name) const;
    // Card CODEGEN2: why the script may not change or delete this object (a generator's input: read only); empty: it may.
    virtual std::string readOnlyWhy(std::uint64_t id) const
    {
        (void)id;
        return {};
    }
    // The run's start and end: one undo step. begin false with `why` when a run cannot start now (a command waits ...).
    // end: keep (a run that worked) merges the run's undo steps into one; otherwise (a dry run, or a failure) the model
    // is put back as it was at begin. Returns the undo step's name ("" when nothing was kept).
    virtual bool begin(bool dry, const std::string& summary, std::string& why) = 0;
    virtual std::string end(bool keep, const std::string& note) = 0;
};

// The host of the tests (and of anything without a window): a document with its runner and player, all its own.
class CoreHost : public Host {
public:
    CoreHost(Document& doc, CommandRunner& runner, CommandFilePlayer& player);
    ~CoreHost() override;
    Document& doc() override { return m_doc; }
    CommandRunner& runner() override { return m_runner; }
    Outcome playLine(const std::string& line) override;
    bool begin(bool dry, const std::string& summary, std::string& why) override;
    std::string end(bool keep, const std::string& note) override;
    std::string undoPrefix = "[AI] code: ";  // card 39E: the Script Editor's own runs are "Script: ..."

protected:
    Document& m_doc;
    CommandRunner& m_runner;
    CommandFilePlayer& m_player;

private:
    struct Saved;
    Saved* m_saved = nullptr;
};

// The commands a script may not run, whatever the permission: files (Open, Save, Import, Export ...), scripts and
// programs (ReadCommandFile, RunPythonScript ...), the system's clipboard, links and windows outside the model. Empty
// when `name` may run, else why not. `fileCommand` is the host's own rule for files (the registry's).
std::string refusedCommand(const std::string& name, bool fileCommand);

// Card CODEGEN2: dn.check inside a code generator, run on the generator's scratch model (core/Generators.h). The window
// installs its own (the check tool's arguments read as the MCP check reads them); without one, the common arguments
// (ids, checks, against, clearance, tol, min_wall, max_deviation) are read here. The answer as the window's control
// request gives it ({"ok", "pass", "failed", "results" ...} or {"ok": false, "error"}).
using GeneratorCheck = std::function<QJsonObject(const Document& scratch, const QJsonObject& req)>;
void setGeneratorCheck(GeneratorCheck check);

}  // namespace dn::code
