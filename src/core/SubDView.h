// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// How SubD objects are shown, for all of them at once (docs/commands/subd_panel_display.md, the SubD panel): the level
// the smooth surface is subdivided to (Auto, or 0 to 4), whether the control net and the smooth surface are drawn, how
// see-through the smooth surface is, and the colour of the lines on it. Not part of the model or its undo history; the
// window keeps it in its settings.
//
// Also the options the SubD panel shares with commands (it shows what a command last used, and a command started from
// the panel takes what the panel shows): a small table of remembered options by command name.

#include <map>
#include <string>

namespace dn {

struct SubDView {
    int level = -1;           // -1 Auto (subdDisplayLevels: by face count); 0 the control net as a box; 1..4
    bool showNet = false;     // the control net's lines over the smooth surface
    bool showSmooth = true;   // the smooth surface (its faces and the lines on it)
    double opacity = 1.0;     // the smooth surface's faces, 0.3 .. 1
    int gridLines = 1;        // the lines on the smooth surface: 0 white, 1 the object's colour (black), 2 hidden
    bool operator==(const SubDView&) const = default;
};
constexpr int kSubDMaxLevel = 4;

const SubDView& subdView();
// Sets it (values kept in range). A new level makes every SubD's drawing be worked out again.
void setSubDView(const SubDView& v);
// Changes each time the level changes: caches of SubD drawings keep the number they were made at.
unsigned subdViewGeneration();

// Remembered command options ("SubDApplyLevel" -> {"Level" -> "2"}). Empty when never set.
std::string rememberedOption(const std::string& command, const std::string& option);
void rememberOption(const std::string& command, const std::string& option, const std::string& value);
const std::map<std::string, std::map<std::string, std::string>>& rememberedOptions();

}  // namespace dn
