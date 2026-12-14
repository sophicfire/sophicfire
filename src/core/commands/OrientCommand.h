// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Orient (two points to two points) and Orient3Pt (three to three): docs/commands/orient_scale1d.md.

#include <optional>
#include <vector>

#include "core/Command.h"

namespace dn {

class OrientCommand : public Command {
public:
    explicit OrientCommand(int pointCount) : m_count(pointCount) {}
    const char* name() const override { return m_count == 3 ? "Orient3Pt" : "Orient"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    // What is wrong with `p` as the next point ("" if nothing).
    std::string problemWith(const CommandContext& ctx, const ON_3dPoint& p) const;
    // With every point given and `last` as the final target.
    std::optional<ON_Xform> transformTo(const ON_3dPoint& last) const;

    int m_count;  // reference points, and as many targets
    bool m_selecting = false, m_copy = false, m_scale = false;
    std::vector<ObjectId> m_objects;
    std::vector<ON_3dPoint> m_points;  // references, then targets
};

}  // namespace dn
