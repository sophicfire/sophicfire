// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MergeAllCoplanarFaces: in each selected polysurface, neighbouring faces in one plane become one face.
// See docs/commands/merge_coplanar_faces.md.

#include "core/Command.h"

namespace dn {

class MergeAllCoplanarFacesCommand : public Command {
public:
    const char* name() const override { return "MergeAllCoplanarFaces"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

}  // namespace dn
