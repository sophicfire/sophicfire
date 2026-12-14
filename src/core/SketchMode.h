// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sketch mode (docs/commands/sketch_menu_mode.md), worked out without the window so it can be tested: the single keys
// that pick the Sketch tools while the mode is on, when a key is a tool and when it is typed, and the display mode each
// view had before the mode switched it to Sketch.

#include <map>
#include <string>
#include <vector>

namespace dn {

// The command a single key starts in Sketch mode ("SketchLine" for L ...); "" when the key is not one. `key`: the key's
// letter (upper case), or ' ' for the space bar (Select: the running command ends). I is "SketchProjection".
std::string sketchKeyCommand(char key);

// Whether a key is a Sketch tool rather than a letter typed: only with the mode on, nothing on the command line and the
// command line not taken for typing (Tab, or a click on it, takes it until what was typed is run or cleared).
bool sketchKeyIsTool(bool modeOn, bool commandLineEmpty, bool typing);

struct SketchShortcut {
    std::string keys, what;
};
// The table under Help and in the Sketch switch's tip.
const std::vector<SketchShortcut>& sketchShortcuts();

// The display mode each view had when Sketch mode switched it to the Sketch display (a view's key, a mode's number).
class SketchModeViews {
public:
    // Turning the mode on in a view showing `mode`: remembered (once), and the mode to show now (`sketch`).
    int turnOn(int view, int mode, int sketch);
    // Turning it off: the mode the view had before (`current` when it was not switched by the mode).
    int turnOff(int view, int current);
    bool switched(int view) const { return m_before.count(view) > 0; }

private:
    std::map<int, int> m_before;
};

}  // namespace dn
