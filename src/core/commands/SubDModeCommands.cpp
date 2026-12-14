// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD modelling modes and the SubD panel's level (docs/commands/subd_keys_modes.md, docs/commands/subd_panel_display.md):
// SubDModeObject / SubDModeVertex / SubDModeEdge / SubDModeFace (keys 0 / 1 / 2 / 3) and SubDApplyLevel.

#include <algorithm>
#include <cctype>
#include <string>

#include "core/Command.h"
#include "core/SelectionFilter.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDModes.h"
#include "core/SubDNet.h"
#include "core/SubDView.h"

namespace dn {

namespace {

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

// ---- the modes: the selection filter set to one kind of SubD part (or back to objects), the selection cleared. Unlike
// SelectionFilterVertices (which turns its mode off when run again) a mode key always lands in its mode.

class SubDModeCommand : public Command {
public:
    explicit SubDModeCommand(SubDMode mode) : m_mode(mode) {}
    const char* name() const override { return subdModeCommand(m_mode); }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        static unsigned own = kFilterAll;  // without the window (tests)
        const unsigned next = subdModeFilter(m_mode, ctx.selectionFilter ? ctx.selectionFilter() : own);
        if (ctx.setSelectionFilter) ctx.setSelectionFilter(next);
        own = next;
        ctx.doc.clearSelection();
        ctx.doc.clearPointSelection();
        return done(subdModeText(m_mode));
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }

private:
    SubDMode m_mode;
};

// ---- SubDApplyLevel: the selected SubDs (none: all) subdivided to the SubD panel's level and that made their control
// net: the same shape, more control points. The level goes back to Auto.

class SubDApplyLevelCommand : public Command {
public:
    const char* name() const override { return "SubDApplyLevel"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        int level = subdView().level;
        // "Level=2" (or "2"): that level instead of the panel's.
        std::string a = lower(args);
        if (const auto eq = a.find('='); eq != std::string::npos) a = a.substr(eq + 1);
        a.erase(std::remove_if(a.begin(), a.end(), [](unsigned char c) { return std::isspace(c); }), a.end());
        if (!a.empty()) {
            if (a == "auto") level = -1;
            else if (a.size() == 1 && a[0] >= '0' && a[0] <= '4') level = a[0] - '0';
            else return cancelled("SubDApplyLevel: the level is 0 to 4 (or Auto).");
        }
        // Auto shows each SubD at a level of its own: applied, one step (four times the faces), not the many Auto may show.
        const int steps = level < 0 ? 1 : level;
        if (steps == 0) return cancelled("Level 0 shows the control net itself: nothing to apply.");
        rememberOption("SubDApplyLevel", "Level", level < 0 ? "Auto" : std::to_string(level));
        std::vector<ObjectId> ids = selectedSubDs(ctx.doc);
        if (ids.empty())
            for (const Object& o : ctx.doc.objects())
                if (ON_SubD::Cast(o.geometry.get()) && ctx.doc.isSelectable(o)) ids.push_back(o.id);
        if (ids.empty()) return cancelled("There is no SubD to apply the level to.");
        int changed = 0;
        std::string why;
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            const auto* old = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!old) continue;
            std::string w;
            auto s = subdAppliedLevel(*old, steps, &w);
            if (!s) {
                why = w;
                continue;
            }
            if (replaceWithNet(ctx.doc, id, subdNet(*s), w)) ++changed;
            else why = w;
        }
        if (!changed) return cancelled(why.empty() ? "Nothing was subdivided." : why);
        SubDView v = subdView();
        v.level = -1;
        setSubDView(v);
        ctx.doc.clearPointSelection();
        return done(std::to_string(changed) + (changed == 1 ? " SubD" : " SubDs") + " subdivided " + std::to_string(steps) +
                    (steps == 1 ? " time" : " times") + " into a new control net (the same shape); the level is Auto again.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SubDModeObject", dn::SubDModeCommand(dn::SubDMode::Object))
DN_COMMAND("SubDModeVertex", dn::SubDModeCommand(dn::SubDMode::Vertex))
DN_COMMAND("SubDModeEdge", dn::SubDModeCommand(dn::SubDMode::Edge))
DN_COMMAND("SubDModeFace", dn::SubDModeCommand(dn::SubDMode::Face))
DN_COMMAND("SubDApplyLevel", dn::SubDApplyLevelCommand())
