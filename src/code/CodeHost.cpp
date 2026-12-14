// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37F (docs/commands/batch37_plan.md): the host a run_code script works through; CoreHost for the tests.
#include "code/CodeHost.h"

#include <algorithm>
#include <cctype>

#include "core/CommandRunner.h"
#include "core/CommandSchema.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"

namespace dn::code {

namespace {
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
}  // namespace

bool Host::fileCommand(const std::string& name) const { return isFileCommandName(name, std::string()); }

std::string refusedCommand(const std::string& rawName, bool fileCommand)
{
    std::string name = rawName;
    while (!name.empty() && (name[0] == '-' || name[0] == '_' || name[0] == '!' || name[0] == '\'')) name.erase(0, 1);
    if (name.empty()) return {};
    if (fileCommand || isFileCommandName(name, std::string()))
        return name + " works with files: a script works on the model only (ask the user, or use run_command with Full permission).";
    const std::string n = lower(name);
    // Scripts, programs, links, the system's clipboard and windows of their own: not from a script.
    static const char* const refused[] = {"readcommandfile", "runpythonscript", "editpythonscript", "scripteditor", "runscript",
                                          "hyperlink",       "openurl",         "pluginmanager",    "packagemanager", "plugins",
                                          "exportruifile",   "optionsimport",   "support",          "tutorials",      "exit",
                                          "quit",            "new",             "close",            "copyclipboard",  "paste",
                                          "cutclipboard",    "viewcapturetofile", "viewcapturetoclipboard", "nodeeditor",
                                          "options",         "documentproperties", "testcrash"};
    for (const char* r : refused)
        if (n == r) return name + " is not offered to scripts (files, programs, links, the clipboard or windows outside the model).";
    if (n.find("clipboard") != std::string::npos) return name + " uses the system's clipboard: not offered to scripts.";
    return {};
}

struct CoreHost::Saved {
    Document copy;
    size_t mark = 0;
    bool dry = false;
    std::string summary;
};

CoreHost::CoreHost(Document& doc, CommandRunner& runner, CommandFilePlayer& player) : m_doc(doc), m_runner(runner), m_player(player) {}

CoreHost::~CoreHost() { delete m_saved; }

Outcome CoreHost::playLine(const std::string& line)
{
    if (m_runner.active()) m_runner.input(Input::escape());
    if (m_player.playing()) m_player.stop("another line started");
    m_player.play(commandFileLines(line), "code");
    Outcome o;
    if (m_player.stoppedAt() > 0) o.ok = false, o.error = m_player.stopReason();
    if (!m_player.note().empty()) o.note = m_player.note();
    return o;
}

bool CoreHost::begin(bool dry, const std::string& summary, std::string& why)
{
    if (m_saved) {
        why = "A script is already running.";
        return false;
    }
    if (m_runner.active()) {
        why = m_runner.runningName() + " is still waiting for input: finish or cancel it first.";
        return false;
    }
    m_saved = new Saved{m_doc, m_doc.undoCount(), dry, summary};
    return true;
}

std::string CoreHost::end(bool keep, const std::string& note)
{
    (void)note;
    if (!m_saved) return {};
    std::string undo;
    if (keep && !m_saved->dry) {
        undo = undoPrefix + m_saved->summary;
        m_doc.mergeUndoSince(m_saved->mark, undo);
    } else {
        m_doc.restoreFrom(m_saved->copy);
    }
    delete m_saved;
    m_saved = nullptr;
    return undo;
}

}  // namespace dn::code
