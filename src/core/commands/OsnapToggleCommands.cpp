// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DisableOsnap, ShowOsnap, ProjectOsnap, SmartTrack, SnapToLocked, SnapToMeshObject, SnapToSubDObject
// (docs/commands/osnap_more.md): each toggles its switch (or sets it with "On" / "Off") and is done; not an undo step.
// The window runs them itself while another command waits, so that one goes on (MainWindow::runSnapToggleTyped).

#include "core/Command.h"
#include "core/Snap.h"

namespace dn {

namespace {

class SnapToggleCommand : public Command {
public:
    explicit SnapToggleCommand(const char* name) : m_name(name) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    // Card 77G: "SmartTrack Off" on a line (run_command, a command file) sets it, not flips it.
    bool takesArguments() const override { return true; }
    Step start(CommandContext&, const std::string& args) override
    {
        Step s;
        s.state = Step::State::Done;
        runSnapToggle(m_name, args, s.message);
        return s;
    }
    Step input(CommandContext&, const Input&) override
    {
        Step s;
        s.state = Step::State::Done;
        return s;
    }

private:
    const char* m_name;
};

}  // namespace

}  // namespace dn

DN_COMMAND("DisableOsnap", dn::SnapToggleCommand("DisableOsnap"))
DN_COMMAND("ShowOsnap", dn::SnapToggleCommand("ShowOsnap"))
DN_COMMAND("ProjectOsnap", dn::SnapToggleCommand("ProjectOsnap"))
DN_COMMAND("SmartTrack", dn::SnapToggleCommand("SmartTrack"))
DN_COMMAND("SnapToLocked", dn::SnapToggleCommand("SnapToLocked"))
DN_COMMAND("SnapToMeshObject", dn::SnapToggleCommand("SnapToMeshObject"))
DN_COMMAND("SnapToSubDObject", dn::SnapToggleCommand("SnapToSubDObject"))
