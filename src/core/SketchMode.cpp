// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch mode (docs/commands/sketch_menu_mode.md); see SketchMode.h. SketchMode and SketchProjection as commands: the
// window turns the mode on and off and switches the active view (CommandContext::viewAction "sketchmode",
// "sketchprojection"); without a window they say so.

#include "core/SketchMode.h"

#include "core/Command.h"

namespace dn {

namespace {
struct KeyRow {
    char key;
    const char* command;
};
// As close as can be to the habits of SketchUp and the user's DONG SKETCH.
const KeyRow kKeys[] = {
    {'L', "SketchLine"},     {'R', "SketchRectangle"}, {'C', "SketchCircle"}, {'G', "SketchPolygon"},
    {'A', "SketchArc"},      {'P', "SketchPushPull"},  {'M', "SketchMove"},   {'Q', "SketchRotate"},
    {'F', "SketchOffset"},   {'E', "SketchEraser"},    {'B', "SketchPaint"},  {'K', "SketchCut"},
    {'H', "SketchHole"},     {' ', "Select"},          {'I', "SketchProjection"},
};
}  // namespace

std::string sketchKeyCommand(char key)
{
    for (const KeyRow& r : kKeys)
        if (r.key == key) return r.command;
    return {};
}

bool sketchKeyIsTool(bool modeOn, bool commandLineEmpty, bool typing) { return modeOn && commandLineEmpty && !typing; }

const std::vector<SketchShortcut>& sketchShortcuts()
{
    static const std::vector<SketchShortcut> rows = {
        {"L", "Line"},       {"R", "Rectangle"}, {"C", "Circle"},  {"G", "Polygon"},       {"A", "Arc"},
        {"P", "Push/Pull"},  {"M", "Move"},      {"Q", "Rotate"},  {"F", "Offset"},        {"E", "Eraser"},
        {"B", "Paint"},      {"K", "Cut"},       {"H", "Hole"},    {"Space", "Select"},    {"I", "Axonometric / perspective"},
        {"→ ← ↑", "Lock to the red / green / blue axis while drawing (↓ unlocks)"},
        {"Shift", "Hold to keep the inference shown"},
        {"Tab", "Type on the command line (the keys are letters until it is run)"},
    };
    return rows;
}

int SketchModeViews::turnOn(int view, int mode, int sketch)
{
    if (!m_before.count(view)) m_before[view] = mode;
    return sketch;
}

int SketchModeViews::turnOff(int view, int current)
{
    const auto it = m_before.find(view);
    if (it == m_before.end()) return current;
    const int before = it->second;
    m_before.erase(it);
    return before;
}

namespace {

Step finished(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }

// SketchMode: the switch; SketchProjection: the active view between axonometric and perspective (I).
class SketchWindowCommand : public Command {
public:
    explicit SketchWindowCommand(bool projection) : m_projection(projection) {}
    const char* name() const override { return m_projection ? "SketchProjection" : "SketchMode"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.viewAction) return finished("Needs a window.");
        double value = -1;  // SketchMode: toggled; "On" / "Off" set it
        if (!args.empty() && (args[0] == 'o' || args[0] == 'O'))
            value = (args.size() > 1 && (args[1] == 'n' || args[1] == 'N')) ? 1 : 0;
        if (!ctx.viewAction(m_projection ? "sketchprojection" : "sketchmode", value)) return finished("No view to change.");
        return finished({});
    }
    Step input(CommandContext&, const Input&) override { return finished({}); }

private:
    bool m_projection;
};

}  // namespace

}  // namespace dn

DN_COMMAND("SketchMode", dn::SketchWindowCommand(false))
DN_COMMAND("SketchProjection", dn::SketchWindowCommand(true))
