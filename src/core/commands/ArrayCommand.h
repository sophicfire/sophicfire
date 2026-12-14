// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Array (rectangular), ArrayPolar and ArrayLinear (docs/commands/array.md): copies of the selected
// objects, each moved (or turned) by the same step once more than the last.
// Card 39G3 (docs/commands/batch39_plan.md): ArrayLinear's Twist and Scale turn and scale each copy once more than the
// last about the axis along the step through the first reference point (a twisting tower, a spiral stair, stacked
// plates in one command).

#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class ArrayCommand : public Command {
public:
    enum class Kind { Rect, Polar, Linear };
    explicit ArrayCommand(Kind k) : m_kind(k) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage {
        Select,
        CountX, CountY, CountZ,          // Rect
        Cell, CellCorner,                // Rect: unit cell or X spacing; its other corner
        SpacingY, SpacingY2,             // Rect: Y spacing (number, or two points)
        SpacingZ, SpacingZ2,             // Rect: Z spacing
        Center, Count,                   // Polar (Center, Count), Linear (Count)
        Fill, FillRef,                   // Polar: fill angle (number, or two points)
        Ref1, Ref2,                      // Linear: reference points
        Confirm,                         // Rect, Polar: preview; options change it; Enter makes it
        Value,                           // after an option at Confirm: its new value
    };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const;
    // The rectangular stage after the X spacing is known (Y, Z or Confirm, skipping counts of 1).
    Stage afterX() const;
    Stage afterY() const;
    // Every copy's transform for object `id` (the original's own place left out); empty if the
    // array is not complete yet. `cursor`: the point the current stage would take, for the preview.
    std::vector<ON_Xform> transforms(const CommandContext& ctx, ObjectId id, const std::optional<ON_3dPoint>& cursor) const;
    double fillAt(const ON_3dPoint& p) const;  // degrees from m_ref to p around the centre, in (0, 360]
    Step afterCounts();  // after the Z count: the first spacing still needed
    Step make(CommandContext& ctx);
    Step setValue(CommandContext& ctx, double v);
    bool option(const std::string& typed);

    Kind m_kind;
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_objects;
    ON_Plane m_plane;  // construction plane when the objects were chosen
    // Rect
    int m_nx = 1, m_ny = 1, m_nz = 1;
    double m_sx = 0, m_sy = 0, m_sz = 0;  // signed spacings along the plane's x, y and normal
    // Polar and Linear
    int m_count = 2;
    ON_3dPoint m_center = ON_3dPoint::UnsetPoint;
    double m_fill = 360;  // degrees; counterclockwise about the plane's normal
    bool m_rotate = true;
    ON_3dPoint m_ref = ON_3dPoint::UnsetPoint;  // first point of a two-point input
    ON_3dVector m_step = ON_3dVector::ZeroVector;  // Linear: from one copy to the next
    // Card 39G3, Linear: each copy turned Twist degrees and scaled Scale times more than the last about the axis along
    // the step through the first reference point; ScaleAlong=No scales across the axis only (a plate keeps its
    // thickness). Not remembered: each run starts with 0, 1 and No.
    double m_twist = 0, m_scale = 1;
    bool m_scaleAlong = false;
    bool m_reference = false;  // card 62B: Reference=Yes, reference copies (share the base and the modifier layers)
    std::string m_pending;                      // the option whose value is asked (Stage::Value)
    Stage m_back = Stage::Confirm;              // where Stage::Value goes back to
};

}  // namespace dn
