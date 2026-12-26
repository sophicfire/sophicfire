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
#include <vector>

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
// Changes each time the level changes (or the cap below): caches of SubD drawings keep the number they were made at.
unsigned subdViewGeneration();

// The budget for all the SubDs shown together (2026-12-23; before, each SubD had its own 400,000 quads and nothing
// counted them together: a document of hundreds of SubDs, shown at once, took 22 GB and froze the window).
// kSubDObjectQuads: the most quads one SubD's smooth surface is drawn with in Auto. kSubDTotalQuads: the most all the
// SubDs shown draw together; over it every SubD's cap is lowered (by quarters: one level less for the largest first)
// until they fit, and a level set in the SubD panel is lowered the same way. Never below one level.
constexpr double kSubDObjectQuads = 400000.0;
constexpr double kSubDTotalQuads = 4000000.0;
struct SubDBudget {
    double objectCap = kSubDObjectQuads;  // the cap each SubD's drawn quads are held to
    bool limited = false;                 // the total was over: the cap is lowered and holds for a panel level too
    double total = 0;                     // quads all the SubDs shown draw together, as it is now
    double wanted = 0;                    // what they would draw without the total budget
    int objects = 0;
    bool operator==(const SubDBudget&) const = default;
};
const SubDBudget& subdBudget();
// How many times a net of `controlQuads` quads is subdivided for drawing under the view's level and this budget.
int subdLevelsFor(double controlQuads);
// The control quads of every SubD shown smooth, given together: works the budget out. True when the cap changed (the
// generation is then bumped: every SubD's drawing is made again at its new level). `total` 0 or less: kSubDTotalQuads.
bool setSubDShownQuads(const std::vector<double>& controlQuads, double total = 0);

// Remembered command options ("SubDApplyLevel" -> {"Level" -> "2"}). Empty when never set.
std::string rememberedOption(const std::string& command, const std::string& option);
void rememberOption(const std::string& command, const std::string& option, const std::string& value);
const std::map<std::string, std::map<std::string, std::string>>& rememberedOptions();

}  // namespace dn
