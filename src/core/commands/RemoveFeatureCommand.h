// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RemoveFeature (docs/commands/remove_feature.md, batch 25 card C): faces of a closed solid removed and the solid closed
// again by the faces round them (needs OCCT).

#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class RemoveFeatureCommand : public Command {
public:
    const char* name() const override { return "RemoveFeature"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // Chain=Yes|No, remembered from one run to the next.
    static bool chain();
    static void setChain(bool on);

private:
    Prompt prompt() const;
    Step apply(CommandContext& ctx);
    Step pickFace(CommandContext& ctx, ObjectId id, int face);
    ObjectId m_object = 0;
    std::vector<int> m_parts;   // faces picked
    std::vector<int> m_failed;  // faces the last try could not remove (shown in red)
};

}  // namespace dn
