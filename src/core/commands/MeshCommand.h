// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Mesh and Export (docs/commands/mesh_and_export.md).
// Mesh: the chosen surfaces and polysurfaces as mesh objects (closed solids give closed meshes).
// Export: chooses the objects; the window then asks for the file. -Export: the file name is typed
// (for scripts), and the file is written here.

#include "core/Command.h"

namespace dn {

class MeshCommand : public Command {
public:
    const char* name() const override { return "Mesh"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt(const CommandContext& ctx) const;
    Step make(CommandContext& ctx);
    ON_Mesh meshFor(const ON_Brep& b, int* bad) const;  // batch 32D
    int m_quality;  // as last time a mesh was made (kept only then)
    // Batch 32D (docs/commands/mesh_and_export.md, batch 32D section): mesh by target, this run only (0: not used).
    enum class Ask { None, MaxEdge, Tolerance, TargetFaces };
    Ask m_ask = Ask::None;
    double m_maxEdge = 0, m_tolerance = 0;
    int m_targetFaces = 0;
    bool m_evenFlat = true;  // card NPICK-2: flat faces' triangles even (this run only)
    bool m_deleteInput = false;  // batch 33C: Mesh DeleteInput=Yes deletes what was meshed (this run only: not remembered)

public:
    MeshCommand();
};

class ExportCommand : public Command {
public:
    explicit ExportCommand(bool typedName) : m_typed(typedName) {}
    const char* name() const override { return m_typed ? "-Export" : "Export"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    bool recordsUndo() const override { return false; }

private:
    bool m_typed = false;
    bool m_askName = false;
};

}  // namespace dn
