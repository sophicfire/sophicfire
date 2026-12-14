// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MeshBox, MeshPlane, MeshSphere, MeshCylinder, MeshCone, MeshTruncatedCone, MeshTorus, MeshEllipsoid
// (docs/commands/mesh_primitives.md): the NURBS primitive's own command takes the points (the same prompts and
// options), and hands the shape over; this adds the face-count options and makes a mesh from it.

#include <memory>
#include <optional>
#include <string>

#include "core/Command.h"
#include "core/MeshPrimitives.h"

namespace dn {

class MeshPrimitiveCommand : public Command {
public:
    using Kind = PrimitiveShape::Kind;
    explicit MeshPrimitiveCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    std::vector<PreviewPolyline> snapTargets() const override { return m_inner->snapTargets(); }
    std::vector<std::shared_ptr<const ON_Curve>> snapCurves() const override { return m_inner->snapCurves(); }

    // The counts the next run starts from (kept while the program runs; tests reset them).
    static MeshFaceCounts& remembered(Kind kind);

private:
    Step after(Step s);                 // the inner command's step, with the count options added
    Prompt decorated(Prompt p) const;
    Prompt valuePrompt() const;
    bool set(const std::string& option, const std::string& value, std::string& why);
    int* countFor(const std::string& option);
    int countOf(const std::string& option) const;
    bool make(CommandContext& ctx, const PrimitiveShape& shape, std::string& why);

    Kind m_kind;
    std::unique_ptr<Command> m_inner;
    MeshFaceCounts m_counts;
    Prompt m_last;                      // the inner command's last prompt
    std::string m_pending;              // the option whose value is being asked for
    bool m_made = false;
};

}  // namespace dn
