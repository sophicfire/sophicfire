// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Bend, Twist and Taper (docs/commands/bend_twist_taper.md); Stretch (docs/commands/shear_stretch.md).

#include <optional>
#include <vector>

#include "core/Command.h"
#include "core/Deform.h"

namespace dn {

// A target deformed: its selected control points moved, or the whole object.
Deformed deformTarget(const Document& doc, ObjectId id, const Morph& m, double tol, const Creases& creases = {});
// The objects deformed (or copies of them): returns what could not be done, "" if all went well.
std::string applyMorph(Document& doc, const std::vector<ObjectId>& objects, const Morph& m, bool copy, std::vector<ObjectId>& copies, int& added,
                       const Creases& creases = {});

class DeformCommand : public Command {
public:
    enum class Kind { Bend, Twist, Taper, Stretch };
    explicit DeformCommand(Kind k) : m_kind(k) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // Select; the axis or spine (Start, End); then Bend: Through. Twist: Angle (a number or a first reference point),
    // Reference (the second). Taper: StartSize, EndSize (numbers, or points measured from the axis).
    enum class Stage { Select, Start, End, Through, Angle, Reference, StartSize, EndSize, NewEnd };
    Prompt prompt() const;
    std::optional<Morph> morphFor(const ON_3dPoint& p) const;  // the last input given as a point
    std::optional<Morph> morphForNumber(double v) const;
    double distanceFromAxis(const ON_3dPoint& p) const;
    Step apply(CommandContext& ctx, const Morph& m);
    Creases creases() const;  // Stretch: square to the axis at both ends

    Kind m_kind;
    Stage m_stage = Stage::Select;
    bool m_copy = false, m_straight = false, m_symmetric = false, m_infinite = false, m_flat = false;
    std::vector<ObjectId> m_objects;
    ON_3dPoint m_start = ON_3dPoint::UnsetPoint, m_end = ON_3dPoint::UnsetPoint, m_ref = ON_3dPoint::UnsetPoint;
    double m_startSize = 0;
    mutable double m_newLength = 0;  // Stretch: the last new length given (or previewed)
    ON_Plane m_plane;
};

}  // namespace dn
