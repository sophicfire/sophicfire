// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39M2a (docs/commands/batch39_plan.md, docs/commands/command_sweep_report.md 3.3 and 4.1): what a call changed
// besides the model. The window answers the control channel's `look` with what is on screen (the selection's counts,
// each viewport's display mode and camera, which are shown and which is active, the side panel shown, the windows open);
// MCP's bridge reads it before and after a run_command / send_input and tells the client what changed, so a view,
// display mode, selection or panel command no longer answers only "objects: none new, changed or removed", and a window
// opened by a command is named with how to work it through MCP.
//
// Qt Core only (no window), so tests/mcplook/test_mcp_look.cpp checks it on its own.

#include <QJsonObject>
#include <QStringList>

namespace dnmcp::look {

// The lines telling what changed from `before` to `after` (two `look` answers), each starting with a word of its own:
// "view <viewport>:", "display <viewport>:", "viewports shown:", "active viewport:", "selection:", "panel:",
// "node graph:" (card 77N),
// "window opened:", "window closed:". Empty when nothing on screen changed.
struct Changes {
    QStringList screen;   // views, display modes, viewports, selection, panel, node graph
    QStringList windows;  // windows opened and closed
};
Changes changes(const QJsonObject& before, const QJsonObject& after);

// The line said when nothing at all changed (no object, nothing on screen) and the command said nothing either.
QString nothingChangedLine();

// True when `line` is one of the lines above (the command sweep counts them as the reply saying what happened).
bool isLookLine(const QString& line);

}  // namespace dnmcp::look
