// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MeshPolyline, MeshFromLines, MeshFromPoints, AppendToMesh (docs/commands/mesh_from_curves_points.md): select the
// curves, points or meshes, then Enter; the new mesh is added (AppendToMesh: the first mesh takes in the others), as one
// undo step.

#include "core/Command.h"

namespace dn {

class MeshFromCurvesCommand : public Command {
public:
    enum class Kind { Polyline, Lines, Points, Append };
    explicit MeshFromCurvesCommand(Kind kind) : m_kind(kind) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

    // MeshFromPoints' MaxEdgeLength (0: no limit); kept while the program runs.
    static double& rememberedMaxEdge();

private:
    Prompt prompt() const;
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    Step run(CommandContext& ctx);
    Step append(CommandContext& ctx);

    Kind m_kind;
    bool m_askMaxEdge = false;
    ObjectId m_target = 0;  // AppendToMesh: the mesh the others go into
};

}  // namespace dn
