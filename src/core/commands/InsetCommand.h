// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Inset (docs/commands/inset.md).

#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class InsetCommand : public Command {
public:
    const char* name() const override { return "Inset"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step finish(CommandContext& ctx, double distance);
    double distanceAt(const CommandContext& ctx, const ON_3dPoint& p) const;
    bool m_distance = false;  // picking done, the distance is asked for
    bool m_lines = false;     // this run's Corners (kept for the next run when it finishes)
    // SubD faces (picked in face mode before, or clicked here) are inset on the SubD, each region's rim pulled in across
    // its faces. Card 77P: the width follows the mouse at once (core/SubDInset), or is typed.
    bool m_subd = false;
    bool m_picking = false;  // SubD faces being clicked inside the command
    Step finishSubD(CommandContext& ctx, double width);
    const struct SubDInset& subdNow(const CommandContext& ctx) const;  // worked out once for what shows
    double widthAt(const CommandContext& ctx, const ON_3dPoint& p) const;
    struct Cached;
    mutable std::shared_ptr<Cached> m_cached;
    ObjectId m_object = 0;
    std::vector<int> m_faces;
};

}  // namespace dn
