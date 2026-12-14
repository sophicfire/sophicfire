// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ArrayCrv (docs/commands/array_crv.md): copies of the selected objects along a curve, placed as they sit by
// the curve's start.

#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Deform.h"

namespace dn {

class ArrayCrvCommand : public Command {
public:
    const char* name() const override { return "ArrayCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Path, Confirm, Value };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    // Every copy's transform (the original's own place left out).
    std::vector<ON_Xform> transforms() const;
    // Batch 33C: AlignStart=Yes turns the objects first, about the path's start, so their CPlane X lies along the curve
    // there (the original too); identity otherwise.
    ON_Xform startTurn() const;
    Step make(CommandContext& ctx);

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_objects;
    ON_Plane m_plane;
    std::shared_ptr<ON_Curve> m_path;
    bool m_fromEnd = false;
    int m_count = 2;
    double m_distance = 0;  // > 0: spacing along the curve instead of a count
    ArrayOrient m_orient = ArrayOrient::Freeform;
    bool m_alignStart = false;  // batch 33C
    bool m_reference = false;   // card 62B: Reference=Yes, reference copies (share the base and the modifier layers)
    std::string m_pending;  // the option whose value is asked
};

}  // namespace dn
