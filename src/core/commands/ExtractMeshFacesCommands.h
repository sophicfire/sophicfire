// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtractMeshFaces, ExtractConnectedMeshFaces, ExtractMeshFacesByArea, ExtractMeshFacesByAspectRatio,
// ExtractMeshFacesByDraftAngle, ExtractDuplicateMeshFaces (docs/commands/extract_mesh_faces.md). The faces found come out
// of their mesh as a new mesh (selected, on the same layer with the same colour, name and linetype); the mesh keeps the
// rest (a mesh left with no faces is deleted).

#include <utility>
#include <vector>

#include "core/Command.h"

namespace dn {

class ExtractMeshFacesCommand : public Command {
public:
    enum class Kind { Pick, Connected, Area, AspectRatio, DraftAngle, Duplicate, Delete };  // Delete: batch 30C (DeleteMeshFaces)
    explicit ExtractMeshFacesCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // The values each command remembers (saved when a run finishes).
    struct Remembered {
        double angle = 30;            // Connected (0: any angle)
        double minArea = 0, maxArea = 1;
        double aspectRatio = 10;
        double minDraft = 0, maxDraft = 30;
    };
    static Remembered& remembered();

private:
    enum class Stage { Select, Value, DirectionStart, DirectionEnd };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    Step picked(CommandContext& ctx);
    Step next(CommandContext& ctx);  // after a value: the next one, or run
    Step run(CommandContext& ctx);
    Step extract(CommandContext& ctx, const std::vector<std::pair<ObjectId, std::vector<int>>>& faces, const char* none);

    Kind m_kind;
    Remembered m_values;
    Stage m_stage = Stage::Select;
    int m_value = 0;              // which value is asked (Area: min, max; DraftAngle: min, max)
    bool m_askAngle = false;      // Connected: the angle is being typed
    std::vector<std::pair<ObjectId, int>> m_faces;  // Pick
    std::optional<ON_3dVector> m_pull;              // DraftAngle: a direction given (otherwise the CPlane's z)
    ON_3dPoint m_pullFrom = ON_3dPoint::UnsetPoint;
};

}  // namespace dn
