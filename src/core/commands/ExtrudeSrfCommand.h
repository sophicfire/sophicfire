// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtrudeSrf (docs/commands/extrude_srf.md): sweep surfaces straight into solids. With the argument
// "face" (Solid Tools button) the user clicks faces of polysurfaces instead; each makes a new solid.

#include <utility>
#include <vector>

#include "core/Command.h"

namespace dn {

class ExtrudeSrfCommand : public Command {
public:
    const char* name() const override { return "ExtrudeSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Distance, DirFrom, DirTo, Boundary, Path };
    Prompt prompt() const;
    Step takeObjects(CommandContext& ctx, const std::vector<ObjectId>& ids);
    Step toDistance(CommandContext& ctx);
    double distanceTo(const ON_3dPoint& p) const { return (p - m_base) * m_dir; }
    Step make(CommandContext& ctx, double distance);
    Step makeToBoundary(CommandContext& ctx, ObjectId boundary);  // face ToBoundary
    Step makeAlong(CommandContext& ctx, ObjectId path, const ON_3dPoint& clicked);  // face AlongCurve

    Stage m_stage = Stage::Select;
    bool m_faceMode = false;
    bool m_toBoundary = false;  // "face ToBoundary" (docs/commands/extrude_face_to_boundary.md)
    bool m_alongCurve = false;  // "face AlongCurve" (docs/commands/extrude_face_along_curve.md)
    std::vector<ObjectId> m_objects;              // whole surfaces and polysurfaces
    std::vector<std::pair<ObjectId, int>> m_faces;  // face mode: clicked faces
    ON_3dVector m_dir = ON_3dVector::ZAxis;  // unit
    ON_3dPoint m_base;                       // where distances are measured from
    ON_3dPoint m_dirFrom;
    bool m_bothSides = false, m_deleteInput = false;
};

}  // namespace dn
